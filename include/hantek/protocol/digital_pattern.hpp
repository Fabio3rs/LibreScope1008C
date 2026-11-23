#pragma once

#include <algorithm>
#include <array>
#include <expected>
#include <span>
#include <vector>

#include "hantek/core/errors.hpp"
#include "hantek/protocol/commands.hpp"

namespace hantek::protocol {

struct DigitalPattern {
    // One bit per track per position. The editor stores 1,440 positions.
    static constexpr size_t editor_position_limit = 1440;
    std::span<const uint8_t> positions;
};

struct DigitalPatternPackets {
    static constexpr size_t positions_per_chunk = 62;
    std::array<uint8_t, 3> length;
    std::vector<std::array<uint8_t, 64>> chunks;
};

[[nodiscard]] inline std::expected<DigitalPatternPackets, core::DeviceError>
encode_digital_pattern(DigitalPattern pattern) {
    const auto count = pattern.positions.size();
    if (count == 0 || count > DigitalPattern::editor_position_limit)
        return std::unexpected(core::DeviceError::InvalidParameter);

    constexpr auto width = DigitalPatternPackets::positions_per_chunk;
    DigitalPatternPackets packets{
        {static_cast<uint8_t>(CommandOpcode::DigitalPatternLength),
         static_cast<uint8_t>(count), static_cast<uint8_t>(count >> 8)}, {}};
    packets.chunks.reserve((count + width - 1) / width);
    for (size_t offset = 0; offset < count; offset += width) {
        std::array<uint8_t, 64> chunk{};
        chunk[0] = static_cast<uint8_t>(CommandOpcode::DigitalPatternChunk);
        chunk[1] = static_cast<uint8_t>(packets.chunks.size() + 1);
        const auto positions = pattern.positions.subspan(offset, std::min(width, count - offset));
        std::ranges::copy(positions, chunk.begin() + 2);
        packets.chunks.push_back(chunk);
    }
    return packets;
}

} // namespace hantek::protocol
