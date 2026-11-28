#pragma once
// The displayed samples of one channel, as the analysis engines receive them.
#include "hantek/core/types.hpp"

#include <vector>

namespace hantek::presentation {

struct ChannelWindow {
    std::vector<float> samples;
    double sample_rate_hz{};
    core::PhysicalUnit unit{core::PhysicalUnit::Volts};
};

} // namespace hantek::presentation
