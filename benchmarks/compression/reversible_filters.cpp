#include "benchmarks/compression/reversible_filters.hpp"
#include "hantek/core/samples.hpp"

#include <algorithm>
#include <cstring>

namespace hantek::experimental {

namespace {

constexpr int RAW16_BIT_PLANES = 16;
constexpr int FLOAT32_BIT_PLANES = 32;
constexpr int SAMPLES_PER_PLANE_BYTE = 8;
constexpr int PLANE_BYTE_ROUNDING_SAMPLES = SAMPLES_PER_PLANE_BYTE - 1;
constexpr int PACK12_SAMPLES_PER_PAIR = 2;
constexpr int PACK12_BYTES_PER_PAIR = 3;

constexpr uint16_t zigzag_encode_i32_to_u16(int32_t d) noexcept {
    return static_cast<uint16_t>(d >= 0 ? (d * 2) : ((-d) * 2 - 1));
}

constexpr int32_t zigzag_decode_u16_to_i32(uint16_t z) noexcept {
    return (z & 1U) ? -static_cast<int32_t>((z + 1U) >> 1)
                    : static_cast<int32_t>(z >> 1);
}

void pack12_samples(std::span<const uint16_t> in, std::vector<uint8_t>& out) {
    const size_t n = in.size();
    const size_t out_bytes = (n * PACK12_BYTES_PER_PAIR + 1) / PACK12_SAMPLES_PER_PAIR;
    out.resize(out_bytes);
    size_t i = 0;
    size_t o = 0;
    while (i + 1 < n) {
        const uint16_t a = in[i] & 0x0FFFU;
        const uint16_t b = in[i + 1] & 0x0FFFU;
        out[o] = static_cast<uint8_t>(a & 0xFFU);
        out[o + 1] =
            static_cast<uint8_t>(((a >> 8) & 0x0FU) | ((b & 0x0FU) << 4));
        out[o + 2] = static_cast<uint8_t>((b >> 4) & 0xFFU);
        i += PACK12_SAMPLES_PER_PAIR;
        o += PACK12_BYTES_PER_PAIR;
    }
    if (i < n) {
        const uint16_t a = in[i] & 0x0FFFU;
        out[o] = static_cast<uint8_t>(a & 0xFFU);
        out[o + 1] = static_cast<uint8_t>((a >> 8) & 0x0FU);
    }
}

bool unpack12_samples(std::span<const uint8_t> in, size_t n, std::vector<uint16_t>& out) {
    const size_t expected = (n * PACK12_BYTES_PER_PAIR + 1) / PACK12_SAMPLES_PER_PAIR;
    if (in.size() != expected) {
        return false;
    }
    out.resize(n);
    size_t i = 0;
    size_t o = 0;
    while (o + 1 < n) {
        const uint8_t b0 = in[i];
        const uint8_t b1 = in[i + 1];
        const uint8_t b2 = in[i + 2];
        out[o] = static_cast<uint16_t>(b0 | ((b1 & 0x0FU) << 8));
        out[o + 1] = static_cast<uint16_t>((b1 >> 4) | (static_cast<uint16_t>(b2) << 4));
        i += PACK12_BYTES_PER_PAIR;
        o += PACK12_SAMPLES_PER_PAIR;
    }
    if (o < n) {
        const uint8_t b0 = in[i];
        const uint8_t b1 = in[i + 1];
        if ((b1 & 0xF0U) != 0) {
            return false;
        }
        out[o] = static_cast<uint16_t>(b0 | ((b1 & 0x0FU) << 8));
    }
    return true;
}

void byte_shuffle_u16(std::span<const uint16_t> in, std::vector<uint8_t>& out) {
    const size_t n = in.size();
    out.resize(n * 2);
    uint8_t* lo = out.data();
    uint8_t* hi = out.data() + n;
    for (size_t i = 0; i < n; ++i) {
        const uint16_t v = in[i];
        lo[i] = static_cast<uint8_t>(v & 0xFFU);
        hi[i] = static_cast<uint8_t>(v >> 8);
    }
}

bool byte_unshuffle_u16(std::span<const uint8_t> in, size_t n, std::vector<uint16_t>& out) {
    if (in.size() != n * 2) {
        return false;
    }
    out.resize(n);
    const uint8_t* lo = in.data();
    const uint8_t* hi = in.data() + n;
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<uint16_t>(lo[i] | (static_cast<uint16_t>(hi[i]) << 8));
    }
    return true;
}

void bit_shuffle_u16(std::span<const uint16_t> in, std::vector<uint8_t>& out) {
    const size_t n = in.size();
    const size_t plane_bytes = (n + PLANE_BYTE_ROUNDING_SAMPLES) / SAMPLES_PER_PLANE_BYTE;
    out.assign(RAW16_BIT_PLANES * plane_bytes, 0);
    for (size_t i = 0; i < n; ++i) {
        const uint16_t v = in[i];
        const size_t byte_idx = i / SAMPLES_PER_PLANE_BYTE;
        const uint8_t bit_mask = static_cast<uint8_t>(1U << (i % SAMPLES_PER_PLANE_BYTE));
        for (size_t b = 0; b < RAW16_BIT_PLANES; ++b) {
            if (v & (uint16_t{1} << b)) {
                out[b * plane_bytes + byte_idx] |= bit_mask;
            }
        }
    }
}

bool bit_unshuffle_u16(std::span<const uint8_t> in, size_t n, std::vector<uint16_t>& out) {
    const size_t plane_bytes = (n + PLANE_BYTE_ROUNDING_SAMPLES) / SAMPLES_PER_PLANE_BYTE;
    if (in.size() != RAW16_BIT_PLANES * plane_bytes) {
        return false;
    }
    out.assign(n, 0);
    for (size_t b = 0; b < RAW16_BIT_PLANES; ++b) {
        const uint8_t* plane = in.data() + b * plane_bytes;
        const uint16_t val_bit = static_cast<uint16_t>(1U << b);
        for (size_t i = 0; i < n; ++i) {
            if (plane[i / SAMPLES_PER_PLANE_BYTE] & (1U << (i % SAMPLES_PER_PLANE_BYTE))) {
                out[i] |= val_bit;
            }
        }
    }
    return true;
}

void byte_shuffle_u32(std::span<const uint32_t> in, std::vector<uint8_t>& out) {
    const size_t n = in.size();
    out.resize(n * 4);
    uint8_t* p0 = out.data();
    uint8_t* p1 = p0 + n;
    uint8_t* p2 = p1 + n;
    uint8_t* p3 = p2 + n;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t v = in[i];
        p0[i] = static_cast<uint8_t>(v & 0xFFU);
        p1[i] = static_cast<uint8_t>((v >> 8) & 0xFFU);
        p2[i] = static_cast<uint8_t>((v >> 16) & 0xFFU);
        p3[i] = static_cast<uint8_t>((v >> 24) & 0xFFU);
    }
}

bool byte_unshuffle_u32(std::span<const uint8_t> in, size_t n, std::vector<uint32_t>& out) {
    if (in.size() != n * 4) {
        return false;
    }
    out.resize(n);
    const uint8_t* p0 = in.data();
    const uint8_t* p1 = p0 + n;
    const uint8_t* p2 = p1 + n;
    const uint8_t* p3 = p2 + n;
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<uint32_t>(p0[i]) |
                 (static_cast<uint32_t>(p1[i]) << 8) |
                 (static_cast<uint32_t>(p2[i]) << 16) |
                 (static_cast<uint32_t>(p3[i]) << 24);
    }
    return true;
}

void bit_shuffle_u32(std::span<const uint32_t> in, std::vector<uint8_t>& out) {
    const size_t n = in.size();
    const size_t plane_bytes = (n + PLANE_BYTE_ROUNDING_SAMPLES) / SAMPLES_PER_PLANE_BYTE;
    out.assign(FLOAT32_BIT_PLANES * plane_bytes, 0);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t v = in[i];
        const size_t byte_idx = i / SAMPLES_PER_PLANE_BYTE;
        const uint8_t bit_mask = static_cast<uint8_t>(1U << (i % SAMPLES_PER_PLANE_BYTE));
        for (size_t b = 0; b < FLOAT32_BIT_PLANES; ++b) {
            if (v & (uint32_t{1} << b)) {
                out[b * plane_bytes + byte_idx] |= bit_mask;
            }
        }
    }
}

bool bit_unshuffle_u32(std::span<const uint8_t> in, size_t n, std::vector<uint32_t>& out) {
    const size_t plane_bytes = (n + PLANE_BYTE_ROUNDING_SAMPLES) / SAMPLES_PER_PLANE_BYTE;
    if (in.size() != FLOAT32_BIT_PLANES * plane_bytes) {
        return false;
    }
    out.assign(n, 0);
    for (size_t b = 0; b < FLOAT32_BIT_PLANES; ++b) {
        const uint8_t* plane = in.data() + b * plane_bytes;
        const uint32_t val_bit = uint32_t{1} << b;
        for (size_t i = 0; i < n; ++i) {
            if (plane[i / SAMPLES_PER_PLANE_BYTE] & (1U << (i % SAMPLES_PER_PLANE_BYTE))) {
                out[i] |= val_bit;
            }
        }
    }
    return true;
}

void apply_delta1_zigzag(std::span<const uint16_t> in, size_t ch_count, size_t pts, std::vector<uint16_t>& out) {
    out.resize(in.size());
    for (size_t ch = 0; ch < ch_count; ++ch) {
        const size_t base = ch * pts;
        int32_t prev = 0;
        for (size_t i = 0; i < pts; ++i) {
            const int32_t cur = static_cast<int32_t>(in[base + i]);
            out[base + i] = zigzag_encode_i32_to_u16(cur - prev);
            prev = cur;
        }
    }
}

void undo_delta1_zigzag(std::span<const uint16_t> in, size_t ch_count, size_t pts, std::vector<uint16_t>& out) {
    out.resize(in.size());
    for (size_t ch = 0; ch < ch_count; ++ch) {
        const size_t base = ch * pts;
        int32_t prev = 0;
        for (size_t i = 0; i < pts; ++i) {
            const int32_t cur = prev + zigzag_decode_u16_to_i32(in[base + i]);
            out[base + i] = static_cast<uint16_t>(cur);
            prev = cur;
        }
    }
}

void apply_delta2_zigzag(std::span<const uint16_t> in, size_t ch_count, size_t pts, std::vector<uint16_t>& out) {
    out.resize(in.size());
    for (size_t ch = 0; ch < ch_count; ++ch) {
        const size_t base = ch * pts;
        int32_t p1 = 0;
        int32_t p2 = 0;
        for (size_t i = 0; i < pts; ++i) {
            const int32_t cur = static_cast<int32_t>(in[base + i]);
            const int32_t pred = (i == 0) ? 0 : (i == 1 ? p1 : (2 * p1 - p2));
            out[base + i] = zigzag_encode_i32_to_u16(cur - pred);
            p2 = p1;
            p1 = cur;
        }
    }
}

void undo_delta2_zigzag(std::span<const uint16_t> in, size_t ch_count, size_t pts, std::vector<uint16_t>& out) {
    out.resize(in.size());
    for (size_t ch = 0; ch < ch_count; ++ch) {
        const size_t base = ch * pts;
        int32_t p1 = 0;
        int32_t p2 = 0;
        for (size_t i = 0; i < pts; ++i) {
            const int32_t pred = (i == 0) ? 0 : (i == 1 ? p1 : (2 * p1 - p2));
            const int32_t cur = pred + zigzag_decode_u16_to_i32(in[base + i]);
            out[base + i] = static_cast<uint16_t>(cur);
            p2 = p1;
            p1 = cur;
        }
    }
}

void apply_delta1_mod12(std::span<const uint16_t> in, size_t ch_count, size_t pts, std::vector<uint16_t>& out) {
    out.resize(in.size());
    for (size_t ch = 0; ch < ch_count; ++ch) {
        const size_t base = ch * pts;
        uint16_t prev = 0;
        for (size_t i = 0; i < pts; ++i) {
            const uint16_t cur = in[base + i] & 0x0FFFU;
            const uint16_t diff = static_cast<uint16_t>((cur - prev) & 0x0FFFU);
            const int32_t signed_d = (diff >= 2048U)
                                         ? static_cast<int32_t>(diff) - 4096
                                         : static_cast<int32_t>(diff);
            out[base + i] = zigzag_encode_i32_to_u16(signed_d); // in [0..4095]
            prev = cur;
        }
    }
}

void undo_delta1_mod12(std::span<const uint16_t> in, size_t ch_count, size_t pts, std::vector<uint16_t>& out) {
    out.resize(in.size());
    for (size_t ch = 0; ch < ch_count; ++ch) {
        const size_t base = ch * pts;
        uint16_t prev = 0;
        for (size_t i = 0; i < pts; ++i) {
            const int32_t signed_d = zigzag_decode_u16_to_i32(in[base + i]);
            const uint16_t cur = static_cast<uint16_t>((static_cast<int32_t>(prev) + signed_d) & 0x0FFF);
            out[base + i] = cur;
            prev = cur;
        }
    }
}

} // namespace

bool parse_raw_filter(std::string_view name, RawFilter& out) noexcept {
    if (name == "none") { out = RawFilter::None; return true; }
    if (name == "pack12") { out = RawFilter::Pack12; return true; }
    if (name == "delta1") { out = RawFilter::Delta1ZigZag; return true; }
    if (name == "delta2") { out = RawFilter::Delta2ZigZag; return true; }
    if (name == "shuffle") { out = RawFilter::ByteShuffle; return true; }
    if (name == "bitshuffle") { out = RawFilter::BitShuffle; return true; }
    if (name == "delta1-shuffle") { out = RawFilter::Delta1ByteShuffle; return true; }
    if (name == "delta1-bitshuffle") { out = RawFilter::Delta1BitShuffle; return true; }
    if (name == "delta2-shuffle") { out = RawFilter::Delta2ByteShuffle; return true; }
    if (name == "delta1-pack12") { out = RawFilter::Delta1Mod12Pack12; return true; }
    return false;
}

bool parse_float_filter(std::string_view name, FloatFilter& out) noexcept {
    if (name == "none") { out = FloatFilter::None; return true; }
    if (name == "shuffle") { out = FloatFilter::ByteShuffle; return true; }
    if (name == "bitshuffle") { out = FloatFilter::BitShuffle; return true; }
    if (name == "xor-shuffle") { out = FloatFilter::XorByteShuffle; return true; }
    if (name == "xor-bitshuffle") { out = FloatFilter::XorBitShuffle; return true; }
    return false;
}

size_t raw_filtered_byte_size(RawFilter filter, size_t total_samples) noexcept {
    switch (filter) {
    case RawFilter::Pack12:
    case RawFilter::Delta1Mod12Pack12:
        return (total_samples * 3 + 1) / 2;
    case RawFilter::BitShuffle:
    case RawFilter::Delta1BitShuffle:
        return RAW16_BIT_PLANES * ((total_samples + PLANE_BYTE_ROUNDING_SAMPLES) / SAMPLES_PER_PLANE_BYTE);
    default:
        return total_samples * 2;
    }
}

size_t float_filtered_byte_size(FloatFilter filter, size_t total_samples) noexcept {
    switch (filter) {
    case FloatFilter::BitShuffle:
    case FloatFilter::XorBitShuffle:
        return FLOAT32_BIT_PLANES * ((total_samples + PLANE_BYTE_ROUNDING_SAMPLES) / SAMPLES_PER_PLANE_BYTE);
    default:
        return total_samples * 4;
    }
}

bool encode_raw16_planar(
    RawFilter filter,
    std::span<const uint16_t> planar_samples,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint8_t>& out,
    std::vector<uint16_t>& scratch_u16) {
    if (planar_samples.size() != channel_count * points_per_channel) {
        return false;
    }
    if (filter == RawFilter::Pack12 || filter == RawFilter::Delta1Mod12Pack12) {
        if (std::ranges::any_of(planar_samples, [](uint16_t v) {
                return v > static_cast<unsigned>(core::MAX_RAW_ADC_CODE);
            })) {
            return false;
        }
    }
    switch (filter) {
    case RawFilter::None:
        out.resize(planar_samples.size() * sizeof(uint16_t));
        if (!out.empty()) {
            std::memcpy(out.data(), planar_samples.data(), out.size());
        }
        return true;
    case RawFilter::Pack12:
        pack12_samples(planar_samples, out);
        return true;
    case RawFilter::Delta1ZigZag:
        apply_delta1_zigzag(planar_samples, channel_count, points_per_channel, scratch_u16);
        out.resize(scratch_u16.size() * sizeof(uint16_t));
        if (!out.empty()) {
            std::memcpy(out.data(), scratch_u16.data(), out.size());
        }
        return true;
    case RawFilter::Delta2ZigZag:
        apply_delta2_zigzag(planar_samples, channel_count, points_per_channel, scratch_u16);
        out.resize(scratch_u16.size() * sizeof(uint16_t));
        if (!out.empty()) {
            std::memcpy(out.data(), scratch_u16.data(), out.size());
        }
        return true;
    case RawFilter::ByteShuffle:
        byte_shuffle_u16(planar_samples, out);
        return true;
    case RawFilter::BitShuffle:
        bit_shuffle_u16(planar_samples, out);
        return true;
    case RawFilter::Delta1ByteShuffle:
        apply_delta1_zigzag(planar_samples, channel_count, points_per_channel, scratch_u16);
        byte_shuffle_u16(scratch_u16, out);
        return true;
    case RawFilter::Delta1BitShuffle:
        apply_delta1_zigzag(planar_samples, channel_count, points_per_channel, scratch_u16);
        bit_shuffle_u16(scratch_u16, out);
        return true;
    case RawFilter::Delta2ByteShuffle:
        apply_delta2_zigzag(planar_samples, channel_count, points_per_channel, scratch_u16);
        byte_shuffle_u16(scratch_u16, out);
        return true;
    case RawFilter::Delta1Mod12Pack12:
        apply_delta1_mod12(planar_samples, channel_count, points_per_channel, scratch_u16);
        pack12_samples(scratch_u16, out);
        return true;
    }
    return false;
}

bool decode_raw16_planar(
    RawFilter filter,
    std::span<const uint8_t> encoded,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint16_t>& out_planar,
    std::vector<uint16_t>& scratch_u16) {
    const size_t total = channel_count * points_per_channel;
    switch (filter) {
    case RawFilter::None:
        if (encoded.size() != total * sizeof(uint16_t)) {
            return false;
        }
        out_planar.resize(total);
        if (!encoded.empty()) {
            std::memcpy(out_planar.data(), encoded.data(), encoded.size());
        }
        return true;
    case RawFilter::Pack12:
        return unpack12_samples(encoded, total, out_planar);
    case RawFilter::Delta1ZigZag:
        if (encoded.size() != total * sizeof(uint16_t)) {
            return false;
        }
        scratch_u16.resize(total);
        if (!encoded.empty()) {
            std::memcpy(scratch_u16.data(), encoded.data(), encoded.size());
        }
        undo_delta1_zigzag(scratch_u16, channel_count, points_per_channel, out_planar);
        return true;
    case RawFilter::Delta2ZigZag:
        if (encoded.size() != total * sizeof(uint16_t)) {
            return false;
        }
        scratch_u16.resize(total);
        if (!encoded.empty()) {
            std::memcpy(scratch_u16.data(), encoded.data(), encoded.size());
        }
        undo_delta2_zigzag(scratch_u16, channel_count, points_per_channel, out_planar);
        return true;
    case RawFilter::ByteShuffle:
        return byte_unshuffle_u16(encoded, total, out_planar);
    case RawFilter::BitShuffle:
        return bit_unshuffle_u16(encoded, total, out_planar);
    case RawFilter::Delta1ByteShuffle:
        if (!byte_unshuffle_u16(encoded, total, scratch_u16)) {
            return false;
        }
        undo_delta1_zigzag(scratch_u16, channel_count, points_per_channel, out_planar);
        return true;
    case RawFilter::Delta1BitShuffle:
        if (!bit_unshuffle_u16(encoded, total, scratch_u16)) {
            return false;
        }
        undo_delta1_zigzag(scratch_u16, channel_count, points_per_channel, out_planar);
        return true;
    case RawFilter::Delta2ByteShuffle:
        if (!byte_unshuffle_u16(encoded, total, scratch_u16)) {
            return false;
        }
        undo_delta2_zigzag(scratch_u16, channel_count, points_per_channel, out_planar);
        return true;
    case RawFilter::Delta1Mod12Pack12:
        if (!unpack12_samples(encoded, total, scratch_u16)) {
            return false;
        }
        undo_delta1_mod12(scratch_u16, channel_count, points_per_channel, out_planar);
        return true;
    }
    return false;
}

bool encode_float32_planar(
    FloatFilter filter,
    std::span<const uint32_t> planar_words,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint8_t>& out,
    std::vector<uint32_t>& scratch_u32) {
    if (planar_words.size() != channel_count * points_per_channel) {
        return false;
    }
    switch (filter) {
    case FloatFilter::None:
        out.resize(planar_words.size() * sizeof(uint32_t));
        if (!out.empty()) {
            std::memcpy(out.data(), planar_words.data(), out.size());
        }
        return true;
    case FloatFilter::ByteShuffle:
        byte_shuffle_u32(planar_words, out);
        return true;
    case FloatFilter::BitShuffle:
        bit_shuffle_u32(planar_words, out);
        return true;
    case FloatFilter::XorByteShuffle:
    case FloatFilter::XorBitShuffle: {
        scratch_u32.resize(planar_words.size());
        for (size_t ch = 0; ch < channel_count; ++ch) {
            const size_t base = ch * points_per_channel;
            uint32_t prev = 0;
            for (size_t i = 0; i < points_per_channel; ++i) {
                const uint32_t cur = planar_words[base + i];
                scratch_u32[base + i] = cur ^ prev;
                prev = cur;
            }
        }
        if (filter == FloatFilter::XorByteShuffle) {
            byte_shuffle_u32(scratch_u32, out);
        } else {
            bit_shuffle_u32(scratch_u32, out);
        }
        return true;
    }
    }
    return false;
}

bool decode_float32_planar(
    FloatFilter filter,
    std::span<const uint8_t> encoded,
    size_t channel_count,
    size_t points_per_channel,
    std::vector<uint32_t>& out_planar,
    std::vector<uint32_t>& scratch_u32) {
    const size_t total = channel_count * points_per_channel;
    switch (filter) {
    case FloatFilter::None:
        if (encoded.size() != total * sizeof(uint32_t)) {
            return false;
        }
        out_planar.resize(total);
        if (!encoded.empty()) {
            std::memcpy(out_planar.data(), encoded.data(), encoded.size());
        }
        return true;
    case FloatFilter::ByteShuffle:
        return byte_unshuffle_u32(encoded, total, out_planar);
    case FloatFilter::BitShuffle:
        return bit_unshuffle_u32(encoded, total, out_planar);
    case FloatFilter::XorByteShuffle:
    case FloatFilter::XorBitShuffle: {
        const bool ok = (filter == FloatFilter::XorByteShuffle)
            ? byte_unshuffle_u32(encoded, total, scratch_u32)
            : bit_unshuffle_u32(encoded, total, scratch_u32);
        if (!ok) {
            return false;
        }
        out_planar.resize(total);
        for (size_t ch = 0; ch < channel_count; ++ch) {
            const size_t base = ch * points_per_channel;
            uint32_t prev = 0;
            for (size_t i = 0; i < points_per_channel; ++i) {
                const uint32_t cur = prev ^ scratch_u32[base + i];
                out_planar[base + i] = cur;
                prev = cur;
            }
        }
        return true;
    }
    }
    return false;
}

} // namespace hantek::experimental
