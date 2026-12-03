#pragma once

#include "hantek/core/samples.hpp"
#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include <cstddef>
#include <algorithm>

namespace hantek::core {

/**
 * @brief High-performance memory pool and buffer recycling for SampleBatch instances (C06).
 *
 * Preallocates, retains and recycles SampleBatch instances and their internal channel
 * vector allocations, eliminating dynamic heap churn and memory fragmentation during
 * sustained real-time acquisition and deep DSP buffering.
 */
class SampleBatchPool {
    static constexpr int DEFAULT_SPARE_BATCHES = 128;
    static constexpr int DEFAULT_CHANNEL_CAPACITY_SAMPLES = 4000;

public:
    explicit SampleBatchPool(size_t max_spare_batches = DEFAULT_SPARE_BATCHES,
                             size_t default_channel_capacity = DEFAULT_CHANNEL_CAPACITY_SAMPLES)
        : max_spare_(max_spare_batches), default_capacity_(default_channel_capacity) {}

    ~SampleBatchPool() = default;
    SampleBatchPool(const SampleBatchPool&) = delete;
    SampleBatchPool& operator=(const SampleBatchPool&) = delete;
    SampleBatchPool(SampleBatchPool&&) noexcept = default;
    SampleBatchPool& operator=(SampleBatchPool&&) noexcept = default;

    /// Acquires a clean SampleBatch, reusing a recycled instance when available
    [[nodiscard]] SampleBatch acquire() {
        {
            std::scoped_lock lock(mutex_);
            if (!pool_.empty()) {
                auto batch = std::move(pool_.back());
                pool_.pop_back();
                recycled_hits_.fetch_add(1, std::memory_order_relaxed);
                reset_batch(batch);
                return batch;
            }
        }
        allocations_.fetch_add(1, std::memory_order_relaxed);
        return SampleBatch{};
    }

    /// Recycles a batch back into the pool, retaining its allocated vector memory
    void recycle(SampleBatch&& batch) {
        std::scoped_lock lock(mutex_);
        if (pool_.size() < max_spare_) {
            reset_batch(batch);
            pool_.push_back(std::move(batch));
        }
    }

    /// Number of pre-allocated batches currently standing by in the pool
    [[nodiscard]] size_t spare_count() const {
        std::scoped_lock lock(mutex_);
        return pool_.size();
    }

    /// Sets maximum number of retained spare batches
    void set_max_spare(size_t max_spare) {
        std::scoped_lock lock(mutex_);
        max_spare_ = max_spare;
        if (pool_.size() > max_spare_) {
            pool_.resize(max_spare_);
        }
    }

    /// Cumulative statistics
    [[nodiscard]] uint64_t recycled_hits() const noexcept {
        return recycled_hits_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] uint64_t fresh_allocations() const noexcept {
        return allocations_.load(std::memory_order_relaxed);
    }

    void clear() {
        std::scoped_lock lock(mutex_);
        pool_.clear();
    }

private:
    static void reset_batch(SampleBatch& batch) {
        batch.sequence_id = 0;
        batch.session_id.clear();
        batch.source = SignalSource::UsbHardware;
        batch.configuration_segment_id = 0;
        batch.timestamp_seconds = 0.0;
        batch.sample_rate_hz = 0.0;
        batch.time_quality = TimeQuality::HardwareClock;
        batch.utc_anchor_ns = 0;
        batch.host_timestamp_ns.reset();
        batch.host_arrival_ns.reset();
        batch.trigger_sample_index.reset();
        batch.channel_skew_ns.fill(0.0);
        batch.has_discontinuity = false;
        batch.gap_duration_ns = 0;
        batch.physical_scan_width = 0;
        for (auto &ch : batch.channels) {
            ch.clear();
        }
        for (auto &raw : batch.raw_channels) {
            raw.clear();
        }
        batch.trailing_adc_words.clear();
    }

    mutable std::mutex mutex_;
    size_t max_spare_{DEFAULT_SPARE_BATCHES};
    size_t default_capacity_{DEFAULT_CHANNEL_CAPACITY_SAMPLES};
    std::vector<SampleBatch> pool_;
    std::atomic<uint64_t> recycled_hits_{0};
    std::atomic<uint64_t> allocations_{0};
};

} // namespace hantek::core
