#include "hantek/presentation/cursor_engine.hpp"

#include <algorithm>
#include <limits>

namespace hantek::presentation {

bool CursorEngine::changed(bool value) {
    if (value) {
        emit configChanged();
        compute();
    }
    return value;
}

bool CursorEngine::set_mode(int mode) {
    if (mode_ == mode || mode < 0 || mode > 4) return false;
    mode_ = mode;
    return changed(true);
}
bool CursorEngine::set_source_index(int source) {
    if (source_index_ == source || source < 0 || source > 9) return false;
    source_index_ = source;
    return changed(true);
}
bool CursorEngine::set_time1(double t) {
    if (time1_ == t) return false;
    time1_ = t;
    return changed(true);
}
bool CursorEngine::set_time2(double t) {
    if (time2_ == t) return false;
    time2_ = t;
    return changed(true);
}
bool CursorEngine::set_voltage1(double v) {
    if (voltage1_ == v) return false;
    voltage1_ = v;
    return changed(true);
}
bool CursorEngine::set_voltage2(double v) {
    if (voltage2_ == v) return false;
    voltage2_ = v;
    return changed(true);
}

void CursorEngine::set_position(int cursor, double time_s, double volts) {
    if (cursor == 1) {
        time1_ = time_s;
        voltage1_ = volts;
    } else {
        time2_ = time_s;
        voltage2_ = volts;
    }
    changed(true);
}

void CursorEngine::move(int cursor, double dt_s, double dv) {
    if (cursor != 2) {
        time1_ += dt_s;
        voltage1_ += dv;
    }
    if (cursor != 1) {
        time2_ += dt_s;
        voltage2_ += dv;
    }
    changed(true);
}

void CursorEngine::compute() {
    dsp::CursorReadout readout{};
    if (mode_ != 0) {
        const auto mode = static_cast<dsp::CursorMode>(std::clamp(mode_, 0, 4));
        const auto input = source_ ? source_(source_index_) : std::nullopt;
        const Input none;
        const auto& in = input ? *input : none;
        const auto unavailable = std::numeric_limits<double>::quiet_NaN();
        readout = dsp::CursorSystem::update(mode, source_index_, in.unit, in.time_available ? time1_ : unavailable,
                                            in.time_available ? time2_ : unavailable, voltage1_, voltage2_, in.samples,
                                            in.time_available ? in.sample_rate_hz : 0.0);
    }
    {
        std::lock_guard lock(mutex_);
        readout_ = std::move(readout);
    }
    emit readoutsChanged();
}

bool CursorEngine::valid() const {
    std::lock_guard lock(mutex_);
    switch (readout_.mode) {
    case dsp::CursorMode::Vertical: return readout_.dt_valid;
    case dsp::CursorMode::Horizontal: return readout_.dv_valid;
    case dsp::CursorMode::Crosshair: return readout_.dt_valid && readout_.dv_valid;
    case dsp::CursorMode::Tracking: return readout_.dt_valid && readout_.v1_valid && readout_.v2_valid;
    default: return false;
    }
}

} // namespace hantek::presentation
