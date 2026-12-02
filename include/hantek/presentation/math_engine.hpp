#pragma once
// MATH channel: a binary or scalar operation on the displayed channels.
//
// The engine owns the operation settings and the latest result and is exposed
// to QML as scopeController.math. It asks its source for the operand windows
// when the settings or the samples change.
#include "hantek/core/types.hpp"
#include "hantek/dsp/math_channel.hpp"
#include "hantek/presentation/channel_window.hpp"

#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace hantek::presentation {

class MathEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE set_enabled NOTIFY configChanged)
    Q_PROPERTY(int operation READ op WRITE set_operator NOTIFY configChanged)
    Q_PROPERTY(int channelA READ channel_a WRITE set_channel_a NOTIFY configChanged)
    Q_PROPERTY(int channelB READ channel_b WRITE set_channel_b NOTIFY configChanged)
    Q_PROPERTY(double scalarB READ scalar_b WRITE set_scalar_b NOTIFY configChanged)
    Q_PROPERTY(bool useScalarB READ use_scalar_b WRITE set_use_scalar_b NOTIFY configChanged)
    Q_PROPERTY(QString unit READ unit NOTIFY resultUpdated)
    Q_PROPERTY(QString status READ status NOTIFY resultUpdated)
    Q_PROPERTY(bool valid READ valid NOTIFY resultUpdated)
public:
    using Operand = ChannelWindow;
    // The displayed window of `channel`, or nullopt when it has no samples.
    using Source = std::function<std::optional<Operand>(int channel)>;

    explicit MathEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_source(Source source) { source_ = std::move(source); }
    template <class F> decltype(auto) read(F&& f) const {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(result_);
    }

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] int op() const noexcept { return operator_; }
    [[nodiscard]] int channel_a() const noexcept { return channel_a_; }
    [[nodiscard]] int channel_b() const noexcept { return channel_b_; }
    [[nodiscard]] double scalar_b() const noexcept { return scalar_b_; }
    [[nodiscard]] bool use_scalar_b() const noexcept { return use_scalar_b_; }
    // Setters validate, emit configChanged and recompute when the setting changed.
    void set_enabled(bool enabled);
    void set_operator(int op);          // dsp::MathOperator 0..4
    void set_channel_a(int channel);
    void set_channel_b(int channel);
    void set_scalar_b(double value);
    void set_use_scalar_b(bool use);

    [[nodiscard]] QString unit() const;
    [[nodiscard]] QString status() const;
    [[nodiscard]] bool valid() const { return read([](const auto& r) { return r.valid; }); }
    [[nodiscard]] std::vector<float> samples_copy() const { return read([](const auto& r) { return r.samples; }); }
    Q_INVOKABLE QList<double> samples() const;
    // One of the 20 measurements of the MATH trace, formatted with its unit; "---" when unavailable.
    Q_INVOKABLE QString measurement(const QString& param) const;

    // Recomputes from the current operand windows (no-op while disabled).
    void compute();

signals:
    void configChanged();
    void resultUpdated();

private:
    void changed();

    Source source_;
    bool enabled_{false};
    int operator_{0}; // Add (A + B)
    int channel_a_{0};
    int channel_b_{1};
    double scalar_b_{0.0};
    bool use_scalar_b_{false};
    mutable std::mutex mutex_;
    dsp::MathResult result_{};
};

} // namespace hantek::presentation
