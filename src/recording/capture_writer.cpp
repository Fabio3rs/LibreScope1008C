#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/file_sync.hpp"
#include <chrono>
#include <utility>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif

namespace hantek::recording {

CaptureWriter::CaptureWriter() = default;

CaptureWriter::~CaptureWriter() {
    (void)close();
}

bool CaptureWriter::write_bytes(const void* data, size_t size) {
    if (std::fwrite(data, 1, size, file_) != size) {
        return false;
    }
    if (track_file_checksum_) {
        file_crc32_ = Crc32::calculate({static_cast<const uint8_t*>(data), size}, ~file_crc32_);
        file_bytes_ += size;
    }
    return true;
}

CaptureWriter::CaptureWriter(CaptureWriter&& other) noexcept {
    std::scoped_lock lock(other.write_mutex_);
    file_ = std::exchange(other.file_, nullptr);
    track_file_checksum_ = other.track_file_checksum_;
    file_crc32_ = other.file_crc32_;
    file_bytes_ = other.file_bytes_;
    stream_buffer_ = std::move(other.stream_buffer_);
    header_ = other.header_;
    expected_seq_ = other.expected_seq_;
    initial_sequence_ = other.initial_sequence_;
    total_samples_per_channel_ = other.total_samples_per_channel_;
    flushed_blocks_ = other.flushed_blocks_;
    is_open_ = other.is_open_;
    enable_trailer_ = other.enable_trailer_;
    telemetry_ = other.telemetry_;
    other.is_open_ = false;
}

CaptureWriter& CaptureWriter::operator=(CaptureWriter&& other) noexcept {
    if (this != &other) {
        (void)close();
        std::scoped_lock lock(write_mutex_, other.write_mutex_);
        file_ = std::exchange(other.file_, nullptr);
        track_file_checksum_ = other.track_file_checksum_;
        file_crc32_ = other.file_crc32_;
        file_bytes_ = other.file_bytes_;
        stream_buffer_ = std::move(other.stream_buffer_);
        header_ = other.header_;
        expected_seq_ = other.expected_seq_;
        initial_sequence_ = other.initial_sequence_;
        total_samples_per_channel_ = other.total_samples_per_channel_;
        flushed_blocks_ = other.flushed_blocks_;
        is_open_ = other.is_open_;
        enable_trailer_ = other.enable_trailer_;
        telemetry_ = other.telemetry_;
        other.is_open_ = false;
    }
    return *this;
}

std::expected<void, core::DeviceError> CaptureWriter::open(
    const std::filesystem::path& file_path,
    double sample_rate,
    uint8_t channel_mask,
    SampleStorageFormat format,
    double channel_rate_hz,
    std::optional<uint64_t> first_sequence,
    CaptureCreation creation,
    std::optional<ChannelRanges> ranges,
    bool track_file_checksum,
    std::optional<CaptureTransformExtension> transforms,
    std::optional<CaptureSegmentIdentity> identity
) {
    std::scoped_lock lock(write_mutex_);
    if (is_open_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }

    if (channel_mask == 0 || (ranges && !valid_channel_ranges(channel_mask, *ranges)) ||
        (identity && !valid_segment_identity(*identity)) ||
        (transforms && (format != SampleStorageFormat::RawAdc12_Int16 ||
                        (!std::ranges::all_of(transforms->channels, valid_capture_transform) ||
                         !std::ranges::all_of(transforms->curves, valid_capture_curve)))) ||
        !std::isfinite(channel_rate_hz) || channel_rate_hz < 0 ||
        !std::isfinite(sample_rate) || sample_rate <= 0 ||
        (format != SampleStorageFormat::Float32_Volts && format != SampleStorageFormat::RawAdc12_Int16)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    if (!stream_buffer_) {
        stream_buffer_.reset(new (std::nothrow) char[stream_buffer_bytes]);
    }
    if (!stream_buffer_) {
        return std::unexpected(core::DeviceError::BufferOverflow);
    }
#ifdef _WIN32
    const int disposition = creation == CaptureCreation::Exclusive ? _O_EXCL : _O_TRUNC;
    const int fd = _wopen(file_path.c_str(), _O_WRONLY | _O_CREAT | _O_BINARY | _O_NOINHERIT | disposition,
                          _S_IREAD | _S_IWRITE);
    if (fd >= 0) {
        file_ = _fdopen(fd, "wb");
        if (!file_) {
            _close(fd);
        }
    }
#else
    file_ = std::fopen(file_path.c_str(), creation == CaptureCreation::Exclusive ? "wbx" : "wb");
#endif
    if (!file_) {
        return std::unexpected(core::DeviceError::IoError);
    }
    if (std::setvbuf(file_, stream_buffer_.get(), _IOFBF, stream_buffer_bytes) != 0) {
        std::fclose(std::exchange(file_, nullptr));
        return std::unexpected(core::DeviceError::IoError);
    }

    // Preenche cabeçalho
    header_ = CaptureFileHeader{};
    header_.magic = transforms ? CAPTURE_FILE_MAGIC_V4 : CAPTURE_FILE_MAGIC_V3;
    header_.version = transforms ? CAPTURE_FORMAT_VERSION_4 : CAPTURE_FORMAT_VERSION_3;
    if (identity) {
        header_.magic = CAPTURE_FILE_MAGIC_V5;
        header_.version = CAPTURE_FORMAT_VERSION_5;
    }
    const bool has_curves = transforms && std::ranges::any_of(transforms->curves, &core::VoltageCurve::complete);
    uint32_t curve_crc{};
    if (has_curves) {
        header_.magic = CAPTURE_FILE_MAGIC_V6;
        header_.version = CAPTURE_FORMAT_VERSION_6;
        curve_crc = Crc32::calculate(std::span(reinterpret_cast<const uint8_t*>(&transforms->curves), sizeof(CaptureCurves)));
    }
    if (channel_rate_hz > 0) {
        header_.reserved_flags = HAS_CHANNEL_RATE;
        header_.channel_rate_hz = channel_rate_hz;
    }
    if (first_sequence) {
        header_.reserved_flags |= HAS_FIRST_SEQUENCE;
        header_.first_sequence = *first_sequence;
    }
    header_.header_size = sizeof(CaptureFileHeader);
    if (has_curves) {
        header_.header_size += sizeof(CaptureCurves) + sizeof(curve_crc);
    }
    if (identity) {
        header_.header_size += sizeof(CaptureSegmentExtension);
    }
    if (transforms) {
        header_.header_size += CAPTURE_AFFINE_TRANSFORM_BYTES;
        const auto bytes = std::span(reinterpret_cast<const uint8_t*>(&*transforms), offsetof(CaptureTransformExtension, crc32));
        transforms->crc32 = Crc32::calculate(bytes);
    }
    if (ranges) {
        header_.reserved_flags |= HAS_CHANNEL_RANGES;
        header_.channel_ranges = *ranges;
    }

    auto now = std::chrono::system_clock::now();
    header_.start_timestamp_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count()
    );

    header_.sample_rate_hz = sample_rate;
    header_.active_channels_mask = channel_mask;
    header_.sample_format = static_cast<uint8_t>(format);

    header_.channel_count = std::popcount(channel_mask);

    // Calcula CRC32 dos primeiros 60 bytes (exclui o campo crc32 no fim)
    auto header_span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(&header_),
        sizeof(CaptureFileHeader) - sizeof(uint32_t)
    );
    header_.header_crc32 = Crc32::calculate(header_span);

    // Escreve cabeçalho no arquivo
    // A normal trigger may wait indefinitely before the first sample block.
    track_file_checksum_ = track_file_checksum;
    file_crc32_ = 0;
    file_bytes_ = 0;
    if (!write_bytes(&header_, sizeof(header_)) ||
        (transforms && !write_bytes(&*transforms, CAPTURE_AFFINE_TRANSFORM_BYTES)) ||
        (has_curves && (!write_bytes(&transforms->curves, sizeof(CaptureCurves)) ||
                        !write_bytes(&curve_crc, sizeof(curve_crc)))) ||
        (identity && !write_bytes(encode_segment_identity(*identity).data(), sizeof(CaptureSegmentExtension))) ||
        std::fflush(file_) != 0 || std::ferror(file_)) {
        std::fclose(std::exchange(file_, nullptr));
        return std::unexpected(core::DeviceError::IoError);
    }

    expected_seq_ = first_sequence.value_or(0);
    initial_sequence_ = expected_seq_;
    total_samples_per_channel_ = 0;
    flushed_blocks_ = 0;
    is_open_ = true;
    telemetry_.reset();

    return {};
}

std::expected<void, core::DeviceError> CaptureWriter::close(
    bool terminal_usb_gap,
    ClosureReason reason,
    std::optional<bool> write_trailer,
    bool sync_file
) {
    std::scoped_lock lock(write_mutex_);
    if (is_open_) {
        bool trailer_written = true;
        const bool should_write_trailer = write_trailer.value_or(enable_trailer_);
        if (terminal_usb_gap) {
            trailer_written = write_bytes(USB_GAP_TRAILER.data(), USB_GAP_TRAILER.size());
        } else if (should_write_trailer) {
            CaptureCompletionTrailer trailer{};
            trailer.magic = CAPTURE_TRAILER_MAGIC;
            trailer.version = 1;
            trailer.trailer_size = sizeof(CaptureCompletionTrailer);
            trailer.closure_reason = static_cast<uint32_t>(reason);
            trailer.gaps_count = static_cast<uint32_t>(telemetry_.gap_count());
            trailer.total_blocks = telemetry_.total_blocks();
            trailer.total_samples_per_channel = total_samples_per_channel_;
            auto now = std::chrono::system_clock::now();
            trailer.end_timestamp_ns = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count()
            );
            trailer.first_sequence = initial_sequence_;
            trailer.overruns_count = static_cast<uint32_t>(telemetry_.overrun_count());
            trailer.trailer_crc32 = calculate_trailer_crc32(trailer);
            trailer_written = write_bytes(&trailer, sizeof(trailer));
        }

        const bool flushed = std::fflush(file_) == 0 && !std::ferror(file_);
        if (flushed) {
            flushed_blocks_ = telemetry_.total_blocks();
        }
        const bool synced = !sync_file || (flushed && sync_flushed_file(file_));
        const bool closed = std::fclose(std::exchange(file_, nullptr)) == 0;
        is_open_ = false;
        if (!trailer_written || !flushed || !synced || !closed) {
            telemetry_.record_error();
            return std::unexpected(core::DeviceError::IoError);
        }
    }
    return {};
}

bool CaptureWriter::is_open() const noexcept {
    std::scoped_lock lock(write_mutex_);
    return is_open_;
}

uint64_t CaptureWriter::flushed_blocks() const {
    std::scoped_lock lock(write_mutex_);
    return flushed_blocks_;
}

std::expected<void, core::DeviceError> CaptureWriter::write_batch(
    const core::SampleBatch& batch,
    uint8_t extra_flags,
    uint64_t* written_timestamp_ns
) {
    std::scoped_lock lock(write_mutex_);
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (std::ferror(file_)) {
        return std::unexpected(core::DeviceError::IoError);
    }

    if ((header_.reserved_flags & HAS_CHANNEL_RATE) && batch.sample_rate_hz != header_.channel_rate_hz) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const bool raw = header_.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_bytes = raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample);
    const size_t stride = header_.channel_count * sample_bytes;
    size_t points_per_channel = 0;
    uint8_t active_mask = 0;
    for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
        const size_t count = raw ? batch.raw_channels[ch].size() : batch.channels[ch].size();
        if (count == 0) {
            continue;
        }
        if (count > MAX_BLOCK_PAYLOAD_BYTES / stride ||
            (points_per_channel && points_per_channel != count)) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        if (raw && std::ranges::any_of(batch.raw_channels[ch],
                                      [](auto value) { return value > core::MAX_RAW_ADC_CODE; })) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        points_per_channel = count;
        active_mask |= 1U << ch;
    }
    if (active_mask != header_.active_channels_mask) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    uint8_t flags = (extra_flags & ~BLOCK_TIME_QUALITY_MASK) | encode_block_time_quality(batch.time_quality);
    if (batch.has_gap_before() ||
        ((telemetry_.total_blocks() || (header_.reserved_flags & HAS_FIRST_SEQUENCE)) &&
         batch.sequence_id != expected_seq_)) {
        flags |= Flag_GapDetected;
    }

    const size_t total_samples = points_per_channel * header_.channel_count;
    const auto& tail = batch.trailing_adc_words;
    if (!valid_scan_tail(header_.channel_count, tail.size(), batch.physical_scan_width) ||
        std::ranges::any_of(tail, [](auto word) { return word > core::MAX_RAW_ADC_CODE; })) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const size_t tail_bytes = tail.size() * sizeof(core::RawSample);
    const size_t payload_bytes = total_samples * sample_bytes + tail_bytes;
    if (payload_bytes > MAX_BLOCK_PAYLOAD_BYTES) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const size_t channel_bytes = points_per_channel * sample_bytes;
    // Every byte in the active prefix is overwritten before CRC or I/O.
    if (payload_buffer_.size() < payload_bytes) {
        payload_buffer_.resize(payload_bytes);
    }
    uint8_t* dst = payload_buffer_.data();
    for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
        if (!(active_mask & (1U << ch))) {
            continue;
        }
        const void* src = raw ? static_cast<const void*>(batch.raw_channels[ch].data())
                              : static_cast<const void*>(batch.channels[ch].data());
        std::memcpy(dst, src, channel_bytes);
        dst += channel_bytes;
    }

    if (!tail.empty()) {
        std::memcpy(dst, tail.data(), tail_bytes);
    }

    // Preenche cabeçalho do bloco
    BlockHeader b_hdr{};
    b_hdr.sync_marker = BLOCK_SYNC_MARKER;
    b_hdr.seq_id = batch.sequence_id;

    if (batch.host_timestamp_ns) {
        b_hdr.timestamp_ns = *batch.host_timestamp_ns;
    } else {
        b_hdr.timestamp_ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count();
    }

    b_hdr.points_per_channel = points_per_channel;
    b_hdr.payload_bytes = static_cast<uint32_t>(payload_bytes);
    b_hdr.channel_mask = active_mask;
    b_hdr.flags = flags;
    b_hdr.trailing_adc_words = static_cast<uint8_t>(tail.size());
    b_hdr.physical_scan_width = batch.physical_scan_width;
    b_hdr.block_crc32 = Crc32::calculate(std::span(payload_buffer_).first(payload_bytes), block_crc_seed(header_.version, b_hdr));

    // Grava cabeçalho e payload
    if (!write_bytes(&b_hdr, sizeof(b_hdr)) ||
        !write_bytes(payload_buffer_.data(), payload_bytes) || std::ferror(file_)) {
        telemetry_.record_error(false);
        return std::unexpected(core::DeviceError::IoError);
    }

    expected_seq_ = batch.sequence_id + 1;
    total_samples_per_channel_ += points_per_channel;
    telemetry_.record_block(
        static_cast<uint32_t>(total_samples),
        static_cast<uint32_t>(sizeof(BlockHeader) + payload_bytes),
        flags, b_hdr.trailing_adc_words
    );
    if (written_timestamp_ns) {
        *written_timestamp_ns = b_hdr.timestamp_ns;
    }

    return {};
}

std::expected<void, core::DeviceError> CaptureWriter::flush() {
    std::scoped_lock lock(write_mutex_);
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (std::fflush(file_) != 0 || std::ferror(file_)) {
        telemetry_.record_error();
        return std::unexpected(core::DeviceError::IoError);
    }
    flushed_blocks_ = telemetry_.total_blocks();
    return {};
}

} // namespace hantek::recording
