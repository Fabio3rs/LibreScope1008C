#pragma once
// Measurement cursors: positions, mode and source, and their readouts,
// exposed to QML as scopeController.cursors.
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
    Q_PROPERTY(int mode READ mode WRITE set_mode NOTIFY configChanged)
    Q_PROPERTY(int source READ source WRITE set_source_index NOTIFY configChanged)
    Q_PROPERTY(double time1 READ time1 WRITE set_time1 NOTIFY configChanged)
    Q_PROPERTY(double time2 READ time2 WRITE set_time2 NOTIFY configChanged)
    Q_PROPERTY(double voltage1 READ voltage1 WRITE set_voltage1 NOTIFY configChanged)
    Q_PROPERTY(double voltage2 READ voltage2 WRITE set_voltage2 NOTIFY configChanged)
    Q_PROPERTY(QString time1Readout READ time1_readout NOTIFY readoutsChanged)
    Q_PROPERTY(QString time2Readout READ time2_readout NOTIFY readoutsChanged)
    Q_PROPERTY(QString deltaTime READ delta_time NOTIFY readoutsChanged)
    Q_PROPERTY(QString invDeltaTime READ inv_delta_time NOTIFY readoutsChanged)
    Q_PROPERTY(QString volt1Readout READ volt1_readout NOTIFY readoutsChanged)
    Q_PROPERTY(QString volt2Readout READ volt2_readout NOTIFY readoutsChanged)
    Q_PROPERTY(QString deltaVoltage READ delta_voltage NOTIFY readoutsChanged)
    Q_PROPERTY(bool valid READ valid NOTIFY readoutsChanged)
public:
    // Samples a cursor source shows; time_available is false without a valid clock.
    struct Input {
        core::PhysicalUnit unit{core::PhysicalUnit::Volts};
        std::vector<float> samples;
        double sample_rate_hz{};
        bool time_available{true};
    };
    // Source 0..7 = channel, 8 = MATH, 9 = REF. These indices are stored in sessions.
    static constexpr int MATH_SOURCE_INDEX = 8;
    static constexpr int REFERENCE_SOURCE_INDEX = 9;
    // Returns nullopt when the source has no samples.
    using Source = std::function<std::optional<Input>(int source)>;

    explicit CursorEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_input(Source source) { source_ = std::move(source); }
    template <class F> decltype(auto) read(F&& f) const {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(readout_);
    }

    [[nodiscard]] int mode() const noexcept { return mode_; }
    [[nodiscard]] int source() const noexcept { return source_index_; }
    [[nodiscard]] double time1() const noexcept { return time1_; }
    [[nodiscard]] double time2() const noexcept { return time2_; }
    [[nodiscard]] double voltage1() const noexcept { return voltage1_; }
    [[nodiscard]] double voltage2() const noexcept { return voltage2_; }
    void set_mode(int mode);       // 0 off, 1 vertical, 2 horizontal, 3 crosshair, 4 tracking
    void set_source_index(int source);
    void set_time1(double t);
    void set_time2(double t);
    void set_voltage1(double v);
    void set_voltage2(double v);
    Q_INVOKABLE void setPosition(int cursor, double timeSeconds, double volts);   // cursor 1 or 2
    Q_INVOKABLE void move(int cursor, double dtSeconds, double dv);              // 1, 2 or both (other values)

    [[nodiscard]] QString time1_readout() const { return text(&dsp::CursorReadout::str_t1); }
    [[nodiscard]] QString time2_readout() const { return text(&dsp::CursorReadout::str_t2); }
    [[nodiscard]] QString delta_time() const { return text(&dsp::CursorReadout::str_dt); }
    [[nodiscard]] QString inv_delta_time() const { return text(&dsp::CursorReadout::str_inv_dt); }
    [[nodiscard]] QString volt1_readout() const { return text(&dsp::CursorReadout::str_v1); }
    [[nodiscard]] QString volt2_readout() const { return text(&dsp::CursorReadout::str_v2); }
    [[nodiscard]] QString delta_voltage() const { return text(&dsp::CursorReadout::str_dv); }
    [[nodiscard]] bool valid() const;

    void compute();

signals:
    void configChanged();
    void readoutsChanged();

private:
    void changed();
    QString text(std::string dsp::CursorReadout::* field) const {
        return read([&](const auto& r) { return QString::fromStdString(r.*field); });
    }

    Source source_;
    int mode_{0};
    int source_index_{0};
    double time1_{0.0};
    double time2_{dsp::CursorSystem::DEFAULT_SECOND_CURSOR_TIME_S};
    double voltage1_{0.0};
    double voltage2_{1.0};
    mutable std::mutex mutex_;
    dsp::CursorReadout readout_{};
};

} // namespace hantek::presentation
