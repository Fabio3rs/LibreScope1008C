#include "benchmarks/compression/arch_e_v2.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/file_sync.hpp"
#include "vendor/json11/json11.hpp"

#include <zstd.h>

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <random>
#include <sstream>
#include <utility>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif

namespace hantek::experimental {

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kArchEV2Version = 2;
constexpr int MAX_CHANNEL_GROUPS = recording::CAPTURE_CHANNEL_SLOTS;
constexpr int MIN_COMPRESSIBLE_BLOCK_DIRECTORY_BYTES = 32;
constexpr int MIN_COMPRESSIBLE_FOOTER_INDEX_BYTES = 64;
constexpr uint32_t MAX_LSREC_TRAILER_BYTES = 256;
constexpr int CHUNK_RESYNC_SCAN_BYTES = 64 * 1024;
constexpr size_t VERIFY_READ_BUFFER_BYTES = size_t{1} << 16;
constexpr double NANOSECONDS_PER_MILLISECOND = 1e6;
constexpr double NANOSECONDS_PER_SECOND = 1e9;

inline uint64_t elapsed_ns(Clock::time_point t0) noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
}

inline bool checked_mul(size_t a, size_t b, size_t& out) noexcept {
    if (a != 0 && b > std::numeric_limits<size_t>::max() / a) {
        return false;
    }
    out = a * b;
    return true;
}

inline bool checked_mul3(size_t a, size_t b, size_t c, size_t& out) noexcept {
    size_t ab = 0;
    return checked_mul(a, b, ab) && checked_mul(ab, c, out);
}

uint32_t calc_preamble_crc(const ArchEV2FilePreamble& p) noexcept {
    return recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&p), offsetof(ArchEV2FilePreamble, preamble_crc32)});
}

uint32_t calc_chunk_header_crc(const ArchEV2ChunkHeader& h) noexcept {
    return recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&h), offsetof(ArchEV2ChunkHeader, header_crc32)});
}

uint32_t calc_footer_crc(const ArchEV2Footer& f) noexcept {
    return recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&f), offsetof(ArchEV2Footer, footer_crc32)});
}

uint32_t read_le32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void compute_group_masks(
    uint8_t active_mask,
    ChannelGrouping grouping,
    std::array<uint8_t, MAX_CHANNEL_GROUPS>& out_masks,
    uint8_t& out_count) noexcept {
    out_masks.fill(0);
    out_count = 0;
    if (active_mask == 0) {
        return;
    }

    switch (grouping) {
    case ChannelGrouping::Combined:
        out_masks[0] = active_mask;
        out_count = 1;
        return;
    case ChannelGrouping::PerChannel:
        for (uint8_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
            const uint8_t m = static_cast<uint8_t>(1U << c);
            if (active_mask & m) {
                out_masks[out_count++] = m;
            }
        }
        return;
    case ChannelGrouping::Group2:
        for (uint8_t g = 0; g < 4; ++g) {
            const uint8_t m =
                static_cast<uint8_t>(active_mask & (0x03U << (g * 2)));
            if (m != 0) {
                out_masks[out_count++] = m;
            }
        }
        return;
    case ChannelGrouping::Group4:
        for (uint8_t g = 0; g < 2; ++g) {
            const uint8_t m =
                static_cast<uint8_t>(active_mask & (0x0FU << (g * 4)));
            if (m != 0) {
                out_masks[out_count++] = m;
            }
        }
        return;
    }
}

bool valid_enum_codec(uint8_t v) noexcept { return v <= static_cast<uint8_t>(CodecId::Lzma2); }
bool valid_enum_raw_filter(uint8_t v) noexcept { return v <= static_cast<uint8_t>(RawFilter::Delta1Mod12Pack12); }
bool valid_enum_float_filter(uint8_t v) noexcept { return v <= static_cast<uint8_t>(FloatFilter::XorBitShuffle); }
bool valid_enum_dir_layout(uint8_t v) noexcept { return v <= static_cast<uint8_t>(DirLayout::SoAConstHoisted); }
bool valid_enum_crc_strat(uint8_t v) noexcept { return v <= static_cast<uint8_t>(CrcStrategy::OmitVerifiedReconstruct); }
bool valid_enum_grouping(uint8_t v) noexcept { return v <= static_cast<uint8_t>(ChannelGrouping::Group4); }

bool parse_lsrec_raw_header(std::span<const uint8_t> raw, RawLsrecHeaderInfo& out) {
    out = {};
    if (raw.size() < sizeof(recording::CaptureFileHeader) ||
        raw.size() > MAX_EMBEDDED_LSREC_HEADER_BYTES) {
        return false;
    }
    std::memcpy(&out.fixed, raw.data(), sizeof(out.fixed));
    if (out.fixed.header_size != raw.size()) {
        return false;
    }

    const auto hdr_crc = recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&out.fixed), sizeof(recording::CaptureFileHeader) - sizeof(uint32_t)});
    if (out.fixed.header_crc32 != hdr_crc) {
        return false;
    }
    if (out.fixed.active_channels_mask == 0 ||
        out.fixed.channel_count != static_cast<uint8_t>(std::popcount(out.fixed.active_channels_mask))) {
        return false;
    }

    out.raw_header_bytes.assign(raw.begin(), raw.end());
    size_t cursor = sizeof(recording::CaptureFileHeader);
    const size_t ext_bytes = raw.size() - sizeof(recording::CaptureFileHeader);

    if (out.fixed.version == recording::CAPTURE_FORMAT_VERSION_4 ||
        (out.fixed.version == recording::CAPTURE_FORMAT_VERSION_5 &&
         ext_bytes == sizeof(recording::CaptureTransformExtension) + sizeof(recording::CaptureSegmentExtension))) {
        if (cursor + sizeof(recording::CaptureTransformExtension) >
            raw.size()) {
            return false;
        }
        recording::CaptureTransformExtension ext{};
        std::memcpy(&ext, raw.data() + cursor, sizeof(ext));
        const uint32_t ext_crc = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&ext), offsetof(recording::CaptureTransformExtension, crc32)});
        if (ext.crc32 != ext_crc) {
            return false;
        }
        out.transforms = ext;
        cursor += sizeof(ext);
    }

    if (out.fixed.version == recording::CAPTURE_FORMAT_VERSION_5) {
        if (cursor + sizeof(recording::CaptureSegmentExtension) != raw.size()) {
            return false;
        }
        recording::CaptureSegmentExtension seg_ext{};
        std::memcpy(seg_ext.data(), raw.data() + cursor, seg_ext.size());
        auto id = recording::decode_segment_identity(seg_ext);
        if (!id) {
            return false;
        }
        out.identity = *id;
    } else if (cursor != raw.size()) {
        return false;
    }
    return true;
}

uint32_t group_table_crc(
    std::span<const ArchEV2GroupDesc> groups,
    std::span<const ArchEV2Envelope> envs) noexcept {
    uint32_t seed = recording::Crc32::INITIAL_REMAINDER;
    if (!groups.empty()) {
        seed = ~recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(groups.data()), groups.size_bytes()}, seed);
    }
    if (!envs.empty()) {
        seed = ~recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(envs.data()), envs.size_bytes()}, seed);
    }
    return ~seed;
}

bool reconstruct_block_crc_if_omitted(
    const RawLsrecHeaderInfo& hdr_info,
    ArchEV2BlockMeta& bm,
    std::span<const uint8_t> block_payload_bytes) noexcept {
    recording::BlockHeader bh{};
    bh.sync_marker = recording::BLOCK_SYNC_MARKER;
    bh.seq_id = bm.seq_id;
    bh.timestamp_ns = bm.timestamp_ns;
    bh.points_per_channel = bm.points_per_channel;
    bh.payload_bytes = static_cast<uint32_t>(block_payload_bytes.size());
    bh.channel_mask = bm.channel_mask;
    bh.flags = bm.flags;
    bh.trailing_adc_words = bm.trailing_adc_words;
    bh.physical_scan_width = bm.physical_scan_width;
    bm.block_crc32 = compute_lsrec_block_crc32(hdr_info.fixed.version, bh, block_payload_bytes);
    return true;
}

// CRC a block would carry in the source .lsrec, from its metadata and the
// per-channel payload bytes (split fragments already joined).
uint32_t source_block_crc32(const RawLsrecHeaderInfo& hdr_info,
                            const ArchEV2BlockMeta& bm,
                            const std::array<std::vector<uint8_t>, recording::CAPTURE_CHANNEL_SLOTS>& ch_bytes,
                            std::span<const uint16_t> trailing,
                            uint32_t pts_total,
                            std::vector<uint8_t>& payload) {
    payload.clear();
    for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
        if (bm.channel_mask & (1U << c)) {
            payload.insert(payload.end(), ch_bytes[c].begin(),
                           ch_bytes[c].end());
        }
    }
    const auto* tw = reinterpret_cast<const uint8_t*>(trailing.data());
    payload.insert(payload.end(), tw, tw + trailing.size() * sizeof(uint16_t));
    recording::BlockHeader bh{};
    bh.sync_marker = recording::BLOCK_SYNC_MARKER;
    bh.seq_id = bm.seq_id;
    bh.timestamp_ns = bm.timestamp_ns;
    bh.points_per_channel = pts_total;
    bh.payload_bytes = static_cast<uint32_t>(payload.size());
    bh.channel_mask = bm.channel_mask;
    bh.flags = bm.flags;
    bh.trailing_adc_words = static_cast<uint8_t>(trailing.size());
    bh.physical_scan_width = bm.physical_scan_width;
    return compute_lsrec_block_crc32(hdr_info.fixed.version, bh, payload);
}

} // namespace

// ============================================================================
// ExperimentalChunkWriter
// ============================================================================
ExperimentalChunkWriter::ExperimentalChunkWriter() = default;
ExperimentalChunkWriter::~ExperimentalChunkWriter() {
    if (is_open_) {
        (void)finalize(recording::ClosureReason::Interrupted, false, false, {});
    }
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::open(
    const std::filesystem::path& file_path,
    double sample_rate_hz,
    uint8_t channel_mask,
    recording::SampleStorageFormat format,
    double channel_rate_hz,
    std::optional<uint64_t> first_sequence,
    recording::CaptureCreation creation,
    std::optional<recording::ChannelRanges> ranges,
    std::optional<recording::CaptureTransformExtension> transforms,
    std::optional<recording::CaptureSegmentIdentity> identity,
    const ArchEV2Options& options) {
    if (is_open_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }
    if (channel_mask == 0 || (ranges && !recording::valid_channel_ranges(channel_mask, *ranges)) ||
        (identity && !recording::valid_segment_identity(*identity)) ||
        (transforms && (format != recording::SampleStorageFormat::RawAdc12_Int16 ||
                        !std::ranges::all_of(transforms->channels, recording::valid_capture_transform))) ||
        !std::isfinite(channel_rate_hz) || channel_rate_hz < 0.0 ||
        !std::isfinite(sample_rate_hz) || sample_rate_hz <= 0.0 ||
        (format != recording::SampleStorageFormat::Float32_Volts &&
         format != recording::SampleStorageFormat::RawAdc12_Int16) ||
        options.target_chunk_bytes == 0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    RawLsrecHeaderInfo info;
    info.fixed = recording::CaptureFileHeader{};
    info.fixed.magic = transforms ? recording::CAPTURE_FILE_MAGIC_V4 : recording::CAPTURE_FILE_MAGIC_V3;
    info.fixed.version = transforms ? recording::CAPTURE_FORMAT_VERSION_4 : recording::CAPTURE_FORMAT_VERSION_3;
    if (identity) {
        info.fixed.magic = recording::CAPTURE_FILE_MAGIC_V5;
        info.fixed.version = recording::CAPTURE_FORMAT_VERSION_5;
    }
    if (channel_rate_hz > 0.0) {
        info.fixed.reserved_flags |= recording::HAS_CHANNEL_RATE;
        info.fixed.channel_rate_hz = channel_rate_hz;
    }
    if (first_sequence) {
        info.fixed.reserved_flags |= recording::HAS_FIRST_SEQUENCE;
        info.fixed.first_sequence = *first_sequence;
    }
    info.fixed.header_size = sizeof(recording::CaptureFileHeader);
    if (transforms) {
        info.fixed.header_size += sizeof(recording::CaptureTransformExtension);
        transforms->crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&*transforms),
             offsetof(recording::CaptureTransformExtension, crc32)});
        info.transforms = *transforms;
    }
    if (identity) {
        info.fixed.header_size += sizeof(recording::CaptureSegmentExtension);
        info.identity = *identity;
    }
    if (ranges) {
        info.fixed.reserved_flags |= recording::HAS_CHANNEL_RANGES;
        info.fixed.channel_ranges = *ranges;
    }
    info.fixed.start_timestamp_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    info.fixed.sample_rate_hz = sample_rate_hz;
    info.fixed.active_channels_mask = channel_mask;
    info.fixed.sample_format = static_cast<uint8_t>(format);
    info.fixed.channel_count = static_cast<uint8_t>(std::popcount(channel_mask));
    info.fixed.header_crc32 = recording::Crc32::calculate(
        {reinterpret_cast<const uint8_t*>(&info.fixed), sizeof(recording::CaptureFileHeader) - sizeof(uint32_t)});

    info.raw_header_bytes.resize(info.fixed.header_size);
    std::memcpy(info.raw_header_bytes.data(), &info.fixed, sizeof(info.fixed));
    size_t cursor = sizeof(recording::CaptureFileHeader);
    if (info.transforms) {
        std::memcpy(info.raw_header_bytes.data() + cursor, &*info.transforms, sizeof(recording::CaptureTransformExtension));
        cursor += sizeof(recording::CaptureTransformExtension);
    }
    if (info.identity) {
        const auto ext = recording::encode_segment_identity(*info.identity);
        std::memcpy(info.raw_header_bytes.data() + cursor, ext.data(), ext.size());
    }

    return open_from_lsrec_header(file_path, info, options, /*preverified=*/true, creation);
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::open_from_lsrec_header(
    const std::filesystem::path& file_path,
    const RawLsrecHeaderInfo& hdr,
    const ArchEV2Options& options,
    bool preverified_input_crcs,
    recording::CaptureCreation creation) {
    if (is_open_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }
    if (hdr.raw_header_bytes.size() < sizeof(recording::CaptureFileHeader) ||
        hdr.fixed.active_channels_mask == 0 ||
        hdr.fixed.channel_count != static_cast<uint8_t>(std::popcount(hdr.fixed.active_channels_mask))) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    if (options.stdio_buffer_bytes > 0) {
        stdio_buf_.reset(new (std::nothrow) char[options.stdio_buffer_bytes]);
        if (!stdio_buf_) {
            return std::unexpected(core::DeviceError::BufferOverflow);
        }
    } else {
        stdio_buf_.reset();
    }

#ifdef _WIN32
    const int disposition = creation == recording::CaptureCreation::Exclusive ? _O_EXCL : _O_TRUNC;
    const int fd = _wopen(file_path.c_str(), _O_WRONLY | _O_CREAT | _O_BINARY | _O_NOINHERIT | disposition,
                         _S_IREAD | _S_IWRITE);
    if (fd >= 0) {
        fp_ = _fdopen(fd, "wb");
        if (!fp_) {
            _close(fd);
        }
    }
#else
    fp_ = std::fopen(file_path.c_str(), creation == recording::CaptureCreation::Exclusive ? "wbx" : "wb");
#endif
    if (!fp_) {
        return std::unexpected(core::DeviceError::IoError);
    }

    if (stdio_buf_) {
        if (std::setvbuf(fp_, stdio_buf_.get(), _IOFBF, options.stdio_buffer_bytes) != 0) {
            std::fclose(std::exchange(fp_, nullptr));
            return std::unexpected(core::DeviceError::IoError);
        }
    } else {
        (void)std::setvbuf(fp_, nullptr, _IONBF, 0);
    }

    path_ = file_path;
    options_ = options;
    hdr_ = hdr;
    preverified_crcs_ = preverified_input_crcs;
    expected_seq_ = (recording::has_extended_capture_header(hdr_.fixed.version) &&
                     (hdr_.fixed.reserved_flags & recording::HAS_FIRST_SEQUENCE))
        ? hdr_.fixed.first_sequence : 0;
    initial_seq_ = expected_seq_;
    current_offset_ = 0;
    last_fflush_offset_ = 0;
    last_fsync_offset_ = 0;
    file_crc32_ = 0;
    gaps_count_ = 0;
    overruns_count_ = 0;
    pending_.clear();
    pending_payload_bytes_ = 0;
    pending_samples_per_ch_ = 0;
    next_chunk_sample_offset_ = 0;
    total_dir_entries_written_ = 0;
    chunk_opened_at_.reset();
    chunk_first_ts_ns_ = 0;
    chunk_last_ts_ns_ = 0;
    last_fsync_at_ = Clock::now();
    index_entries_.clear();
    session_envelopes_.clear();
    stats_ = {};

    if (auto r = write_preamble(preverified_input_crcs); !r) {
        abort_unclean();
        return r;
    }

    stats_.logical_lsrec_bytes = hdr_.raw_header_bytes.size();
    stats_.metadata_bytes = sizeof(ArchEV2FilePreamble) + hdr_.raw_header_bytes.size();
    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::write_raw_bytes(const void* data, size_t n) {
    if (!fp_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (n == 0) {
        return {};
    }
    const auto t0 = Clock::now();
    if (std::fwrite(data, 1, n, fp_) != n || std::ferror(fp_)) {
        stats_.fwrite_ns += elapsed_ns(t0);
        return std::unexpected(core::DeviceError::IoError);
    }
    stats_.fwrite_ns += elapsed_ns(t0);
    if (options_.track_file_crc) {
        file_crc32_ = recording::Crc32::calculate(
            {static_cast<const uint8_t*>(data), n}, ~file_crc32_);
    }
    current_offset_ += n;
    stats_.file_bytes_written = current_offset_;
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::write_preamble(bool preverified_crcs) {
    ArchEV2FilePreamble pre{};
    pre.magic = kArchEV2FileMagic;
    pre.container_version = kArchEV2Version;
    pre.preamble_flags = preverified_crcs ? 0x01U : 0U;
    pre.lsrec_header_size = static_cast<uint32_t>(hdr_.raw_header_bytes.size());
    pre.preamble_crc32 = calc_preamble_crc(pre);

    if (auto r = write_raw_bytes(&pre, sizeof(pre)); !r) {
        return r;
    }
    if (auto r = write_raw_bytes(hdr_.raw_header_bytes.data(),
                                 hdr_.raw_header_bytes.size());
        !r) {
        return r;
    }
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::append_slice_internal(
    const ArchEV2BlockMeta& meta,
    std::span<const uint8_t> payload) {
    if (fault_.point == WriterFaultPoint::SkipSplitStartSlice && meta.split_state == BlockSplitState::SplitStart) {
        fault_.point = WriterFaultPoint::None;
        stats_.total_samples_per_ch -= meta.points_per_channel;  // The footer agrees with the chunks.
        return {};
    }
    const size_t new_payload = pending_payload_bytes_ + payload.size();
    const bool hit_bytes = !pending_.empty() && new_payload > options_.target_chunk_bytes;
    const bool hit_blocks = !pending_.empty() && options_.max_chunk_blocks > 0 &&
                            pending_.size() >= options_.max_chunk_blocks;
    const bool hit_samples = !pending_.empty() && options_.max_chunk_samples > 0 &&
                             pending_samples_per_ch_ + meta.points_per_channel > options_.max_chunk_samples;
    bool hit_deadline = false;
    if (!pending_.empty() && options_.max_chunk_duration.count() > 0) {
        if (options_.deadline_clock == DeadlineClock::BlockTimestamp) {
            // A block that would stretch the chunk past the deadline starts the next chunk.
            const uint64_t limit_ns = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(options_.max_chunk_duration).count());
            hit_deadline = meta.timestamp_ns >= chunk_first_ts_ns_ &&
                           meta.timestamp_ns - chunk_first_ts_ns_ > limit_ns;
        } else {
            hit_deadline = monotonic_deadline_expired();
        }
    }

    if (hit_bytes || hit_blocks || hit_samples || hit_deadline) {
        if (auto r = flush_chunk_internal(hit_deadline); !r) {
            return r;
        }
    }

    if (pending_.empty()) {
        chunk_opened_at_ = Clock::now();
        chunk_first_ts_ns_ = meta.timestamp_ns;
    }
    chunk_last_ts_ns_ = std::max(chunk_last_ts_ns_, meta.timestamp_ns);

    PendingSlice ps;
    ps.meta = meta;
    ps.payload.assign(payload.begin(), payload.end());
    pending_.push_back(std::move(ps));
    pending_payload_bytes_ += payload.size();
    pending_samples_per_ch_ += meta.points_per_channel;
    stats_.peak_pending_bytes = std::max<uint64_t>(stats_.peak_pending_bytes, pending_payload_bytes_);
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::append_batch(
    const core::SampleBatch& batch,
    uint8_t extra_flags) {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    const auto t_prep0 = Clock::now();
    const bool extended = recording::has_extended_capture_header(hdr_.fixed.version);
    if (extended && (hdr_.fixed.reserved_flags & recording::HAS_CHANNEL_RATE) &&
        batch.sample_rate_hz != hdr_.fixed.channel_rate_hz) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const bool raw = extended &&
                     hdr_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_sz = raw ? sizeof(uint16_t) : sizeof(float);
    const size_t stride = hdr_.fixed.channel_count * sample_sz;

    size_t pts = 0;
    uint8_t active_mask = 0;
    for (size_t ch = 0; ch < recording::CAPTURE_CHANNEL_SLOTS; ++ch) {
        const size_t count = raw ? batch.raw_channels[ch].size() : batch.channels[ch].size();
        if (count == 0) {
            continue;
        }
        if (stride == 0 || count > recording::MAX_BLOCK_PAYLOAD_BYTES / stride ||
            (pts != 0 && pts != count)) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        if (raw && std::ranges::any_of(batch.raw_channels[ch], [](uint16_t v) { return v > core::MAX_RAW_ADC_CODE; })) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        pts = count;
        active_mask |= static_cast<uint8_t>(1U << ch);
    }
    if (active_mask != hdr_.fixed.active_channels_mask) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    if (!recording::valid_scan_tail(hdr_.fixed.channel_count, batch.trailing_adc_words.size(), batch.physical_scan_width) ||
        std::ranges::any_of(batch.trailing_adc_words, [](uint16_t w) { return w > core::MAX_RAW_ADC_CODE; })) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    uint8_t flags = static_cast<uint8_t>((extra_flags & ~recording::BLOCK_TIME_QUALITY_MASK) |
                                         recording::encode_block_time_quality(batch.time_quality));
    if (batch.has_gap_before() ||
        ((stats_.blocks_written > 0 || (hdr_.fixed.reserved_flags & recording::HAS_FIRST_SEQUENCE)) &&
         batch.sequence_id != expected_seq_)) {
        flags |= recording::Flag_GapDetected;
    }

    const uint64_t ts_ns = batch.host_timestamp_ns
        ? *batch.host_timestamp_ns
        : static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::system_clock::now().time_since_epoch()).count());

    const size_t ch_bytes = pts * sample_sz;
    const size_t tw_bytes = batch.trailing_adc_words.size() * sizeof(uint16_t);
    const size_t total_pay_bytes = hdr_.fixed.channel_count * ch_bytes + tw_bytes;
    if (total_pay_bytes > recording::MAX_BLOCK_PAYLOAD_BYTES) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    scratch_lsrec_payload_.resize(total_pay_bytes);
    uint8_t* dst = scratch_lsrec_payload_.data();
    for (size_t ch = 0; ch < recording::CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (!(active_mask & (1U << ch))) {
            continue;
        }
        const void* src = raw ? static_cast<const void*>(batch.raw_channels[ch].data())
                              : static_cast<const void*>(batch.channels[ch].data());
        std::memcpy(dst, src, ch_bytes);
        dst += ch_bytes;
    }
    if (tw_bytes > 0) {
        std::memcpy(dst, batch.trailing_adc_words.data(), tw_bytes);
    }

    recording::BlockHeader bh{};
    bh.sync_marker = recording::BLOCK_SYNC_MARKER;
    bh.seq_id = batch.sequence_id;
    bh.timestamp_ns = ts_ns;
    bh.points_per_channel = static_cast<uint32_t>(pts);
    bh.payload_bytes = static_cast<uint32_t>(total_pay_bytes);
    bh.channel_mask = active_mask;
    bh.flags = flags;
    bh.trailing_adc_words = static_cast<uint8_t>(batch.trailing_adc_words.size());
    bh.physical_scan_width = batch.physical_scan_width;
    bh.block_crc32 = compute_lsrec_block_crc32(hdr_.fixed.version, bh, scratch_lsrec_payload_);

    expected_seq_ = batch.sequence_id + 1;
    stats_.prep_ns += elapsed_ns(t_prep0);
    return append_raw_block(bh, scratch_lsrec_payload_, /*preverified=*/true);
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::append_raw_block(
    const recording::BlockHeader& bh,
    std::span<const uint8_t> payload,
    bool preverified_crc) {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    const auto t_prep0 = Clock::now();
    const bool extended = recording::has_extended_capture_header(hdr_.fixed.version);
    const bool raw = extended &&
                     hdr_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const uint8_t ch_cnt = hdr_.fixed.channel_count;
    const size_t sample_sz = raw ? sizeof(uint16_t) : sizeof(float);

    if (bh.sync_marker != recording::BLOCK_SYNC_MARKER ||
        bh.channel_mask != hdr_.fixed.active_channels_mask ||
        bh.points_per_channel == 0 ||
        bh.payload_bytes != payload.size() ||
        payload.size() > recording::MAX_BLOCK_PAYLOAD_BYTES) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    size_t sample_pay_bytes = 0;
    size_t tw_bytes = 0;
    if (!checked_mul3(ch_cnt, bh.points_per_channel, sample_sz, sample_pay_bytes) ||
        !checked_mul(bh.trailing_adc_words, sizeof(uint16_t), tw_bytes) ||
        sample_pay_bytes + tw_bytes != payload.size() ||
        !recording::valid_scan_tail(ch_cnt, bh.trailing_adc_words, bh.physical_scan_width)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    // Rule §8: Never drop/omit unverified preexisting CRCs without verifying first
    if (!preverified_crc) {
        const uint32_t actual = compute_lsrec_block_crc32(hdr_.fixed.version, bh, payload);
        if (actual != bh.block_crc32) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
    }

    if (bh.flags & recording::Flag_GapDetected) {
        ++gaps_count_;
    }
    if (bh.flags & recording::Flag_BufferOverrun) {
        ++overruns_count_;
    }
    stats_.logical_lsrec_bytes += sizeof(recording::BlockHeader) + payload.size();
    ++stats_.blocks_written;
    stats_.total_samples_per_ch += bh.points_per_channel;

    // Decide oversized handling
    if (options_.oversized_policy == OversizedPolicy::SplitLogicalBlock &&
        sample_pay_bytes > options_.target_chunk_bytes &&
        bh.points_per_channel > 1) {
        const size_t slice_max_pts = std::max<size_t>(1, options_.target_chunk_bytes / (ch_cnt * sample_sz));
        if (slice_max_pts < bh.points_per_channel) {
            stats_.prep_ns += elapsed_ns(t_prep0);
            std::vector<uint8_t> slice_pay;
            size_t offset_pts = 0;
            size_t part_idx = 0;
            while (offset_pts < bh.points_per_channel) {
                const size_t cur_pts = std::min(slice_max_pts, bh.points_per_channel - offset_pts);
                const bool first = (part_idx == 0);
                const bool last = (offset_pts + cur_pts == bh.points_per_channel);
                const size_t cur_tw = last ? bh.trailing_adc_words : 0;
                const size_t slice_sample_bytes = ch_cnt * cur_pts * sample_sz;
                slice_pay.resize(slice_sample_bytes + cur_tw * sizeof(uint16_t));

                const size_t full_ch_bytes = bh.points_per_channel * sample_sz;
                const size_t cur_ch_bytes = cur_pts * sample_sz;
                for (uint8_t c = 0; c < ch_cnt; ++c) {
                    std::memcpy(
                        slice_pay.data() + c * cur_ch_bytes,
                        payload.data() + c * full_ch_bytes + offset_pts * sample_sz,
                        cur_ch_bytes);
                }
                if (last && tw_bytes > 0) {
                    std::memcpy(slice_pay.data() + slice_sample_bytes,
                                payload.data() + sample_pay_bytes, tw_bytes);
                }

                ArchEV2BlockMeta meta{};
                meta.seq_id = bh.seq_id;
                meta.timestamp_ns = bh.timestamp_ns;
                meta.points_per_channel = static_cast<uint32_t>(cur_pts);
                meta.channel_mask = bh.channel_mask;
                meta.flags = bh.flags;
                meta.trailing_adc_words = static_cast<uint8_t>(cur_tw);
                meta.physical_scan_width = last ? bh.physical_scan_width : 0;
                meta.block_crc32 = bh.block_crc32;
                meta.split_state = first ? BlockSplitState::SplitStart
                                         : (last ? BlockSplitState::SplitEnd : BlockSplitState::SplitMid);
                ++stats_.split_slices_written;
                if (auto r = append_slice_internal(meta, slice_pay); !r) {
                    return r;
                }

                offset_pts += cur_pts;
                ++part_idx;
            }
            return {};
        }
    }

    if (sample_pay_bytes > options_.max_chunk_bytes &&
        options_.oversized_policy == OversizedPolicy::AllowOversizedChunk) {
        return std::unexpected(core::DeviceError::BufferOverflow);
    }

    ArchEV2BlockMeta meta{};
    meta.seq_id = bh.seq_id;
    meta.timestamp_ns = bh.timestamp_ns;
    meta.points_per_channel = bh.points_per_channel;
    meta.channel_mask = bh.channel_mask;
    meta.flags = bh.flags;
    meta.trailing_adc_words = bh.trailing_adc_words;
    meta.physical_scan_width = bh.physical_scan_width;
    meta.block_crc32 = bh.block_crc32;
    meta.split_state = BlockSplitState::Whole;
    stats_.prep_ns += elapsed_ns(t_prep0);
    return append_slice_internal(meta, payload);
}

std::expected<bool, core::DeviceError> ExperimentalChunkWriter::poll_deadline() {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (pending_.empty() || options_.max_chunk_duration.count() <= 0 ||
        options_.deadline_clock != DeadlineClock::HostMonotonic) {
        return false;
    }
    if (monotonic_deadline_expired()) {
        if (auto r = flush_chunk_internal(true); !r) {
            return std::unexpected(r.error());
        }
        return true;
    }
    return false;
}

bool ExperimentalChunkWriter::monotonic_deadline_expired() const noexcept {
    return chunk_opened_at_ && (Clock::now() - *chunk_opened_at_) >= options_.max_chunk_duration;
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::flush_chunk() {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    return flush_chunk_internal(false);
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::flush_chunk_internal(bool from_deadline) {
    if (pending_.empty()) {
        return {};
    }

    // Check fault injection for chunk writes
    if (stats_.chunks_written >= fault_.trigger_after_chunks) {
        if (fault_.point == WriterFaultPoint::DiskFullOnWrite) {
            return std::unexpected(core::DeviceError::DiskSpaceLow);
        }
        if (fault_.point == WriterFaultPoint::WriteChunk) {
            return std::unexpected(core::DeviceError::IoError);
        }
    }

    const bool extended = recording::has_extended_capture_header(hdr_.fixed.version);
    const bool is_raw = extended &&
                        hdr_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const uint8_t chunk_mask = hdr_.fixed.active_channels_mask;
    const uint8_t total_ch = hdr_.fixed.channel_count;
    const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);

    uint32_t pts_total = 0;
    size_t tw_total = 0;
    bool has_splits = false;
    for (const auto& p : pending_) {
        pts_total += p.meta.points_per_channel;
        tw_total += p.meta.trailing_adc_words;
        if (p.meta.split_state != BlockSplitState::Whole) {
            has_splits = true;
        }
    }

    // 1. Encode Block Directory (and trailing words)
    const auto t_dir0 = Clock::now();
    dir_metas_.resize(pending_.size());
    dir_trailing_words_.clear();
    dir_trailing_words_.reserve(tw_total);
    for (size_t i = 0; i < pending_.size(); ++i) {
        dir_metas_[i] = pending_[i].meta;
        if (pending_[i].meta.trailing_adc_words > 0) {
            const size_t main_bytes = static_cast<size_t>(pending_[i].meta.points_per_channel) * total_ch * sample_sz;
            const size_t tw_bytes = static_cast<size_t>(pending_[i].meta.trailing_adc_words) * sizeof(uint16_t);
            const size_t old = dir_trailing_words_.size();
            dir_trailing_words_.resize(old + pending_[i].meta.trailing_adc_words);
            std::memcpy(dir_trailing_words_.data() + old, pending_[i].payload.data() + main_bytes, tw_bytes);
        }
    }
    DirEncodeStats dir_st{};
    if (!encode_block_directory(options_.dir_layout, options_.crc_strategy,
                                dir_metas_, dir_trailing_words_, dir_encoded_, &dir_st)) {
        return std::unexpected(core::DeviceError::IoError);
    }
    const uint32_t dir_crc = recording::Crc32::calculate(dir_encoded_);
    uint8_t chunk_flags = 0;
    if (tw_total > 0) {
        chunk_flags |= V2_HasTrailingWords;
    }
    if (options_.write_envelopes) {
        chunk_flags |= V2_HasEnvelopes;
    }
    if (has_splits) {
        chunk_flags |= V2_HasSplitBlocks;
    }
    if (preverified_crcs_) {
        chunk_flags |= V2_PreverifiedCrcs;
    }

    std::span<const uint8_t> stored_dir = dir_encoded_;
    if (options_.compress_block_dir && options_.codec != CodecId::None &&
        options_.codec != CodecId::Flac && dir_encoded_.size() >= MIN_COMPRESSIBLE_BLOCK_DIRECTORY_BYTES) {
        if (codec_.compress(options_.codec, options_.level, dir_encoded_, dir_comp_, options_.threads, false) &&
            dir_comp_.size() < dir_encoded_.size()) {
            chunk_flags |= V2_CompressedBlockDir;
            stored_dir = dir_comp_;
        }
    }
    stats_.dir_raw_baseline_bytes += dir_st.raw_unencoded_bytes;
    stats_.dir_encoded_bytes += dir_st.encoded_dir_bytes;
    stats_.dir_stored_bytes += stored_dir.size();
    stats_.dir_encode_ns += elapsed_ns(t_dir0);

    // 2. Partition channels into groups and compress each group independently
    std::array<uint8_t, MAX_CHANNEL_GROUPS> group_masks{};
    uint8_t group_count = 0;
    compute_group_masks(chunk_mask, options_.channel_grouping, group_masks, group_count);
    if (group_count == 0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    std::array<uint8_t, recording::CAPTURE_CHANNEL_SLOTS> ch_slot{};
    uint8_t slot_counter = 0;
    for (uint8_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
        if (chunk_mask & (1U << c)) {
            ch_slot[c] = slot_counter++;
        }
    }

    std::vector<ArchEV2GroupDesc> group_descs(group_count);
    std::vector<std::vector<uint8_t>> group_payloads(group_count);
    std::vector<ArchEV2Envelope> chunk_envelopes;
    if (options_.write_envelopes) {
        chunk_envelopes.resize(total_ch, ArchEV2Envelope{std::numeric_limits<float>::infinity(),
                                                         -std::numeric_limits<float>::infinity()});
    }

    uint32_t total_pay_stored = 0;
    for (uint8_t gi = 0; gi < group_count; ++gi) {
        const uint8_t gm = group_masks[gi];
        const uint8_t g_ch_cnt = static_cast<uint8_t>(std::popcount(gm));
        const size_t g_total_samples = static_cast<size_t>(g_ch_cnt) * pts_total;
        const size_t g_raw_bytes = g_total_samples * sample_sz;

        const auto t_reorg0 = Clock::now();
        if (is_raw) {
            group_u16_.resize(g_total_samples);
            size_t dst_sample = 0;
            for (const auto& slice : pending_) {
                const size_t pts = slice.meta.points_per_channel;
                size_t local_c = 0;
                for (uint8_t phys_c = 0; phys_c < recording::CAPTURE_CHANNEL_SLOTS; ++phys_c) {
                    if (!(gm & (1U << phys_c))) {
                        continue;
                    }
                    const uint16_t* src_ptr = reinterpret_cast<const uint16_t*>(
                        slice.payload.data() + ch_slot[phys_c] * pts * sizeof(uint16_t));
                    std::memcpy(group_u16_.data() + local_c * pts_total + dst_sample,
                                src_ptr, pts * sizeof(uint16_t));
                    if (options_.write_envelopes && pts > 0) {
                        auto& env = chunk_envelopes[ch_slot[phys_c]];
                        float lo = env.min_val;
                        float hi = env.max_val;
                        if (hdr_.transforms) {
                            const auto xf = hdr_.transforms->channels[phys_c].to_transform();
                            for (size_t i = 0; i < pts; ++i) {
                                const float v = xf.raw_to_physical(src_ptr[i]);
                                if (v < lo) {
                                    lo = v;
                                }
                                if (v > hi) {
                                    hi = v;
                                }
                            }
                        } else {
                            uint16_t u_lo = src_ptr[0];
                            uint16_t u_hi = src_ptr[0];
                            for (size_t i = 1; i < pts; ++i) {
                                const uint16_t u = src_ptr[i];
                                if (u < u_lo) {
                                    u_lo = u;
                                }
                                if (u > u_hi) {
                                    u_hi = u;
                                }
                            }
                            lo = std::min(lo, static_cast<float>(u_lo));
                            hi = std::max(hi, static_cast<float>(u_hi));
                        }
                        env.min_val = lo;
                        env.max_val = hi;
                    }
                    ++local_c;
                }
                dst_sample += pts;
            }
        } else {
            group_u32_.resize(g_total_samples);
            size_t dst_sample = 0;
            for (const auto& slice : pending_) {
                const size_t pts = slice.meta.points_per_channel;
                size_t local_c = 0;
                for (uint8_t phys_c = 0; phys_c < recording::CAPTURE_CHANNEL_SLOTS; ++phys_c) {
                    if (!(gm & (1U << phys_c))) {
                        continue;
                    }
                    const uint32_t* src_ptr = reinterpret_cast<const uint32_t*>(
                        slice.payload.data() + ch_slot[phys_c] * pts * sizeof(uint32_t));
                    std::memcpy(group_u32_.data() + local_c * pts_total + dst_sample,
                                src_ptr, pts * sizeof(uint32_t));
                    if (options_.write_envelopes && pts > 0) {
                        auto& env = chunk_envelopes[ch_slot[phys_c]];
                        float lo = env.min_val;
                        float hi = env.max_val;
                        const float* fptr = reinterpret_cast<const float*>(src_ptr);
                        for (size_t i = 0; i < pts; ++i) {
                            const float v = fptr[i];
                            if (!std::isfinite(v)) {
                                continue;
                            }
                            if (v < lo) {
                                lo = v;
                            }
                            if (v > hi) {
                                hi = v;
                            }
                        }
                        env.min_val = lo;
                        env.max_val = hi;
                    }
                    ++local_c;
                }
                dst_sample += pts;
            }
        }
        stats_.reorganize_ns += elapsed_ns(t_reorg0);

        const uint32_t g_crc = is_raw
            ? recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(group_u16_.data()), g_raw_bytes})
            : recording::Crc32::calculate({reinterpret_cast<const uint8_t*>(group_u32_.data()), g_raw_bytes});

        const auto t_flt0 = Clock::now();
        bool flt_ok = false;
        if (options_.codec == CodecId::Flac) {
            flt_ok = is_raw;
        } else {
            flt_ok = is_raw
                ? encode_raw16_planar(options_.raw_filter, group_u16_, g_ch_cnt, pts_total, filtered_bytes_, scratch_u16_)
                : encode_float32_planar(options_.float_filter, group_u32_, g_ch_cnt, pts_total, filtered_bytes_, scratch_u32_);
        }
        stats_.filter_ns += elapsed_ns(t_flt0);
        if (!flt_ok) {
            return std::unexpected(core::DeviceError::IoError);
        }

        const auto t_cmp0 = Clock::now();
        bool cmp_ok = false;
        if (options_.codec == CodecId::Flac) {
            cmp_ok = codec_.compress_flac_raw16(
                g_ch_cnt, static_cast<uint32_t>(std::max(1.0, hdr_.fixed.sample_rate_hz)),
                options_.level, group_u16_, pts_total, comp_buf_);
        } else {
            cmp_ok = codec_.compress(options_.codec, options_.level, filtered_bytes_, comp_buf_, options_.threads, false);
        }
        stats_.compress_ns += elapsed_ns(t_cmp0);
        if (!cmp_ok) {
            return std::unexpected(core::DeviceError::IoError);
        }

        uint8_t g_flags = 0;
        if (options_.allow_raw_fallback && options_.codec != CodecId::None && comp_buf_.size() >= g_raw_bytes) {
            g_flags |= V2Group_UncompressedFallback;
            ++stats_.raw_fallback_groups;
            const uint8_t* raw_ptr = is_raw
                ? reinterpret_cast<const uint8_t*>(group_u16_.data())
                : reinterpret_cast<const uint8_t*>(group_u32_.data());
            group_payloads[gi].assign(raw_ptr, raw_ptr + g_raw_bytes);
        } else {
            group_payloads[gi] = std::move(comp_buf_);
            comp_buf_.clear();
        }

        group_descs[gi] = ArchEV2GroupDesc{
            .phys_channel_mask = gm,
            .flags = g_flags,
            .reserved = 0,
            .raw_bytes = static_cast<uint32_t>(g_raw_bytes),
            .stored_bytes = static_cast<uint32_t>(group_payloads[gi].size()),
            .group_crc32 = g_crc,
        };
        total_pay_stored += group_descs[gi].stored_bytes;
    }

    for (auto& env : chunk_envelopes) {
        if (env.min_val > env.max_val) {
            env.min_val = std::numeric_limits<float>::quiet_NaN();
            env.max_val = std::numeric_limits<float>::quiet_NaN();
        }
        session_envelopes_.push_back(env);
    }

    const uint64_t chunk_file_offset = current_offset_;
    ArchEV2ChunkHeader ch{};
    ch.sync_marker = kArchEV2ChunkSync;
    ch.chunk_index = static_cast<uint32_t>(stats_.chunks_written);
    ch.codec = static_cast<uint8_t>(options_.codec);
    ch.raw_filter = static_cast<uint8_t>(options_.raw_filter);
    ch.float_filter = static_cast<uint8_t>(options_.float_filter);
    ch.dir_layout = static_cast<uint8_t>(options_.dir_layout);
    ch.crc_strategy = static_cast<uint8_t>(options_.crc_strategy);
    ch.channel_grouping = static_cast<uint8_t>(options_.channel_grouping);
    ch.chunk_flags = chunk_flags;
    ch.group_count = group_count;
    ch.channel_mask = chunk_mask;
    ch.first_seq = pending_.front().meta.seq_id;
    ch.last_seq = pending_.back().meta.seq_id;
    ch.first_sample_offset = next_chunk_sample_offset_;
    ch.first_timestamp_ns = pending_.front().meta.timestamp_ns;
    ch.last_timestamp_ns = pending_.back().meta.timestamp_ns;
    ch.total_samples_per_ch = pts_total;
    ch.block_count = static_cast<uint32_t>(pending_.size());
    ch.block_dir_raw_bytes = static_cast<uint32_t>(dir_encoded_.size());
    ch.block_dir_stored_bytes = static_cast<uint32_t>(stored_dir.size());
    ch.payload_total_stored_bytes = total_pay_stored;
    ch.dir_crc32 = dir_crc;
    ch.group_table_crc32 = group_table_crc(group_descs, chunk_envelopes);
    ch.header_crc32 = calc_chunk_header_crc(ch);

    if (stats_.chunks_written >= fault_.trigger_after_chunks &&
        fault_.point == WriterFaultPoint::PartialWriteChunk) {
        (void)write_raw_bytes(&ch, sizeof(ch) / 2);
        (void)std::fflush(fp_);
        return std::unexpected(core::DeviceError::IoError);
    }

    if (auto r = write_raw_bytes(&ch, sizeof(ch)); !r) {
        return r;
    }
    if (auto r = write_raw_bytes(group_descs.data(),
                                 group_descs.size() * sizeof(ArchEV2GroupDesc));
        !r) {
        return r;
    }
    if (!chunk_envelopes.empty()) {
        if (auto r = write_raw_bytes(chunk_envelopes.data(),
                                     chunk_envelopes.size() *
                                         sizeof(ArchEV2Envelope));
            !r) {
            return r;
        }
    }
    if (auto r = write_raw_bytes(stored_dir.data(), stored_dir.size()); !r) {
        return r;
    }
    for (const auto& gp : group_payloads) {
        if (auto r = write_raw_bytes(gp.data(), gp.size()); !r) {
            return r;
        }
    }

    const uint64_t chunk_total_bytes = current_offset_ - chunk_file_offset;
    index_entries_.push_back(ArchEV2IndexEntry{
        .file_offset = chunk_file_offset,
        .chunk_total_bytes = static_cast<uint32_t>(chunk_total_bytes),
        .block_count = ch.block_count,
        .first_sample_offset = ch.first_sample_offset,
        .total_samples_per_ch = ch.total_samples_per_ch,
        .channel_mask = ch.channel_mask,
        .chunk_flags = ch.chunk_flags,
        .reserved = 0,
        .first_seq = ch.first_seq,
        .last_seq = ch.last_seq,
        .first_timestamp_ns = ch.first_timestamp_ns,
        .last_timestamp_ns = ch.last_timestamp_ns,
    });

    stats_.metadata_bytes += sizeof(ch) + group_descs.size() * sizeof(ArchEV2GroupDesc) +
                             chunk_envelopes.size() * sizeof(ArchEV2Envelope) + stored_dir.size();
    stats_.envelope_bytes += chunk_envelopes.size() * sizeof(ArchEV2Envelope);
    ++stats_.chunks_written;
    next_chunk_sample_offset_ += pts_total;
    total_dir_entries_written_ += pending_.size();
    if (from_deadline) {
        ++stats_.deadline_flushes;
        if (options_.deadline_clock == DeadlineClock::HostMonotonic && chunk_opened_at_) {
            const auto late = (Clock::now() - *chunk_opened_at_) - options_.max_chunk_duration;
            if (late.count() > 0) {
                stats_.max_deadline_lag_ns = std::max<uint64_t>(
                    stats_.max_deadline_lag_ns,
                    static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(late).count()));
            }
        }
    }
    if (chunk_last_ts_ns_ >= chunk_first_ts_ns_) {
        stats_.max_chunk_span_ns = std::max(stats_.max_chunk_span_ns, chunk_last_ts_ns_ - chunk_first_ts_ns_);
    }

    pending_.clear();
    pending_payload_bytes_ = 0;
    pending_samples_per_ch_ = 0;
    chunk_opened_at_.reset();
    chunk_first_ts_ns_ = 0;
    chunk_last_ts_ns_ = 0;
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::fsync_now() {
    if (fault_.point == WriterFaultPoint::SyncError &&
        stats_.chunks_written >= fault_.trigger_after_chunks) {
        return std::unexpected(core::DeviceError::IoError);
    }
    const auto t0 = Clock::now();
    const bool ok = recording::sync_flushed_file(fp_);
    const uint64_t ns = elapsed_ns(t0);
    stats_.fsync_ns += ns;
    stats_.max_fsync_ns = std::max(stats_.max_fsync_ns, ns);
    ++stats_.fsync_count;
    last_fsync_at_ = Clock::now();
    if (!ok) {
        return std::unexpected(core::DeviceError::IoError);
    }
    last_fsync_offset_ = current_offset_;
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::flush(bool close_open_chunk) {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (close_open_chunk) {
        if (auto r = flush_chunk_internal(false); !r) {
            return r;
        }
    }
    if (fault_.point == WriterFaultPoint::FlushError &&
        stats_.chunks_written >= fault_.trigger_after_chunks) {
        return std::unexpected(core::DeviceError::IoError);
    }
    const auto t0 = Clock::now();
    if (std::fflush(fp_) != 0 || std::ferror(fp_)) {
        stats_.fflush_ns += elapsed_ns(t0);
        return std::unexpected(core::DeviceError::IoError);
    }
    stats_.fflush_ns += elapsed_ns(t0);
    last_fflush_offset_ = current_offset_;
    stats_.flushed_chunks = stats_.chunks_written;
    if (options_.fsync_interval.count() > 0 && current_offset_ > last_fsync_offset_ &&
        Clock::now() - last_fsync_at_ >= options_.fsync_interval) {
        return fsync_now();
    }
    return {};
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::sync() {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (auto r = flush(true); !r) {
        return r;
    }
    return fsync_now();
}

std::expected<void, core::DeviceError> ExperimentalChunkWriter::finalize(
    recording::ClosureReason reason,
    bool write_lsrec_completion_trailer,
    bool terminal_usb_gap,
    std::span<const uint8_t> preserved_lsrec_trailer) {
    if (!is_open_) {
        return {};
    }

    auto cleanup_close = [&]() {
        if (fp_) {
            (void)std::fclose(std::exchange(fp_, nullptr));
        }
        is_open_ = false;
    };

    if (auto r = flush_chunk_internal(false); !r) {
        cleanup_close();
        return r;
    }

    if (options_.write_footer) {
        const auto t_fin0 = Clock::now();
        if (fault_.point == WriterFaultPoint::WriteIndexError) {
            cleanup_close();
            return std::unexpected(core::DeviceError::IoError);
        }

        std::vector<uint8_t> trailer_bytes;
        if (!preserved_lsrec_trailer.empty()) {
            trailer_bytes.assign(preserved_lsrec_trailer.begin(), preserved_lsrec_trailer.end());
            stats_.logical_lsrec_bytes += trailer_bytes.size();
        } else if (terminal_usb_gap) {
            trailer_bytes.assign(recording::USB_GAP_TRAILER.begin(), recording::USB_GAP_TRAILER.end());
            stats_.logical_lsrec_bytes += trailer_bytes.size();
        } else if (write_lsrec_completion_trailer) {
            recording::CaptureCompletionTrailer tr{};
            tr.magic = recording::CAPTURE_TRAILER_MAGIC;
            tr.version = 1;
            tr.trailer_size = sizeof(recording::CaptureCompletionTrailer);
            tr.closure_reason = static_cast<uint32_t>(reason);
            tr.gaps_count = static_cast<uint32_t>(gaps_count_);
            tr.total_blocks = stats_.blocks_written;
            tr.total_samples_per_channel = stats_.total_samples_per_ch;
            tr.end_timestamp_ns = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count());
            tr.first_sequence = initial_seq_;
            tr.overruns_count = static_cast<uint32_t>(overruns_count_);
            tr.trailer_crc32 = recording::calculate_trailer_crc32(tr);
            trailer_bytes.resize(sizeof(tr));
            std::memcpy(trailer_bytes.data(), &tr, sizeof(tr));
            stats_.logical_lsrec_bytes += trailer_bytes.size();
        }

        // Assemble raw index payload: ArchEV2IndexEntry[] + optional SessionEnvelopes[] + optional LSREC trailer
        std::vector<uint8_t> idx_raw;
        const size_t idx_bytes = index_entries_.size() * sizeof(ArchEV2IndexEntry);
        const size_t env_bytes = options_.write_envelopes
            ? session_envelopes_.size() * sizeof(ArchEV2Envelope) : 0;
        const size_t tr_field_bytes = trailer_bytes.empty() ? 0 : (sizeof(uint32_t) + trailer_bytes.size());
        idx_raw.resize(idx_bytes + env_bytes + tr_field_bytes);
        size_t pos = 0;
        if (idx_bytes > 0) {
            std::memcpy(idx_raw.data() + pos, index_entries_.data(), idx_bytes);
            pos += idx_bytes;
        }
        if (env_bytes > 0) {
            std::memcpy(idx_raw.data() + pos, session_envelopes_.data(), env_bytes);
            pos += env_bytes;
        }
        if (tr_field_bytes > 0) {
            const uint32_t tr_sz = static_cast<uint32_t>(trailer_bytes.size());
            std::memcpy(idx_raw.data() + pos, &tr_sz, sizeof(tr_sz));
            std::memcpy(idx_raw.data() + pos + sizeof(tr_sz), trailer_bytes.data(), tr_sz);
        }

        const uint32_t idx_crc =
            idx_raw.empty() ? 0U : recording::Crc32::calculate(idx_raw);
        uint32_t ft_flags = 0;
        if (!trailer_bytes.empty()) {
            ft_flags |= V2Footer_HasLsrecTrailer;
        }
        if (options_.write_envelopes) {
            ft_flags |= V2Footer_HasEnvelopes;
        }
        if (terminal_usb_gap) {
            ft_flags |= V2Footer_IsTerminalGap;
        }

        std::vector<uint8_t> idx_comp;
        std::span<const uint8_t> stored_idx = idx_raw;
        if (options_.compress_index && options_.codec != CodecId::None &&
            options_.codec != CodecId::Flac && idx_raw.size() >= MIN_COMPRESSIBLE_FOOTER_INDEX_BYTES) {
            if (codec_.compress(CodecId::Zstd, options_.level, idx_raw, idx_comp, 1, false) &&
                idx_comp.size() < idx_raw.size()) {
                ft_flags |= V2Footer_CompressedIndex;
                stored_idx = idx_comp;
            }
        }

        const uint64_t index_offset = current_offset_;
        if (!stored_idx.empty()) {
            if (auto r = write_raw_bytes(stored_idx.data(), stored_idx.size()); !r) {
                cleanup_close();
                return r;
            }
        }

        if (fault_.point == WriterFaultPoint::WriteFooterError) {
            (void)std::fflush(fp_);
            cleanup_close();
            return std::unexpected(core::DeviceError::IoError);
        }

        ArchEV2Footer ft{};
        ft.magic = kArchEV2FooterMagic;
        ft.version = kArchEV2Version;
        ft.footer_flags = ft_flags;
        ft.chunk_count = static_cast<uint32_t>(index_entries_.size());
        ft.index_crc32 = idx_crc;
        ft.index_offset = index_offset;
        ft.index_raw_bytes = static_cast<uint32_t>(idx_raw.size());
        ft.index_stored_bytes = static_cast<uint32_t>(stored_idx.size());
        ft.total_blocks = total_dir_entries_written_;
        ft.total_samples_per_ch = stats_.total_samples_per_ch;
        ft.closure_reason = static_cast<uint8_t>(reason);
        ft.footer_crc32 = calc_footer_crc(ft);

        if (auto r = write_raw_bytes(&ft, sizeof(ft)); !r) {
            cleanup_close();
            return r;
        }
        stats_.index_bytes = stored_idx.size() + sizeof(ft);
        stats_.metadata_bytes += stats_.index_bytes;
        stats_.finalize_index_ns += elapsed_ns(t_fin0);
    }

    if (fault_.point == WriterFaultPoint::FlushError) {
        cleanup_close();
        return std::unexpected(core::DeviceError::IoError);
    }

    const auto tf0 = Clock::now();
    const bool flushed = std::fflush(fp_) == 0 && !std::ferror(fp_);
    stats_.fflush_ns += elapsed_ns(tf0);
    if (!flushed) {
        cleanup_close();
        return std::unexpected(core::DeviceError::IoError);
    }
    last_fflush_offset_ = current_offset_;
    stats_.flushed_chunks = stats_.chunks_written;

    bool synced = true;
    if (options_.sync_on_close) {
        if (fault_.point == WriterFaultPoint::SyncError) {
            cleanup_close();
            return std::unexpected(core::DeviceError::IoError);
        }
        synced = fsync_now().has_value();
    }

    const bool closed = std::fclose(std::exchange(fp_, nullptr)) == 0;
    is_open_ = false;
    if (!synced || !closed) {
        return std::unexpected(core::DeviceError::IoError);
    }
    return {};
}

void ExperimentalChunkWriter::abort_unclean() noexcept {
    if (fp_) {
        (void)std::fclose(std::exchange(fp_, nullptr));
    }
    is_open_ = false;
}

ExperimentalChunkWriter::LayerAccounting ExperimentalChunkWriter::layer_accounting() const noexcept {
    LayerAccounting a;
    a.pending_chunk_blocks = pending_.size();
    a.pending_chunk_bytes = pending_payload_bytes_;
    a.in_stdio_buffer_bytes = current_offset_ >= last_fflush_offset_ ? (current_offset_ - last_fflush_offset_) : 0;
    a.synced_disk_bytes = last_fsync_offset_;
    a.total_written_bytes = current_offset_;
    return a;
}

// ============================================================================
// compress_file_arch_e_v2
// ============================================================================
bool compress_file_arch_e_v2(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_lsrecx,
    const ArchEV2Options& options,
    WriterTimingBreakdown& out_stats) {
    out_stats = {};
    RawLsrecHeaderInfo hdr;
    std::vector<uint8_t> trailer_bytes;
    ExperimentalChunkWriter writer;
    bool opened = false;
    bool append_failed = false;
    const bool must_verify_crc = (options.crc_strategy == CrcStrategy::OmitVerifiedReconstruct);
    const bool ok = stream_lsrec_raw_blocks(
        input_lsrec,
        hdr,
        [&](const recording::BlockHeader& bh, std::span<const uint8_t> payload) -> bool {
            if (!opened) {
                if (!writer.open_from_lsrec_header(output_lsrecx, hdr, options, /*preverified_input_crcs=*/true)) {
                    append_failed = true;
                    return false;
                }
                opened = true;
            }
            if (!writer.append_raw_block(bh, payload, /*preverified_crc=*/!must_verify_crc).has_value()) {
                append_failed = true;
                return false;
            }
            return true;
        },
        &trailer_bytes);

    if (!ok || append_failed) {
        writer.abort_unclean();
        return false;
    }
    if (!opened) {
        if (!writer.open_from_lsrec_header(output_lsrecx, hdr, options, true)) {
            return false;
        }
    }
    const bool term_gap = trailer_bytes.size() == recording::USB_GAP_TRAILER.size() &&
                          std::memcmp(trailer_bytes.data(), recording::USB_GAP_TRAILER.data(), trailer_bytes.size()) == 0;
    if (!writer.finalize(recording::ClosureReason::Normal, !trailer_bytes.empty() && !term_gap,
                         term_gap, trailer_bytes)) {
        return false;
    }
    out_stats = writer.stats();
    return true;
}

// ============================================================================
// ArchEV2Reader
// ============================================================================
struct ArchEV2Reader::Impl {
    std::ifstream file;
    uint64_t file_size{0};
    CodecContext codec;
    std::vector<uint16_t> scratch_u16;
    std::vector<uint32_t> scratch_u32;
};

ArchEV2Reader::ArchEV2Reader() : impl_(std::make_unique<Impl>()) {}
ArchEV2Reader::~ArchEV2Reader() = default;

void ArchEV2Reader::set_cache_policy(CacheUnit unit, size_t max_bytes) noexcept {
    cache_unit_ = unit;
    cache_limit_bytes_ = max_bytes;
    clear_cache();
}

void ArchEV2Reader::clear_cache() noexcept {
    lru_list_.clear();
    lru_map_.clear();
    cache_used_bytes_ = 0;
}

void ArchEV2Reader::close() {
    if (impl_->file.is_open()) {
        impl_->file.close();
    }
    impl_->file_size = 0;
    is_open_ = false;
    used_footer_ = false;
    used_expanded_index_ = false;
    has_session_envelopes_ = false;
    preverified_crcs_ = false;
    open_io_ms_ = 0.0;
    data_start_ = 0;
    data_end_ = 0;
    lsrec_header_ = {};
    index_.clear();
    session_envelopes_.clear();
    lsrec_trailer_.clear();
    corrupted_chunks_skipped_ = 0;
    clear_cache();
}

uint64_t ArchEV2Reader::total_samples_per_channel() const noexcept {
    if (index_.empty()) {
        return 0;
    }
    return index_.back().first_sample_offset + index_.back().total_samples_per_ch;
}

uint64_t ArchEV2Reader::total_blocks() const noexcept {
    uint64_t n = 0;
    for (const auto &e : index_) {
        n += e.block_count;
    }
    return n;
}

size_t ArchEV2Reader::index_memory_bytes() const noexcept {
    return index_.capacity() * sizeof(ArchEV2IndexEntry) +
           session_envelopes_.capacity() * sizeof(ArchEV2Envelope) +
           lsrec_header_.raw_header_bytes.capacity();
}

bool ArchEV2Reader::validate_index_consistency(uint64_t max_data_end) const noexcept {
    uint64_t expected_min_off = data_start_;
    uint64_t expected_sample = 0;
    for (const auto &e : index_) {
        if (e.file_offset < expected_min_off) {
            return false;
        }
        if (e.chunk_total_bytes < sizeof(ArchEV2ChunkHeader) ||
            e.chunk_total_bytes > kMaxSafeV2FrameBytes) {
            return false;
        }
        if (e.file_offset > max_data_end || e.chunk_total_bytes > max_data_end - e.file_offset) {
            return false;
        }
        if (e.block_count == 0 || e.total_samples_per_ch == 0) {
            return false;
        }
        if ((e.channel_mask & ~lsrec_header_.fixed.active_channels_mask) != 0) {
            return false;
        }
        if (e.first_sample_offset != expected_sample) {
            return false;
        }
        if (e.first_sample_offset > std::numeric_limits<uint64_t>::max() - e.total_samples_per_ch) {
            return false;
        }
        expected_sample += e.total_samples_per_ch;
        expected_min_off = e.file_offset + e.chunk_total_bytes;
    }
    return true;
}

bool ArchEV2Reader::open(const std::filesystem::path& path, bool verify_chunk_headers_against_index) {
    close();
    const auto t0 = Clock::now();
    std::error_code ec;
    const uint64_t fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz < sizeof(ArchEV2FilePreamble) + sizeof(recording::CaptureFileHeader)) {
        return false;
    }

    impl_->file.open(path, std::ios::binary);
    if (!impl_->file) {
        return false;
    }
    impl_->file_size = fsz;

    ArchEV2FilePreamble pre{};
    impl_->file.read(reinterpret_cast<char*>(&pre), sizeof(pre));
    if (!impl_->file || pre.magic != kArchEV2FileMagic || pre.container_version != kArchEV2Version ||
        pre.preamble_crc32 != calc_preamble_crc(pre) ||
        pre.lsrec_header_size < sizeof(recording::CaptureFileHeader) ||
        pre.lsrec_header_size > MAX_EMBEDDED_LSREC_HEADER_BYTES ||
        sizeof(pre) + pre.lsrec_header_size > fsz) {
        return false;
    }
    preverified_crcs_ = (pre.preamble_flags & 0x01U) != 0;

    std::vector<uint8_t> raw_hdr(pre.lsrec_header_size);
    impl_->file.read(reinterpret_cast<char*>(raw_hdr.data()), raw_hdr.size());
    if (!impl_->file || !parse_lsrec_raw_header(raw_hdr, lsrec_header_)) {
        return false;
    }

    data_start_ = sizeof(ArchEV2FilePreamble) + pre.lsrec_header_size;
    data_end_ = fsz;

    // 1. Try EOF Footer + Expanded Index
    if (fsz >= data_start_ + sizeof(ArchEV2Footer)) {
        ArchEV2Footer ft{};
        impl_->file.seekg(static_cast<std::streamoff>(fsz - sizeof(ArchEV2Footer)), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(&ft), sizeof(ft));
        if (impl_->file && ft.magic == kArchEV2FooterMagic && ft.version == kArchEV2Version &&
            ft.footer_crc32 == calc_footer_crc(ft) &&
            ft.chunk_count <= kMaxSafeV2IndexEntries &&
            ft.index_raw_bytes <= kMaxSafeV2FrameBytes &&
            ft.index_stored_bytes <= kMaxSafeV2FrameBytes &&
            ft.index_offset >= data_start_ &&
            ft.index_offset <= fsz - sizeof(ArchEV2Footer) &&
            ft.index_stored_bytes <= (fsz - sizeof(ArchEV2Footer)) - ft.index_offset) {

            std::vector<uint8_t> stored_idx(ft.index_stored_bytes);
            if (!stored_idx.empty()) {
                impl_->file.seekg(static_cast<std::streamoff>(ft.index_offset), std::ios::beg);
                impl_->file.read(reinterpret_cast<char*>(stored_idx.data()), stored_idx.size());
            }
            std::vector<uint8_t> raw_idx;
            bool idx_ok = static_cast<bool>(impl_->file);
            if (idx_ok) {
                if (ft.footer_flags & V2Footer_CompressedIndex) {
                    idx_ok = impl_->codec.decompress(CodecId::Zstd, stored_idx, ft.index_raw_bytes, raw_idx);
                } else {
                    raw_idx = std::move(stored_idx);
                    idx_ok = raw_idx.size() == ft.index_raw_bytes;
                }
            }
            if (idx_ok && !raw_idx.empty()) {
                idx_ok = recording::Crc32::calculate(raw_idx) == ft.index_crc32;
            }
            if (idx_ok) {
                size_t entries_bytes = 0;
                const size_t ch_cnt = lsrec_header_.fixed.channel_count;
                size_t env_bytes = 0;
                const bool expect_env = (ft.footer_flags & V2Footer_HasEnvelopes) != 0;
                const bool expect_tr = (ft.footer_flags & V2Footer_HasLsrecTrailer) != 0;
                if (checked_mul(ft.chunk_count, sizeof(ArchEV2IndexEntry), entries_bytes) &&
                    (!expect_env || checked_mul3(ft.chunk_count, ch_cnt, sizeof(ArchEV2Envelope), env_bytes)) &&
                    entries_bytes + env_bytes <= raw_idx.size()) {

                    index_.resize(ft.chunk_count);
                    if (entries_bytes > 0) {
                        std::memcpy(index_.data(), raw_idx.data(),
                                    entries_bytes);
                    }
                    size_t pos = entries_bytes;
                    if (expect_env && env_bytes > 0) {
                        session_envelopes_.resize(static_cast<size_t>(ft.chunk_count) * ch_cnt);
                        std::memcpy(session_envelopes_.data(), raw_idx.data() + pos, env_bytes);
                        pos += env_bytes;
                    }
                    bool tr_ok = true;
                    if (expect_tr) {
                        if (pos + sizeof(uint32_t) > raw_idx.size()) {
                            tr_ok = false;
                        } else {
                            const uint32_t tr_sz = read_le32(raw_idx.data() + pos);
                            pos += sizeof(uint32_t);
                            if (tr_sz > MAX_LSREC_TRAILER_BYTES || pos + tr_sz != raw_idx.size()) {
                                tr_ok = false;
                            } else {
                                lsrec_trailer_.assign(raw_idx.begin() + pos, raw_idx.end());
                            }
                        }
                    } else if (pos != raw_idx.size()) {
                        tr_ok = false;
                    }

                    if (tr_ok && validate_index_consistency(ft.index_offset) &&
                        total_blocks() == ft.total_blocks &&
                        total_samples_per_channel() == ft.total_samples_per_ch) {

                        bool hdrs_ok = true;
                        if (verify_chunk_headers_against_index) {
                            std::vector<ArchEV2GroupDesc> g;
                            std::vector<ArchEV2Envelope> e;
                            ArchEV2ChunkHeader ch{};
                            for (size_t i = 0; i < index_.size(); ++i) {
                                if (!load_chunk_disk_header(i, ch, g, e, nullptr) ||
                                    ch.chunk_index != i ||
                                    ch.first_sample_offset != index_[i].first_sample_offset ||
                                    ch.total_samples_per_ch != index_[i].total_samples_per_ch ||
                                    ch.block_count != index_[i].block_count ||
                                    ch.first_seq != index_[i].first_seq ||
                                    ch.last_seq != index_[i].last_seq ||
                                    ch.channel_mask != index_[i].channel_mask) {
                                    hdrs_ok = false;
                                    break;
                                }
                            }
                        }
                        if (hdrs_ok) {
                            used_footer_ = true;
                            used_expanded_index_ = true;
                            has_session_envelopes_ = expect_env;
                            data_end_ = ft.index_offset;
                            is_open_ = true;
                            open_io_ms_ = elapsed_ns(t0) / NANOSECONDS_PER_MILLISECOND;
                            return true;
                        }
                    }
                }
            }
            index_.clear();
            session_envelopes_.clear();
            lsrec_trailer_.clear();
        }
    }

    // 2. Hardened Linear Scan & Sync-Marker Recovery Fallback
    auto resync_next = [&](uint64_t start) -> std::optional<uint64_t> {
        std::array<uint8_t, CHUNK_RESYNC_SCAN_BYTES> scan{};
        uint64_t cur = start;
        while (cur + 4 <= fsz) {
            const size_t to_read = static_cast<size_t>(std::min<uint64_t>(scan.size(), fsz - cur));
            impl_->file.clear();
            impl_->file.seekg(static_cast<std::streamoff>(cur), std::ios::beg);
            impl_->file.read(reinterpret_cast<char*>(scan.data()), to_read);
            const size_t got = static_cast<size_t>(impl_->file.gcount());
            if (got < 4) {
                break;
            }
            for (size_t i = 0; i + 4 <= got; ++i) {
                if (read_le32(scan.data() + i) == kArchEV2ChunkSync) {
                    return cur + i;
                }
            }
            if (got < scan.size()) {
                break;
            }
            cur += got - 3;
        }
        return std::nullopt;
    };

    uint64_t pos = data_start_;
    while (pos + sizeof(ArchEV2ChunkHeader) <= fsz && index_.size() < kMaxSafeV2IndexEntries) {
        ArchEV2ChunkHeader ch{};
        impl_->file.clear();
        impl_->file.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        impl_->file.read(reinterpret_cast<char*>(&ch), sizeof(ch));
        if (!impl_->file) {
            break;
        }

        auto valid_header_basics = [&]() -> bool {
            if (ch.sync_marker != kArchEV2ChunkSync) {
                return false;
            }
            if (ch.header_crc32 != calc_chunk_header_crc(ch)) {
                return false;
            }
            if (!valid_enum_codec(ch.codec) || !valid_enum_raw_filter(ch.raw_filter) ||
                !valid_enum_float_filter(ch.float_filter) || !valid_enum_dir_layout(ch.dir_layout) ||
                !valid_enum_crc_strat(ch.crc_strategy) || !valid_enum_grouping(ch.channel_grouping)) {
                return false;
            }
            if (ch.group_count == 0 || ch.group_count > MAX_CHANNEL_GROUPS || ch.block_count == 0 || ch.total_samples_per_ch == 0) {
                return false;
            }
            if (ch.channel_mask == 0 || (ch.channel_mask & ~lsrec_header_.fixed.active_channels_mask) != 0) {
                return false;
            }
            if (ch.block_dir_raw_bytes > kMaxSafeV2FrameBytes ||
                ch.block_dir_stored_bytes > kMaxSafeV2FrameBytes ||
                ch.payload_total_stored_bytes > kMaxSafeV2FrameBytes) {
                return false;
            }
            const bool has_env = (ch.chunk_flags & V2_HasEnvelopes) != 0;
            const size_t env_bytes = has_env ? static_cast<size_t>(std::popcount(ch.channel_mask)) * sizeof(ArchEV2Envelope) : 0;
            const uint64_t extra = static_cast<uint64_t>(ch.group_count) * sizeof(ArchEV2GroupDesc) + env_bytes +
                                   ch.block_dir_stored_bytes + ch.payload_total_stored_bytes;
            if (sizeof(ch) + extra > kMaxSafeV2FrameBytes ||
                pos + sizeof(ch) + extra > fsz) {
                return false;
            }

            // Validate group table + envelope CRC before accepting (eliminates false sync hits)
            std::vector<ArchEV2GroupDesc> g(ch.group_count);
            impl_->file.read(reinterpret_cast<char*>(g.data()), g.size() * sizeof(ArchEV2GroupDesc));
            if (!impl_->file) {
                return false;
            }
            std::vector<ArchEV2Envelope> envs;
            if (has_env) {
                envs.resize(std::popcount(ch.channel_mask));
                impl_->file.read(reinterpret_cast<char*>(envs.data()), envs.size() * sizeof(ArchEV2Envelope));
                if (!impl_->file) {
                    return false;
                }
            }
            if (group_table_crc(g, envs) != ch.group_table_crc32) {
                return false;
            }
            uint64_t sum_stored = 0;
            for (const auto& gd : g) {
                if ((gd.phys_channel_mask & ch.channel_mask) != gd.phys_channel_mask ||
                    gd.phys_channel_mask == 0 ||
                    gd.raw_bytes > kMaxSafeV2FrameBytes || gd.stored_bytes > kMaxSafeV2FrameBytes) {
                    return false;
                }
                sum_stored += gd.stored_bytes;
            }
            if (sum_stored != ch.payload_total_stored_bytes) {
                return false;
            }

            const uint64_t chunk_total = sizeof(ch) + extra;
            index_.push_back(ArchEV2IndexEntry{
                .file_offset = pos,
                .chunk_total_bytes = static_cast<uint32_t>(chunk_total),
                .block_count = ch.block_count,
                .first_sample_offset = ch.first_sample_offset,
                .total_samples_per_ch = ch.total_samples_per_ch,
                .channel_mask = ch.channel_mask,
                .chunk_flags = ch.chunk_flags,
                .reserved = 0,
                .first_seq = ch.first_seq,
                .last_seq = ch.last_seq,
                .first_timestamp_ns = ch.first_timestamp_ns,
                .last_timestamp_ns = ch.last_timestamp_ns,
            });
            for (const auto &ev : envs) {
                session_envelopes_.push_back(ev);
            }
            pos += chunk_total;
            return true;
        };

        if (valid_header_basics()) {
            continue;
        }

        auto next = resync_next(pos + (ch.sync_marker == kArchEV2ChunkSync ? 4 : 1));
        if (!next) {
            if (ch.sync_marker == kArchEV2ChunkSync) {
                ++corrupted_chunks_skipped_;
            }
            break;
        }
        ++corrupted_chunks_skipped_;
        pos = *next;
    }

    is_open_ = !index_.empty();
    has_session_envelopes_ = is_open_ && !session_envelopes_.empty();
    open_io_ms_ = elapsed_ns(t0) / NANOSECONDS_PER_MILLISECOND;
    return is_open_;
}

bool ArchEV2Reader::load_chunk_disk_header(
    size_t chunk_idx,
    ArchEV2ChunkHeader& out_hdr,
    std::vector<ArchEV2GroupDesc>& out_groups,
    std::vector<ArchEV2Envelope>& out_envs,
    uint64_t* out_bytes_read) {
    if (chunk_idx >= index_.size()) {
        return false;
    }
    const auto& entry = index_[chunk_idx];
    impl_->file.clear();
    impl_->file.seekg(static_cast<std::streamoff>(entry.file_offset), std::ios::beg);
    impl_->file.read(reinterpret_cast<char*>(&out_hdr), sizeof(out_hdr));
    if (!impl_->file || out_hdr.sync_marker != kArchEV2ChunkSync ||
        out_hdr.header_crc32 != calc_chunk_header_crc(out_hdr) ||
        !valid_enum_codec(out_hdr.codec) || !valid_enum_raw_filter(out_hdr.raw_filter) ||
        !valid_enum_float_filter(out_hdr.float_filter) || !valid_enum_dir_layout(out_hdr.dir_layout) ||
        !valid_enum_crc_strat(out_hdr.crc_strategy) || !valid_enum_grouping(out_hdr.channel_grouping) ||
        out_hdr.group_count == 0 || out_hdr.group_count > MAX_CHANNEL_GROUPS ||
        out_hdr.block_count == 0 || out_hdr.total_samples_per_ch == 0 ||
        out_hdr.channel_mask == 0 || (out_hdr.channel_mask & ~lsrec_header_.fixed.active_channels_mask) != 0 ||
        out_hdr.block_dir_raw_bytes > kMaxSafeV2FrameBytes ||
        out_hdr.block_dir_stored_bytes > kMaxSafeV2FrameBytes ||
        out_hdr.payload_total_stored_bytes > kMaxSafeV2FrameBytes) {
        return false;
    }

    out_groups.resize(out_hdr.group_count);
    impl_->file.read(reinterpret_cast<char*>(out_groups.data()), out_groups.size() * sizeof(ArchEV2GroupDesc));
    if (!impl_->file) {
        return false;
    }

    const bool has_env = (out_hdr.chunk_flags & V2_HasEnvelopes) != 0;
    out_envs.clear();
    if (has_env) {
        out_envs.resize(std::popcount(out_hdr.channel_mask));
        impl_->file.read(reinterpret_cast<char*>(out_envs.data()), out_envs.size() * sizeof(ArchEV2Envelope));
        if (!impl_->file) {
            return false;
        }
    }

    const uint64_t header_bytes = sizeof(out_hdr) + out_groups.size() * sizeof(ArchEV2GroupDesc) +
                                  out_envs.size() * sizeof(ArchEV2Envelope);
    if (header_bytes + out_hdr.block_dir_stored_bytes + out_hdr.payload_total_stored_bytes !=
        entry.chunk_total_bytes) {
        return false;
    }
    if (out_bytes_read) {
        *out_bytes_read += header_bytes;
    }

    if (group_table_crc(out_groups, out_envs) != out_hdr.group_table_crc32) {
        return false;
    }
    uint64_t expected_pay = 0;
    const bool is_raw = recording::has_extended_capture_header(lsrec_header_.fixed.version) &&
                        lsrec_header_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);
    for (const auto& gd : out_groups) {
        if ((gd.phys_channel_mask & out_hdr.channel_mask) != gd.phys_channel_mask ||
            gd.phys_channel_mask == 0 || gd.stored_bytes > kMaxSafeV2FrameBytes ||
            gd.raw_bytes > kMaxSafeV2FrameBytes) {
            return false;
        }
        size_t expected_raw = 0;
        if (!checked_mul3(std::popcount(gd.phys_channel_mask), out_hdr.total_samples_per_ch, sample_sz, expected_raw) ||
            expected_raw != gd.raw_bytes) {
            return false;
        }
        expected_pay += gd.stored_bytes;
    }
    return expected_pay == out_hdr.payload_total_stored_bytes;
}

std::optional<size_t> ArchEV2Reader::seek_chunk_by_sample(uint64_t sample_idx) const noexcept {
    if (index_.empty()) {
        return std::nullopt;
    }
    auto it = std::upper_bound(index_.begin(), index_.end(), sample_idx,
        [](uint64_t s, const ArchEV2IndexEntry& e) {
            return s < e.first_sample_offset + e.total_samples_per_ch;
        });
    if (it == index_.end()) {
        return std::nullopt;
    }
    return static_cast<size_t>(std::distance(index_.begin(), it));
}

std::optional<size_t> ArchEV2Reader::seek_chunk_by_timestamp(uint64_t ts_ns) const noexcept {
    if (index_.empty()) {
        return std::nullopt;
    }
    auto it = std::upper_bound(index_.begin(), index_.end(), ts_ns,
        [](uint64_t ts, const ArchEV2IndexEntry& e) { return ts < e.last_timestamp_ns; });
    if (it == index_.end()) {
        return index_.size() - 1;
    }
    return static_cast<size_t>(std::distance(index_.begin(), it));
}

void ArchEV2Reader::evict_cache_if_needed(size_t needed_bytes) {
    if (cache_limit_bytes_ == 0) {
        return;
    }
    while (!lru_list_.empty() && cache_used_bytes_ + needed_bytes > cache_limit_bytes_) {
        const auto& back = lru_list_.back();
        cache_used_bytes_ -= back.approx_bytes;
        lru_map_.erase(back.key);
        lru_list_.pop_back();
    }
}

namespace {
// Heap a cached entry really holds. Roll chunks carry thousands of small blocks,
// so the per-batch struct and per-allocation overhead dominate the sample bytes
// themselves (measured on a Pi 4 Roll 8ch segment: 14x more heap than counted
// when only sample bytes were summed).
constexpr size_t kAllocOverhead = 16;  // malloc chunk header and rounding, glibc 64-bit
template <class V> size_t vector_heap_bytes(const V& v) {
    return v.capacity() == 0 ? 0 : v.capacity() * sizeof(typename V::value_type) + kAllocOverhead;
}
size_t batch_heap_bytes(const core::SampleBatch& b) {
    size_t bytes = vector_heap_bytes(b.trailing_adc_words);
    for (const auto &c : b.channels) {
        bytes += vector_heap_bytes(c);
    }
    for (const auto &r : b.raw_channels) {
        bytes += vector_heap_bytes(r);
    }
    constexpr int ASSUMED_INLINE_SESSION_ID_CAPACITY = 15;
    if (b.session_id.capacity() > ASSUMED_INLINE_SESSION_ID_CAPACITY) {
        bytes += b.session_id.capacity() + 1 + kAllocOverhead;
    }
    return bytes;
}
}  // namespace

size_t ArchEV2Reader::cached_blob_bytes(const CachedBlob& blob) noexcept {
    // The LRU list node and the map node holding this entry.
    size_t bytes = sizeof(CachedBlob) + 2 * kAllocOverhead + 4 * sizeof(void*) + sizeof(uint64_t);
    bytes += vector_heap_bytes(blob.raw_bytes) + vector_heap_bytes(blob.metas) + vector_heap_bytes(blob.trailing);
    bytes += vector_heap_bytes(blob.batches);
    for (const auto &b : blob.batches) {
        bytes += batch_heap_bytes(b);
    }
    return bytes;
}

void ArchEV2Reader::put_cache(uint64_t key, CachedBlob&& blob) {
    blob.approx_bytes = cached_blob_bytes(blob);
    if (cache_unit_ == CacheUnit::None || cache_limit_bytes_ == 0 || blob.approx_bytes > cache_limit_bytes_) {
        return;
    }
    auto existing = lru_map_.find(key);
    if (existing != lru_map_.end()) {
        cache_used_bytes_ -= existing->second->approx_bytes;
        lru_list_.erase(existing->second);
        lru_map_.erase(existing);
    }
    evict_cache_if_needed(blob.approx_bytes);
    lru_list_.push_front(std::move(blob));
    lru_map_[key] = lru_list_.begin();
    cache_used_bytes_ += lru_list_.front().approx_bytes;
}

ArchEV2Reader::CachedBlob* ArchEV2Reader::get_cache(uint64_t key) {
    auto it = lru_map_.find(key);
    if (it == lru_map_.end()) {
        return nullptr;
    }
    lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
    return &*it->second;
}

bool ArchEV2Reader::read_chunk_batches(
    size_t chunk_idx,
    std::vector<core::SampleBatch>& out_batches,
    uint8_t selective_channel_mask,
    std::vector<ArchEV2BlockMeta>* out_metas,
    std::vector<uint16_t>* out_trailing_flat,
    ChunkReadSummary* out_summary) {
    out_batches.clear();
    if (out_metas) {
        out_metas->clear();
    }
    if (out_trailing_flat) {
        out_trailing_flat->clear();
    }
    if (chunk_idx >= index_.size()) {
        return false;
    }

    const uint64_t dir_cache_key = (static_cast<uint64_t>(CacheUnit::BlockDirectory) << 56) | chunk_idx;
    const uint64_t chunk_dec_key = (static_cast<uint64_t>(CacheUnit::DecompressedChunk) << 56) | chunk_idx;
    const uint64_t chunk_cmp_key = (static_cast<uint64_t>(CacheUnit::CompressedChunk) << 56) | chunk_idx;

    const uint8_t all_file_mask = lsrec_header_.fixed.active_channels_mask;
    const bool is_full_file_mask = (selective_channel_mask & all_file_mask) == all_file_mask;

    if (is_full_file_mask && cache_unit_ == CacheUnit::DecompressedChunk) {
        if (auto* hit = get_cache(chunk_dec_key)) {
            ++cache_hits_;
            out_batches = hit->batches;
            if (out_metas) {
                *out_metas = hit->metas;
            }
            if (out_trailing_flat) {
                *out_trailing_flat = hit->trailing;
            }
            if (out_summary) {
                ++out_summary->cache_hits;
                out_summary->verification.file_preamble_ok = true;
                out_summary->verification.chunk_header_crc_ok = true;
                out_summary->verification.group_table_crc_ok = true;
                out_summary->verification.dir_crc_ok = true;
                out_summary->verification.read_channels_crc_ok = true;
                out_summary->verification.all_channels_crc_ok = true;
                out_summary->verification.verified_mask = lsrec_header_.fixed.active_channels_mask;
            }
            return true;
        }
    }

    uint64_t bytes_read = 0;
    uint64_t dec_bytes = 0;
    ArchEV2ChunkHeader ch{};
    std::vector<ArchEV2GroupDesc> groups;
    std::vector<ArchEV2Envelope> envs;

    // Optional compressed-chunk cache: entire serialized chunk held in RAM to avoid disk reads
    std::vector<uint8_t> mem_chunk_blob;
    bool using_comp_cache = false;
    if (cache_unit_ == CacheUnit::CompressedChunk) {
        if (auto* hit = get_cache(chunk_cmp_key)) {
            ++cache_hits_;
            if (out_summary) {
                ++out_summary->cache_hits;
            }
            mem_chunk_blob = hit->raw_bytes;
            using_comp_cache = true;
        }
    }

    if (using_comp_cache) {
        if (mem_chunk_blob.size() < sizeof(ArchEV2ChunkHeader)) {
            return false;
        }
        std::memcpy(&ch, mem_chunk_blob.data(), sizeof(ch));
        if (ch.sync_marker != kArchEV2ChunkSync ||
            ch.header_crc32 != calc_chunk_header_crc(ch)) {
            return false;
        }
        size_t p = sizeof(ch);
        groups.resize(ch.group_count);
        if (p + groups.size() * sizeof(ArchEV2GroupDesc) >
            mem_chunk_blob.size()) {
            return false;
        }
        std::memcpy(groups.data(), mem_chunk_blob.data() + p, groups.size() * sizeof(ArchEV2GroupDesc));
        p += groups.size() * sizeof(ArchEV2GroupDesc);
        if (ch.chunk_flags & V2_HasEnvelopes) {
            envs.resize(std::popcount(ch.channel_mask));
            if (p + envs.size() * sizeof(ArchEV2Envelope) >
                mem_chunk_blob.size()) {
                return false;
            }
            std::memcpy(envs.data(), mem_chunk_blob.data() + p, envs.size() * sizeof(ArchEV2Envelope));
        }
    } else {
        if (!load_chunk_disk_header(chunk_idx, ch, groups, envs, &bytes_read)) {
            return false;
        }
        if (cache_unit_ == CacheUnit::CompressedChunk) {
            const uint32_t csz = index_[chunk_idx].chunk_total_bytes;
            mem_chunk_blob.resize(csz);
            impl_->file.clear();
            impl_->file.seekg(static_cast<std::streamoff>(index_[chunk_idx].file_offset), std::ios::beg);
            impl_->file.read(reinterpret_cast<char*>(mem_chunk_blob.data()), csz);
            if (!impl_->file) {
                return false;
            }
            bytes_read = csz; // full chunk disk transfer accounted cleanly
            using_comp_cache = true;
            ++cache_misses_;
            if (out_summary) {
                ++out_summary->cache_misses;
            }
            CachedBlob cb;
            cb.key = chunk_cmp_key;
            cb.raw_bytes = mem_chunk_blob;
            put_cache(chunk_cmp_key, std::move(cb));
        }
    }

    const uint8_t req_mask = (selective_channel_mask == ALL_ACTIVE_CHANNELS_MASK)
        ? ch.channel_mask : static_cast<uint8_t>(selective_channel_mask & ch.channel_mask);
    if (req_mask == 0) {
        return false;
    }

    const CodecId codec_id = static_cast<CodecId>(ch.codec);
    const DirLayout dir_layout = static_cast<DirLayout>(ch.dir_layout);
    const CrcStrategy crc_strat = static_cast<CrcStrategy>(ch.crc_strategy);
    const RawFilter rf = static_cast<RawFilter>(ch.raw_filter);
    const FloatFilter ff = static_cast<FloatFilter>(ch.float_filter);

    const size_t chunk_hdr_and_tbl_bytes = sizeof(ch) +
                                           groups.size() * sizeof(ArchEV2GroupDesc) +
                                           envs.size() * sizeof(ArchEV2Envelope);
    const uint64_t dir_offset = index_[chunk_idx].file_offset + chunk_hdr_and_tbl_bytes;

    // Load & decode block directory (check BlockDirectory cache first)
    std::vector<ArchEV2BlockMeta> metas;
    std::vector<uint16_t> trailing_flat;
    bool dir_from_cache = false;
    if (cache_unit_ == CacheUnit::BlockDirectory) {
        if (auto* dhit = get_cache(dir_cache_key)) {
            ++cache_hits_;
            if (out_summary) {
                ++out_summary->cache_hits;
            }
            metas = dhit->metas;
            trailing_flat = dhit->trailing;
            dir_from_cache = true;
        }
    }

    if (!dir_from_cache) {
        std::vector<uint8_t> dir_stored(ch.block_dir_stored_bytes);
        if (!dir_stored.empty()) {
            if (using_comp_cache) {
                if (chunk_hdr_and_tbl_bytes + dir_stored.size() >
                    mem_chunk_blob.size()) {
                    return false;
                }
                std::memcpy(dir_stored.data(), mem_chunk_blob.data() + chunk_hdr_and_tbl_bytes, dir_stored.size());
            } else {
                impl_->file.clear();
                impl_->file.seekg(static_cast<std::streamoff>(dir_offset), std::ios::beg);
                impl_->file.read(reinterpret_cast<char*>(dir_stored.data()), dir_stored.size());
                if (!impl_->file) {
                    return false;
                }
                bytes_read += dir_stored.size();
            }
        }
        std::span<const uint8_t> dir_raw_span = dir_stored;
        std::vector<uint8_t> dir_dec;
        if (ch.chunk_flags & V2_CompressedBlockDir) {
            if (!impl_->codec.decompress(codec_id, dir_stored,
                                         ch.block_dir_raw_bytes, dir_dec)) {
                return false;
            }
            dec_bytes += dir_dec.size();
            dir_raw_span = dir_dec;
        } else if (dir_stored.size() != ch.block_dir_raw_bytes) {
            return false;
        }
        if (recording::Crc32::calculate(dir_raw_span) != ch.dir_crc32) {
            return false;
        }
        const size_t max_tw = static_cast<size_t>(ch.block_count) * 8;
        if (!decode_block_directory(dir_layout, crc_strat, dir_raw_span, ch.block_count, max_tw, metas, trailing_flat)) {
            return false;
        }
        if (cache_unit_ == CacheUnit::BlockDirectory) {
            ++cache_misses_;
            if (out_summary) {
                ++out_summary->cache_misses;
            }
            CachedBlob cb;
            cb.key = dir_cache_key;
            cb.metas = metas;
            cb.trailing = trailing_flat;
            put_cache(dir_cache_key, std::move(cb));
        }
    }

    // Validate block directory semantics strictly (§15)
    uint64_t sum_pts = 0;
    size_t sum_tw = 0;
    const uint8_t ch_cnt = lsrec_header_.fixed.channel_count;
    for (const auto& bm : metas) {
        if (bm.points_per_channel == 0 ||
            bm.points_per_channel > ch.total_samples_per_ch) {
            return false;
        }
        if (bm.channel_mask != ch.channel_mask) {
            return false;
        }
        if (!recording::valid_scan_tail(ch_cnt, bm.trailing_adc_words,
                                        bm.physical_scan_width)) {
            return false;
        }
        sum_pts += bm.points_per_channel;
        sum_tw += bm.trailing_adc_words;
    }
    if (sum_pts != ch.total_samples_per_ch || sum_tw != trailing_flat.size()) {
        return false;
    }

    const bool is_raw = recording::has_extended_capture_header(lsrec_header_.fixed.version) &&
                        lsrec_header_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);

    // Prepare decoded channel planar buffers per physical channel `c` for selected groups only!
    std::array<std::vector<uint16_t>, recording::CAPTURE_CHANNEL_SLOTS> phys_u16;
    std::array<std::vector<uint32_t>, recording::CAPTURE_CHANNEL_SLOTS> phys_u32;

    uint64_t pay_cursor = dir_offset + ch.block_dir_stored_bytes;
    uint64_t mem_pay_cursor = chunk_hdr_and_tbl_bytes + ch.block_dir_stored_bytes;
    uint8_t verified_mask = 0;
    for (uint8_t gi = 0; gi < ch.group_count; ++gi) {
        const auto& gd = groups[gi];
        if ((gd.phys_channel_mask & req_mask) == 0) {
            pay_cursor += gd.stored_bytes;
            mem_pay_cursor += gd.stored_bytes;
            continue; // SKIP disk read & decompression for unselected channels!
        }

        const uint64_t grp_key = (static_cast<uint64_t>(CacheUnit::ChannelGroupFrames) << 56) |
                                 (chunk_idx << 8) | gi;
        std::vector<uint8_t> raw_group_bytes;
        bool got_from_cache = false;
        if (cache_unit_ == CacheUnit::ChannelGroupFrames) {
            if (auto* ghit = get_cache(grp_key)) {
                ++cache_hits_;
                if (out_summary) {
                    ++out_summary->cache_hits;
                }
                raw_group_bytes = ghit->raw_bytes;
                got_from_cache = true;
            }
        }

        const uint8_t g_ch_cnt = static_cast<uint8_t>(std::popcount(gd.phys_channel_mask));
        if (!got_from_cache) {
            if (cache_unit_ != CacheUnit::None && !using_comp_cache) {
                ++cache_misses_;
                if (out_summary) {
                    ++out_summary->cache_misses;
                }
            }
            std::vector<uint8_t> g_stored(gd.stored_bytes);
            if (!g_stored.empty()) {
                if (using_comp_cache) {
                    if (mem_pay_cursor + g_stored.size() >
                        mem_chunk_blob.size()) {
                        return false;
                    }
                    std::memcpy(g_stored.data(), mem_chunk_blob.data() + mem_pay_cursor, g_stored.size());
                } else {
                    impl_->file.clear();
                    impl_->file.seekg(static_cast<std::streamoff>(pay_cursor), std::ios::beg);
                    impl_->file.read(reinterpret_cast<char*>(g_stored.data()), g_stored.size());
                    if (!impl_->file) {
                        return false;
                    }
                    bytes_read += g_stored.size();
                }
            }

            if (gd.flags & V2Group_UncompressedFallback) {
                if (g_stored.size() != gd.raw_bytes) {
                    return false;
                }
                raw_group_bytes = std::move(g_stored);
            } else if (codec_id == CodecId::Flac) {
                if (!is_raw) {
                    return false;
                }
                std::vector<uint16_t> dec16;
                if (!impl_->codec.decompress_flac_raw16(g_stored, g_ch_cnt, ch.total_samples_per_ch, dec16)) {
                    return false;
                }
                dec_bytes += gd.raw_bytes;
                raw_group_bytes.resize(gd.raw_bytes);
                std::memcpy(raw_group_bytes.data(), dec16.data(), gd.raw_bytes);
            } else {
                const size_t flt_sz = is_raw
                    ? raw_filtered_byte_size(rf, static_cast<size_t>(g_ch_cnt) * ch.total_samples_per_ch)
                    : float_filtered_byte_size(ff, static_cast<size_t>(g_ch_cnt) * ch.total_samples_per_ch);
                std::vector<uint8_t> flt;
                if (!impl_->codec.decompress(codec_id, g_stored, flt_sz, flt)) {
                    return false;
                }
                dec_bytes += flt.size();
                if (is_raw) {
                    std::vector<uint16_t> out16;
                    if (!decode_raw16_planar(rf, flt, g_ch_cnt, ch.total_samples_per_ch, out16, impl_->scratch_u16)) {
                        return false;
                    }
                    raw_group_bytes.resize(gd.raw_bytes);
                    std::memcpy(raw_group_bytes.data(), out16.data(), gd.raw_bytes);
                } else {
                    std::vector<uint32_t> out32;
                    if (!decode_float32_planar(ff, flt, g_ch_cnt, ch.total_samples_per_ch, out32, impl_->scratch_u32)) {
                        return false;
                    }
                    raw_group_bytes.resize(gd.raw_bytes);
                    std::memcpy(raw_group_bytes.data(), out32.data(), gd.raw_bytes);
                }
            }

            if (recording::Crc32::calculate(raw_group_bytes) != gd.group_crc32) {
                return false;
            }

            if (cache_unit_ == CacheUnit::ChannelGroupFrames) {
                CachedBlob cb;
                cb.key = grp_key;
                cb.raw_bytes = raw_group_bytes;
                put_cache(grp_key, std::move(cb));
            }
        }

        // Unpack group channels into per-physical-channel buffers
        const size_t ch_plane_bytes = static_cast<size_t>(ch.total_samples_per_ch) * sample_sz;
        size_t local_c = 0;
        for (uint8_t phys_c = 0; phys_c < recording::CAPTURE_CHANNEL_SLOTS; ++phys_c) {
            if (!(gd.phys_channel_mask & (1U << phys_c))) {
                continue;
            }
            if (is_raw) {
                phys_u16[phys_c].resize(ch.total_samples_per_ch);
                std::memcpy(phys_u16[phys_c].data(), raw_group_bytes.data() + local_c * ch_plane_bytes, ch_plane_bytes);
            } else {
                phys_u32[phys_c].resize(ch.total_samples_per_ch);
                std::memcpy(phys_u32[phys_c].data(), raw_group_bytes.data() + local_c * ch_plane_bytes, ch_plane_bytes);
            }
            ++local_c;
        }
        verified_mask |= gd.phys_channel_mask;
        pay_cursor += gd.stored_bytes;
        mem_pay_cursor += gd.stored_bytes;
    }

    // Reconstruct batches for requested channels
    out_batches.reserve(metas.size());
    const bool extended = recording::has_extended_capture_header(lsrec_header_.fixed.version);
    const double rate = (extended && (lsrec_header_.fixed.reserved_flags & recording::HAS_CHANNEL_RATE))
        ? lsrec_header_.fixed.channel_rate_hz : lsrec_header_.fixed.sample_rate_hz;

    size_t sample_cursor = 0;
    size_t trail_cursor = 0;
    for (auto &bm : metas) {
        core::SampleBatch batch{};
        batch.sequence_id = bm.seq_id;
        batch.host_timestamp_ns = bm.timestamp_ns;
        batch.timestamp_seconds = static_cast<double>(bm.timestamp_ns) / NANOSECONDS_PER_SECOND;
        batch.source = core::SignalSource::RecordingReplay;
        batch.sample_rate_hz = rate;
        batch.time_quality = lsrec_header_.fixed.version >= recording::CAPTURE_FORMAT_VERSION_3
            ? recording::decode_block_time_quality(bm.flags) : core::TimeQuality::InterpolatedOrInferred;
        batch.has_discontinuity = (bm.flags & recording::Flag_GapDetected) != 0;

        for (uint8_t phys_c = 0; phys_c < recording::CAPTURE_CHANNEL_SLOTS; ++phys_c) {
            if (!(req_mask & (1U << phys_c))) {
                continue;
            }
            if (is_raw) {
                batch.raw_channels[phys_c].assign(
                    phys_u16[phys_c].data() + sample_cursor,
                    phys_u16[phys_c].data() + sample_cursor + bm.points_per_channel);
                if (lsrec_header_.transforms) {
                    batch.transforms[phys_c] = lsrec_header_.transforms->channels[phys_c].to_transform();
                }
            } else {
                batch.channels[phys_c].resize(bm.points_per_channel);
                std::memcpy(batch.channels[phys_c].data(),
                            phys_u32[phys_c].data() + sample_cursor,
                            bm.points_per_channel * sample_sz);
            }
        }
        if (bm.trailing_adc_words > 0) {
            batch.trailing_adc_words.assign(
                trailing_flat.data() + trail_cursor,
                trailing_flat.data() + trail_cursor + bm.trailing_adc_words);
            batch.physical_scan_width = bm.physical_scan_width;
            trail_cursor += bm.trailing_adc_words;
        }
        sample_cursor += bm.points_per_channel;
        out_batches.push_back(std::move(batch));
    }

    const bool cache_dec_chunk = is_full_file_mask && cache_unit_ == CacheUnit::DecompressedChunk;
    std::vector<uint16_t> trailing_for_cache;
    if (cache_dec_chunk && !trailing_flat.empty()) {
        trailing_for_cache = trailing_flat;
    }

    if (out_metas) {
        *out_metas = metas;
    }
    if (out_trailing_flat) {
        *out_trailing_flat = std::move(trailing_flat);
    }

    if (cache_dec_chunk) {
        ++cache_misses_;
        if (out_summary) {
            ++out_summary->cache_misses;
        }
        CachedBlob cb;
        cb.key = chunk_dec_key;
        cb.batches = out_batches;
        cb.metas = metas;
        cb.trailing = std::move(trailing_for_cache);
        put_cache(chunk_dec_key, std::move(cb));
    }

    if (out_summary) {
        out_summary->disk_bytes_read += bytes_read;
        out_summary->decompressed_bytes += dec_bytes;
        out_summary->verification.file_preamble_ok = true;
        out_summary->verification.chunk_header_crc_ok = true;
        out_summary->verification.group_table_crc_ok = true;
        out_summary->verification.dir_crc_ok = true;
        out_summary->verification.read_channels_crc_ok = (verified_mask & req_mask) == req_mask;
        out_summary->verification.all_channels_crc_ok = (verified_mask == ch.channel_mask);
        out_summary->verification.requested_mask = req_mask;
        out_summary->verification.verified_mask = verified_mask;
        out_summary->verification.original_lsrec_crc_verified =
            (crc_strat != CrcStrategy::OmitVerifiedReconstruct) || out_summary->verification.all_channels_crc_ok;
    }
    return true;
}

bool ArchEV2Reader::read_sample_window(
    uint64_t start_sample,
    uint64_t sample_count,
    std::vector<core::SampleBatch>& out_batches,
    uint8_t selective_channel_mask,
    ChunkReadSummary* out_summary) {
    out_batches.clear();
    if (out_summary) {
        *out_summary = {};
    }
    if (index_.empty() || sample_count == 0) {
        return false;
    }
    const uint64_t total = total_samples_per_channel();
    if (start_sample >= total || sample_count > total - start_sample) {
        return false;
    }

    const uint64_t win_key = (static_cast<uint64_t>(CacheUnit::SampleWindow) << 56) ^
                             ((start_sample * 11400714819323198485ULL) ^
                              (sample_count * 14029467366897019727ULL) ^ selective_channel_mask);
    if (cache_unit_ == CacheUnit::SampleWindow) {
        if (auto* hit = get_cache(win_key)) {
            ++cache_hits_;
            if (out_summary) {
                ++out_summary->cache_hits;
                out_summary->verification.read_channels_crc_ok = true;
            }
            out_batches = hit->batches;
            return true;
        }
    }

    auto first = seek_chunk_by_sample(start_sample);
    if (!first) {
        return false;
    }

    const uint64_t end_sample = start_sample + sample_count;
    std::vector<core::SampleBatch> tmp;
    std::vector<ArchEV2BlockMeta> tmp_metas;
    std::optional<core::SampleBatch> pending_split;
    uint64_t pending_split_seq = 0;

    for (size_t ci = *first; ci < index_.size(); ++ci) {
        if (index_[ci].first_sample_offset >= end_sample) {
            break;
        }
        ChunkReadSummary sub{};
        const bool has_split = (index_[ci].chunk_flags & V2_HasSplitBlocks) != 0;
        if (!read_chunk_batches(ci, tmp, selective_channel_mask,
                                has_split ? &tmp_metas : nullptr, nullptr, &sub)) {
            return false;
        }
        if (out_summary) {
            out_summary->disk_bytes_read += sub.disk_bytes_read;
            out_summary->decompressed_bytes += sub.decompressed_bytes;
            out_summary->cache_hits += sub.cache_hits;
            out_summary->cache_misses += sub.cache_misses;
            out_summary->verification = sub.verification;
        }
        for (size_t i = 0; i < tmp.size(); ++i) {
            if (!has_split || tmp_metas[i].split_state == BlockSplitState::Whole) {
                if (pending_split) {
                    out_batches.push_back(std::move(*pending_split));
                    pending_split.reset();
                }
                out_batches.push_back(std::move(tmp[i]));
                continue;
            }
            const auto st = tmp_metas[i].split_state;
            if (st == BlockSplitState::SplitStart || !pending_split || pending_split_seq != tmp[i].sequence_id) {
                if (pending_split) {
                    out_batches.push_back(std::move(*pending_split));
                }
                pending_split = std::move(tmp[i]);
                pending_split_seq = pending_split->sequence_id;
            } else {
                for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
                    if (!tmp[i].raw_channels[c].empty()) {
                        pending_split->raw_channels[c].insert(
                            pending_split->raw_channels[c].end(),
                            tmp[i].raw_channels[c].begin(), tmp[i].raw_channels[c].end());
                    }
                    if (!tmp[i].channels[c].empty()) {
                        pending_split->channels[c].insert(
                            pending_split->channels[c].end(),
                            tmp[i].channels[c].begin(), tmp[i].channels[c].end());
                    }
                }
                if (st == BlockSplitState::SplitEnd) {
                    pending_split->trailing_adc_words = std::move(tmp[i].trailing_adc_words);
                    pending_split->physical_scan_width = tmp[i].physical_scan_width;
                    out_batches.push_back(std::move(*pending_split));
                    pending_split.reset();
                }
            }
        }
    }
    if (pending_split) {
        out_batches.push_back(std::move(*pending_split));
    }

    if (cache_unit_ == CacheUnit::SampleWindow && !out_batches.empty()) {
        ++cache_misses_;
        if (out_summary) {
            ++out_summary->cache_misses;
        }
        CachedBlob cb;
        cb.key = win_key;
        cb.batches = out_batches;
        put_cache(win_key, std::move(cb));
    }
    return !out_batches.empty();
}

// ============================================================================
// SplitReassembler and byte sinks
// ============================================================================
bool SplitReassembler::same_block(const ArchEV2BlockMeta& m) const noexcept {
    return m.seq_id == meta_.seq_id && m.timestamp_ns == meta_.timestamp_ns &&
           m.channel_mask == meta_.channel_mask && m.flags == meta_.flags && m.block_crc32 == meta_.block_crc32;
}

// The delivered block was consumed: clears it without counting a loss.
void SplitReassembler::release() {
    if (!ready_) {
        return;
    }
    ready_ = false;
    state_ = State::Idle;
    drop();
}

void SplitReassembler::drop() {
    if (state_ == State::Open) {
        ++dropped_;
    }
    state_ = State::Idle;
    payload_bytes_ = 0;
    for (auto &v : bytes_) {
        v.clear();
    }
    trailing_.clear();
}

bool SplitReassembler::append(const ArchEV2BlockMeta& m, const core::SampleBatch& b) {
    const bool final_slice = m.split_state == BlockSplitState::Whole || m.split_state == BlockSplitState::SplitEnd;
    // Only the last slice carries the block's trailing words.
    if (!final_slice && m.trailing_adc_words != 0) {
        return false;
    }
    if (b.trailing_adc_words.size() != m.trailing_adc_words) {
        return false;
    }
    const auto channels = static_cast<uint64_t>(std::popcount(static_cast<unsigned>(m.channel_mask)));
    const uint64_t slice_bytes = channels * m.points_per_channel * sample_size_ +
                                 uint64_t{m.trailing_adc_words} * sizeof(uint16_t);
    if (slice_bytes > max_payload_bytes_ - payload_bytes_) {
        return false;
    }
    const size_t n = static_cast<size_t>(m.points_per_channel) * sample_size_;
    const bool raw = sample_size_ == sizeof(uint16_t);
    for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
        if (!(m.channel_mask & (1U << c))) {
            continue;
        }
        const size_t available = raw ? b.raw_channels[c].size() * sizeof(uint16_t)
                                     : b.channels[c].size() * sizeof(float);
        if (available != n) {
            return false;
        }
        const auto* ptr = raw ? reinterpret_cast<const uint8_t*>(b.raw_channels[c].data())
                              : reinterpret_cast<const uint8_t*>(b.channels[c].data());
        bytes_[c].insert(bytes_[c].end(), ptr, ptr + n);
    }
    payload_bytes_ += slice_bytes;
    if (final_slice) {
        trailing_.assign(b.trailing_adc_words.begin(), b.trailing_adc_words.end());
        const auto first = std::countr_zero(static_cast<unsigned>(meta_.channel_mask));
        meta_.points_per_channel = static_cast<uint32_t>(meta_.channel_mask ? bytes_[first].size() / sample_size_ : 0);
        meta_.trailing_adc_words = m.trailing_adc_words;
        meta_.physical_scan_width = m.physical_scan_width;
        meta_.split_state = BlockSplitState::Whole;
    }
    return true;
}

bool SplitReassembler::push(const ArchEV2BlockMeta& m, const core::SampleBatch& b) {
    ++fragments_;
    release();
    switch (m.split_state) {
    case BlockSplitState::Whole:
    case BlockSplitState::SplitStart:
        drop();
        orphan_seq_.reset();
        meta_ = m;
        state_ = State::Open;
        if (!append(m, b)) {
            drop();
            orphan_seq_ = m.seq_id;  // Its remaining slices are orphans of a counted block.
            if (m.split_state == BlockSplitState::SplitStart) {
                state_ = State::Orphan;
            }
            return false;
        }
        if (m.split_state == BlockSplitState::Whole) {
            ready_ = true;
        }
        return ready_;
    case BlockSplitState::SplitMid:
    case BlockSplitState::SplitEnd:
        if (state_ == State::Open && same_block(m)) {
            if (!append(m, b)) {
                drop();
                orphan_seq_ = m.seq_id;  // Its remaining slices are orphans of a counted block.
                state_ = m.split_state == BlockSplitState::SplitEnd ? State::Idle : State::Orphan;
                return false;
            }
            if (m.split_state == BlockSplitState::SplitEnd) {
                ready_ = true;
            }
            return ready_;
        }
        break;
    default:
        break;
    }
    // A continuation with no matching open block, or an unknown state: the open
    // block, if any, is incomplete, and so is the one this slice belongs to.
    const bool known_orphan = (state_ == State::Orphan && orphan_seq_ == m.seq_id) ||
                              (state_ == State::Open && meta_.seq_id == m.seq_id);  // Counted by drop().
    drop();
    if (!known_orphan) {
        ++dropped_;
        orphan_seq_ = m.seq_id;
    }
    state_ = m.split_state == BlockSplitState::SplitMid ? State::Orphan : State::Idle;
    return false;
}

void SplitReassembler::interrupt() {
    release();
    // Slices of the dropped block that follow the lost chunk are not a new loss;
    // an orphan run already counted stays one.
    if (state_ == State::Open) {
        const auto seq = meta_.seq_id;
        drop();
        orphan_seq_ = seq;
        state_ = State::Orphan;
    }
}

void SplitReassembler::finish() {
    release();
    drop();
    orphan_seq_.reset();
}

FileByteSink::FileByteSink(const std::filesystem::path& path) : os_(path, std::ios::binary | std::ios::trunc) {}

bool FileByteSink::write(std::span<const uint8_t> bytes) {
    os_.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(os_);
}

bool FileByteSink::finish() {
    os_.flush();
    return static_cast<bool>(os_);
}

ComparingByteSink::ComparingByteSink(const std::filesystem::path& expected)
    : is_(expected, std::ios::binary), buffer_(VERIFY_READ_BUFFER_BYTES) {
    if (!is_) {
        read_error_ = true;
    }
}

bool ComparingByteSink::write(std::span<const uint8_t> bytes) {
    if (mismatch_ || read_error_) {
        return false;
    }
    while (!bytes.empty()) {
        const size_t n = std::min(bytes.size(), buffer_.size());
        is_.read(reinterpret_cast<char*>(buffer_.data()), static_cast<std::streamsize>(n));
        const auto got = static_cast<size_t>(is_.gcount());
        if (is_.bad()) {
            read_error_ = true;
            return false;
        }
        // A short read without an error is the end of the file: it is shorter.
        if (got != n || std::memcmp(buffer_.data(), bytes.data(), n) != 0) {
            mismatch_ = true;
            return false;
        }
        compared_ += n;
        bytes = bytes.subspan(n);
    }
    return true;
}

bool ComparingByteSink::finish() {
    if (mismatch_ || read_error_) {
        return false;
    }
    const auto next = is_.peek();
    if (is_.bad()) {
        read_error_ = true;
        return false;
    }
    if (next != std::ifstream::traits_type::eof()) {
        mismatch_ = true;  // The expected file is longer.
        return false;
    }
    return true;
}

bool ArchEV2Reader::inspect_source_trailer(RecoveryReport& report) const noexcept {
    if (lsrec_trailer_.empty()) {
        return false;
    }
    if (std::ranges::equal(lsrec_trailer_, recording::USB_GAP_TRAILER)) {
        return true;
    }

    recording::CaptureCompletionTrailer trailer{};
    if (lsrec_trailer_.size() != sizeof(trailer)) {
        report.source_trailer_invalid = true;
        return false;
    }
    std::memcpy(&trailer, lsrec_trailer_.data(), sizeof(trailer));
    report.source_trailer_invalid = !recording::is_valid_trailer(trailer);
    report.trailer_totals_mismatch = trailer.total_blocks != report.blocks_recovered ||
                                     trailer.total_samples_per_channel != report.samples_recovered_per_ch;
    return false;
}

bool ArchEV2Reader::recovered_all_blocks(const RecoveryReport& report) const noexcept {
    if (!used_footer_ || report.chunks_lost != 0 || report.blocks_dropped != 0 ||
        report.fragments_read != total_blocks() ||
        report.samples_recovered_per_ch != total_samples_per_channel()) {
        return false;
    }
    if (report.trailer_totals_mismatch) {
        // Require full coverage of the data region before attributing the
        // mismatch to the source. A valid index can allow holes between chunks.
        uint64_t offset = data_start_;
        for (const auto& entry : index_) {
            if (entry.file_offset != offset) {
                return false;
            }
            offset += entry.chunk_total_bytes;
        }
        return offset == data_end_;
    }
    return true;
}

void ArchEV2Reader::classify_recovery(RecoveryReport& report, bool terminal_gap) const noexcept {
    const bool all_blocks_recovered = recovered_all_blocks(report);
    report.gaps_preserved |= all_blocks_recovered && terminal_gap;
    report.original_crcs_verified = report.chunks_lost == 0 && report.blocks_dropped == 0 &&
                                    report.source_crc_mismatches == 0;
    if (!all_blocks_recovered) {
        report.classification = RecoveryClassification::ContainerCorruptedRecovered;
    } else if (report.trailer_totals_mismatch) {
        report.classification = RecoveryClassification::SourceTrailerTotalsMismatchPreserved;
    } else if (report.source_crc_mismatches > 0 || report.source_trailer_invalid) {
        report.classification = RecoveryClassification::SourceCrcMismatchPreserved;
    } else if (report.gaps_preserved || lsrec_trailer_.empty()) {
        report.classification = RecoveryClassification::ValidIncompleteOrGaps;
    } else {
        report.classification = RecoveryClassification::ByteExactComplete;
    }
}

static void record_recovered_block(RecoveryReport& report, std::optional<uint64_t>& expected_sequence,
                                   const ArchEV2BlockMeta& block) {
    if (expected_sequence && block.seq_id != *expected_sequence) {
        report.sequences_continuous = false;
        report.gaps_preserved = true;
    }
    expected_sequence = block.seq_id + 1;
    report.gaps_preserved |= (block.flags & recording::Flag_GapDetected) != 0;
    ++report.blocks_recovered;
    report.samples_recovered_per_ch += block.points_per_channel;
}

bool ArchEV2Reader::audit_integrity(RecoveryReport& out_report) {
    out_report = {};
    if (index_.empty()) {
        return false;
    }

    std::vector<core::SampleBatch> batches;
    std::vector<ArchEV2BlockMeta> metas;
    std::vector<uint8_t> payload_buf;

    const bool is_raw = recording::has_extended_capture_header(lsrec_header_.fixed.version) &&
                        lsrec_header_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);

    size_t chunks_bad = corrupted_chunks_skipped_;
    std::optional<uint64_t> expected_sequence;

    // Stored block CRCs are checked against the payload they cover, so a source
    // that was already damaged is reported instead of passing as verified.
    SplitReassembler blocks(is_raw);

    for (size_t ci = 0; ci < index_.size(); ++ci) {
        ChunkReadSummary sum{};
        ArchEV2ChunkHeader ch{};
        std::vector<ArchEV2GroupDesc> groups;
        std::vector<ArchEV2Envelope> envs;
        if (!load_chunk_disk_header(ci, ch, groups, envs, nullptr) ||
            !read_chunk_batches(ci, batches, ALL_ACTIVE_CHANNELS_MASK, &metas, nullptr, &sum) ||
            !sum.verification.all_channels_crc_ok) {
            ++chunks_bad;
            blocks.interrupt();
            continue;
        }
        const bool crc_stored = static_cast<CrcStrategy>(ch.crc_strategy) != CrcStrategy::OmitVerifiedReconstruct;
        ++out_report.chunks_recovered;
        for (size_t bi = 0; bi < metas.size(); ++bi) {
            if (!blocks.push(metas[bi], batches[bi])) {
                continue;
            }
            const auto& bm = blocks.meta();
            if (crc_stored && source_block_crc32(lsrec_header_, bm, blocks.channel_bytes(), blocks.trailing_words(),
                                                 bm.points_per_channel, payload_buf) != bm.block_crc32) {
                ++out_report.source_crc_mismatches;
            }
            record_recovered_block(out_report, expected_sequence, bm);
        }
    }
    blocks.finish();
    out_report.fragments_read = blocks.fragments();
    out_report.blocks_dropped = blocks.blocks_dropped();
    if (out_report.blocks_dropped > 0) {
        out_report.truncated_incomplete_blocks_dropped = true;
        out_report.sequences_continuous = false;
    }
    out_report.chunks_lost = chunks_bad;
    const bool terminal_gap = inspect_source_trailer(out_report);
    if (out_report.chunks_recovered == 0) {
        return false;
    }
    classify_recovery(out_report, terminal_gap);
    return true;
}

bool ArchEV2Reader::reconstruct_lsrec(
    const std::filesystem::path& output_lsrec,
    RecoveryReport& out_report) {
    out_report = {};
    if (index_.empty()) {
        return false;
    }
    FileByteSink sink(output_lsrec);
    if (!sink.is_open()) {
        return false;
    }
    return reconstruct_lsrec(sink, out_report);
}

bool ArchEV2Reader::reconstruct_lsrec(LsrecByteSink& sink, RecoveryReport& out_report) {
    out_report = {};
    if (index_.empty()) {
        return false;
    }

    const auto write = [&](const void* data, size_t size) {
        return sink.write({static_cast<const uint8_t*>(data), size});
    };
    if (!write(lsrec_header_.raw_header_bytes.data(),
               lsrec_header_.raw_header_bytes.size())) {
        return false;
    }

    const bool is_raw = recording::has_extended_capture_header(lsrec_header_.fixed.version) &&
                        lsrec_header_.fixed.sample_format == static_cast<uint8_t>(recording::SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_sz = is_raw ? sizeof(uint16_t) : sizeof(float);

    std::vector<core::SampleBatch> batches;
    std::vector<ArchEV2BlockMeta> metas;
    std::vector<uint8_t> payload_buf;
    size_t chunks_lost = corrupted_chunks_skipped_;
    SplitReassembler blocks(is_raw);
    std::optional<uint64_t> expected_sequence;

    auto emit_lsrec_block = [&](ArchEV2BlockMeta bm,
                                const std::array<std::vector<uint8_t>, recording::CAPTURE_CHANNEL_SLOTS>& ch_data,
                                std::span<const uint16_t> trailing,
                                bool reconstruct_crc) -> bool {
        const uint32_t pts_total = bm.points_per_channel;
        const uint8_t ch_cnt = std::popcount(bm.channel_mask);
        const size_t ch_bytes = static_cast<size_t>(pts_total) * sample_sz;
        const size_t tw_bytes = trailing.size() * sizeof(uint16_t);
        payload_buf.resize(static_cast<size_t>(ch_cnt) * ch_bytes + tw_bytes);
        uint8_t* dst = payload_buf.data();
        for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
            if (!(bm.channel_mask & (1U << c))) {
                continue;
            }
            if (ch_data[c].size() != ch_bytes) {
                return false;
            }
            std::memcpy(dst, ch_data[c].data(), ch_bytes);
            dst += ch_bytes;
        }
        if (tw_bytes > 0) {
            std::memcpy(dst, trailing.data(), tw_bytes);
        }

        recording::BlockHeader bh{};
        bh.sync_marker = recording::BLOCK_SYNC_MARKER;
        bh.seq_id = bm.seq_id;
        bh.timestamp_ns = bm.timestamp_ns;
        bh.points_per_channel = pts_total;
        bh.payload_bytes = static_cast<uint32_t>(payload_buf.size());
        bh.channel_mask = bm.channel_mask;
        bh.flags = bm.flags;
        bh.trailing_adc_words = static_cast<uint8_t>(trailing.size());
        bh.physical_scan_width = bm.physical_scan_width;
        if (reconstruct_crc) {
            reconstruct_block_crc_if_omitted(lsrec_header_, bm, payload_buf);
        } else if (compute_lsrec_block_crc32(lsrec_header_.fixed.version, bh, payload_buf) != bm.block_crc32) {
            // Written back as stored: the damage came from the source and is not repaired.
            ++out_report.source_crc_mismatches;
        }
        bh.block_crc32 = bm.block_crc32;

        if (!write(&bh, sizeof(bh)) ||
            !write(payload_buf.data(), payload_buf.size())) {
            return false;
        }

        record_recovered_block(out_report, expected_sequence, bm);
        return true;
    };

    for (size_t ci = 0; ci < index_.size(); ++ci) {
        ArchEV2ChunkHeader ch{};
        std::vector<ArchEV2GroupDesc> g;
        std::vector<ArchEV2Envelope> e;
        if (!load_chunk_disk_header(ci, ch, g, e, nullptr) ||
            !read_chunk_batches(ci, batches, ALL_ACTIVE_CHANNELS_MASK, &metas)) {
            ++chunks_lost;
            blocks.interrupt();
            continue;
        }

        const bool omitted_crc = (static_cast<CrcStrategy>(ch.crc_strategy) == CrcStrategy::OmitVerifiedReconstruct);
        for (size_t bi = 0; bi < batches.size(); ++bi) {
            if (!blocks.push(metas[bi], batches[bi])) {
                continue;
            }
            if (!emit_lsrec_block(blocks.meta(), blocks.channel_bytes(),
                                  blocks.trailing_words(), omitted_crc)) {
                return false;
            }
        }
        ++out_report.chunks_recovered;
    }
    blocks.finish();
    out_report.fragments_read = blocks.fragments();
    out_report.blocks_dropped = blocks.blocks_dropped();
    if (out_report.blocks_dropped > 0) {
        out_report.truncated_incomplete_blocks_dropped = true;
        out_report.sequences_continuous = false;
    }

    // A source ending applies to the whole capture. Restore it only when all
    // blocks were recovered, preserving the bytes even if its CRC is invalid.
    out_report.chunks_lost = chunks_lost;
    const bool terminal_gap = inspect_source_trailer(out_report);
    bool written = true;
    if (recovered_all_blocks(out_report) && !lsrec_trailer_.empty()) {
        written = write(lsrec_trailer_.data(), lsrec_trailer_.size());
        out_report.lsrec_trailer_restored = written;
    }
    written = written && sink.finish();

    if (out_report.chunks_recovered == 0 || !written) {
        return false;
    }
    classify_recovery(out_report, terminal_gap);
    return true;
}

bool ArchEV2Reader::get_overview_envelope(
    size_t phys_channel,
    size_t max_bins,
    std::vector<float>& out_min,
    std::vector<float>& out_max) {
    out_min.clear();
    out_max.clear();
    if (!is_open_ || index_.empty() || phys_channel >= recording::CAPTURE_CHANNEL_SLOTS) {
        return false;
    }
    const uint8_t bit = static_cast<uint8_t>(1U << phys_channel);
    if (!(lsrec_header_.fixed.active_channels_mask & bit)) {
        return false;
    }

    const size_t ch_cnt = lsrec_header_.fixed.channel_count;
    size_t ch_slot = 0;
    for (size_t c = 0; c < phys_channel; ++c) {
        if (lsrec_header_.fixed.active_channels_mask & (1U << c)) {
            ++ch_slot;
        }
    }

    std::vector<ArchEV2Envelope> per_chunk_envs;
    if (has_session_envelopes_ && session_envelopes_.size() == index_.size() * ch_cnt) {
        per_chunk_envs.reserve(index_.size());
        for (size_t ci = 0; ci < index_.size(); ++ci) {
            per_chunk_envs.push_back(session_envelopes_[ci * ch_cnt + ch_slot]);
        }
    } else {
        // Compute on-demand reading only the selected channel!
        per_chunk_envs.reserve(index_.size());
        std::vector<core::SampleBatch> batches;
        for (size_t ci = 0; ci < index_.size(); ++ci) {
            if (!read_chunk_batches(ci, batches, bit)) {
                return false;
            }
            float mn = std::numeric_limits<float>::infinity();
            float mx = -std::numeric_limits<float>::infinity();
            for (const auto& b : batches) {
                if (!b.raw_channels[phys_channel].empty()) {
                    for (uint16_t raw_v : b.raw_channels[phys_channel]) {
                        const float v = lsrec_header_.transforms
                            ? b.transforms[phys_channel].raw_to_physical(raw_v) : static_cast<float>(raw_v);
                        if (v < mn) {
                            mn = v;
                        }
                        if (v > mx) {
                            mx = v;
                        }
                    }
                } else {
                    for (float v : b.channels[phys_channel]) {
                        if (!std::isfinite(v)) {
                            continue;
                        }
                        if (v < mn) {
                            mn = v;
                        }
                        if (v > mx) {
                            mx = v;
                        }
                    }
                }
            }
            per_chunk_envs.push_back({mn, mx});
        }
    }

    const size_t bins = max_bins > 0 ? std::min(max_bins, per_chunk_envs.size()) : per_chunk_envs.size();
    const size_t base = per_chunk_envs.size() / bins;
    const size_t rem = per_chunk_envs.size() % bins;
    size_t cur = 0;
    out_min.reserve(bins);
    out_max.reserve(bins);
    for (size_t bin = 0; bin < bins; ++bin) {
        const size_t end = cur + base + (bin < rem ? 1 : 0);
        float mn = std::numeric_limits<float>::infinity();
        float mx = -std::numeric_limits<float>::infinity();
        for (size_t i = cur; i < end; ++i) {
            const float lo_v = per_chunk_envs[i].min_val;
            const float hi_v = per_chunk_envs[i].max_val;
            if (std::isfinite(lo_v) && lo_v < mn) {
                mn = lo_v;
            }
            if (std::isfinite(hi_v) && hi_v > mx) {
                mx = hi_v;
            }
        }
        out_min.push_back(mn <= mx ? mn : std::numeric_limits<float>::quiet_NaN());
        out_max.push_back(mn <= mx ? mx : std::numeric_limits<float>::quiet_NaN());
        cur = end;
    }
    return true;
}

// ============================================================================
// ExperimentalRotatingWriter
// ============================================================================
ExperimentalRotatingWriter::~ExperimentalRotatingWriter() {
    if (is_open_) {
        (void)close(recording::ClosureReason::Interrupted, false, false);
    }
}

std::filesystem::path ExperimentalRotatingWriter::make_segment_path(size_t index) const {
    auto stem = base_path_.stem();
    auto ext = base_path_.extension();
    if (ext.empty()) {
        ext = ".lsrecx";
    }
    std::ostringstream oss;
    oss << "_part" << std::setfill('0') << std::setw(4) << index;
    stem += oss.str();
    stem += ext;
    return base_path_.parent_path() / stem;
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::open(
    const std::filesystem::path& base_path,
    double sample_rate_hz,
    uint8_t channel_mask,
    recording::SampleStorageFormat format,
    double channel_rate_hz,
    recording::RotationPolicy rot_policy,
    ArchEV2Options v2_opts,
    std::optional<recording::CaptureTransformExtension> transforms) {
    if (is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    base_path_ = base_path;
    manifest_path_ = base_path_;
    manifest_path_ += ".manifest.json";
    manifest_published_ = false;
    sample_rate_hz_ = sample_rate_hz;
    channel_rate_hz_ = channel_rate_hz;
    channel_mask_ = channel_mask;
    format_ = format;
    rot_policy_ = rot_policy;
    v2_opts_ = v2_opts;
    v2_opts_.sync_on_close = rot_policy.sync_segments;
    v2_opts_.track_file_crc = true;
    transforms_ = std::move(transforms);

    std::random_device rd;
    for (auto &b : session_uuid_) {
        b = static_cast<uint8_t>(rd());
    }
    constexpr int UUID_VERSION_OFFSET_BYTES = 6;
    constexpr int UUID_VARIANT_OFFSET_BYTES = 8;
    session_uuid_[UUID_VERSION_OFFSET_BYTES] = (session_uuid_[UUID_VERSION_OFFSET_BYTES] & 0x0FU) | 0x40U;
    session_uuid_[UUID_VARIANT_OFFSET_BYTES] = (session_uuid_[UUID_VARIANT_OFFSET_BYTES] & 0x3FU) | 0x80U;

    current_seg_index_ = 0;
    expected_seq_ = 0;
    global_blocks_ = 0;
    global_samples_ = 0;
    max_rotation_ns_ = 0;
    completed_segments_.clear();

    if (auto r = start_segment(0); !r) {
        return r;
    }
    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::start_segment(uint64_t next_seq) {
    ++current_seg_index_;
    current_seg_path_ = make_segment_path(current_seg_index_);
    if (rot_policy_.min_disk_free_bytes > 0) {
        std::error_code ec;
        auto dir = current_seg_path_.has_parent_path() ? current_seg_path_.parent_path() : std::filesystem::path(".");
        const auto sp = std::filesystem::space(dir, ec);
        if (ec || sp.available < rot_policy_.min_disk_free_bytes) {
            return std::unexpected(core::DeviceError::DiskSpaceLow);
        }
    }
    auto res = writer_.open(
        current_seg_path_, sample_rate_hz_, channel_mask_, format_, channel_rate_hz_,
        next_seq, recording::CaptureCreation::Replace, std::nullopt, transforms_,
        recording::CaptureSegmentIdentity{session_uuid_, static_cast<uint32_t>(current_seg_index_)},
        v2_opts_);
    if (!res) {
        return res;
    }
    current_seg_first_seq_ = next_seq;
    current_seg_last_seq_ = next_seq;
    current_seg_blocks_ = 0;
    current_seg_samples_ = 0;
    current_seg_open_ = Clock::now();
    return {};
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::close_current_segment(
    recording::ClosureReason reason,
    bool terminal_gap,
    bool complete) {
    if (!writer_.is_open()) {
        return {};
    }
    if (auto r =
            writer_.finalize(reason, complete && !terminal_gap, terminal_gap);
        !r) {
        return r;
    }
    recording::SegmentRecord rec;
    rec.index = current_seg_index_;
    rec.file_path = current_seg_path_;
    rec.file_name = current_seg_path_.filename().string();
    rec.file_size_bytes = writer_.stats().file_bytes_written;
    rec.file_crc32 = writer_.file_crc32();
    rec.first_sequence = current_seg_first_seq_;
    rec.last_sequence = current_seg_last_seq_;
    rec.total_blocks = current_seg_blocks_;
    rec.total_samples_per_channel = current_seg_samples_;
    rec.closure_reason = reason;
    completed_segments_.push_back(std::move(rec));
    return {};
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::write_batch(
    const core::SampleBatch& batch,
    uint8_t extra_flags) {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    bool rotate = false;
    if (current_seg_blocks_ > 0) {
        if (rot_policy_.max_segment_bytes &&
            writer_.current_file_bytes() >= *rot_policy_.max_segment_bytes) {
            rotate = true;
        } else if (rot_policy_.max_segment_duration) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                Clock::now() - current_seg_open_);
            if (elapsed >= *rot_policy_.max_segment_duration) {
                rotate = true;
            }
        }
    }

    if (rotate) {
        const auto rt0 = Clock::now();
        if (auto r = close_current_segment(recording::ClosureReason::Normal, false, true); !r) {
            is_open_ = false;
            return r;
        }
        if (auto r = write_manifest(recording::ClosureReason::Interrupted, false); !r) {
            is_open_ = false;
            return r;
        }
        if (auto r = start_segment(batch.sequence_id); !r) {
            is_open_ = false;
            return r;
        }
        max_rotation_ns_ = std::max<uint64_t>(max_rotation_ns_, elapsed_ns(rt0));
    }

    if (batch.has_gap_before() || batch.sequence_id != expected_seq_) {
        extra_flags |= recording::Flag_GapDetected;
    }
    if (auto r = writer_.append_batch(batch, extra_flags); !r) {
        return r;
    }

    expected_seq_ = batch.sequence_id + 1;
    current_seg_last_seq_ = batch.sequence_id;
    ++current_seg_blocks_;
    ++global_blocks_;
    for (size_t c = 0; c < recording::CAPTURE_CHANNEL_SLOTS; ++c) {
        if (channel_mask_ & (1U << c)) {
            const size_t n = batch.sample_count(c);
            current_seg_samples_ += n;
            global_samples_ += n;
            break;
        }
    }
    return {};
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::poll_deadline() {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    auto r = writer_.poll_deadline();
    if (!r) {
        return std::unexpected(r.error());
    }
    return {};
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::flush() {
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    return writer_.flush(true);
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::close(
    recording::ClosureReason reason,
    bool terminal_gap,
    bool complete) {
    if (!is_open_) {
        return {};
    }
    auto r = close_current_segment(reason, terminal_gap, complete);
    is_open_ = false;
    if (!r) {
        return r;
    }
    return write_manifest(reason, complete && !terminal_gap);
}

std::expected<void, core::DeviceError> ExperimentalRotatingWriter::write_manifest(
    recording::ClosureReason reason,
    bool final) {
    using namespace json11;
    Json::array segs;
    for (const auto& s : completed_segments_) {
        std::ostringstream hx;
        hx << recording::MANIFEST_CRC32_PREFIX << std::hex << std::setfill('0')
                   << std::setw(recording::MANIFEST_CRC32_HEX_DIGITS) << s.file_crc32;
        Json::object o;
        o["index"] = static_cast<int>(s.index);
        o["file_name"] = s.file_name;
        o["file_path"] = s.file_path.string();
        o["file_size_bytes"] = std::to_string(s.file_size_bytes);
        o["file_crc32"] = hx.str();
        o["first_sequence"] = std::to_string(s.first_sequence);
        o["last_sequence"] = std::to_string(s.last_sequence);
        o["total_blocks"] = std::to_string(s.total_blocks);
        o["total_samples_per_channel"] = std::to_string(s.total_samples_per_channel);
        o["closure_reason"] = std::string(recording::to_string(s.closure_reason));
        segs.push_back(o);
    }
    Json::object root;
    root["manifest_version"] = 2;
    root["container"] = "lsrecx_v2";
    root["session_uuid"] = recording::format_session_uuid(session_uuid_);
    root["total_segments"] = static_cast<int>(completed_segments_.size());
    root["total_blocks"] = std::to_string(global_blocks_);
    root["total_samples_per_channel"] = std::to_string(global_samples_);
    root["final"] = final;
    root["closure_reason"] = std::string(recording::to_string(reason));
    root["segments"] = segs;

    const std::string text = Json(root).dump();
    core::StagedOutput st;
    if (!st.prepare(manifest_path_, true)) {
        return std::unexpected(core::DeviceError::IoError);
    }
#ifdef _WIN32
    FILE* fp = _wfopen(st.file().c_str(), L"wb");
#else
    FILE* fp = std::fopen(st.file().c_str(), "wb");
#endif
    if (!fp) {
        return std::unexpected(core::DeviceError::IoError);
    }
    const bool ok = std::fwrite(text.data(), 1, text.size(), fp) == text.size() &&
                    std::fflush(fp) == 0 &&
                    (!rot_policy_.sync_segments || recording::sync_flushed_file(fp));
    const int rc = std::fclose(fp);
    if (!ok || rc != 0 || !st.publish(manifest_path_, true)) {
        return std::unexpected(core::DeviceError::IoError);
    }
    manifest_published_ = true;
    return {};
}

// ============================================================================
// AsyncPostRotationCompressor (Arch P)
// ============================================================================
AsyncPostRotationCompressor::AsyncPostRotationCompressor(ArchEV2Options opts)
    : opts_(opts), worker_([this] { worker_loop(); }) {}

AsyncPostRotationCompressor::~AsyncPostRotationCompressor() {
    (void)wait_finish();
}

void AsyncPostRotationCompressor::submit_closed_segment(
    const std::filesystem::path& lsrec_path,
    const std::filesystem::path& target_lsrecx_path) {
    std::scoped_lock lock(mu_);
    queue_.push_back({lsrec_path, target_lsrecx_path});
    ++stats_.segments_submitted;
    cv_.notify_one();
}

PostRotationStats AsyncPostRotationCompressor::wait_finish() {
    {
        std::scoped_lock lock(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::scoped_lock lock(mu_);
    return stats_;
}

void AsyncPostRotationCompressor::worker_loop() {
    const auto t0 = Clock::now();
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mu_);
            cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (queue_.empty() && stop_) {
                break;
            }
            job = std::move(queue_.front());
            queue_.erase(queue_.begin());
        }

        PostRotationResult result;
        result.source = job.src;
        result.target = job.dst;
        // The production audit classifies the source on its own terms: a lossless
        // copy of a damaged or interrupted recording is still damaged or interrupted.
        {
            recording::CaptureReader source;
            if (source.open(job.src)) {
                result.source_status = source.audit_integrity().status;
            }
        }
        const auto record = [&](auto &&update) {
            std::scoped_lock lock(mu_);
            using S = recording::CaptureIntegrityStatus;
            if (result.source_status == S::Complete) {
                ++stats_.sources_complete;
            } else if (result.source_status == S::InterruptedRecoverable ||
                       result.source_status == S::RecordedGaps) {
                ++stats_.sources_incomplete;
            } else {
                ++stats_.sources_damaged;
            }
            update();
            stats_.results.push_back(result);
        };

        core::StagedOutput staged;
        // Never replace: an existing target may be the only verified copy of an
        // earlier conversion, or another session's file.
        std::error_code exists_error;
        if (std::filesystem::exists(job.dst, exists_error) || exists_error) {
            record([&] {
                ++stats_.destination_exists;
                ++stats_.failures;
            });
            continue;
        }
        if (!staged.prepare(job.dst, false)) {
            record([&] { ++stats_.failures; });
            continue;
        }
        WriterTimingBreakdown st{};
        const auto c_start = Clock::now();
        bool ok = compress_file_arch_e_v2(job.src, staged.file(), opts_, st);
        bool mismatch = false;
        bool read_error = false;
        if (ok) {
            ArchEV2Reader reader;
            RecoveryReport rep{};
            ok = reader.open(staged.file(), true) && reader.audit_integrity(rep) &&
                 rep.chunks_lost == 0 && rep.blocks_dropped == 0 && rep.original_crcs_verified;
            result.container_ok = ok;
            if (ok) {
                // The internal audit proves the container is self-consistent; only a
                // reconstruction compared with the source proves it holds the same
                // file. It is compared as it is produced, with no second copy on disk.
                ComparingByteSink compare(job.src);
                RecoveryReport rebuild_rep{};
                ok = reader.reconstruct_lsrec(compare, rebuild_rep);
                mismatch = compare.mismatch();
                read_error = compare.read_error();
                result.lossless = ok;
            }
        }
        // Release the staged file's read handle before moving it into place.
        if (ok) {
            ok = staged.publish(job.dst, false);
            result.published = ok;
#ifndef _WIN32
            if (ok && opts_.sync_on_close) ok = recording::sync_parent_directory(job.dst);
#endif
            result.durable = ok && opts_.sync_on_close;
        }
        const double worker_sec = std::chrono::duration<double>(Clock::now() - c_start).count();
        record([&] {
            stats_.total_worker_cpu_s += worker_sec;
            if (ok) {
                ++stats_.segments_compressed;
                ++stats_.segments_verified;
                stats_.orig_bytes += st.logical_lsrec_bytes;
                stats_.compressed_bytes += st.file_bytes_written;
            } else {
                ++stats_.failures;
                stats_.reconstruction_mismatches += mismatch;
                stats_.source_read_errors += read_error;
            }
        });
    }
    std::scoped_lock lock(mu_);
    stats_.total_wall_ms = elapsed_ns(t0) / NANOSECONDS_PER_MILLISECOND;
}

} // namespace hantek::experimental
