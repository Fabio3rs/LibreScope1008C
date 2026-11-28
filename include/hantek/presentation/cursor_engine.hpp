#pragma once
// Measurement cursors: positions, mode and source, and their readouts.
#include "hantek/dsp/cursor_system.hpp"

#include <QObject>
#include <QString>

#include <functional>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace hantek::presentation {

class CursorEngine : public QObject {
    Q_OBJECT
public:
    // Samples a cursor source shows; time_available is false without a valid clock.
    struct Input {
        core::PhysicalUnit unit{core::PhysicalUnit::Volts};
        std::vector<float> samples;
        double sample_rate_hz{};
        bool time_available{true};
    };
    // Source 0..7 = channel, 8 = MATH, 9 = REF; nullopt when it has no samples.
    using Source = std::function<std::optional<Input>(int source)>;

    explicit CursorEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_source(Source source) { source_ = std::move(source); }

    [[nodiscard]] int mode() const noexcept { return mode_; }
    [[nodiscard]] int source() const noexcept { return source_index_; }
    [[nodiscard]] double time1() const noexcept { return time1_; }
    [[nodiscard]] double time2() const noexcept { return time2_; }
    [[nodiscard]] double voltage1() const noexcept { return voltage1_; }
    [[nodiscard]] double voltage2() const noexcept { return voltage2_; }
    bool set_mode(int mode);       // 0 off, 1 vertical, 2 horizontal, 3 crosshair, 4 tracking
    bool set_source_index(int source);
    bool set_time1(double t);
    bool set_time2(double t);
    bool set_voltage1(double v);
    bool set_voltage2(double v);
    void set_position(int cursor, double time_s, double volts);   // cursor 1 or 2
    void move(int cursor, double dt_s, double dv);                 // 1, 2 or both (other values)

    void compute();
    template <class F> decltype(auto) read(F&& f) const {
        std::lock_guard lock(mutex_);
        return std::forward<F>(f)(readout_);
    }
    [[nodiscard]] bool valid() const;

signals:
    void configChanged();
    void readoutsChanged();

private:
    bool changed(bool value);

    Source source_;
    int mode_{0};
    int source_index_{0};
    double time1_{0.0};
    double time2_{0.001};
    double voltage1_{0.0};
    double voltage2_{1.0};
    mutable std::mutex mutex_;
    dsp::CursorReadout readout_{};
};

} // namespace hantek::presentation
