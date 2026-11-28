#include "hantek/presentation/xy_engine.hpp"

namespace hantek::presentation {

bool XyEngine::changed(bool value) {
    if (value) {
        emit configChanged();
        compute();
    }
    return value;
}

bool XyEngine::set_enabled(bool enabled) {
    if (enabled_ == enabled) return false;
    enabled_ = enabled;
    return changed(true);
}
bool XyEngine::set_channel_x(int channel) {
    if (channel_x_ == channel || channel < 0 || channel >= 8) return false;
    channel_x_ = channel;
    return changed(true);
}
bool XyEngine::set_channel_y(int channel) {
    if (channel_y_ == channel || channel < 0 || channel >= 8) return false;
    channel_y_ = channel;
    return changed(true);
}
bool XyEngine::set_deskew_seconds(double seconds) {
    if (deskew_seconds_ == seconds) return false;
    deskew_seconds_ = seconds;
    return changed(true);
}

void XyEngine::compute() {
    if (!enabled_) return;
    const auto x = source_ ? source_(channel_x_) : std::nullopt;
    const auto y = source_ ? source_(channel_y_) : std::nullopt;
    const ChannelWindow none;
    const auto& wx = x ? *x : none;
    const auto& wy = y ? *y : none;
    auto result = dsp::XyProcessor::compute(wx.samples, wx.sample_rate_hz, wx.unit, wy.samples, wy.sample_rate_hz,
                                            wy.unit, deskew_seconds_);
    {
        std::lock_guard lock(mutex_);
        result_ = std::move(result);
    }
    emit dataUpdated();
}

void XyEngine::reset() {
    {
        std::lock_guard lock(mutex_);
        result_ = {};
    }
    emit dataUpdated();
}

} // namespace hantek::presentation
