#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <expected>
#include <limits>
#include <span>
#include <vector>

#include "hantek/core/errors.hpp"
#include "hantek/protocol/commands.hpp"

namespace hantek::protocol {

struct DigitalPattern {
    // One bit per track per position. The editor stores 1,440 positions.
    static constexpr int TRACK_SLOTS = std::numeric_limits<uint8_t>::digits;
    static constexpr size_t editor_position_limit = 1440;
    static constexpr double MAX_EDITOR_POSITION_US = 30'000'000.0;
    std::span<const uint8_t> positions;
};

struct DigitalPatternPackets {
    static constexpr int CHUNK_HEADER_BYTES = 2;
    static constexpr size_t positions_per_chunk = USB_BULK_PACKET_BYTES - CHUNK_HEADER_BYTES;
    std::array<uint8_t, 3> length;
    std::vector<std::array<uint8_t, USB_BULK_PACKET_BYTES>> chunks;
};

inline constexpr int B9_LONG_INTERVAL_MIN_US = 20;
inline constexpr int GENERATOR_TIME_COMMAND_BYTES = 6;

namespace detail {
inline constexpr int THREE_TRACK_MODE = 3;
inline constexpr int FIVE_TRACK_MODE = 5;
inline constexpr double GENERATOR_MICROSECONDS_PER_SECOND = 1'000'000.0;
} // namespace detail

[[nodiscard]] constexpr bool supports_generator_track_count(int tracks) noexcept {
    return tracks == detail::THREE_TRACK_MODE || tracks == detail::FIVE_TRACK_MODE ||
           tracks == DigitalPattern::TRACK_SLOTS;
}

// Reproduce the host-side calculation in dsoSetGeneratorTimeUS. The requested
// time is the DLL argument, not a measurement of the output interval.
[[nodiscard]] inline std::expected<std::array<uint8_t, GENERATOR_TIME_COMMAND_BYTES>, core::DeviceError>
encode_generator_time(double time_us, uint8_t tracks) {
    if (!std::isfinite(time_us) || time_us < 0 || !supports_generator_track_count(tracks)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const bool short_interval = time_us < static_cast<double>(B9_LONG_INTERVAL_MIN_US);
    const double correction = tracks == detail::THREE_TRACK_MODE ? 14.68 :
                              tracks == detail::FIVE_TRACK_MODE ? 22.0 : 32.98;
    const double count = short_interval ? std::max(0.0, 12.0 * time_us - correction) : 24.0 * time_us;
    if (count >=
        static_cast<double>(std::numeric_limits<int32_t>::max()) + 1.0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const auto ticks = static_cast<uint32_t>(count);
    return std::array<uint8_t, GENERATOR_TIME_COMMAND_BYTES>{
        static_cast<uint8_t>(CommandOpcode::SetGeneratorTimeUS),
        static_cast<uint8_t>(short_interval ? 2 : 1),
        static_cast<uint8_t>(ticks), static_cast<uint8_t>(ticks >> 8),
        static_cast<uint8_t>(ticks >> 16), static_cast<uint8_t>(ticks >> 24)};
}

[[nodiscard]] constexpr std::array<uint8_t, 2> encode_generator_slot(uint8_t slot = 0) noexcept {
    return {static_cast<uint8_t>(CommandOpcode::SetGeneratorOut), slot};
}

[[nodiscard]] constexpr std::array<uint8_t, 3> encode_generator_output(uint8_t tracks, bool enable) noexcept {
    return {static_cast<uint8_t>(CommandOpcode::DdsDownload), tracks, static_cast<uint8_t>(enable ? 1 : 0)};
}

[[nodiscard]] constexpr std::array<uint8_t, 2> encode_generator_io_program(bool enable) noexcept {
    return {static_cast<uint8_t>(CommandOpcode::SetIOEnableProgram), static_cast<uint8_t>(enable ? 1 : 0)};
}

[[nodiscard]] constexpr std::array<uint8_t, 1> encode_save_to_device() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::SaveToDevice)};
}

[[nodiscard]] constexpr std::array<uint8_t, 1> encode_generator_readback_query() noexcept {
    return {static_cast<uint8_t>(CommandOpcode::QueryGeneratorPattern)};
}

[[nodiscard]] inline std::expected<DigitalPatternPackets, core::DeviceError>
encode_digital_pattern(DigitalPattern pattern) {
    const auto count = pattern.positions.size();
    if (count == 0 || count > DigitalPattern::editor_position_limit) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    constexpr auto width = DigitalPatternPackets::positions_per_chunk;
    DigitalPatternPackets packets{
        {static_cast<uint8_t>(CommandOpcode::DigitalPatternLength),
         static_cast<uint8_t>(count), static_cast<uint8_t>(count >> 8)}, {}};
    packets.chunks.reserve((count + width - 1) / width);
    for (size_t offset = 0; offset < count; offset += width) {
        std::array<uint8_t, USB_BULK_PACKET_BYTES> chunk{};
        chunk[0] = static_cast<uint8_t>(CommandOpcode::DigitalPatternChunk);
        chunk[1] = static_cast<uint8_t>(packets.chunks.size() + 1);
        const auto positions = pattern.positions.subspan(offset, std::min(width, count - offset));
        std::ranges::copy(positions, chunk.begin() + DigitalPatternPackets::CHUNK_HEADER_BYTES);
        packets.chunks.push_back(chunk);
    }
    return packets;
}

// Nominal editor timing. The period assumes one traversal of the table.
struct DigitalPatternTiming {
    double position_us;
    double pattern_us;
    double position_rate_hz;
    double pattern_rate_hz;
};

[[nodiscard]] inline std::expected<DigitalPatternTiming, core::DeviceError>
calculate_digital_pattern_timing(DigitalPattern pattern, double rpm) {
    const auto positions = pattern.positions.size();
    if (positions == 0 || positions > DigitalPattern::editor_position_limit ||
        !std::isfinite(rpm) || rpm <= 0.0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const double position_us = std::min(DigitalPattern::MAX_EDITOR_POSITION_US, 120'000'000.0 / positions / rpm);
    const double pattern_us = position_us * positions;
    const double position_rate_hz = detail::GENERATOR_MICROSECONDS_PER_SECOND / position_us;
    if (!std::isfinite(position_rate_hz)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    return DigitalPatternTiming{position_us, pattern_us, position_rate_hz,
                                detail::GENERATOR_MICROSECONDS_PER_SECOND / pattern_us};
}

[[nodiscard]] inline std::expected<double, core::DeviceError>
calculate_frequency_from_period(double step_us, size_t positions) noexcept {
    if (!std::isfinite(step_us) || step_us <= 0.0 || positions == 0 ||
        positions > DigitalPattern::editor_position_limit) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const double pattern_period_us = step_us * static_cast<double>(positions);
    return detail::GENERATOR_MICROSECONDS_PER_SECOND / pattern_period_us;
}

[[nodiscard]] inline std::expected<double, core::DeviceError>
calculate_step_us_from_frequency(double frequency_hz, size_t positions) noexcept {
    if (!std::isfinite(frequency_hz) || frequency_hz <= 0.0 || positions == 0 ||
        positions > DigitalPattern::editor_position_limit) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const double pattern_period_us = detail::GENERATOR_MICROSECONDS_PER_SECOND / frequency_hz;
    return pattern_period_us / static_cast<double>(positions);
}

inline constexpr int GENERATOR_READBACK_COUNT_BYTES = 2;
inline constexpr size_t GENERATOR_FIRST_REPLY_POSITIONS = USB_BULK_PACKET_BYTES - GENERATOR_READBACK_COUNT_BYTES;

// The first BA reply carries the count and up to 62 positions. Subsequent
// replies carry up to 64 positions, beginning at byte zero.
[[nodiscard]] inline std::expected<std::vector<uint8_t>, core::DeviceError>
decode_digital_pattern(std::span<const std::array<uint8_t, USB_BULK_PACKET_BYTES>> replies) {
    if (replies.empty()) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }
    const size_t count = replies.front()[0] | (size_t{replies.front()[1]} << 8);
    if (count == 0 || count > DigitalPattern::editor_position_limit) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const size_t first_count = std::min(count, GENERATOR_FIRST_REPLY_POSITIONS);
    const size_t remaining = count - first_count;
    if (replies.size() !=
        1 + (remaining + USB_BULK_PACKET_BYTES - 1) / USB_BULK_PACKET_BYTES) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    std::vector<uint8_t> positions;
    positions.reserve(count);
    const auto first_position = replies.front().begin() + GENERATOR_READBACK_COUNT_BYTES;
    positions.insert(positions.end(), first_position, first_position + first_count);
    for (const auto& reply : replies.subspan(1)) {
        const auto length = std::min(reply.size(), count - positions.size());
        positions.insert(positions.end(), reply.begin(), reply.begin() + length);
    }
    return positions;
}

} // namespace hantek::protocol
