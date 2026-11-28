#pragma once
// X-Y (Lissajous) plot of two displayed channels with optional deskew.
#include "hantek/dsp/xy_plot.hpp"
#include "hantek/presentation/channel_window.hpp"

#include <QObject>

#include <functional>
#include <mutex>
#include <optional>
#include <utility>

namespace hantek::presentation {

class XyEngine : public QObject {
    Q_OBJECT
public:
    using Source = std::function<std::optional<ChannelWindow>(int channel)>;

    explicit XyEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_source(Source source) { source_ = std::move(source); }

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] int channel_x() const noexcept { return channel_x_; }
    [[nodiscard]] int channel_y() const noexcept { return channel_y_; }
    [[nodiscard]] double deskew_seconds() const noexcept { return deskew_seconds_; }
    bool set_enabled(bool enabled);
    bool set_channel_x(int channel);
    bool set_channel_y(int channel);
    bool set_deskew_seconds(double seconds);

    void compute();   // no-op while disabled
    void reset();     // drops the plotted points
    template <class F> decltype(auto) read(F&& f) const {
        std::lock_guard lock(mutex_);
        return std::forward<F>(f)(result_);
    }

signals:
    void configChanged();
    void dataUpdated();

private:
    bool changed(bool value);

    Source source_;
    bool enabled_{false};
    int channel_x_{0};
    int channel_y_{1};
    double deskew_seconds_{0.0};
    mutable std::mutex mutex_;
    dsp::XyResult result_{};
};

} // namespace hantek::presentation
