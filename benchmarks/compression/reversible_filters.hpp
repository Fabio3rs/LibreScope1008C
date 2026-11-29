#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace hantek::experimental {

enum class RawFilter : uint8_t {
    None = 0,
    Pack12 = 1,
    Delta1ZigZag = 2,
    Delta2ZigZag = 3,
    ByteShuffle = 4,
    BitShuffle = 5,
    Delta1ByteShuffle = 6,
    Delta1BitShuffle = 7,
    Delta2ByteShuffle = 8,
    Delta1Mod12Pack12 = 9,
};

enum class FloatFilter : uint8_t {
    None = 0,
    ByteShuffle = 1,
    BitShuffle = 2,
    XorByteShuffle = 3,
    XorBitShuffle = 4,
};

[[nodiscard]] constexpr std::string_view to_string(RawFilter filter) noexcept {
    switch (filter) {
    case RawFilter::None: return "none";
    case RawFilter::Pack12: return "pack12";
    case RawFilter::Delta1ZigZag: return "delta1";
    case RawFilter::Delta2ZigZag: return "delta2";
    case RawFilter::ByteShuffle: return "shuffle";
    case RawFilter::BitShuffle: return "bitshuffle";
    case RawFilter::Delta1ByteShuffle: return "delta1-shuffle";
    case RawFilter::Delta1BitShuffle: return "delta1-bitshuffle";
    case RawFilter::Delta2ByteShuffle: return "delta2-shuffle";
    case RawFilter::Delta1Mod12Pack12: return "delta1-pack12";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(FloatFilter filter) noexcept {
    switch (filter) {
    case FloatFilter::None: return "none";
    case FloatFilter::ByteShuffle: return "shuffle";
    case FloatFilter::BitShuffle: return "bitshuffle";
    case FloatFilter::XorByteShuffle: return "xor-shuffle";
    case FloatFilter::XorBitShuffle: return "xor-bitshuffle";
    }
    return "unknown";
}

[[nodiscard]] bool parse_raw_filter(std::string_view name, RawFilter& out) noexcept;
[[nodiscard]] bool parse_float_filter(std::string_view name, FloatFilter& out) noexcept;

// Planar encoding: `planar_samples` contains `channel_count` contiguous channels,
// each with `points_per_channel` elements. Any `trailing_adc_words` are appended
// verbatim (or packed in Pack12) so exact wire representation is preserved.
[[nodiscard]] bool encode_raw16_planar(
    RawFilter filter,
    std::span<const uint16_t> planar_samples,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint8_t>& out,
    std::vector<uint16_t>& scratch_u16);

[[nodiscard]] bool decode_raw16_planar(
    RawFilter filter,
    std::span<const uint8_t> encoded,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint16_t>& out_planar,
    std::vector<uint16_t>& scratch_u16);

// Encodes IEEE-754 float32 words bit-exactly using uint32_t representations.
[[nodiscard]] bool encode_float32_planar(
    FloatFilter filter,
    std::span<const uint32_t> planar_words,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint8_t>& out,
    std::vector<uint32_t>& scratch_u32);

[[nodiscard]] bool decode_float32_planar(
    FloatFilter filter,
    std::span<const uint8_t> encoded,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint32_t>& out_planar,
    std::vector<uint32_t>& scratch_u32);

// Helpers for byte-stream shuffling (e.g. direct raw byte payloads).
[[nodiscard]] size_t raw_filtered_byte_size(RawFilter filter, size_t total_samples) noexcept;
[[nodiscard]] size_t float_filtered_byte_size(FloatFilter filter, size_t total_samples) noexcept;

} // namespace hantek::experimental
