#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <istream>
#include <span>

namespace hantek::storage {

enum class ScopeDrcError { Truncated, UnsupportedMetadata, InvalidRecord, Cancelled };

struct ScopeDrcWaveform {
    std::uint64_t frame;
    unsigned channel; // 1..8
    unsigned probe_index;
    unsigned vertical_scale_index;
    unsigned timebase_index;
    std::uint32_t sample_offset;
    std::uint32_t sample_count;
    std::span<const std::int16_t> samples; // Valid only during the callback.
};

// Visits waveform chunks in file order, without assigning physical timestamps.
// A caller publishing an output file should stage it until this returns success.
[[nodiscard]] std::expected<std::uint64_t, ScopeDrcError> read_scope_drc(
    std::istream& input, const std::function<bool(const ScopeDrcWaveform&)>& visitor);

} // namespace hantek::storage
