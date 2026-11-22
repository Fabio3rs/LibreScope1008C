#include "hantek/presentation/generator_controller.hpp"
#include <cmath>
#include <algorithm>

namespace hantek::presentation {

GeneratorController::GeneratorController(QObject* parent)
    : QObject(parent)
{
    update_readout();
}

void GeneratorController::start() {
    if (!is_running_) {
        is_running_ = true;
        emit runningChanged(true);
        emit patternDataUpdated();
    }
}

void GeneratorController::stop() {
    if (is_running_) {
        is_running_ = false;
        emit runningChanged(false);
        emit patternDataUpdated();
    }
}

void GeneratorController::toggle() {
    if (is_running_) stop();
    else start();
}

void GeneratorController::set_frequency_hz(double freq) {
    if (freq > 0.0 && std::abs(frequency_hz_ - freq) > 0.001) {
        frequency_hz_ = freq;
        emit frequencyHzChanged(frequency_hz_);
        update_readout();
        emit patternDataUpdated();
    }
}

void GeneratorController::set_duty_cycle(double duty) {
    duty = std::clamp(duty, 1.0, 99.0);
    if (std::abs(duty_cycle_ - duty) > 0.01) {
        duty_cycle_ = duty;
        emit dutyCycleChanged(duty_cycle_);
        emit patternDataUpdated();
    }
}

void GeneratorController::set_pattern_type(int type) {
    if (pattern_type_ != type) {
        pattern_type_ = type;
        emit patternTypeChanged(pattern_type_);
        emit patternDataUpdated();
    }
}

void GeneratorController::set_cursor1_percent(double p) {
    cursor1_percent_ = std::clamp(p, 0.0, 1.0);
    emit cursorChanged();
    update_readout();
}

void GeneratorController::set_cursor2_percent(double p) {
    cursor2_percent_ = std::clamp(p, 0.0, 1.0);
    emit cursorChanged();
    update_readout();
}

bool GeneratorController::evaluate_track(int channel_idx, double phase_norm) const {
    if (channel_idx < 0 || channel_idx >= 8) return false;
    double p = phase_norm - std::floor(phase_norm);

    auto p_type = static_cast<GeneratorPatternType>(pattern_type_);

    if (p_type == GeneratorPatternType::SquareWave) {
        // Onda quadrada com divisão de frequência ou defasagem por canal
        double sub_phase = p * (1 << (channel_idx % 4));
        sub_phase -= std::floor(sub_phase);
        return sub_phase < (duty_cycle_ / 100.0);
    }

    if (p_type == GeneratorPatternType::Crankshaft_60_2 ||
        p_type == GeneratorPatternType::Crankshaft_And_Camshaft) {
        if (channel_idx == 0) {
            // Roda Fônica 60-2 (58 dentes presentes, 2 ausentes para sincronismo)
            int tooth = static_cast<int>(p * 60.0) % 60;
            if (tooth >= 58) {
                return false; // Gap dos dentes ausentes
            }
            double tooth_phase = std::fmod(p * 60.0, 1.0);
            return tooth_phase < 0.5;
        }
        if (channel_idx == 1) {
            // Sensor de Fase (Comando de Válvulas CMP) - 1 pulso largo por ciclo de 720°
            return (p >= 0.40 && p <= 0.60);
        }
        // Demais canais: pulsos de injeção e ignição sequencial
        double cyl_phase = std::fmod(p + static_cast<double>(channel_idx) * 0.25, 1.0);
        return (cyl_phase < 0.10);
    }

    if (p_type == GeneratorPatternType::Camshaft_CMP) {
        // Sinal de comando de válvulas (1 dente largo)
        return (p >= 0.45 && p <= 0.55);
    }

    if (p_type == GeneratorPatternType::Stepper_8Phase) {
        int step = static_cast<int>(p * 8.0) % 8;
        return (step == channel_idx);
    }

    return (p < (duty_cycle_ / 100.0));
}

void GeneratorController::update_readout() {
    double period_s = (frequency_hz_ > 0.0) ? (1.0 / frequency_hz_) : 0.001;
    double t1_deg = cursor1_percent_ * 720.0;
    double t1_ms = cursor1_percent_ * period_s * 1000.0;

    double t2_deg = cursor2_percent_ * 720.0;
    double t2_ms = cursor2_percent_ * period_s * 1000.0;

    double dt_deg = std::abs(t2_deg - t1_deg);
    double dt_ms = std::abs(t2_ms - t1_ms);

    readout_text_ = QString("Freq = %1 kHz   T1 = %2° (%3 ms)   T2 = %4° (%5 ms)   ΔT = %6° (%7 ms)")
        .arg(frequency_hz_ / 1000.0, 0, 'f', 3)
        .arg(t1_deg, 0, 'f', 0)
        .arg(t1_ms, 0, 'f', 3)
        .arg(t2_deg, 0, 'f', 0)
        .arg(t2_ms, 0, 'f', 3)
        .arg(dt_deg, 0, 'f', 0)
        .arg(dt_ms, 0, 'f', 3);

    emit readoutTextChanged(readout_text_);
}

} // namespace hantek::presentation
