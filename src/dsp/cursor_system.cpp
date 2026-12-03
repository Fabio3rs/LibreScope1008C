#include "hantek/dsp/cursor_system.hpp"
#include <iomanip>
#include <sstream>
#include <cmath>
#include <limits>
#include <algorithm>

namespace hantek::dsp {

std::string CursorSystem::format_time(double t_sec) {
    constexpr double SECONDS_PER_MILLISECOND = 1e-3;
    constexpr double SECONDS_PER_MICROSECOND = 1e-6;
    constexpr double MILLISECONDS_PER_SECOND = 1e3;
    constexpr double MICROSECONDS_PER_SECOND = 1e6;
    constexpr double NANOSECONDS_PER_SECOND = 1e9;
    if (std::isnan(t_sec) || std::isinf(t_sec)) {
        return "---";
    }
    const double abs_t = std::abs(t_sec);
    std::ostringstream ss;
    ss << std::fixed;
    if (abs_t >= 1.0) {
        ss << std::setprecision(3) << t_sec << " s";
    } else if (abs_t >= SECONDS_PER_MILLISECOND) {
        ss << std::setprecision(3) << (t_sec * MILLISECONDS_PER_SECOND) << " ms";
    } else if (abs_t >= SECONDS_PER_MICROSECOND) {
        ss << std::setprecision(3) << (t_sec * MICROSECONDS_PER_SECOND) << " us";
    } else if (abs_t > 0.0) {
        ss << std::setprecision(1) << (t_sec * NANOSECONDS_PER_SECOND) << " ns";
    } else {
        ss << "0.0 s";
    }
    return ss.str();
}

std::string CursorSystem::format_frequency(double f_hz) {
    constexpr double HZ_PER_MEGAHERTZ = 1e6;
    constexpr double HZ_PER_KILOHERTZ = 1e3;
    if (std::isnan(f_hz) || std::isinf(f_hz) || f_hz <= 0.0) {
        return "---";
    }
    std::ostringstream ss;
    ss << std::fixed;
    if (f_hz >= HZ_PER_MEGAHERTZ) {
        ss << std::setprecision(3) << (f_hz / HZ_PER_MEGAHERTZ) << " MHz";
    } else if (f_hz >= HZ_PER_KILOHERTZ) {
        ss << std::setprecision(3) << (f_hz / HZ_PER_KILOHERTZ) << " kHz";
    } else {
        ss << std::setprecision(1) << f_hz << " Hz";
    }
    return ss.str();
}

std::string CursorSystem::format_amplitude(double val, core::PhysicalUnit unit) {
    if (std::isnan(val) || std::isinf(val)) {
        return "---";
    }
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(3) << val;
    const auto u_str = core::to_string(unit);
    if (!u_str.empty()) {
        ss << " " << u_str;
    }
    return ss.str();
}

std::pair<double, bool> CursorSystem::sample_at_time(
    std::span<const float> samples,
    double sample_rate_hz,
    double t_seconds,
    double t_start_seconds)
{
    if (samples.empty() || !std::isfinite(sample_rate_hz) || sample_rate_hz <= 0.0) {
        return {0.0, false};
    }

    const double t_rel = t_seconds - t_start_seconds;
    const double pos = t_rel * sample_rate_hz;
    const double max_idx = static_cast<double>(samples.size() - 1);

    if (!std::isfinite(pos) || pos < 0.0 || pos > max_idx) {
        return {0.0, false};
    }

    const size_t idx0 = static_cast<size_t>(pos);
    const size_t idx1 = std::min(idx0 + 1, samples.size() - 1);
    const float frac = static_cast<float>(pos - static_cast<double>(idx0));

    const float s0 = samples[idx0];
    if (std::isnan(s0) || std::isinf(s0)) {
        return {0.0, false};
    }

    constexpr float SAMPLE_SNAP_FRACTION = 1e-6F;
    if (frac <= SAMPLE_SNAP_FRACTION || idx0 == idx1) {
        return {static_cast<double>(s0), true};
    }

    const float s1 = samples[idx1];
    if (std::isnan(s1) || std::isinf(s1)) {
        return {0.0, false};
    }

    const double val = static_cast<double>((1.0F - frac) * s0 + frac * s1);
    return {val, true};
}

CursorReadout CursorSystem::update(
    CursorMode mode,
    int source_channel,
    core::PhysicalUnit unit_v,
    double t1_s,
    double t2_s,
    double v1,
    double v2,
    std::span<const float> source_samples,
    double sample_rate_hz,
    double t_start_seconds)
{
    CursorReadout readout;
    readout.mode = mode;
    readout.source_channel = source_channel;
    readout.unit_v = unit_v;
    readout.unit_t = core::PhysicalUnit::Seconds;

    if (mode == CursorMode::Off) {
        return readout;
    }

    readout.t1_s = t1_s;
    readout.t2_s = t2_s;
    readout.v1 = v1;
    readout.v2 = v2;

    const bool has_time = (mode == CursorMode::Vertical || mode == CursorMode::Crosshair || mode == CursorMode::Tracking);
    const bool has_manual_volt = (mode == CursorMode::Horizontal || mode == CursorMode::Crosshair);
    const bool is_tracking = (mode == CursorMode::Tracking);

    if (has_time) {
        readout.t1_valid = !std::isnan(t1_s) && !std::isinf(t1_s);
        readout.t2_valid = !std::isnan(t2_s) && !std::isinf(t2_s);
        if (readout.t1_valid && readout.t2_valid) {
            readout.dt_s = t2_s - t1_s;
            readout.dt_valid = true;
            readout.str_dt = format_time(readout.dt_s);

            const double abs_dt = std::abs(readout.dt_s);
            constexpr double MIN_RECIPROCAL_DELTA_SECONDS = 1e-12;
            if (abs_dt > MIN_RECIPROCAL_DELTA_SECONDS) {
                readout.inv_dt_hz = 1.0 / abs_dt;
                readout.inv_dt_valid = true;
                readout.str_inv_dt = format_frequency(readout.inv_dt_hz);
            } else {
                readout.inv_dt_hz = 0.0;
                readout.inv_dt_valid = false;
                readout.str_inv_dt = "---";
            }
        }
        readout.str_t1 = readout.t1_valid ? format_time(t1_s) : "---";
        readout.str_t2 = readout.t2_valid ? format_time(t2_s) : "---";
    }

    if (has_manual_volt) {
        readout.v1_valid = !std::isnan(v1) && !std::isinf(v1);
        readout.v2_valid = !std::isnan(v2) && !std::isinf(v2);
        if (readout.v1_valid && readout.v2_valid) {
            readout.dv = v2 - v1;
            readout.dv_valid = true;
            readout.str_dv = format_amplitude(readout.dv, unit_v);
        }
        readout.str_v1 = readout.v1_valid ? format_amplitude(v1, unit_v) : "---";
        readout.str_v2 = readout.v2_valid ? format_amplitude(v2, unit_v) : "---";
    }

    if (is_tracking) {
        auto [track_v1, valid1] = sample_at_time(source_samples, sample_rate_hz, t1_s, t_start_seconds);
        auto [track_v2, valid2] = sample_at_time(source_samples, sample_rate_hz, t2_s, t_start_seconds);

        readout.v1 = track_v1;
        readout.v1_valid = valid1;
        readout.v2 = track_v2;
        readout.v2_valid = valid2;

        if (valid1) {
            readout.str_v1 = format_amplitude(track_v1, unit_v);
        } else {
            readout.str_v1 = "---";
        }

        if (valid2) {
            readout.str_v2 = format_amplitude(track_v2, unit_v);
        } else {
            readout.str_v2 = "---";
        }

        if (valid1 && valid2) {
            readout.dv = track_v2 - track_v1;
            readout.dv_valid = true;
            readout.str_dv = format_amplitude(readout.dv, unit_v);
        } else {
            readout.dv = 0.0;
            readout.dv_valid = false;
            readout.str_dv = "---";
        }
    }

    return readout;
}

} // namespace hantek::dsp
