#include "hantek/recording/capture_reader.hpp"
#include <algorithm>
#include <cstring>

namespace hantek::recording {

core::ChannelTransform CaptureReader::raw_transform(size_t channel) const noexcept {
    if (transform_extension_ &&
        channel < transform_extension_->channels.size()) {
        auto transform = transform_extension_->channels[channel].to_transform();
        transform.voltage_curve = transform_extension_->curves[channel];
        return transform;
    }
    core::ChannelTransform transform;
    if (channel < header_.channel_ranges.size() && has_extended_capture_header(header_.version) &&
        (header_.reserved_flags & HAS_CHANNEL_RANGES)) {
        transform.v_per_lsb = static_cast<float>(
            core::volts_per_lsb(static_cast<core::VoltageRange>(header_.channel_ranges[channel])));
    }
    return transform;
}

static constexpr uint8_t acquisition_error_flags = Flag_BufferOverrun | Flag_Truncated | Flag_HardwareError;

std::string_view to_string(ReadError error) noexcept {
    switch (error) {
    case ReadError::FileNotFound: return "File not found";
    case ReadError::FileTooSmall: return "Incomplete file header";
    case ReadError::InvalidMagic: return "Invalid file signature";
    case ReadError::CorruptedHeader: return "Invalid file header";
    case ReadError::PayloadTruncated: return "Incomplete final block";
    case ReadError::ChecksumMismatch: return "CRC mismatch";
    case ReadError::InvalidBlock: return "Inconsistent block layout or sample";
    case ReadError::ExtraData: return "Unexpected bytes between blocks or after final block";
    case ReadError::SequenceGap: return "Sequence discontinuity";
    case ReadError::AcquisitionError: return "Acquisition error recorded during capture";
    case ReadError::IoError: return "File I/O error";
    case ReadError::EndOfFile: return "End of file";
    case ReadError::Cancelled: return "Inspection cancelled";
    }
    return "Unknown read error";
}

CaptureReader::CaptureReader(size_t read_buffer_bytes)
    : read_buffer_(read_buffer_bytes) {}

CaptureReader::~CaptureReader() {
    close();
}

CaptureReader::CaptureReader(CaptureReader&& other) noexcept
    : read_buffer_(std::move(other.read_buffer_))
    , file_(std::move(other.file_))
    , path_(std::move(other.path_))
    , header_(other.header_)
    , transform_extension_(other.transform_extension_)
    , segment_identity_(other.segment_identity_)
    , session_id_(std::move(other.session_id_))
    , is_open_(other.is_open_)
    , expected_seq_(other.expected_seq_)
    , valid_blocks_read_(other.valid_blocks_read_)
    , corrupted_blocks_(other.corrupted_blocks_)
    , gaps_detected_(other.gaps_detected_)
    , total_samples_per_channel_(other.total_samples_per_channel_)
    , acquisition_errors_(other.acquisition_errors_)
    , is_truncated_(other.is_truncated_)
    , trailer_(other.trailer_)
    , first_read_error_(other.first_read_error_)
{
    other.is_open_ = false;
}

CaptureReader& CaptureReader::operator=(CaptureReader&& other) noexcept {
    if (this != &other) {
        close();
        file_ = std::move(other.file_);
        read_buffer_ = std::move(other.read_buffer_);
        path_ = std::move(other.path_);
        header_ = other.header_;
        transform_extension_ = other.transform_extension_;
        segment_identity_ = other.segment_identity_;
        session_id_ = std::move(other.session_id_);
        is_open_ = other.is_open_;
        expected_seq_ = other.expected_seq_;
        valid_blocks_read_ = other.valid_blocks_read_;
        corrupted_blocks_ = other.corrupted_blocks_;
        gaps_detected_ = other.gaps_detected_;
        total_samples_per_channel_ = other.total_samples_per_channel_;
        acquisition_errors_ = other.acquisition_errors_;
        is_truncated_ = other.is_truncated_;
        trailer_ = other.trailer_;
        first_read_error_ = other.first_read_error_;
        other.is_open_ = false;
    }
    return *this;
}

std::expected<void, ReadError> CaptureReader::open(const std::filesystem::path& file_path) {
    close();
    transform_extension_.reset();
    segment_identity_.reset();
    session_id_.clear();
    path_ = file_path;

    if (!read_buffer_.empty()) {
        file_.rdbuf()->pubsetbuf(read_buffer_.data(), read_buffer_.size());
    }
    file_.open(path_, std::ios::binary | std::ios::in);
    if (!file_.is_open()) {
        return std::unexpected(ReadError::FileNotFound);
    }

    // Lê cabeçalho fixo
    file_.read(reinterpret_cast<char*>(&header_), sizeof(CaptureFileHeader));
    if (!file_.good()) {
        const auto error = file_.eof() ? ReadError::FileTooSmall : ReadError::IoError;
        close();
        return std::unexpected(error);
    }

    // 1. Valida Magic
    if (header_.magic != CAPTURE_FILE_MAGIC && header_.magic != CAPTURE_FILE_MAGIC_V2 &&
        header_.magic != CAPTURE_FILE_MAGIC_V3 && header_.magic != CAPTURE_FILE_MAGIC_V4 &&
        header_.magic != CAPTURE_FILE_MAGIC_V5 && header_.magic != CAPTURE_FILE_MAGIC_V6) {
        close();
        return std::unexpected(ReadError::InvalidMagic);
    }

    // 2. Valida CRC32 do cabeçalho
    auto header_span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(&header_),
        sizeof(CaptureFileHeader) - sizeof(uint32_t)
    );
    uint32_t expected_crc = Crc32::calculate(header_span);
    const bool v4 = header_.version == CAPTURE_FORMAT_VERSION_4 && header_.magic == CAPTURE_FILE_MAGIC_V4;
    const bool v5 = header_.version == CAPTURE_FORMAT_VERSION_5 && header_.magic == CAPTURE_FILE_MAGIC_V5;
    const bool v6 = header_.version == CAPTURE_FORMAT_VERSION_6 && header_.magic == CAPTURE_FILE_MAGIC_V6;
    constexpr size_t curve_bytes = sizeof(CaptureCurves) + sizeof(uint32_t);
    const bool has_identity = v5 || (v6 && header_.header_size == sizeof(header_) +
        CAPTURE_AFFINE_TRANSFORM_BYTES + curve_bytes + sizeof(CaptureSegmentExtension));
    const size_t base_size = sizeof(header_) + (has_identity ? sizeof(CaptureSegmentExtension) : 0) +
        (v6 ? curve_bytes : 0);
    const bool has_transforms = v4 || v6 || (v5 && header_.header_size == base_size + CAPTURE_AFFINE_TRANSFORM_BYTES);
    const bool supported_version = v4 || v5 || v6 || (header_.version == CAPTURE_FORMAT_VERSION && header_.magic == CAPTURE_FILE_MAGIC) ||
                                   (header_.version == CAPTURE_FORMAT_VERSION_2 && header_.magic == CAPTURE_FILE_MAGIC_V2) ||
                                   (header_.version == CAPTURE_FORMAT_VERSION_3 && header_.magic == CAPTURE_FILE_MAGIC_V3);
    const bool invalid_channel_rate = has_extended_capture_header(header_.version) &&
        (header_.reserved_flags & HAS_CHANNEL_RATE) &&
        (!std::isfinite(header_.channel_rate_hz) || header_.channel_rate_hz <= 0);
    const bool invalid_ranges = has_extended_capture_header(header_.version) &&
        (header_.reserved_flags & HAS_CHANNEL_RANGES) && !valid_channel_ranges(header_.active_channels_mask, header_.channel_ranges);
    if (invalid_ranges || invalid_channel_rate || header_.header_crc32 != expected_crc || !supported_version ||
        header_.header_size != base_size + (has_transforms ? CAPTURE_AFFINE_TRANSFORM_BYTES : 0) || header_.active_channels_mask == 0 ||
        header_.channel_count != std::popcount(header_.active_channels_mask) ||
        !std::isfinite(header_.sample_rate_hz) || header_.sample_rate_hz <= 0 ||
        header_.sample_format > static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16)) {
        close();
        return std::unexpected(ReadError::CorruptedHeader);
    }

    if (has_transforms) {
        CaptureTransformExtension extension;
        file_.read(reinterpret_cast<char*>(&extension), CAPTURE_AFFINE_TRANSFORM_BYTES);
        const auto bytes = std::span(reinterpret_cast<const uint8_t*>(&extension), offsetof(CaptureTransformExtension, crc32));
        if (!file_ || header_.sample_format != static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16) ||
            Crc32::calculate(bytes) != extension.crc32 || !std::ranges::all_of(extension.channels, valid_capture_transform)) {
            close();
            return std::unexpected(ReadError::CorruptedHeader);
        }
        if (v6) {
            uint32_t curve_crc{};
            file_.read(reinterpret_cast<char*>(&extension.curves), sizeof(CaptureCurves));
            file_.read(reinterpret_cast<char*>(&curve_crc), sizeof(curve_crc));
            const auto curve_data = std::span(reinterpret_cast<const uint8_t*>(&extension.curves), sizeof(CaptureCurves));
            if (!file_ || Crc32::calculate(curve_data) != curve_crc ||
                !std::ranges::all_of(extension.curves, valid_capture_curve)) {
                close();
                return std::unexpected(ReadError::CorruptedHeader);
            }
        }
        transform_extension_ = extension;
    }
    if (has_identity) {
        CaptureSegmentExtension extension{};
        file_.read(reinterpret_cast<char*>(extension.data()), extension.size());
        if (!file_ || !(segment_identity_ = decode_segment_identity(extension))) {
            close();
            return std::unexpected(ReadError::CorruptedHeader);
        }
        session_id_ = format_session_uuid(segment_identity_->session_uuid);
    }

    is_open_ = true;
    expected_seq_ = header_.first_sequence;
    valid_blocks_read_ = 0;
    corrupted_blocks_ = 0;
    gaps_detected_ = 0;
    total_samples_per_channel_ = 0;
    acquisition_errors_ = {};
    is_truncated_ = false;
    trailer_.reset();
    first_read_error_.reset();

    return {};
}

void CaptureReader::close() {
    if (file_.is_open()) {
        file_.close();
        is_open_ = false;
    }
}

bool CaptureReader::is_open() const noexcept {
    return is_open_;
}

std::expected<core::SampleBatch, ReadError> CaptureReader::read_next_block() {
    core::SampleBatch batch;
    if (auto result = process_next_block(&batch); !result) {
        return std::unexpected(result.error());
    }
    return batch;
}

std::expected<void, ReadError> CaptureReader::process_next_block(core::SampleBatch* output) {
    if (!is_open_) {
        return std::unexpected(ReadError::FileNotFound);
    }
    if (first_read_error_) {
        return std::unexpected(*first_read_error_);
    }
    auto result = decode_next_block(output);
    if (!result && result.error() != ReadError::EndOfFile) {
        first_read_error_ = result.error();
    }
    return result;
}

bool CaptureReader::find_next_marker(std::streamoff start, std::stop_token stop) {
    file_.clear();
    file_.seekg(start);
    constexpr int MARKER_SEARCH_BUFFER_BYTES = 65536;
    std::array<char, MARKER_SEARCH_BUFFER_BYTES> buffer;
    const uint32_t marker = BLOCK_SYNC_MARKER;
    while (file_ && !stop.stop_requested()) {
        file_.read(buffer.data(), buffer.size());
        const auto size = file_.gcount();
        if (file_.bad()) {
            return false;
        }
        for (std::streamoff i = 0; i + sizeof(marker) <= static_cast<size_t>(size); ++i) {
            if (std::memcmp(buffer.data() + i, &marker, sizeof(marker)) == 0) {
                file_.clear();
                file_.seekg(start + i);
                return file_.good();
            }
        }
        if (size < static_cast<std::streamsize>(buffer.size())) {
            break;
        }
        start += size - static_cast<std::streamoff>(sizeof(marker) - 1);
        file_.seekg(start);
    }
    return false;
}

std::expected<core::SampleBatch, ReadError> CaptureReader::read_next_recovering(
        const std::function<void(const CaptureGap&)>& on_gap, std::stop_token stop, bool include_samples) {
    core::SampleBatch batch;
    if (const auto result =
            recover_next_block(on_gap, stop, &batch, include_samples);
        !result) {
        return std::unexpected(result.error());
    }
    return batch;
}

std::expected<BlockHeader, ReadError> CaptureReader::read_next_header_recovering(
        const std::function<void(const CaptureGap&)>& on_gap, std::stop_token stop) {
    return recover_next_block(on_gap, stop, nullptr, false);
}

std::expected<BlockHeader, ReadError> CaptureReader::recover_next_block(
        const std::function<void(const CaptureGap&)>& on_gap, std::stop_token stop,
        core::SampleBatch* output, bool include_samples) {
    if (!is_open_) {
        return std::unexpected(ReadError::FileNotFound);
    }
    if (file_.bad()) {
        return std::unexpected(ReadError::IoError);
    }
    if (file_.eof()) {
        return std::unexpected(ReadError::EndOfFile);
    }
    const auto begin = file_.tellg();
    if (begin < 0) {
        return std::unexpected(ReadError::IoError);
    }
    const bool known = valid_blocks_read_ || (has_extended_capture_header(header_.version) &&
                                               (header_.reserved_flags & HAS_FIRST_SEQUENCE));
    const auto expected = known ? std::optional(expected_seq_) : std::nullopt;
    std::optional<ReadError> reason;
    auto offset = begin;
    for (;;) {
        if (stop.stop_requested()) {
            return std::unexpected(ReadError::Cancelled);
        }
        BlockHeader block{};
        auto result = decode_next_block(output, nullptr, include_samples, &block, nullptr, {}, true, true);
        if (result && !(block.flags & acquisition_error_flags)) {
            const uint64_t sequence = block.seq_id;
            if (!reason && ((expected && *expected != sequence) ||
                            (block.flags & Flag_GapDetected))) {
                reason = ReadError::SequenceGap;
            }
            if (reason) {
                if (output) {
                    output->has_discontinuity = true;
                }
                on_gap({uint64_t(begin), uint64_t(offset), expected, sequence, *reason});
            }
            return block;
        }
        if (result) {
            if (!reason) {
                reason = ReadError::AcquisitionError;
            }
            if (output) {
                *output = {};
            }
            offset = file_.tellg();
            if (offset < 0) {
                return std::unexpected(ReadError::IoError);
            }
            continue;
        }
        if (result.error() == ReadError::IoError) {
            return std::unexpected(result.error());
        }
        if (result.error() == ReadError::SequenceGap) {
            on_gap({uint64_t(begin), uint64_t(offset) + USB_GAP_TRAILER.size(), expected,
                    std::nullopt, reason.value_or(ReadError::AcquisitionError)});
            return std::unexpected(ReadError::EndOfFile);
        }
        if (result.error() != ReadError::EndOfFile) {
            if (!reason) {
                reason = result.error();
            }
            if (!first_read_error_) {
                first_read_error_ = result.error();
            }
            if (find_next_marker(static_cast<std::streamoff>(offset) + 1, stop)) {
                offset = file_.tellg();
                if (offset < 0) {
                    return std::unexpected(ReadError::IoError);
                }
                continue;
            }
            if (stop.stop_requested()) {
                return std::unexpected(ReadError::Cancelled);
            }
            if (file_.bad() || !file_.eof()) {
                return std::unexpected(ReadError::IoError);
            }
        }
        if (reason) {
            file_.clear();
            file_.seekg(0, std::ios::end);
            const auto end = file_.tellg();
            if (end < 0) {
                return std::unexpected(ReadError::IoError);
            }
            on_gap({uint64_t(begin), uint64_t(end), expected, std::nullopt, *reason});
        }
        return std::unexpected(ReadError::EndOfFile);
    }
}

std::expected<void, ReadError> CaptureReader::decode_next_block(core::SampleBatch* output, uint8_t* flags, bool include_samples,
                                                               BlockHeader* decoded_header, uint32_t* file_crc,
                                                               const PayloadVisitor& visit_payload,
                                                               bool include_session_id, bool recovering) {
    BlockHeader b_hdr{};

    file_.read(reinterpret_cast<char*>(&b_hdr), sizeof(b_hdr));
    if (file_.bad()) {
        return std::unexpected(ReadError::IoError);
    }
    const auto count = file_.gcount();
    if (count == 0 && file_.eof()) {
        return std::unexpected(ReadError::EndOfFile);
    }
    if (has_extended_capture_header(header_.version) &&
        count == static_cast<std::streamsize>(USB_GAP_TRAILER.size()) &&
        file_.eof() && std::memcmp(&b_hdr, USB_GAP_TRAILER.data(), USB_GAP_TRAILER.size()) == 0) {
        ++gaps_detected_;
        return std::unexpected(ReadError::SequenceGap);
    }
    if (count >= static_cast<std::streamsize>(CAPTURE_TRAILER_MAGIC.size()) &&
        std::memcmp(&b_hdr, CAPTURE_TRAILER_MAGIC.data(), CAPTURE_TRAILER_MAGIC.size()) == 0) {
        CaptureCompletionTrailer tr{};
        const size_t copy_bytes = std::min<size_t>(static_cast<size_t>(count), sizeof(b_hdr));
        auto* trailer_bytes = reinterpret_cast<char*>(&tr);
        std::copy_n(reinterpret_cast<const char*>(&b_hdr), copy_bytes, trailer_bytes);
        const size_t needed = sizeof(CaptureCompletionTrailer) - copy_bytes;
        if (needed > 0) {
            file_.read(trailer_bytes + copy_bytes, needed);
            if (file_.gcount() != static_cast<std::streamsize>(needed)) {
                is_truncated_ = true;
                ++corrupted_blocks_;
                return std::unexpected(ReadError::PayloadTruncated);
            }
        }
        if (!is_valid_trailer(tr)) {
            ++corrupted_blocks_;
            return std::unexpected(ReadError::ChecksumMismatch);
        }
        if (tr.total_blocks != valid_blocks_read_ ||
            tr.total_samples_per_channel != total_samples_per_channel_) {
            // Skipping a damaged middle block changes the decoded totals.
            // Only accept that mismatch when the original contiguous ending is known.
            const bool reached_original_end = recovering && corrupted_blocks_ > 0 && valid_blocks_read_ > 0 &&
                has_extended_capture_header(header_.version) && (header_.reserved_flags & HAS_FIRST_SEQUENCE) &&
                tr.gaps_count == 0 && tr.first_sequence == header_.first_sequence &&
                tr.total_blocks > valid_blocks_read_ && tr.total_samples_per_channel > total_samples_per_channel_ &&
                expected_seq_ >= tr.first_sequence && expected_seq_ - tr.first_sequence == tr.total_blocks;
            if (!reached_original_end) {
                ++corrupted_blocks_;
                return std::unexpected(ReadError::InvalidBlock);
            }
        }
        const auto next = file_.peek();
        if (file_.bad()) {
            return std::unexpected(ReadError::IoError);
        }
        if (next != std::ifstream::traits_type::eof()) {
            ++corrupted_blocks_;
            return std::unexpected(ReadError::ExtraData);
        }

        trailer_ = tr;
        return std::unexpected(ReadError::EndOfFile);
    }
    const auto marker = BLOCK_SYNC_MARKER;
    if (std::memcmp(&b_hdr, &marker, std::min<size_t>(count, sizeof(marker))) != 0) {
        ++corrupted_blocks_;
        return std::unexpected(ReadError::ExtraData);
    }
    if (count != sizeof(b_hdr)) {
        is_truncated_ = true;
        return std::unexpected(ReadError::PayloadTruncated);
    }

    const bool raw = has_extended_capture_header(header_.version) &&
                     header_.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_bytes = raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample);
    const bool extended = has_extended_capture_header(header_.version);
    const size_t tail_words = extended ? b_hdr.trailing_adc_words : 0;
    const uint8_t width = extended ? b_hdr.physical_scan_width : 0;
    const size_t tail_bytes = tail_words * sizeof(core::RawSample);
    const uint64_t expected_bytes = uint64_t{b_hdr.points_per_channel} * header_.channel_count * sample_bytes + tail_bytes;
    if (!valid_scan_tail(header_.channel_count, tail_words, width) || !b_hdr.points_per_channel ||
        b_hdr.channel_mask != header_.active_channels_mask ||
        expected_bytes != b_hdr.payload_bytes || expected_bytes > MAX_BLOCK_PAYLOAD_BYTES) {
        ++corrupted_blocks_;
        return std::unexpected(ReadError::InvalidBlock);
    }

    const size_t payload_size = b_hdr.payload_bytes;
    constexpr size_t verification_chunk = 64 * 1024;
    // Recovering replay skips flagged blocks after checking their payload and CRC.
    // Strict block reads still expose the samples for callers inspecting those blocks.
    const bool copy_samples = output && include_samples && !(flags && (b_hdr.flags & acquisition_error_flags));
    const auto buffer_size = copy_samples ? payload_size : std::min(payload_size, verification_chunk);
    if (buffer_size > verification_chunk && buffer_size > payload_buffer_.capacity()) {
        // A plausible corrupt header can request the full 50 MiB limit in a tiny file.
        // Check the open stream before growing the replay buffer beyond one chunk.
        const auto payload_start = file_.tellg();
        file_.seekg(0, std::ios::end);
        const auto end = file_.tellg();
        if (payload_start < 0 || end < 0) {
            return std::unexpected(ReadError::IoError);
        }
        if (end - payload_start < static_cast<std::streamoff>(payload_size)) {
            is_truncated_ = true;
            ++corrupted_blocks_;
            return std::unexpected(ReadError::PayloadTruncated);
        }
        if (!file_.seekg(payload_start)) {
            return std::unexpected(ReadError::IoError);
        }
    }
    if (payload_buffer_.size() < buffer_size) {
        payload_buffer_.resize(buffer_size);
    }
    const size_t adc_offset = raw ? 0 : payload_size - tail_bytes;
    bool invalid_adc = false;
    uint32_t actual_crc = ~block_crc_seed(header_.version, b_hdr);
    uint32_t block_file_crc = 0;
    if (file_crc) {
        const auto header_bytes = std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(&b_hdr), sizeof(b_hdr));
        block_file_crc = Crc32::calculate(header_bytes, ~*file_crc);
    }
    for (size_t offset = 0; offset < payload_size;) {
        const size_t length = std::min(buffer_size, payload_size - offset);
        auto chunk = std::span(payload_buffer_).first(length);
        file_.read(reinterpret_cast<char*>(chunk.data()), length);
        if (file_.bad()) {
            return std::unexpected(ReadError::IoError);
        }
        if (!file_.good()) {
            is_truncated_ = true;
            ++corrupted_blocks_;
            return std::unexpected(ReadError::PayloadTruncated);
        }
        actual_crc = Crc32::calculate(chunk, ~actual_crc);
        if (file_crc) {
            block_file_crc = Crc32::calculate(chunk, ~block_file_crc);
        }
        // Chunk boundaries and the start of the ADC tail are both word aligned.
        constexpr int MAX_RAW_ADC_HIGH_BYTE = core::MAX_RAW_ADC_CODE >> 8;
        for (size_t high = std::max(adc_offset, offset) - offset + 1;
             high < length; high += 2) {
            invalid_adc |= chunk[high] > MAX_RAW_ADC_HIGH_BYTE;
        }
        if (visit_payload) {
            visit_payload(b_hdr, offset, chunk);
        }
        offset += length;
    }
    if (actual_crc != b_hdr.block_crc32) {
        corrupted_blocks_++;
        return std::unexpected(ReadError::ChecksumMismatch);
    }

    if (invalid_adc) {
        ++corrupted_blocks_;
        return std::unexpected(ReadError::InvalidBlock);
    }
    if (output) {
        output->sequence_id = b_hdr.seq_id;
        output->source = core::SignalSource::RecordingReplay;
        if (include_session_id) {
            output->session_id = session_id_;
        }
        output->host_timestamp_ns = static_cast<uint64_t>(b_hdr.timestamp_ns);
    constexpr double NANOSECONDS_PER_SECOND = 1e9;
    output->timestamp_seconds = static_cast<double>(b_hdr.timestamp_ns) / NANOSECONDS_PER_SECOND;
        output->sample_rate_hz = extended && (header_.reserved_flags & HAS_CHANNEL_RATE)
            ? header_.channel_rate_hz : header_.sample_rate_hz;
        output->time_quality = header_.version >= CAPTURE_FORMAT_VERSION_3
            ? decode_block_time_quality(b_hdr.flags) : core::TimeQuality::InterpolatedOrInferred;
        output->has_discontinuity = false;
    }
    if (copy_samples) {
        const uint8_t* src = payload_buffer_.data();
        for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
            if (!(b_hdr.channel_mask & (1 << ch))) {
                continue;
            }
            const size_t copy_bytes = static_cast<size_t>(b_hdr.points_per_channel) * sample_bytes;
            if (raw) {
                auto& samples = output->raw_channels[ch];
                output->transforms[ch] = raw_transform(ch);
                samples.resize(b_hdr.points_per_channel);
                std::memcpy(samples.data(), src, copy_bytes);
            } else {
                output->channels[ch].resize(b_hdr.points_per_channel);
                std::memcpy(output->channels[ch].data(), src, copy_bytes);
            }
            src += copy_bytes;
        }
        if (tail_words) {
            output->trailing_adc_words.resize(tail_words);
            std::memcpy(output->trailing_adc_words.data(), src, tail_bytes);
            output->physical_scan_width = width;
        }
    }
    const bool known_start = has_extended_capture_header(header_.version) && (header_.reserved_flags & HAS_FIRST_SEQUENCE);
    if (((valid_blocks_read_ || known_start) && b_hdr.seq_id != expected_seq_) || (b_hdr.flags & Flag_GapDetected)) {
        ++gaps_detected_;
        if (output) {
            output->has_discontinuity = true;
        }
    }
    if (b_hdr.flags & acquisition_error_flags) {
        if (output) {
            output->has_discontinuity = true;
        }
        if (!acquisition_errors_.first_sequence) {
            acquisition_errors_.first_sequence.emplace(
                static_cast<uint64_t>(b_hdr.seq_id));
        }
        acquisition_errors_.overruns += (b_hdr.flags & Flag_BufferOverrun) != 0;
        acquisition_errors_.truncated_blocks += (b_hdr.flags & Flag_Truncated) != 0;
        acquisition_errors_.hardware_errors += (b_hdr.flags & Flag_HardwareError) != 0;
    }
    expected_seq_ = b_hdr.seq_id + 1;
    if (flags) {
        *flags = b_hdr.flags;
    }
    if (decoded_header) {
        *decoded_header = b_hdr;
    }
    if (file_crc) {
        *file_crc = block_file_crc;
    }
    total_samples_per_channel_ += b_hdr.points_per_channel;
    ++valid_blocks_read_;
    return {};
}

std::expected<std::vector<core::SampleBatch>, ReadError> CaptureReader::read_all_batches() {
    std::vector<core::SampleBatch> batches;
    while (true) {
        auto next = read_next_block();
        if (next.has_value()) {
            batches.push_back(std::move(*next));
        } else {
            if (next.error() == ReadError::EndOfFile) {
                break; // Fim normal
            }
            if (is_truncated_) {
                // Arquivo truncado: retorna todos os blocos válidos até o ponto de corte
                break;
            }
            return std::unexpected(next.error());
        }
    }
    return batches;
}

std::expected<void, ReadError> CaptureReader::verify_remaining() {
    for (;;) {
        auto next = process_next_block(nullptr);
        if (next) {
            continue;
        }
        if (next.error() != ReadError::EndOfFile) {
            return std::unexpected(next.error());
        }
        if (gaps_detected_) {
            return std::unexpected(ReadError::SequenceGap);
        }
        if (acquisition_errors_.first_sequence) {
            return std::unexpected(ReadError::AcquisitionError);
        }
        return {};
    }
}

CaptureIntegrityReport CaptureReader::audit_integrity() {
    CaptureIntegrityReport report{};
    if (!is_open_) {
        report.status = CaptureIntegrityStatus::Corrupted;
        report.diagnostic_message = "Arquivo nao aberto ou nao encontrado";
        return report;
    }

    if (header_.version == CAPTURE_FORMAT_VERSION) {
        report.demonstrated_guarantees = "Versao 1 (legada): CRC32 por bloco e cabecalho; sem trailer de conclusao";
    } else if (header_.version == CAPTURE_FORMAT_VERSION_6) {
        report.demonstrated_guarantees = "Versao 6: CRC32 do cabecalho, curvas e blocos, com trailer LSEND01";
    } else if (header_.version == CAPTURE_FORMAT_VERSION_5) {
        report.demonstrated_guarantees = "Versao 5: CRC32 do cabecalho, identidade de sessao, blocos e suporte a trailer LSEND01";
    } else if (header_.version == CAPTURE_FORMAT_VERSION_4) {
        report.demonstrated_guarantees = "Versao 4: CRC32 do cabecalho, transformacoes, blocos e suporte a trailer LSEND01";
    } else if (header_.version == CAPTURE_FORMAT_VERSION_3) {
        report.demonstrated_guarantees = "Versao 3: CRC32 do cabecalho e payload de cada bloco, suporte a trailer LSEND01";
    } else if (header_.version == CAPTURE_FORMAT_VERSION_2) {
        report.demonstrated_guarantees = "Versao 2: CRC32 por bloco, cabecalho estendido com taxas e ranges, suporte a trailer LSEND01";
    } else {
        report.status = CaptureIntegrityStatus::UnsupportedVersion;
        report.diagnostic_message = "Versao do formato nao suportada: " + std::to_string(header_.version);
        return report;
    }

    file_.clear();
    file_.seekg(header_.header_size, std::ios::beg);
    if (!file_.good()) {
        report.status = CaptureIntegrityStatus::Corrupted;
        report.diagnostic_message = "Falha ao posicionar no inicio dos blocos";
        return report;
    }

    uint64_t blocks_count = 0;
    std::optional<uint64_t> previous_timestamp_ns;
    bool unmarked_sequence_gap = false;
    uint64_t acquisition_only_gaps = 0;
    const double rate = has_extended_capture_header(header_.version) && (header_.reserved_flags & HAS_CHANNEL_RATE)
        ? header_.channel_rate_hz : header_.sample_rate_hz;

    trailer_.reset();
    is_truncated_ = false;
    valid_blocks_read_ = 0;
    corrupted_blocks_ = 0;
    gaps_detected_ = 0;
    expected_seq_ = header_.first_sequence;
    acquisition_errors_ = {};
    total_samples_per_channel_ = 0;
    first_read_error_.reset();

    for (;;) {
        const auto expected_sequence = expected_seq_;
        const bool sequence_known = blocks_count > 0 ||
            (has_extended_capture_header(header_.version) && (header_.reserved_flags & HAS_FIRST_SEQUENCE));
        BlockHeader block{};
        auto res = decode_next_block(nullptr, nullptr, false, &block);
        if (res.has_value()) {
            const uint64_t sequence = block.seq_id;
            const uint64_t timestamp_ns = block.timestamp_ns;
            const bool sequence_jump = sequence_known && sequence != expected_sequence;
            const bool marked_gap = block.flags & Flag_GapDetected;
            const bool acquisition_error = block.flags & acquisition_error_flags;
            unmarked_sequence_gap |= sequence_jump && !marked_gap && !acquisition_error;
            acquisition_only_gaps += acquisition_error && !marked_gap && !sequence_jump;
            if (blocks_count == 0) {
                report.first_verified_sequence = sequence;
                report.first_verified_timestamp_ns = timestamp_ns;
            }
            report.last_verified_sequence = sequence;
            report.last_verified_timestamp_ns = timestamp_ns;
            ++blocks_count;
            if (previous_timestamp_ns) {
                if (timestamp_ns < *previous_timestamp_ns) {
                    ++report.block_timestamp_regressions;
                    report.max_block_timestamp_regression_ns = std::max(
                        report.max_block_timestamp_regression_ns, *previous_timestamp_ns - timestamp_ns);
                } else if (const auto interval = timestamp_ns - *previous_timestamp_ns;
                           interval > report.max_verified_block_interval_ns) {
                    report.max_verified_block_interval_ns = interval;
                    report.max_interval_end_sequence = sequence;
                    report.max_interval_end_timestamp_ns = timestamp_ns;
                }
            }
            previous_timestamp_ns = timestamp_ns;
            if (report.last_estimated_sample_host_time_ns && timestamp_ns < *report.last_estimated_sample_host_time_ns) {
                ++report.estimated_host_time_regressions;
                report.max_estimated_host_time_regression_ns = std::max(
                    report.max_estimated_host_time_regression_ns, *report.last_estimated_sample_host_time_ns - timestamp_ns);
            }
            const auto quality = header_.version >= CAPTURE_FORMAT_VERSION_3
                ? decode_block_time_quality(block.flags) : core::TimeQuality::InterpolatedOrInferred;
            report.last_estimated_sample_host_time_ns = estimate_block_host_time_ns(
                timestamp_ns, block.points_per_channel - 1, rate, quality);
            continue;
        }

        if (res.error() == ReadError::EndOfFile || res.error() == ReadError::SequenceGap) {
            report.has_terminal_gap = res.error() == ReadError::SequenceGap;
            break;
        } else {
            report.status = CaptureIntegrityStatus::Corrupted;
            report.corrupted_blocks_count = corrupted_blocks_;
            report.gaps_detected = gaps_detected_ + acquisition_only_gaps;
            report.is_truncated = is_truncated_;
            report.total_blocks_found = blocks_count;
            report.total_samples_per_channel = total_samples_per_channel_;
            report.diagnostic_message = std::string("Bloco corrompido ou truncado: ") + std::string(to_string(res.error()));
            return report;
        }
    }

    report.total_blocks_found = blocks_count;
    report.total_samples_per_channel = total_samples_per_channel_;
    report.gaps_detected = gaps_detected_ + acquisition_only_gaps;
    report.corrupted_blocks_count = corrupted_blocks_;
    report.is_truncated = is_truncated_;
    if (trailer_) {
        report.has_completion_trailer = true;
        report.closure_reason = static_cast<ClosureReason>(trailer_->closure_reason);
        // Read the packed field by value before optional's forwarding assignment.
        const uint64_t trailer_total_blocks = trailer_->total_blocks;
        report.trailer_total_blocks = trailer_total_blocks;
        const uint32_t trailer_overruns = trailer_->overruns_count;
        report.trailer_overruns = trailer_overruns;
    }

    if (report.block_timestamp_regressions != 0) {
        report.status = CaptureIntegrityStatus::Corrupted;
        report.diagnostic_message = "Inversao temporal / timestamp inconsistente entre blocos";
        return report;
    }

    if (unmarked_sequence_gap) {
        report.status = CaptureIntegrityStatus::Corrupted;
        report.diagnostic_message = "Descontinuidade de sequencia sem marca de lacuna";
        return report;
    }

    if (corrupted_blocks_ > 0) {
        report.status = CaptureIntegrityStatus::Corrupted;
        report.diagnostic_message = "Blocos corrompidos detectados";
        return report;
    }

    if (report.gaps_detected > 0) {
        report.status = CaptureIntegrityStatus::RecordedGaps;
        report.diagnostic_message = "Blocos verificados com lacunas registradas";
        if (report.has_terminal_gap) {
            report.diagnostic_message += ", incluindo lacuna terminal";
        }
        if (!report.has_completion_trailer) {
            report.diagnostic_message += " e sem trailer de conclusao";
        }
        return report;
    }

    if (report.has_completion_trailer) {
        report.status = CaptureIntegrityStatus::Complete;
        report.diagnostic_message = "Gravacao completa e integra com trailer verificado (fechamento: " +
            std::string(to_string(*report.closure_reason)) + ")";
        return report;
    }

    report.status = CaptureIntegrityStatus::InterruptedRecoverable;
    report.diagnostic_message = "Gravacao interrompida recuperavel (ausencia de trailer de conclusao; blocos prefixo integram dados validos)";
    return report;
}

} // namespace hantek::recording
