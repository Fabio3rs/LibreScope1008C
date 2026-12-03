#pragma once

#include "benchmarks/compression/codecs.hpp"
#include "benchmarks/compression/lsrec_corpus.hpp"
#include "benchmarks/compression/reversible_filters.hpp"
#include "hantek/recording/capture_format.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace hantek::experimental {

inline constexpr size_t kMaxSafeFrameBytes = 64ULL * 1024 * 1024;
inline constexpr size_t kMaxSafeIndexEntries = 2'000'000;

struct ContainerBuildStats {
    uint64_t original_bytes{0};
    uint64_t compressed_bytes{0};
    uint64_t metadata_bytes{0};
    uint64_t chunk_count{0};
    uint64_t block_count{0};
    uint64_t uncompressed_fallback_chunks{0};
    double build_wall_ms{0.0};
    double index_build_ms{0.0};
};

// ============================================================================
// Architecture B: Continuous Zstd Stream
// ============================================================================
[[nodiscard]] bool compress_file_arch_b(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_zst,
    int level,
    int threads,
    bool checksum,
    ContainerBuildStats& stats);

[[nodiscard]] bool decompress_file_arch_b(
    const std::filesystem::path& input_zst,
    const std::filesystem::path& output_lsrec);

// ============================================================================
// Architecture C: Zstd Seekable Format (RFC 8878 + Seek Table 0x184D2A5E)
// ============================================================================
struct SeekableFrameEntry {
    uint64_t compressed_offset{0};
    uint32_t compressed_size{0};
    uint64_t decompressed_offset{0};
    uint32_t decompressed_size{0};
};

struct SeekableLsrecBlockMap {
    uint64_t seq_id{0};
    uint64_t timestamp_ns{0};
    uint64_t global_sample_offset{0};
    uint32_t points_per_channel{0};
    uint64_t uncompressed_offset{0};
    uint32_t total_block_bytes{0};
    uint32_t frame_index{0};
};

[[nodiscard]] bool compress_file_arch_c(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_zst,
    int level,
    size_t target_chunk_bytes,
    bool zstd_checksum,
    ContainerBuildStats& stats,
    size_t* out_seek_table_bytes = nullptr);

class ArchCReader {
public:
    ArchCReader();
    ~ArchCReader();

    [[nodiscard]] bool open(const std::filesystem::path& path, bool allow_scan_fallback = true);
    void close();

    [[nodiscard]] bool used_seek_table() const noexcept { return used_seek_table_; }
    [[nodiscard]] size_t seek_table_bytes() const noexcept { return seek_table_bytes_; }
    [[nodiscard]] size_t frame_count() const noexcept { return frames_.size(); }
    [[nodiscard]] uint64_t total_decompressed_bytes() const noexcept;
    [[nodiscard]] size_t index_memory_bytes() const noexcept;
    [[nodiscard]] const std::vector<SeekableFrameEntry>& frames() const noexcept { return frames_; }
    [[nodiscard]] const std::vector<SeekableLsrecBlockMap>& lsrec_map() const noexcept { return lsrec_map_; }

    // Builds two-level LSREC block->frame index (requires reading/parsing LSREC headers inside frames).
    [[nodiscard]] bool build_lsrec_block_index();

    // Reads arbitrary byte range [offset, offset + length) across 1+ frames.
    [[nodiscard]] bool read_range(
        uint64_t offset,
        size_t length,
        std::vector<uint8_t>& out,
        uint64_t* out_compressed_bytes_read = nullptr,
        uint64_t* out_decompressed_bytes = nullptr);

    // Seeks by LSREC sample index (requires build_lsrec_block_index()) and reads window bytes.
    [[nodiscard]] bool read_sample_window_blocks(
        uint64_t start_sample,
        uint64_t sample_count,
        std::vector<core::SampleBatch>& out_batches,
        uint64_t* out_compressed_bytes_read = nullptr,
        uint64_t* out_decompressed_bytes = nullptr);

    [[nodiscard]] bool decompress_all_to_file(const std::filesystem::path& output_lsrec, uint64_t* valid_bytes = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool used_seek_table_{false};
    size_t seek_table_bytes_{0};
    std::vector<SeekableFrameEntry> frames_;
    std::vector<SeekableLsrecBlockMap> lsrec_map_;
    RawLsrecHeaderInfo lsrec_header_;
};

// ============================================================================
// Architecture D: Independent Zstd Frames + Skippable Metadata & Checkpoints
// ============================================================================
inline constexpr uint32_t kArchDSessionMagic = 0x184D2A50U;
inline constexpr uint32_t kArchDChunkMagic = 0x184D2A51U;
inline constexpr uint32_t kArchDCheckpointMagic = 0x184D2A52U;

#pragma pack(push, 1)
struct ArchDSessionMeta {
    uint32_t version{1};
    uint32_t lsrec_version{0};
    uint8_t sample_format{0};
    uint8_t channel_mask{0};
    uint8_t channel_count{0};
    uint8_t reserved{0};
    double sample_rate_hz{0.0};
    double channel_rate_hz{0.0};
    uint8_t session_uuid[recording::CAPTURE_SESSION_UUID_BYTES]{};
    uint32_t segment_index{0};
    uint32_t meta_crc32{0};
};
static_assert(sizeof(ArchDSessionMeta) == 52);

struct ArchDChunkMeta {
    uint32_t chunk_index{0};
    uint32_t block_count{0};
    uint64_t first_seq{0};
    uint64_t first_sample_offset{0};
    uint64_t total_samples_per_ch{0};
    uint64_t first_timestamp_ns{0};
    uint64_t last_timestamp_ns{0};
    uint32_t uncompressed_lsrec_bytes{0};
    uint32_t compressed_zstd_bytes{0};
    uint32_t meta_crc32{0};
};
static_assert(sizeof(ArchDChunkMeta) == 60);
#pragma pack(pop)

struct ArchDChunkIndexEntry {
    ArchDChunkMeta meta{};
    uint64_t zstd_frame_offset{0};
};

[[nodiscard]] bool compress_file_arch_d(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_zst,
    int level,
    size_t target_chunk_bytes,
    size_t checkpoint_interval_chunks,
    bool zstd_checksum,
    ContainerBuildStats& stats);

class ArchDReader {
public:
    ArchDReader();
    ~ArchDReader();

    // Opens without decompressing sample frames (only parses skippable metadata + Zstd frame sizes).
    [[nodiscard]] bool open(const std::filesystem::path& path);
    void close();

    [[nodiscard]] const std::optional<ArchDSessionMeta>& session_meta() const noexcept { return session_meta_; }
    [[nodiscard]] const std::vector<ArchDChunkIndexEntry>& chunks() const noexcept { return chunks_; }
    [[nodiscard]] size_t checkpoints_found() const noexcept { return checkpoints_found_; }
    [[nodiscard]] size_t corrupted_chunks_skipped() const noexcept { return corrupted_chunks_skipped_; }
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept;
    [[nodiscard]] size_t index_memory_bytes() const noexcept;

    [[nodiscard]] std::optional<size_t> seek_chunk_by_sample(uint64_t sample_idx) const noexcept;
    [[nodiscard]] std::optional<size_t> seek_chunk_by_timestamp(uint64_t ts_ns) const noexcept;

    [[nodiscard]] bool read_chunk_raw_lsrec(
        size_t chunk_idx,
        std::vector<uint8_t>& out_bytes,
        uint64_t* out_compressed_bytes_read = nullptr);

    [[nodiscard]] bool read_sample_window(
        uint64_t start_sample,
        uint64_t sample_count,
        std::vector<core::SampleBatch>& out_batches,
        uint64_t* out_compressed_bytes_read = nullptr,
        uint64_t* out_decompressed_bytes = nullptr);

    // Recovers intact chunks (even across damaged mid-stream frames) into a clean LSREC file.
    [[nodiscard]] bool recover_to_lsrec(
        const std::filesystem::path& output_lsrec,
        size_t& out_chunks_recovered,
        size_t& out_chunks_lost);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::optional<ArchDSessionMeta> session_meta_;
    std::vector<ArchDChunkIndexEntry> chunks_;
    size_t checkpoints_found_{0};
    size_t corrupted_chunks_skipped_{0};
};

// ============================================================================
// Architecture E: Experimental Native LSREC-Chunk Container (.lsrecx)
// ============================================================================
inline constexpr std::array<uint8_t, 8> kArchEFileMagic{'L', 'S', 'E', 'X', 'P', 'C', '1', '\0'};
inline constexpr std::array<uint8_t, 8> kArchEFooterMagic{'L', 'S', 'E', 'X', 'E', 'N', 'D', '\0'};
inline constexpr uint32_t kArchEChunkSync = 0x4C534348U; // "LSCH"

enum ArchEFlags : uint8_t {
    ArchE_UncompressedFallback = 0x01,
    ArchE_CompressedBlockDir = 0x02,
    ArchE_HasTrailingWords = 0x04,
};

#pragma pack(push, 1)
struct ArchEChunkHeader {
    uint32_t sync_marker{kArchEChunkSync};
    uint32_t chunk_index{0};
    uint8_t codec{0};
    uint8_t raw_filter{0};
    uint8_t float_filter{0};
    uint8_t flags{0};
    uint64_t first_seq{0};
    uint64_t first_sample_offset{0};
    uint64_t first_timestamp_ns{0};
    uint64_t last_timestamp_ns{0};
    uint32_t total_samples_per_ch{0};
    uint32_t block_count{0};
    uint32_t block_dir_raw_bytes{0};
    uint32_t block_dir_stored_bytes{0};
    uint32_t payload_raw_bytes{0};
    uint32_t payload_stored_bytes{0};
    uint32_t payload_crc32{0};
    uint32_t header_crc32{0};
};
static_assert(sizeof(ArchEChunkHeader) == 76);

struct ArchEBlockMeta {
    uint64_t seq_id{0};
    uint64_t timestamp_ns{0};
    uint32_t points_per_channel{0};
    uint8_t channel_mask{0};
    uint8_t flags{0};
    uint8_t trailing_adc_words{0};
    uint8_t physical_scan_width{0};
    uint32_t block_crc32{0};
};
static_assert(sizeof(ArchEBlockMeta) == 28);

struct ArchEFooter {
    std::array<uint8_t, kArchEFooterMagic.size()> magic{kArchEFooterMagic};
    uint32_t version{1};
    uint32_t chunk_count{0};
    uint64_t index_offset{0};
    uint64_t total_blocks{0};
    uint64_t total_samples_per_ch{0};
    uint8_t has_lsrec_trailer{0};
    uint8_t reserved[3]{};
    uint32_t footer_crc32{0};
};
static_assert(sizeof(ArchEFooter) == 48);
#pragma pack(pop)

struct ArchEChunkIndexEntry {
    ArchEChunkHeader header{};
    uint64_t file_offset{0};
};

struct ArchEOptions {
    static constexpr int DEFAULT_TARGET_CHUNK_BYTES = 64 * 1024;

    CodecId codec{CodecId::Zstd};
    int level{1};
    RawFilter raw_filter{RawFilter::Delta1ByteShuffle};
    FloatFilter float_filter{FloatFilter::XorByteShuffle};
    size_t target_chunk_bytes{DEFAULT_TARGET_CHUNK_BYTES};
    bool compress_block_dir{true};
    bool allow_raw_fallback{true};
    bool write_footer{true};
};

[[nodiscard]] bool compress_file_arch_e(
    const std::filesystem::path& input_lsrec,
    const std::filesystem::path& output_lsrecx,
    const ArchEOptions& options,
    ContainerBuildStats& stats);

class ArchEReader {
public:
    ArchEReader();
    ~ArchEReader();

    [[nodiscard]] bool open(const std::filesystem::path& path);
    void close();

    [[nodiscard]] bool used_footer() const noexcept { return used_footer_; }
    [[nodiscard]] const RawLsrecHeaderInfo& lsrec_header() const noexcept { return lsrec_header_; }
    [[nodiscard]] const std::vector<ArchEChunkIndexEntry>& chunks() const noexcept { return chunks_; }
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept;
    [[nodiscard]] uint64_t total_blocks() const noexcept;
    [[nodiscard]] size_t corrupted_chunks_skipped() const noexcept { return corrupted_chunks_skipped_; }
    [[nodiscard]] size_t index_memory_bytes() const noexcept;

    [[nodiscard]] std::optional<size_t> seek_chunk_by_sample(uint64_t sample_idx) const noexcept;
    [[nodiscard]] std::optional<size_t> seek_chunk_by_timestamp(uint64_t ts_ns) const noexcept;

    [[nodiscard]] bool read_chunk_batches(
        size_t chunk_idx,
        std::vector<core::SampleBatch>& out_batches,
        std::vector<ArchEBlockMeta>* out_block_metas = nullptr,
        uint64_t* out_bytes_read = nullptr,
        uint64_t* out_decompressed_bytes = nullptr);

    [[nodiscard]] bool read_sample_window(
        uint64_t start_sample,
        uint64_t sample_count,
        std::vector<core::SampleBatch>& out_batches,
        uint64_t* out_bytes_read = nullptr,
        uint64_t* out_decompressed_bytes = nullptr);

    // Reconstructs a verified LSREC file (all intact chunks; skips damaged chunks on recovery).
    [[nodiscard]] bool reconstruct_lsrec(
        const std::filesystem::path& output_lsrec,
        size_t& out_chunks_recovered,
        size_t& out_chunks_lost);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool used_footer_{false};
    RawLsrecHeaderInfo lsrec_header_;
    std::vector<ArchEChunkIndexEntry> chunks_;
    std::vector<uint8_t> lsrec_trailer_;
    size_t corrupted_chunks_skipped_{0};
};

} // namespace hantek::experimental
