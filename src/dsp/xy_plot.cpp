#include "hantek/dsp/xy_plot.hpp"
#include <algorithm>
#include <limits>
#include <numbers>

namespace hantek::dsp {

std::pair<double, bool> XyProcessor::estimate_phase_difference(std::span<const XyPoint> points) {
    // A gap may separate captures with different phase relationships.
    std::span<const XyPoint> longest_run;
    size_t run_start = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        if (!point.valid || !std::isfinite(point.x) || !std::isfinite(point.y)) {
            run_start = i + 1;
        } else if (i - run_start + 1 > longest_run.size()) {
            longest_run = points.subspan(run_start, i - run_start + 1);
        }
    }
    points = longest_run;
    constexpr int MIN_PHASE_CONTIGUOUS_POINTS = 16;
    if (points.size() < MIN_PHASE_CONTIGUOUS_POINTS) {
        return {0.0, false};
    }

    double sum_x = 0.0, sum_y = 0.0;
    for (const auto& pt : points) {
        sum_x += pt.x;
        sum_y += pt.y;
    }

    const double mean_x = sum_x / static_cast<double>(points.size());
    const double mean_y = sum_y / static_cast<double>(points.size());

    double var_x = 0.0, var_y = 0.0, cov_xy = 0.0;
    for (const auto& pt : points) {
        const double dx = pt.x - mean_x;
        const double dy = pt.y - mean_y;
        var_x += dx * dx;
        var_y += dy * dy;
        cov_xy += dx * dy;
    }

    constexpr double MIN_PHASE_CENTERED_SUM_OF_SQUARES = 1e-9;
    if (var_x < MIN_PHASE_CENTERED_SUM_OF_SQUARES || var_y < MIN_PHASE_CENTERED_SUM_OF_SQUARES) {
        return {0.0, false};
    }

    const double denom = std::sqrt(var_x * var_y);
    if (denom <= 0.0) {
        return {0.0, false};
    }

    double rho = cov_xy / denom;
    rho = std::clamp(rho, -1.0, 1.0);

    const double phase_rad = std::acos(rho);
    const double phase_deg = phase_rad * (180.0 / std::numbers::pi);

    return {phase_deg, true};
}

XyResult XyProcessor::compute(
    std::span<const float> samples_x,
    double rate_x,
    core::PhysicalUnit unit_x,
    std::span<const float> samples_y,
    double rate_y,
    core::PhysicalUnit unit_y,
    double deskew_seconds)
{
    XyResult result;
    result.unit_x = unit_x;
    result.unit_y = unit_y;

    if (samples_x.empty() || samples_y.empty() || !std::isfinite(rate_x) || !std::isfinite(rate_y) ||
        rate_x <= 0.0 || rate_y <= 0.0 || !std::isfinite(deskew_seconds)) {
        return result;
    }

    float min_x = std::numeric_limits<float>::max();
    float max_x = std::numeric_limits<float>::lowest();
    float min_y = std::numeric_limits<float>::max();
    float max_y = std::numeric_limits<float>::lowest();

    const bool fast_path = rate_x == rate_y && deskew_seconds == 0.0;

    if (fast_path) {
        const size_t len = std::min(samples_x.size(), samples_y.size());
        result.points.resize(len);

        for (size_t i = 0; i < len; ++i) {
            const float x = samples_x[i];
            const float y = samples_y[i];
            const bool valid = std::isfinite(x) && std::isfinite(y);

            result.points[i] = XyPoint{ x, y, valid };

            if (valid) {
                if (x < min_x) {
                    min_x = x;
                }
                if (x > max_x) {
                    max_x = x;
                }
                if (y < min_y) {
                    min_y = y;
                }
                if (y > max_y) {
                    max_y = y;
                }
            }
        }
    } else {
        const size_t len = samples_x.size();
        result.points.resize(len);

        const double max_idx_y = static_cast<double>(samples_y.size() - 1);
        const double step_y = rate_y / rate_x;
        const double offset_y = -deskew_seconds * rate_y;

        for (size_t i = 0; i < len; ++i) {
            const float x = samples_x[i];
            const double pos_y = static_cast<double>(i) * step_y + offset_y;

            if (!std::isfinite(pos_y) || pos_y < 0.0 || pos_y > max_idx_y || !std::isfinite(x)) {
                result.points[i] = XyPoint{x, 0.0F, false};
                continue;
            }

            const size_t idx0 = static_cast<size_t>(pos_y);
            const double frac = pos_y - static_cast<double>(idx0);
            const size_t idx1 = frac == 0.0 ? idx0 : std::min(idx0 + 1, samples_y.size() - 1);

            const float y0 = samples_y[idx0];
            const float y1 = samples_y[idx1];

            if (!std::isfinite(y0) || !std::isfinite(y1)) {
                result.points[i] = XyPoint{x, 0.0F, false};
                continue;
            }

            const float y = static_cast<float>(std::lerp(double(y0), double(y1), frac));
            result.points[i] = XyPoint{ x, y, true };

            if (x < min_x) {
                min_x = x;
            }
            if (x > max_x) {
                max_x = x;
            }
            if (y < min_y) {
                min_y = y;
            }
            if (y > max_y) {
                max_y = y;
            }
        }
    }

    result.min_x = (min_x <= max_x) ? min_x : 0.0F;
    result.max_x = (min_x <= max_x) ? max_x : 0.0F;
    result.min_y = (min_y <= max_y) ? min_y : 0.0F;
    result.max_y = (min_y <= max_y) ? max_y : 0.0F;
    result.valid = min_x <= max_x && min_y <= max_y;

    auto [phase, p_valid] = estimate_phase_difference(result.points);
    result.estimated_phase_deg = phase;
    result.phase_valid = p_valid;

    return result;
}

} // namespace hantek::dsp
