#include "hantek/presentation/generator_controller.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"
#include <cmath>
#include <algorithm>

namespace hantek::presentation {

GeneratorController::GeneratorController(OscilloscopeController& scope)
    : pattern_(scope.generator_pattern_snapshot())
{
    connect(&scope, &OscilloscopeController::generatorPatternChanged, this, [this, &scope] {
        pattern_ = scope.generator_pattern_snapshot();
        update_readout();
        emit patternDataUpdated();
    });
    update_readout();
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

void GeneratorController::update_readout() {
    const double period_s = pattern_.total_period_us() / 1'000'000.0;
    double t1_deg = cursor1_percent_ * 720.0;
    double t1_ms = cursor1_percent_ * period_s * 1000.0;

    double t2_deg = cursor2_percent_ * 720.0;
    double t2_ms = cursor2_percent_ * period_s * 1000.0;

    double dt_deg = std::abs(t2_deg - t1_deg);
    double dt_ms = std::abs(t2_ms - t1_ms);

    readout_text_ = QString("Freq = %1 kHz   T1 = %2° (%3 ms)   T2 = %4° (%5 ms)   ΔT = %6° (%7 ms)")
        .arg(pattern_.frequency_hz() / 1000.0, 0, 'f', 3)
        .arg(t1_deg, 0, 'f', 0)
        .arg(t1_ms, 0, 'f', 3)
        .arg(t2_deg, 0, 'f', 0)
        .arg(t2_ms, 0, 'f', 3)
        .arg(dt_deg, 0, 'f', 0)
        .arg(dt_ms, 0, 'f', 3);

    emit readoutTextChanged(readout_text_);
}

} // namespace hantek::presentation
