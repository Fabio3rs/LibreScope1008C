#pragma once

#include "benchmarks/compression/codecs.hpp"
#include "benchmarks/compression/columnar_meta.hpp"
#include "benchmarks/compression/lsrec_corpus.hpp"
#include "benchmarks/compression/reversible_filters.hpp"
#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace hantek::experimental {

inline constexpr std::array<uint8_t, 8> kArchEV2FileMagic{'L', 'S', 'E', 'X', 'P', 'C', '2', '\0'};
inline constexpr std::array<uint8_t, 8> kArchEV2FooterMagic{'L', 'S', 'E', 'X', 'E', 'N', 'D', '2'};
inline constexpr uint32_t kArchEV2ChunkSync = 0x4C534332U; // "LSC2"
inline constexpr size_t kMaxSafeV2FrameBytes = 64ULL * 1024 * 1024;
inline constexpr size_t kMaxSafeV2IndexEntries = 4'000'000;

enum class ChannelGrouping : uint8_t {
    Combined = 0,   // Single compressed frame for all active channels
    PerChannel = 1, // One independent frame per active channel
    Group2 = 2,     // Physical pairs: (0,1), (2,3), (4,5), (6,7)
    Group4 = 3,     // Physical quads: (0..3), (4..7)
};

enum class OversizedPolicy : uint8_t {
    AllowOversizedChunk = 0, // Emit single chunk up to max_chunk_bytes
    SplitLogicalBlock = 1,   // Split single large block across target-sized slices preserving identity & CRC
};

enum class CacheUnit : uint8_t {
    None = 0,
    CompressedChunk = 1,
    DecompressedChunk = 2,
    BlockDirectory = 3,
    ChannelGroupFrames = 4,
    SampleWindow = 5,
};

enum ArchEV2ChunkFlags : uint8_t {
    V2_CompressedBlockDir = 0x01,
    V2_HasTrailingWords = 0x02,
    V2_HasEnvelopes = 0x04,
    V2_HasSplitBlocks = 0x08,
    V2_PreverifiedCrcs = 0x10,
};

enum ArchEV2GroupFlags : uint8_t {
    V2Group_UncompressedFallback = 0x01,
};

enum ArchEV2FooterFlags : uint32_t {
    V2Footer_HasLsrecTrailer = 0x01,
    V2Footer_CompressedIndex = 0x02,
    V2Footer_HasEnvelopes = 0x04,
    V2Footer_IsTerminalGap = 0x08,
};

#pragma pack(push, 1)
struct ArchEV2FilePreamble {
    std::array<uint8_t, kArchEV2FileMagic.size()> magic{kArchEV2FileMagic};
    uint32_t container_version{2};
    uint32_t preamble_flags{0};
    uint32_t lsrec_header_size{0};
    uint32_t preamble_crc32{0};
};
static_assert(sizeof(ArchEV2FilePreamble) == 24);

struct ArchEV2ChunkHeader {
    static constexpr int RESERVED_BYTES = 7;

    uint32_t sync_marker{kArchEV2ChunkSync};
    uint32_t chunk_index{0};
    uint8_t codec{0};
    uint8_t raw_filter{0};
    uint8_t float_filter{0};
    uint8_t dir_layout{0};
    uint8_t crc_strategy{0};
    uint8_t channel_grouping{0};
    uint8_t chunk_flags{0};
    uint8_t group_count{0};
    uint8_t channel_mask{0};
    uint8_t reserved[RESERVED_BYTES]{};
    uint64_t first_seq{0};
    uint64_t last_seq{0};
    uint64_t first_sample_offset{0};
    uint64_t first_timestamp_ns{0};
    uint64_t last_timestamp_ns{0};
    uint32_t total_samples_per_ch{0};
    uint32_t block_count{0};
    uint32_t block_dir_raw_bytes{0};
    uint32_t block_dir_stored_bytes{0};
    uint32_t payload_total_stored_bytes{0};
    uint32_t dir_crc32{0};
    uint32_t group_table_crc32{0};
    uint32_t header_crc32{0};
};
static_assert(sizeof(ArchEV2ChunkHeader) == 96);

struct ArchEV2GroupDesc {
    uint8_t phys_channel_mask{0};
    uint8_t flags{0};
    uint16_t reserved{0};
    uint32_t raw_bytes{0};
    uint32_t stored_bytes{0};
    uint32_t group_crc32{0};
};
static_assert(sizeof(ArchEV2GroupDesc) == 16);

struct ArchEV2Envelope {
    float min_val{0.0F};
    float max_val{0.0F};
};
static_assert(sizeof(ArchEV2Envelope) == 8);

struct ArchEV2IndexEntry {
    uint64_t file_offset{0};
    uint32_t chunk_total_bytes{0};
    uint32_t block_count{0};
    uint64_t first_sample_offset{0};
    uint32_t total_samples_per_ch{0};
    uint8_t channel_mask{0};
    uint8_t chunk_flags{0};
    uint16_t reserved{0};
    uint64_t first_seq{0};
    uint64_t last_seq{0};
    uint64_t first_timestamp_ns{0};
    uint64_t last_timestamp_ns{0};
};
static_assert(sizeof(ArchEV2IndexEntry) == 64);

struct ArchEV2Footer {
    std::array<uint8_t, kArchEV2FooterMagic.size()> magic{kArchEV2FooterMagic};
    uint32_t version{2};
    uint32_t footer_flags{0};
    uint32_t chunk_count{0};
    uint32_t index_crc32{0};
    uint64_t index_offset{0};
    uint32_t index_raw_bytes{0};
    uint32_t index_stored_bytes{0};
    uint64_t total_blocks{0};
    uint64_t total_samples_per_ch{0};
    uint8_t closure_reason{0};
    uint8_t reserved[3]{};
    uint32_t footer_crc32{0};
};
static_assert(sizeof(ArchEV2Footer) == 64);
#pragma pack(pop)

// Clock used by max_chunk_duration.
// HostMonotonic: wall time since the chunk opened (live recording).
// BlockTimestamp: span of block host timestamps in the chunk. Offline conversion
// uses it to reproduce the chunking a live recording with the same deadline produces.
enum class DeadlineClock : uint8_t {
    HostMonotonic = 0,
    BlockTimestamp = 1,
};

struct ArchEV2Options {
    static constexpr int DEFAULT_TARGET_CHUNK_BYTES = 64 * 1024;
    static constexpr int DEFAULT_MAX_CHUNK_BYTES = 8 * 1024 * 1024;
    static constexpr int DEFAULT_STDIO_BUFFER_BYTES = 256 * 1024;

    CodecId codec{CodecId::Zstd};
    int level{1};
    int threads{1};
    RawFilter raw_filter{RawFilter::Delta1ByteShuffle};
    FloatFilter float_filter{FloatFilter::XorByteShuffle};
    DirLayout dir_layout{DirLayout::SoAConstHoisted};
    CrcStrategy crc_strategy{CrcStrategy::KeepInline};
    ChannelGrouping channel_grouping{ChannelGrouping::Combined};
    OversizedPolicy oversized_policy{OversizedPolicy::AllowOversizedChunk};
    size_t target_chunk_bytes{DEFAULT_TARGET_CHUNK_BYTES};
    size_t max_chunk_bytes{DEFAULT_MAX_CHUNK_BYTES};
    size_t max_chunk_samples{0};
    size_t max_chunk_blocks{0};
    std::chrono::milliseconds max_chunk_duration{0};
    DeadlineClock deadline_clock{DeadlineClock::HostMonotonic};
    // flush() also fsyncs once this much time has passed since the last fsync
    // (0 = only on close when sync_on_close). It bounds loss on kernel crash or power loss;
    // max_chunk_duration bounds loss on a process crash.
    std::chrono::milliseconds fsync_interval{0};
    bool compress_block_dir{true};
    bool compress_index{true};
    bool allow_raw_fallback{true};
    bool write_footer{true};
    bool write_envelopes{true};
    bool sync_on_close{true};
    bool track_file_crc{false};
    size_t stdio_buffer_bytes{DEFAULT_STDIO_BUFFER_BYTES};
};

struct WriterTimingBreakdown {
    uint64_t prep_ns{0};
    uint64_t reorganize_ns{0};
    uint64_t dir_encode_ns{0};
    uint64_t filter_ns{0};
    uint64_t compress_ns{0};
    uint64_t fwrite_ns{0};
    uint64_t fflush_ns{0};
    uint64_t fsync_ns{0};
    uint64_t finalize_index_ns{0};

    uint64_t logical_lsrec_bytes{0};
    uint64_t file_bytes_written{0};
    uint64_t metadata_bytes{0};
    uint64_t index_bytes{0};
    uint64_t envelope_bytes{0};
    uint64_t dir_raw_baseline_bytes{0};
    uint64_t dir_encoded_bytes{0};
    uint64_t dir_stored_bytes{0};
    uint64_t chunks_written{0};
    uint64_t blocks_written{0};
    uint64_t split_slices_written{0};
    uint64_t raw_fallback_groups{0};
    uint64_t total_samples_per_ch{0};
    uint64_t peak_pending_bytes{0};
    uint64_t flushed_chunks{0};
    uint64_t deadline_flushes{0};
    uint64_t fsync_count{0};
    uint64_t max_fsync_ns{0};
    uint64_t max_deadline_lag_ns{0}; // HostMonotonic: how late a deadline close happened
    uint64_t max_chunk_span_ns{0};   // Block timestamp span of the widest chunk (loss window)
};

enum class WriterFaultPoint : uint8_t {
    None = 0,
    WriteChunk = 1,
    PartialWriteChunk = 2,
    DiskFullOnWrite = 3,
    FlushError = 4,
    SyncError = 5,
    WriteIndexError = 6,
    WriteFooterError = 7,
    // Leaves out the first SplitStart slice: every chunk stays valid, but the
    // block's remaining slices arrive with no start (a malformed container).
    SkipSplitStartSlice = 8,
};

struct WriterFaultInjection {
    WriterFaultPoint point{WriterFaultPoint::None};
    size_t trigger_after_chunks{0}; // 0 = trigger on first occurrence at that point
};

class ExperimentalChunkWriter {
public:
    ExperimentalChunkWriter();
    ~ExperimentalChunkWriter();

    ExperimentalChunkWriter(const ExperimentalChunkWriter&) = delete;
    ExperimentalChunkWriter& operator=(const ExperimentalChunkWriter&) = delete;

    [[nodiscard]] std::expected<void, core::DeviceError> open(
        const std::filesystem::path& file_path,
        double sample_rate_hz,
        uint8_t channel_mask,
        recording::SampleStorageFormat format,
        double channel_rate_hz = 0.0,
        std::optional<uint64_t> first_sequence = std::nullopt,
        recording::CaptureCreation creation = recording::CaptureCreation::Replace,
        std::optional<recording::ChannelRanges> ranges = std::nullopt,
        std::optional<recording::CaptureTransformExtension> transforms = std::nullopt,
        std::optional<recording::CaptureSegmentIdentity> identity = std::nullopt,
        const ArchEV2Options& options = {});

    [[nodiscard]] std::expected<void, core::DeviceError> open_from_lsrec_header(
        const std::filesystem::path& file_path,
        const RawLsrecHeaderInfo& hdr,
        const ArchEV2Options& options = {},
        bool preverified_input_crcs = true,
        recording::CaptureCreation creation = recording::CaptureCreation::Replace);

    [[nodiscard]] std::expected<void, core::DeviceError> append_batch(
        const core::SampleBatch& batch,
        uint8_t extra_flags = 0);

    [[nodiscard]] std::expected<void, core::DeviceError> append_raw_block(
        const recording::BlockHeader& bh,
        std::span<const uint8_t> payload,
        bool preverified_crc = true);

    // Checks real host monotonic clock deadline even when no new blocks arrive.
    [[nodiscard]] std::expected<bool, core::DeviceError> poll_deadline();

    [[nodiscard]] std::expected<void, core::DeviceError> flush_chunk();
    [[nodiscard]] std::expected<void, core::DeviceError> flush(bool close_open_chunk = false);
    [[nodiscard]] std::expected<void, core::DeviceError> sync();

    [[nodiscard]] std::expected<void, core::DeviceError> finalize(
        recording::ClosureReason reason = recording::ClosureReason::Normal,
        bool write_lsrec_completion_trailer = true,
        bool terminal_usb_gap = false,
        std::span<const uint8_t> preserved_lsrec_trailer = {});

    void abort_unclean() noexcept;
    void set_fault_injection(WriterFaultInjection fault) noexcept { fault_ = fault; }

    [[nodiscard]] bool is_open() const noexcept { return is_open_; }
    [[nodiscard]] uint64_t total_blocks() const noexcept { return stats_.blocks_written; }
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept { return stats_.total_samples_per_ch; }
    [[nodiscard]] uint64_t current_file_bytes() const noexcept { return current_offset_; }
    [[nodiscard]] uint32_t file_crc32() const noexcept { return file_crc32_; }
    [[nodiscard]] size_t pending_blocks() const noexcept { return pending_.size(); }
    [[nodiscard]] size_t pending_bytes() const noexcept { return pending_payload_bytes_; }
    [[nodiscard]] const WriterTimingBreakdown& stats() const noexcept { return stats_; }
    [[nodiscard]] const RawLsrecHeaderInfo& lsrec_header() const noexcept { return hdr_; }

    struct LayerAccounting {
        uint64_t pending_chunk_blocks{0};
        uint64_t pending_chunk_bytes{0};
        uint64_t in_stdio_buffer_bytes{0};  // Written to stdio FILE*, not yet fflush'ed
        uint64_t synced_disk_bytes{0};      // Known synced via fsync
        uint64_t total_written_bytes{0};    // Submitted to FILE* (may still sit in stdio or page cache)
    };
    [[nodiscard]] LayerAccounting layer_accounting() const noexcept;

private:
    struct PendingSlice {
        ArchEV2BlockMeta meta{};
        std::vector<uint8_t> payload; // Sample bytes + trailing words in LSREC channel order
    };

    [[nodiscard]] std::expected<void, core::DeviceError> write_preamble(bool preverified_crcs);
    [[nodiscard]] std::expected<void, core::DeviceError> write_raw_bytes(const void* data, size_t n);
    [[nodiscard]] std::expected<void, core::DeviceError> flush_chunk_internal(bool from_deadline);
    [[nodiscard]] bool monotonic_deadline_expired() const noexcept;
    [[nodiscard]] std::expected<void, core::DeviceError> fsync_now();
    [[nodiscard]] std::expected<void, core::DeviceError> append_slice_internal(
        const ArchEV2BlockMeta& meta,
        std::span<const uint8_t> payload);

    std::FILE* fp_{nullptr};
    std::unique_ptr<char[]> stdio_buf_;
    std::filesystem::path path_;
    ArchEV2Options options_{};
    RawLsrecHeaderInfo hdr_{};
    bool is_open_{false};
    bool preverified_crcs_{true};
    uint64_t expected_seq_{0};
    uint64_t initial_seq_{0};
    uint64_t current_offset_{0};
    uint64_t last_fflush_offset_{0};
    uint64_t last_fsync_offset_{0};
    uint32_t file_crc32_{0};
    uint64_t gaps_count_{0};
    uint64_t overruns_count_{0};

    std::vector<PendingSlice> pending_;
    size_t pending_payload_bytes_{0};
    size_t pending_samples_per_ch_{0};
    uint64_t next_chunk_sample_offset_{0};
    uint64_t total_dir_entries_written_{0};
    std::optional<std::chrono::steady_clock::time_point> chunk_opened_at_;
    uint64_t chunk_first_ts_ns_{0};
    uint64_t chunk_last_ts_ns_{0};
    std::chrono::steady_clock::time_point last_fsync_at_{};

    CodecContext codec_;
    std::vector<uint8_t> scratch_lsrec_payload_;
    std::vector<uint16_t> group_u16_;
    std::vector<uint16_t> scratch_u16_;
    std::vector<uint32_t> group_u32_;
    std::vector<uint32_t> scratch_u32_;
    std::vector<uint8_t> filtered_bytes_;
    std::vector<uint8_t> comp_buf_;
    std::vector<uint8_t> dir_encoded_;
    std::vector<uint8_t> dir_comp_;
    std::vector<uint16_t> dir_trailing_words_;
    std::vector<ArchEV2BlockMeta> dir_metas_;

    std::vector<ArchEV2IndexEntry> index_entries_;
    std::vector<ArchEV2Envelope> session_envelopes_;
    WriterTimingBreakdown stats_{};
    WriterFaultInjection fault_{};
};

// ============================================================================
// Unified Streaming Compression Wrapper via ExperimentalChunkWriter
// ============================================================================
[[nodiscard]] bool compress_file_arch_e_v2(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_lsrecx,
    const ArchEV2Options& options,
    WriterTimingBreakdown& out_stats);

// ============================================================================
// Hardened Reader with Selective Channel Decoding, Envelopes & Cache Units
// ============================================================================
struct ReadVerificationStatus {
    bool file_preamble_ok{false};
    bool chunk_header_crc_ok{false};
    bool group_table_crc_ok{false};
    bool dir_crc_ok{false};
    bool read_channels_crc_ok{false};
    bool all_channels_crc_ok{false};
    bool original_lsrec_crc_verified{false};
    uint8_t requested_mask{0};
    uint8_t verified_mask{0};
};

enum class RecoveryClassification : uint8_t {
    Failed = 0,
    ByteExactComplete = 1,
    ValidIncompleteOrGaps = 2,
    ContainerCorruptedRecovered = 3,
    // The container is intact, but a stored source block CRC or completion
    // trailer is invalid. Reconstruction preserves those bytes.
    SourceCrcMismatchPreserved = 4,
    // The container held all blocks, but the source completion totals were wrong.
    SourceTrailerTotalsMismatchPreserved = 5,
};

struct RecoveryReport {
    RecoveryClassification classification{RecoveryClassification::Failed};
    size_t chunks_recovered{0};
    size_t chunks_lost{0};
    uint64_t blocks_recovered{0};
    uint64_t samples_recovered_per_ch{0};
    bool sequences_continuous{true};
    bool gaps_preserved{false};
    bool truncated_incomplete_blocks_dropped{false};
    bool original_crcs_verified{false}; // Block CRCs only.
    size_t source_crc_mismatches{0};  // stored block CRCs that do not match their payload
    bool source_trailer_invalid{false}; // Source trailer format or CRC is invalid.
    bool lsrec_trailer_restored{false};
    uint64_t fragments_read{0};       // stored slices; blocks_recovered counts logical LSREC blocks
    uint64_t blocks_dropped{0};       // logical blocks abandoned by SplitReassembler
    // LSEND01 totals differ from the rebuilt blocks. The trailer is preserved
    // when the container independently accounts for every recovered block.
    bool trailer_totals_mismatch{false};
};

// Rebuilds logical LSREC blocks from the slices a container stores, for both the
// audit and the reconstruction, so the two cannot disagree on what is a block.
//
//   Whole                       -> block ready
//   SplitStart                  -> open a block (abandons one already open)
//   SplitMid  (same identity)   -> append
//   SplitEnd  (same identity)   -> append, block ready
//
// A Mid/End with no open block, or with another identity (sequence, timestamp,
// mask, flags, stored CRC), a non-final slice with trailing words, an
// unknown state, or a block whose payload would pass max_payload_bytes drops the
// block; interrupt() drops an open block when a chunk is lost. Every drop is
// counted once per logical block, and a dropped block must keep a container from
// being classified as complete.
class SplitReassembler {
public:
    explicit SplitReassembler(bool raw_samples,
                              uint64_t max_payload_bytes = recording::MAX_BLOCK_PAYLOAD_BYTES) noexcept
        : sample_size_(raw_samples ? sizeof(uint16_t) : sizeof(float)), max_payload_bytes_(max_payload_bytes) {}

    // Feeds one stored slice. Returns true when a logical block is ready; it stays
    // readable through meta()/channel_bytes()/trailing_words() until the next push.
    [[nodiscard]] bool push(const ArchEV2BlockMeta& meta, const core::SampleBatch& batch);
    void interrupt();  // A chunk was lost: the open block, if any, cannot be completed.
    void finish();     // End of the container.

    // Header of the ready block, from its first slice; points, trailing words and
    // scan width describe the whole block.
    [[nodiscard]] const ArchEV2BlockMeta& meta() const noexcept { return meta_; }
    [[nodiscard]] const std::array<std::vector<uint8_t>, recording::CAPTURE_CHANNEL_SLOTS>&
    channel_bytes() const noexcept { return bytes_; }
    [[nodiscard]] std::span<const uint16_t> trailing_words() const noexcept { return trailing_; }
    [[nodiscard]] uint64_t blocks_dropped() const noexcept { return dropped_; }
    [[nodiscard]] uint64_t fragments() const noexcept { return fragments_; }

private:
    enum class State : uint8_t { Idle, Open, Orphan };
    void drop();
    void release();
    [[nodiscard]] bool append(const ArchEV2BlockMeta& meta, const core::SampleBatch& batch);
    [[nodiscard]] bool same_block(const ArchEV2BlockMeta& meta) const noexcept;

    size_t sample_size_;
    uint64_t max_payload_bytes_;
    State state_{State::Idle};
    bool ready_{false};
    ArchEV2BlockMeta meta_{};
    std::optional<uint64_t> orphan_seq_;
    uint64_t payload_bytes_{0};
    std::array<std::vector<uint8_t>, recording::CAPTURE_CHANNEL_SLOTS> bytes_;
    std::vector<uint16_t> trailing_;
    uint64_t dropped_{0};
    uint64_t fragments_{0};
};

// Receives a reconstructed LSREC in order. write() returning false stops the
// reconstruction.
class LsrecByteSink {
public:
    virtual ~LsrecByteSink() = default;
    [[nodiscard]] virtual bool write(std::span<const uint8_t> bytes) = 0;
    [[nodiscard]] virtual bool finish() = 0;
};

class FileByteSink final : public LsrecByteSink {
public:
    explicit FileByteSink(const std::filesystem::path& path);
    [[nodiscard]] bool is_open() const { return static_cast<bool>(os_); }
    [[nodiscard]] bool write(std::span<const uint8_t> bytes) override;
    [[nodiscard]] bool finish() override;

private:
    std::ofstream os_;
};

// Compares the reconstruction with a file as it is produced, so a lossless check
// needs no second, uncompressed copy on disk. Memory is one 64 KiB buffer.
class ComparingByteSink final : public LsrecByteSink {
public:
    explicit ComparingByteSink(const std::filesystem::path& expected);
    [[nodiscard]] bool write(std::span<const uint8_t> bytes) override;
    // True only if every byte matched and the expected file ended exactly there.
    [[nodiscard]] bool finish() override;
    [[nodiscard]] bool mismatch() const noexcept { return mismatch_; }      // Bytes or length differ.
    [[nodiscard]] bool read_error() const noexcept { return read_error_; }  // The expected file could not be read.
    [[nodiscard]] uint64_t bytes_compared() const noexcept { return compared_; }

private:
    std::ifstream is_;
    std::vector<uint8_t> buffer_;
    uint64_t compared_{0};
    bool mismatch_{false};
    bool read_error_{false};
};

struct ChunkReadSummary {
    uint64_t disk_bytes_read{0};
    uint64_t decompressed_bytes{0};
    uint64_t cache_hits{0};
    uint64_t cache_misses{0};
    ReadVerificationStatus verification{};
};

class ArchEV2Reader {
public:
    static constexpr uint8_t ALL_ACTIVE_CHANNELS_MASK = 0xFF;

    ArchEV2Reader();
    ~ArchEV2Reader();

    void set_cache_policy(CacheUnit unit, size_t max_bytes) noexcept;
    [[nodiscard]] size_t cache_bytes_used() const noexcept { return cache_used_bytes_; }
    [[nodiscard]] uint64_t cache_hits() const noexcept { return cache_hits_; }
    [[nodiscard]] uint64_t cache_misses() const noexcept { return cache_misses_; }
    void clear_cache() noexcept;

    [[nodiscard]] bool open(const std::filesystem::path& path, bool load_chunk_headers_if_expanded = false);
    void close();

    [[nodiscard]] bool is_open() const noexcept { return is_open_; }
    [[nodiscard]] bool used_footer() const noexcept { return used_footer_; }
    [[nodiscard]] bool used_expanded_index() const noexcept { return used_expanded_index_; }
    [[nodiscard]] bool footer_has_envelopes() const noexcept { return has_session_envelopes_; }
    [[nodiscard]] const RawLsrecHeaderInfo& lsrec_header() const noexcept { return lsrec_header_; }
    [[nodiscard]] const std::vector<ArchEV2IndexEntry>& index_entries() const noexcept { return index_; }
    [[nodiscard]] const std::vector<ArchEV2Envelope>& session_envelopes() const noexcept { return session_envelopes_; }
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept;
    [[nodiscard]] uint64_t total_blocks() const noexcept;
    [[nodiscard]] size_t corrupted_chunks_skipped() const noexcept { return corrupted_chunks_skipped_; }
    [[nodiscard]] size_t index_memory_bytes() const noexcept;
    [[nodiscard]] double open_io_ms() const noexcept { return open_io_ms_; }

    [[nodiscard]] std::optional<size_t> seek_chunk_by_sample(uint64_t sample_idx) const noexcept;
    [[nodiscard]] std::optional<size_t> seek_chunk_by_timestamp(uint64_t ts_ns) const noexcept;

    // Reads batches for a single chunk, all active channels by default.
    [[nodiscard]] bool read_chunk_batches(
        size_t chunk_idx,
        std::vector<core::SampleBatch>& out_batches,
        uint8_t selective_channel_mask = ALL_ACTIVE_CHANNELS_MASK,
        std::vector<ArchEV2BlockMeta>* out_metas = nullptr,
        std::vector<uint16_t>* out_trailing_flat = nullptr,
        ChunkReadSummary* out_summary = nullptr);

    // Reads aligned logical window `[start_sample, start_sample + sample_count)` for selected channels,
    // coalescing split logical blocks transparently and respecting byte-budgeted cache.
    [[nodiscard]] bool read_sample_window(
        uint64_t start_sample,
        uint64_t sample_count,
        std::vector<core::SampleBatch>& out_batches,
        uint8_t selective_channel_mask = ALL_ACTIVE_CHANNELS_MASK,
        ChunkReadSummary* out_summary = nullptr);

    // Full audit (reads & verifies EVERY channel group, block directory, and reconstructed CRC32).
    [[nodiscard]] bool audit_integrity(RecoveryReport& out_report);

    // Reconstructs verified LSREC file preserving gaps, trailing words, and completion semantics.
    [[nodiscard]] bool reconstruct_lsrec(
        const std::filesystem::path& output_lsrec,
        RecoveryReport& out_report);
    [[nodiscard]] bool reconstruct_lsrec(LsrecByteSink& sink, RecoveryReport& out_report);

private:
    // True when the preserved LSREC trailer counts exactly these blocks and samples.
    [[nodiscard]] bool inspect_source_trailer(RecoveryReport& report) const noexcept;
    [[nodiscard]] bool recovered_all_blocks(const RecoveryReport& report) const noexcept;
    void classify_recovery(RecoveryReport& report, bool terminal_gap) const noexcept;

public:

    // Overview envelope extraction (uses O(1) footer session envelopes when present, else computes).
    [[nodiscard]] bool get_overview_envelope(
        size_t phys_channel,
        size_t max_bins,
        std::vector<float>& out_min,
        std::vector<float>& out_max);

private:
    struct CachedBlob {
        uint64_t key{0};
        size_t approx_bytes{0};  // set by put_cache from cached_blob_bytes()
        std::vector<uint8_t> raw_bytes;
        std::vector<ArchEV2BlockMeta> metas;
        std::vector<uint16_t> trailing;
        std::vector<core::SampleBatch> batches;
    };

    [[nodiscard]] bool validate_index_consistency(uint64_t max_data_end) const noexcept;
    [[nodiscard]] bool load_chunk_disk_header(
        size_t chunk_idx,
        ArchEV2ChunkHeader& out_hdr,
        std::vector<ArchEV2GroupDesc>& out_groups,
        std::vector<ArchEV2Envelope>& out_envs,
        uint64_t* out_bytes_read);

    void evict_cache_if_needed(size_t needed_bytes);
    // Counted from the entry itself (capacities, batch structs, nodes), not
    // from each caller's estimate, so the byte budget bounds real heap.
    [[nodiscard]] static size_t cached_blob_bytes(const CachedBlob& blob) noexcept;
    void put_cache(uint64_t key, CachedBlob&& blob);
    CachedBlob* get_cache(uint64_t key);

    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool is_open_{false};
    bool used_footer_{false};
    bool used_expanded_index_{false};
    bool has_session_envelopes_{false};
    bool preverified_crcs_{false};
    double open_io_ms_{0.0};
    uint64_t data_start_{0};
    uint64_t data_end_{0};

    RawLsrecHeaderInfo lsrec_header_{};
    std::vector<ArchEV2IndexEntry> index_;
    std::vector<ArchEV2Envelope> session_envelopes_;
    std::vector<uint8_t> lsrec_trailer_;
    size_t corrupted_chunks_skipped_{0};

    CacheUnit cache_unit_{CacheUnit::None};
    size_t cache_limit_bytes_{0};
    size_t cache_used_bytes_{0};
    uint64_t cache_hits_{0};
    uint64_t cache_misses_{0};
    std::list<CachedBlob> lru_list_;
    std::unordered_map<uint64_t, std::list<CachedBlob>::iterator> lru_map_;
};

// ============================================================================
// Experimental Rotated Session Writer & Post-Rotation Compressor (Arch P)
// ============================================================================
class ExperimentalRotatingWriter {
public:
    ExperimentalRotatingWriter() = default;
    ~ExperimentalRotatingWriter();

    [[nodiscard]] std::expected<void, core::DeviceError> open(
        const std::filesystem::path& base_path,
        double sample_rate_hz,
        uint8_t channel_mask,
        recording::SampleStorageFormat format,
        double channel_rate_hz,
        recording::RotationPolicy rot_policy,
        ArchEV2Options v2_opts,
        std::optional<recording::CaptureTransformExtension> transforms = std::nullopt);

    [[nodiscard]] std::expected<void, core::DeviceError> write_batch(
        const core::SampleBatch& batch,
        uint8_t extra_flags = 0);

    [[nodiscard]] std::expected<void, core::DeviceError> poll_deadline();
    [[nodiscard]] std::expected<void, core::DeviceError> flush();
    [[nodiscard]] std::expected<void, core::DeviceError> close(
        recording::ClosureReason reason = recording::ClosureReason::Normal,
        bool terminal_gap = false,
        bool complete = true);

    [[nodiscard]] const std::vector<recording::SegmentRecord>& segments() const noexcept { return completed_segments_; }
    [[nodiscard]] const std::filesystem::path& manifest_path() const noexcept { return manifest_path_; }
    [[nodiscard]] uint64_t total_blocks() const noexcept { return global_blocks_; }
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept { return global_samples_; }
    [[nodiscard]] uint64_t max_rotation_ns() const noexcept { return max_rotation_ns_; }

private:
    [[nodiscard]] std::filesystem::path make_segment_path(size_t index) const;
    [[nodiscard]] std::expected<void, core::DeviceError> start_segment(uint64_t next_seq);
    [[nodiscard]] std::expected<void, core::DeviceError> close_current_segment(
        recording::ClosureReason reason, bool terminal_gap, bool complete);
    [[nodiscard]] std::expected<void, core::DeviceError> write_manifest(
        recording::ClosureReason reason, bool final);

    std::filesystem::path base_path_;
    std::filesystem::path manifest_path_;
    bool manifest_published_{false};
    double sample_rate_hz_{0.0};
    double channel_rate_hz_{0.0};
    uint8_t channel_mask_{0};
    recording::SampleStorageFormat format_{recording::SampleStorageFormat::RawAdc12_Int16};
    recording::RotationPolicy rot_policy_{};
    ArchEV2Options v2_opts_{};
    std::optional<recording::CaptureTransformExtension> transforms_;
    std::array<uint8_t, recording::CAPTURE_SESSION_UUID_BYTES> session_uuid_{};

    ExperimentalChunkWriter writer_;
    std::filesystem::path current_seg_path_;
    size_t current_seg_index_{0};
    uint64_t current_seg_first_seq_{0};
    uint64_t current_seg_last_seq_{0};
    uint64_t current_seg_blocks_{0};
    uint64_t current_seg_samples_{0};
    std::chrono::steady_clock::time_point current_seg_open_{};
    uint64_t expected_seq_{0};
    uint64_t global_blocks_{0};
    uint64_t global_samples_{0};
    uint64_t max_rotation_ns_{0};
    bool is_open_{false};
    std::vector<recording::SegmentRecord> completed_segments_;
};

// Post-rotation async worker (Arch P): compresses closed .lsrec segments in background.
// Each job: compress to a staged file (synced when sync_on_close), audit it,
// reconstruct the LSREC from it and compare byte for byte with the source, then
// publish without replacing an existing destination and sync the directory.
// Any failed step counts as a failure and publishes nothing. The source segment
// is never removed: nothing here rewrites the session manifest, so deleting it
// would leave the manifest pointing at a missing file.
// One converted segment. The checks answer separate questions: a lossless
// container of a damaged source is still a damaged recording.
struct PostRotationResult {
    std::filesystem::path source;
    std::filesystem::path target;
    std::optional<recording::CaptureIntegrityStatus> source_status;  ///< Production audit; empty if unreadable
    bool container_ok{false};   ///< The container's own audit found no damage or dropped blocks
    bool lossless{false};       ///< Streaming reconstruction matched the source, byte for byte
    bool published{false};      ///< Target published (never over an existing file)
    bool durable{false};        ///< Published and its directory synced (sync_on_close)
};

struct PostRotationStats {
    size_t segments_submitted{0};
    size_t segments_compressed{0};
    size_t segments_verified{0};        ///< Reconstruction identical to the source, byte for byte
    size_t destination_exists{0};       ///< Refused: the target already existed (left untouched)
    size_t reconstruction_mismatches{0};
    size_t source_read_errors{0};       ///< The source could not be read back for the comparison
    size_t sources_complete{0};         ///< Production audit: Complete
    size_t sources_incomplete{0};       ///< InterruptedRecoverable or RecordedGaps: intact, but not a whole session
    size_t sources_damaged{0};          ///< Corrupted, unsupported or unreadable
    size_t failures{0};
    std::vector<PostRotationResult> results;
    uint64_t orig_bytes{0};
    uint64_t compressed_bytes{0};
    double total_worker_cpu_s{0.0};
    double total_wall_ms{0.0};
};

class AsyncPostRotationCompressor {
public:
    explicit AsyncPostRotationCompressor(ArchEV2Options opts);
    ~AsyncPostRotationCompressor();

    void submit_closed_segment(const std::filesystem::path& lsrec_path,
                               const std::filesystem::path& target_lsrecx_path);
    [[nodiscard]] PostRotationStats wait_finish();

private:
    void worker_loop();

    struct Job {
        std::filesystem::path src;
        std::filesystem::path dst;
    };

    ArchEV2Options opts_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<Job> queue_;
    bool stop_{false};
    PostRotationStats stats_{};
    std::thread worker_;
};

} // namespace hantek::experimental
