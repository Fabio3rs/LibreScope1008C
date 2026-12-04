#pragma once

#include "hantek/core/samples.hpp"

namespace hantek::calibration {

struct UsbProfile {
    static constexpr float minimum_zero = 1500;
    static constexpr float maximum_zero = 2600;
    static constexpr float minimum_gain = 0.5F;
    static constexpr float maximum_gain = 2.0F;
    using RangeValues = std::array<float, core::SampleBatch::CHANNEL_SLOTS>;

    std::string device_id;
    std::optional<double> zero_temperature;
    int64_t zero_timestamp{};
    std::array<RangeValues, 3> zero{};
    std::array<RangeValues, 3> gain{};
    std::array<std::array<core::VoltageCurve, core::SampleBatch::CHANNEL_SLOTS>, 3> curves{};

    [[nodiscard]] core::ChannelTransform transform(const core::ChannelConfig& config, uint8_t channel) const {
        const auto range = static_cast<uint8_t>(config.range) - 1U;
        auto effective = core::ChannelTransform::from_config(config);
        effective.cal_zero = zero[range][channel];
        effective.cal_gain = gain[range][channel];
        effective.voltage_curve = curves[range][channel];
        return effective;
    }
};

} // namespace hantek::calibration
