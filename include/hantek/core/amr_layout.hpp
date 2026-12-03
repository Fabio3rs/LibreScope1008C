#pragma once

#include <cstdint>

namespace hantek::core::amr_layout {

inline constexpr uint8_t FLOAT_SIGNATURE[] = {
    'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0
};
inline constexpr uint8_t RAW_SIGNATURE[] = {
    'H', 0, 'T', 0, 'K', 0, '-', 0, 'N', 0, 'E', 0, 'W', 0, '-', 0, 'A', 0, 'M', 0
};
static_assert(sizeof(FLOAT_SIGNATURE) == 20 && sizeof(RAW_SIGNATURE) == 20);
static_assert(sizeof(float) == 4 && sizeof(double) == 8);

inline constexpr int CHANNEL_COUNT_OFFSET_BYTES = sizeof(FLOAT_SIGNATURE);
inline constexpr int SAMPLE_COUNT_OFFSET_BYTES = CHANNEL_COUNT_OFFSET_BYTES + sizeof(uint16_t);
inline constexpr int HEADER_BYTES = SAMPLE_COUNT_OFFSET_BYTES + sizeof(uint32_t);
inline constexpr int SCALE_VALUES_PER_CHANNEL = 2; // Maximum, then minimum.
inline constexpr int SCALE_BYTES_PER_CHANNEL = SCALE_VALUES_PER_CHANNEL * sizeof(double);
inline constexpr int FLOAT_SAMPLE_BYTES = sizeof(float);
inline constexpr int RAW_SAMPLE_BYTES = sizeof(uint16_t);

} // namespace hantek::core::amr_layout
