#pragma once
// MATH channel: a binary or scalar operation on the displayed channels.
//
// The engine owns the operation settings and the latest result. It asks its
// source for the operand windows when the settings or the samples change.
#include "hantek/core/types.hpp"
#include "hantek/dsp/math_channel.hpp"

#include <QObject>

#include <functional>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace hantek::presentation {

class MathEngine : public QObject {
    Q_OBJECT
public:
    struct Operand {
        std::vector<float> samples;
        double sample_rate_hz{};
        core::PhysicalUnit unit{core::PhysicalUnit::Volts};
    };
    // The displayed window of `channel`, or nullopt when it has no samples.
    using Source = std::function<std::optional<Operand>(int channel)>;

    explicit MathEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_source(Source source) { source_ = std::move(source); }

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] int op() const noexcept { return operator_; }
    [[nodiscard]] int channel_a() const noexcept { return channel_a_; }
    [[nodiscard]] int channel_b() const noexcept { return channel_b_; }
    [[nodiscard]] double scalar_b() const noexcept { return scalar_b_; }
    [[nodiscard]] bool use_scalar_b() const noexcept { return use_scalar_b_; }
    // Setters validate, recompute and return whether the setting changed.
    bool set_enabled(bool enabled);
    bool set_operator(int op);          // dsp::MathOperator 0..4
    bool set_channel_a(int channel);
    bool set_channel_b(int channel);
    bool set_scalar_b(double value);
    bool set_use_scalar_b(bool use);

    // Recomputes from the current operand windows (no-op while disabled).
    void compute();
    template <class F> decltype(auto) read(F&& f) const {
        std::lock_guard lock(mutex_);
        return std::forward<F>(f)(result_);
    }

signals:
    void configChanged();
    void resultUpdated();

private:
    bool changed(bool value);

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
