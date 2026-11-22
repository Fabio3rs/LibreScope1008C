#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <vector>
#include <array>

namespace hantek::presentation {

enum class GeneratorPatternType {
    SquareWave = 0,
    Crankshaft_60_2 = 1,
    Camshaft_CMP = 2,
    Crankshaft_And_Camshaft = 3,
    Stepper_8Phase = 4
};

class GeneratorController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool running READ is_running NOTIFY runningChanged)
    Q_PROPERTY(double frequencyHz READ frequency_hz WRITE set_frequency_hz NOTIFY frequencyHzChanged)
    Q_PROPERTY(double dutyCycle READ duty_cycle WRITE set_duty_cycle NOTIFY dutyCycleChanged)
    Q_PROPERTY(int patternType READ pattern_type WRITE set_pattern_type NOTIFY patternTypeChanged)
    Q_PROPERTY(double cursor1Percent READ cursor1_percent WRITE set_cursor1_percent NOTIFY cursorChanged)
    Q_PROPERTY(double cursor2Percent READ cursor2_percent WRITE set_cursor2_percent NOTIFY cursorChanged)
    Q_PROPERTY(QString readoutText READ readout_text NOTIFY readoutTextChanged)

public:
    explicit GeneratorController(QObject* parent = nullptr);

    [[nodiscard]] bool is_running() const noexcept { return is_running_; }
    [[nodiscard]] double frequency_hz() const noexcept { return frequency_hz_; }
    void set_frequency_hz(double freq);

    [[nodiscard]] double duty_cycle() const noexcept { return duty_cycle_; }
    void set_duty_cycle(double duty);

    [[nodiscard]] int pattern_type() const noexcept { return pattern_type_; }
    void set_pattern_type(int type);

    [[nodiscard]] double cursor1_percent() const noexcept { return cursor1_percent_; }
    void set_cursor1_percent(double p);

    [[nodiscard]] double cursor2_percent() const noexcept { return cursor2_percent_; }
    void set_cursor2_percent(double p);

    [[nodiscard]] QString readout_text() const { return readout_text_; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void toggle();

    // Extrai o estado lógico (0 ou 1) para um canal e ponto de fase normalizada (0.0 a 1.0)
    [[nodiscard]] bool evaluate_track(int channel_idx, double phase_norm) const;

signals:
    void runningChanged(bool running);
    void frequencyHzChanged(double freq);
    void dutyCycleChanged(double duty);
    void patternTypeChanged(int type);
    void cursorChanged();
    void readoutTextChanged(const QString& text);
    void patternDataUpdated();

private:
    void update_readout();

    bool is_running_{true};
    double frequency_hz_{1000.0};
    double duty_cycle_{50.0}; // 50%
    int pattern_type_{1}; // Padrão: 60-2 Roda Fônica Automotiva
    double cursor1_percent_{0.20}; // T1 ~ 144°
    double cursor2_percent_{0.80}; // T2 ~ 576°
    QString readout_text_{""};
};

} // namespace hantek::presentation
