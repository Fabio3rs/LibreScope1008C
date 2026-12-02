#pragma once
// X-Y (Lissajous) plot of two displayed channels with optional deskew,
// exposed to QML as scopeController.xy.
#include "hantek/dsp/xy_plot.hpp"
#include "hantek/presentation/channel_window.hpp"

#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace hantek::presentation {

class XyEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE set_enabled NOTIFY configChanged)
    Q_PROPERTY(int channelX READ channel_x WRITE set_channel_x NOTIFY configChanged)
    Q_PROPERTY(int channelY READ channel_y WRITE set_channel_y NOTIFY configChanged)
    Q_PROPERTY(double deskewSeconds READ deskew_seconds WRITE set_deskew_seconds NOTIFY configChanged)
    Q_PROPERTY(double estimatedPhaseDeg READ estimated_phase_deg NOTIFY dataUpdated)
    Q_PROPERTY(bool phaseValid READ phase_valid NOTIFY dataUpdated)
    Q_PROPERTY(QString unitX READ unit_x NOTIFY dataUpdated)
    Q_PROPERTY(QString unitY READ unit_y NOTIFY dataUpdated)
    Q_PROPERTY(bool valid READ valid NOTIFY dataUpdated)
public:
    using Source = std::function<std::optional<ChannelWindow>(int channel)>;

    explicit XyEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_source(Source source) { source_ = std::move(source); }
    template <class F> decltype(auto) read(F&& f) const {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(result_);
    }

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] int channel_x() const noexcept { return channel_x_; }
    [[nodiscard]] int channel_y() const noexcept { return channel_y_; }
    [[nodiscard]] double deskew_seconds() const noexcept { return deskew_seconds_; }
    void set_enabled(bool enabled);
    void set_channel_x(int channel);
    void set_channel_y(int channel);
    void set_deskew_seconds(double seconds);

    [[nodiscard]] double estimated_phase_deg() const { return read([](const auto& r) { return r.estimated_phase_deg; }); }
    [[nodiscard]] bool phase_valid() const { return read([](const auto& r) { return r.phase_valid; }); }
    [[nodiscard]] QString unit_x() const;
    [[nodiscard]] QString unit_y() const;
    [[nodiscard]] bool valid() const { return read([](const auto& r) { return r.valid; }); }
    [[nodiscard]] std::vector<dsp::XyPoint> points_copy() const { return read([](const auto& r) { return r.points; }); }
    Q_INVOKABLE QVariantList points() const;
    Q_INVOKABLE void reset();   // drops the plotted points

    void compute();   // no-op while disabled

signals:
    void configChanged();
    void dataUpdated();

private:
    void changed();

    Source source_;
    bool enabled_{false};
    int channel_x_{0};
    int channel_y_{1};
    double deskew_seconds_{0.0};
    mutable std::mutex mutex_;
    dsp::XyResult result_{};
};

} // namespace hantek::presentation
