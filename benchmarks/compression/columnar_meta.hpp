#pragma once

#include "hantek/recording/capture_format.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace hantek::experimental {

enum class DirLayout : uint8_t {
    AoS = 0,             // Array of structs (ArchEBlockMeta style, 28/29 B per block)
    SoA = 1,             // Structure of arrays (raw columnar arrays)
    SoAFiltered = 2,     // SoA + Seq delta + TS delta2+zigzag+varint + RLE + byte shuffle
    SoAConstHoisted = 3, // Chunk constant-property hoisting + SoA filters for exceptions
};

enum class CrcStrategy : uint8_t {
    KeepInline = 0,              // Preserve original LSREC block CRC32 in block metadata
    SeparateColumn = 1,          // Store block CRC32 in a separate trailing section (same raw dir, split entropy)
    OmitVerifiedReconstruct = 2, // Omit per-block CRC after pre-verification; reconstruct deterministically on full audit
};

enum class BlockSplitState : uint8_t {
    Whole = 0,
    SplitStart = 1,
    SplitMid = 2,
    SplitEnd = 3,
};

struct ArchEV2BlockMeta {
    uint64_t seq_id{0};
    uint64_t timestamp_ns{0};
    uint32_t points_per_channel{0};
    uint8_t channel_mask{0};
    uint8_t flags{0};
    uint8_t trailing_adc_words{0};
    uint8_t physical_scan_width{0};
    uint32_t block_crc32{0};
    BlockSplitState split_state{BlockSplitState::Whole};

    bool operator==(const ArchEV2BlockMeta&) const = default;
};

struct DirEncodeStats {
    size_t raw_unencoded_bytes{0}; // Comparable original AoS baseline (28 B * N + tail_words * 2)
    size_t encoded_dir_bytes{0};   // Size before general codec (e.g. Zstd)
};

// Encodes block metadata + trailing ADC words using selected layout & CRC strategy.
// Trailing words are stored in `trailing_words_flat` concatenated across blocks.
[[nodiscard]] bool encode_block_directory(
    DirLayout layout,
    CrcStrategy crc_strategy,
    std::span<const ArchEV2BlockMeta> blocks,
    std::span<const uint16_t> trailing_words_flat,
    std::vector<uint8_t>& out_bytes,
    DirEncodeStats* out_stats = nullptr);

// Decodes block metadata + trailing ADC words cleanly with strict bounds checks.
[[nodiscard]] bool decode_block_directory(
    DirLayout layout,
    CrcStrategy crc_strategy,
    std::span<const uint8_t> encoded,
    size_t expected_block_count,
    size_t max_allowed_trailing_words,
    std::vector<ArchEV2BlockMeta>& out_blocks,
    std::vector<uint16_t>& out_trailing_words_flat);

// Deterministically reconstructs an LSREC BlockHeader::block_crc32 from header + payload.
[[nodiscard]] inline uint32_t compute_lsrec_block_crc32(
    uint32_t lsrec_version,
    const recording::BlockHeader& hdr,
    std::span<const uint8_t> payload) noexcept {
    return recording::Crc32::calculate(payload, recording::block_crc_seed(lsrec_version, hdr));
}

} // namespace hantek::experimental
