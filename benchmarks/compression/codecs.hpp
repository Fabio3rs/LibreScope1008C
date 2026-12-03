#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hantek::experimental {

namespace detail {
// Zstd frame identifiers from RFC 8878, distinct from the container metadata tags.
inline constexpr uint32_t ZSTD_FRAME_MAGIC = 0xFD2FB528U;
inline constexpr uint32_t ZSTD_SKIPPABLE_FIRST_MAGIC = 0x184D2A50U;
inline constexpr uint32_t ZSTD_SKIPPABLE_LAST_MAGIC = 0x184D2A5FU;
} // namespace detail

enum class CodecId : uint8_t {
    None = 0,
    Zstd = 1,
    Lz4 = 2,
    Lz4Hc = 3,
    Zlib = 4,
    Flac = 5,
    Lzma2 = 6,
};

[[nodiscard]] constexpr std::string_view to_string(CodecId codec) noexcept {
    switch (codec) {
    case CodecId::None: return "none";
    case CodecId::Zstd: return "zstd";
    case CodecId::Lz4: return "lz4";
    case CodecId::Lz4Hc: return "lz4hc";
    case CodecId::Zlib: return "zlib";
    case CodecId::Flac: return "flac";
    case CodecId::Lzma2: return "lzma2";
    }
    return "unknown";
}

[[nodiscard]] bool parse_codec(std::string_view name, CodecId& out) noexcept;
[[nodiscard]] bool is_codec_available(CodecId codec) noexcept;

struct ZstdInternalBlockStats {
    size_t frames{0};
    size_t skippable_frames{0};
    size_t raw_blocks{0};
    size_t rle_blocks{0};
    size_t compressed_blocks{0};
    size_t reserved_blocks{0};
    size_t raw_block_bytes{0};
    size_t rle_block_bytes{0};
    size_t compressed_block_bytes{0};
};

// Parses RFC 8878 frame & internal block headers (Raw=0, RLE=1, Compressed=2).
[[nodiscard]] bool inspect_zstd_stream_blocks(std::span<const uint8_t> data, ZstdInternalBlockStats& stats);

class CodecContext {
public:
    CodecContext();
    ~CodecContext();

    CodecContext(const CodecContext&) = delete;
    CodecContext& operator=(const CodecContext&) = delete;
    CodecContext(CodecContext&&) noexcept;
    CodecContext& operator=(CodecContext&&) noexcept;

    [[nodiscard]] bool compress(
        CodecId codec,
        int level,
        std::span<const uint8_t> input,
        std::vector<uint8_t>& output,
        int threads = 1,
        bool zstd_checksum = false);

    [[nodiscard]] bool decompress(
        CodecId codec,
        std::span<const uint8_t> input,
        size_t expected_raw_size,
        std::vector<uint8_t>& output);

    // Dictionary helpers for Zstd small-block experiments.
    [[nodiscard]] bool set_zstd_dictionary(std::span<const uint8_t> dict_bytes, int level);
    void clear_zstd_dictionary();
    [[nodiscard]] bool compress_zstd_dict(std::span<const uint8_t> input, std::vector<uint8_t>& output);
    [[nodiscard]] bool decompress_zstd_dict(std::span<const uint8_t> input, size_t expected_raw_size, std::vector<uint8_t>& output);

    // FLAC integer audio codec for planar 12-bit Raw16 channels (1..8 channels).
    [[nodiscard]] bool compress_flac_raw16(
        uint8_t channel_count,
        uint32_t sample_rate_hz,
        int level,
        std::span<const uint16_t> planar_samples,
        size_t points_per_channel,
        std::vector<uint8_t>& output);

    [[nodiscard]] bool decompress_flac_raw16(
        std::span<const uint8_t> input,
        uint8_t expected_channels,
        size_t expected_points_per_channel,
        std::vector<uint16_t>& out_planar);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] bool train_zstd_dictionary(
    std::span<const uint8_t> concatenated_samples,
    std::span<const size_t> sample_sizes,
    size_t dict_capacity_bytes,
    std::vector<uint8_t>& out_dict);

// Library version strings for reproducible experiment reporting.
struct CodecVersions {
    std::string zstd;
    std::string lz4;
    std::string zlib;
    std::string lzma;
    std::string flac;
};

[[nodiscard]] CodecVersions query_codec_versions();

} // namespace hantek::experimental
