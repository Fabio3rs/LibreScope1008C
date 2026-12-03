#include "hantek/presentation/xy_engine.hpp"
#include "hantek/core/samples.hpp"

#include <QVariantMap>

namespace hantek::presentation {

void XyEngine::changed() {
    emit configChanged();
    compute();
}

void XyEngine::set_enabled(bool enabled) {
    if (enabled_ == enabled) {
        return;
    }
    enabled_ = enabled;
    changed();
}
void XyEngine::set_channel_x(int channel) {
    if (channel_x_ == channel || channel < 0 || channel >= static_cast<int>(core::SampleBatch::CHANNEL_SLOTS)) {
        return;
    }
    channel_x_ = channel;
    changed();
}
void XyEngine::set_channel_y(int channel) {
    if (channel_y_ == channel || channel < 0 || channel >= static_cast<int>(core::SampleBatch::CHANNEL_SLOTS)) {
        return;
    }
    channel_y_ = channel;
    changed();
}
void XyEngine::set_deskew_seconds(double seconds) {
    if (deskew_seconds_ == seconds) {
        return;
    }
    deskew_seconds_ = seconds;
    changed();
}

QString XyEngine::unit_x() const {
    return read([](const auto& r) { return QString::fromUtf8(core::to_string(r.unit_x).data()); });
}
QString XyEngine::unit_y() const {
    return read([](const auto& r) { return QString::fromUtf8(core::to_string(r.unit_y).data()); });
}

QVariantList XyEngine::points() const {
    return read([](const auto& r) {
        QVariantList list;
        list.reserve(static_cast<qsizetype>(r.points.size()));
        for (const auto &pt : r.points) {
            list.append(QVariantMap{{"x", static_cast<double>(pt.x)},
                                    {"y", static_cast<double>(pt.y)},
                                    {"valid", pt.valid}});
        }
        return list;
    });
}

void XyEngine::compute() {
    if (!enabled_) {
        return;
    }
    const auto x = source_ ? source_(channel_x_) : std::nullopt;
    const auto y = source_ ? source_(channel_y_) : std::nullopt;
    const ChannelWindow none;
    const auto& wx = x ? *x : none;
    const auto& wy = y ? *y : none;
    auto result = dsp::XyProcessor::compute(wx.samples, wx.sample_rate_hz, wx.unit, wy.samples, wy.sample_rate_hz,
                                            wy.unit, deskew_seconds_);
    {
        std::scoped_lock lock(mutex_);
        result_ = std::move(result);
    }
    emit dataUpdated();
}

void XyEngine::reset() {
    {
        std::scoped_lock lock(mutex_);
        result_ = {};
    }
    emit dataUpdated();
}

} // namespace hantek::presentation
