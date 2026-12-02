#pragma once

#include <span>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include "hantek/core/samples.hpp"

namespace hantek::dsp {

/**
 * @brief Decimates a sequence of samples into a peak-detect (min-max) envelope
 * preserving chronological order of peaks/troughs within each bucket.
 *
 * If input.size() <= target_points, copies input 1:1.
 * If input.size() > target_points, partitions the input into target_points / 2 buckets.
 * In each bucket, evaluates minimum and maximum values and their first occurrence index.
 * If min_idx <= max_idx, emits [min, max].
 * If max_idx < min_idx, emits [max, min].
 * A bucket containing a nonfinite sample is emitted as a gap. With only
 * two output points, a mixed bucket cannot preserve extrema and all breaks.
 *
 * This guarantees:
 * 1. Missing samples remain visible after reduction.
 * 2. Any narrow impulse / glitch of even 1 sample is preserved in finite buckets.
 * 3. Direction of signal (rising vs falling edge) is preserved without phase jumps or backwards zig-zags.
 * 4. Seamless 1:1 transition when buffer fits target_points.
 */
inline void decimate_min_max_envelope(
    std::span<const float> input,
    size_t target_points,
    std::vector<float>& output,
    std::vector<size_t>* positions = nullptr)
{
    output.clear();
    if (positions) {
        positions->clear();
    }
    const size_t n = input.size();
    if (n == 0) {
        return;
    }
    if (target_points < 2 || n <= target_points) {
        output.assign(input.begin(), input.end());
        if (positions) {
            positions->reserve(n);
            for (size_t i = 0; i < n; ++i) {
                positions->push_back(i);
            }
        }
        return;
    }

    const size_t num_buckets = target_points / 2;
    output.reserve(num_buckets * 2);
    if (positions) {
        positions->reserve(num_buckets * 2);
    }

    for (size_t b = 0; b < num_buckets; ++b) {
        const size_t start = static_cast<size_t>(static_cast<uint64_t>(b) * n / num_buckets);
        const size_t end = static_cast<size_t>(static_cast<uint64_t>(b + 1) * n / num_buckets);

        float min_val = input[start];
        float max_val = input[start];
        size_t min_idx = start;
        size_t max_idx = start;
        bool has_gap = !std::isfinite(input[start]);

        for (size_t i = start + 1; i < end && !has_gap; ++i) {
            const float val = input[i];
            if (!std::isfinite(val)) {
                has_gap = true;
                break;
            }
            if (val < min_val) {
                min_val = val;
                min_idx = i;
            }
            if (val > max_val) {
                max_val = val;
                max_idx = i;
            }
        }

        if (has_gap) {
            output.insert(output.end(), 2, std::numeric_limits<float>::quiet_NaN());
            if (positions) {
                positions->push_back(start);
                positions->push_back(end - 1);
            }
        } else if (min_idx <= max_idx) {
            output.push_back(min_val);
            output.push_back(max_val);
            if (positions) {
                positions->push_back(min_idx);
                positions->push_back(max_idx);
            }
        } else {
            output.push_back(max_val);
            output.push_back(min_val);
            if (positions) {
                positions->push_back(max_idx);
                positions->push_back(min_idx);
            }
        }
    }
}

inline std::vector<float> decimate_min_max_envelope(
    std::span<const float> input,
    size_t target_points)
{
    std::vector<float> result;
    decimate_min_max_envelope(input, target_points, result);
    return result;
}

/**
 * @brief Computes the effective sample rate for a decimated preview of K points
 * derived from an original buffer of N points at original_rate_hz,
 * preserving the exact physical duration T = (original_points - 1) / original_rate_hz.
 */
inline double decimated_sample_rate(
    size_t original_points,
    double original_rate_hz,
    size_t decimated_points)
{
    if (original_points <= 1 || decimated_points <= 1 || original_rate_hz <= 0.0) {
        return original_rate_hz;
    }
    return original_rate_hz * static_cast<double>(decimated_points - 1) / static_cast<double>(original_points - 1);
}

/**
 * @brief Reduces the physical channels for display and preserves the source rate.
 * Min/max points are not uniformly spaced. Use the envelope source indices
 * when the consumer needs their original horizontal coordinates.
 */
inline core::SampleBatch decimate_sample_batch(
    const core::SampleBatch& batch,
    size_t target_points)
{
    core::SampleBatch out;
    out.copy_metadata_from(batch);
    out.raw_channels = batch.raw_channels;
    out.trailing_adc_words = batch.trailing_adc_words;
    out.physical_scan_width = batch.physical_scan_width;
    size_t max_orig = 0;
    size_t max_dec = 0;

    for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
        const auto& src = batch.channels[ch];
        max_orig = std::max(max_orig, src.size());
        if (target_points == 0 || src.size() <= target_points) {
            out.channels[ch] = src;
        } else {
            decimate_min_max_envelope(src, target_points, out.channels[ch]);
        }
        max_dec = std::max(max_dec, out.channels[ch].size());
    }

    if (batch.trigger_sample_index.has_value() && max_orig > 1 && max_dec > 1) {
        const double ratio = static_cast<double>(max_dec - 1) / static_cast<double>(max_orig - 1);
        out.trigger_sample_index = static_cast<size_t>(std::round(*batch.trigger_sample_index * ratio));
    }
    return out;
}

} // namespace hantek::dsp
