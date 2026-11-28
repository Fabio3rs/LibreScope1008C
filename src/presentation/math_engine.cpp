#include "hantek/presentation/math_engine.hpp"

#include <algorithm>

namespace hantek::presentation {

bool MathEngine::changed(bool value) {
    if (value) {
        emit configChanged();
        compute();
    }
    return value;
}

bool MathEngine::set_enabled(bool enabled) {
    if (enabled_ == enabled) return false;
    enabled_ = enabled;
    return changed(true);
}
bool MathEngine::set_operator(int op) {
    if (operator_ == op || op < 0 || op > 4) return false;
    operator_ = op;
    return changed(true);
}
bool MathEngine::set_channel_a(int channel) {
    if (channel_a_ == channel || channel < 0 || channel >= 8) return false;
    channel_a_ = channel;
    return changed(true);
}
bool MathEngine::set_channel_b(int channel) {
    if (channel_b_ == channel || channel < 0 || channel >= 8) return false;
    channel_b_ = channel;
    return changed(true);
}
bool MathEngine::set_scalar_b(double value) {
    if (scalar_b_ == value) return false;
    scalar_b_ = value;
    return changed(true);
}
bool MathEngine::set_use_scalar_b(bool use) {
    if (use_scalar_b_ == use) return false;
    use_scalar_b_ = use;
    return changed(true);
}

void MathEngine::compute() {
    if (!enabled_) return;
    const auto a = source_ ? source_(channel_a_) : std::nullopt;
    const auto b = (!use_scalar_b_ && source_) ? source_(channel_b_) : std::nullopt;
    const auto op = static_cast<dsp::MathOperator>(std::clamp(operator_, 0, 4));
    const Operand none;
    const auto& lhs = a ? *a : none;
    dsp::MathResult result;
    if (use_scalar_b_) {
        result = dsp::MathProcessor::compute_scalar(op, lhs.samples, lhs.sample_rate_hz, lhs.unit,
                                                    static_cast<float>(scalar_b_));
    } else {
        const auto& rhs = b ? *b : none;
        result = dsp::MathProcessor::compute(op, lhs.samples, lhs.sample_rate_hz, lhs.unit, rhs.samples,
                                             rhs.sample_rate_hz, rhs.unit);
    }
    {
        std::lock_guard lock(mutex_);
        result_ = std::move(result);
    }
    emit resultUpdated();
}

} // namespace hantek::presentation
