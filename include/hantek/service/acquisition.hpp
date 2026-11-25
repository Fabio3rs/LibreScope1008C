#pragma once
#include <stop_token>

#include "hantek/core/device.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/core/block_pool.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/dsp/decimation.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <deque>
#include <new>
#include <type_traits>
#include <optional>
#include <string>
#include <string_view>
#include <mutex>
#include <ostream>

namespace hantek::service {

inline double configured_channel_rate_hz(std::string_view device, core::AcquisitionMode mode,
                                         core::SampleRateCode rate, uint8_t channels) {
    if (device == "sim") return core::aggregate_sample_rate_hz(rate);
    if (mode == core::AcquisitionMode::Triggered) return protocol::triggered_channel_rate_hz(rate, channels);
    return protocol::continuous_channel_rate_hz(mode, rate, channels);
}

inline std::filesystem::path argument_path(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

struct RecordingDiagnostics {
    size_t peak_queue_blocks{};
    uint64_t rejected_blocks{};
    uint64_t abandoned_blocks{};
    uint64_t sequence_gaps{};
    uint64_t flagged_overruns{};
    size_t unpublished_usb_bytes{};
    uint64_t writer_accepted_blocks{};
    size_t cancelled_window_bytes{};
    uint64_t preview_dropped_frames{};
    size_t in_flight_bytes{};
    size_t queue_capacity{};
    std::string overflow_policy{};
};

// Copies are bounded to one acquired block per read. Consumers never pin slots.
// Features reusable memory pool and configurable host RAM retention budget (C06).
class AcquisitionHistory {
public:
    static constexpr size_t default_budget = 16 * 1024 * 1024;
    static constexpr size_t max_query_blocks = 64; // Increased from 4 to 64 for extended DSP windows

    explicit AcquisitionHistory(size_t budget = default_budget) : budget_(budget) {}

    struct Status {
        size_t budget{}, bytes{}, peak_bytes{}, blocks{};
        size_t spare_pool_blocks{};
        uint64_t evicted{}, missed{}, generation{};
        double retained_duration_sec{0.0};
        std::optional<uint64_t> first, last;
    };

    void reset(size_t budget) {
        std::lock_guard lock(mutex_);
        for (auto& b : blocks_) {
            pool_.recycle(std::move(b));
        }
        blocks_.clear();
        bytes_ = peak_bytes_ = evicted_ = 0;
        missed_.store(0, std::memory_order_relaxed);
        budget_ = budget;
        generation_.fetch_add(1, std::memory_order_relaxed);
    }

    [[nodiscard]] uint64_t generation() const noexcept {
        return generation_.load(std::memory_order_relaxed);
    }

    void publish(const core::SampleBatch& batch) {
        std::lock_guard lock(mutex_);
        if (!budget_) return;
        const auto incoming = block_bytes(batch, false);
        if (incoming > budget_) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }

        // Evict expired blocks to stay within budget, recycling buffers
        while (!blocks_.empty() && incoming > budget_ - bytes_) {
            bytes_ -= block_bytes(blocks_.front(), true);
            pool_.recycle(std::move(blocks_.front()));
            blocks_.pop_front();
            ++evicted_;
        }

        core::SampleBatch slot = pool_.acquire();
        try {
            slot = batch;
        } catch (const std::bad_alloc&) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const auto used = block_bytes(slot, true);
        if (used > budget_) {
            pool_.recycle(std::move(slot));
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        while (used > budget_ - bytes_ && !blocks_.empty()) {
            bytes_ -= block_bytes(blocks_.front(), true);
            pool_.recycle(std::move(blocks_.front()));
            blocks_.pop_front();
            ++evicted_;
        }
        try {
            blocks_.push_back(std::move(slot));
        } catch (const std::bad_alloc&) {
            missed_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        bytes_ += used;
        peak_bytes_ = std::max(peak_bytes_, bytes_);
    }

    [[nodiscard]] Status status() const {
        std::lock_guard lock(mutex_);
        Status result{budget_, bytes_, peak_bytes_, blocks_.size(), pool_.spare_count(),
                      evicted_, missed_.load(std::memory_order_relaxed), generation(), 0.0, {}, {}};
        if (!blocks_.empty()) {
            result.first = blocks_.front().sequence_id;
            result.last = blocks_.back().sequence_id;
            const double t0 = blocks_.front().timestamp_seconds;
            const double t1 = blocks_.back().timestamp_seconds;
            const double rate = blocks_.back().sample_rate_hz;
            const size_t last_pts = blocks_.back().max_voltage_sample_count();
            const double dt_last = (rate > 0.0) ? static_cast<double>(last_pts) / rate : 0.0;
            result.retained_duration_sec = std::max(0.0, (t1 - t0) + dt_last);
        }
        return result;
    }

    using BlockRange = std::vector<std::optional<core::SampleBatch>>;

    [[nodiscard]] std::optional<BlockRange> read_range(uint64_t generation, uint64_t first, size_t count) const {
        if (count == 0 || count > max_query_blocks || count - 1 > UINT64_MAX - first)
            return std::nullopt;
        std::lock_guard lock(mutex_);
        if (generation != this->generation()) return std::nullopt;
        BlockRange result(count);
        auto it = std::ranges::lower_bound(blocks_, first, {}, &core::SampleBatch::sequence_id);
        for (size_t index = 0; index < count && it != blocks_.end(); ++index) {
            if (it->sequence_id == first + index) result[index] = *it++;
        }
        return result;
    }

    [[nodiscard]] std::vector<float> read_continuous_channel_span(uint64_t generation, uint64_t first_seq,
                                                                  size_t count, size_t channel,
                                                                  bool& is_continuous) const {
        is_continuous = true;
        if (count == 0 || count > max_query_blocks || count - 1 > UINT64_MAX - first_seq) {
            is_continuous = false;
            return {};
        }
        std::lock_guard lock(mutex_);
        if (generation != this->generation()) {
            is_continuous = false;
            return {};
        }
        std::vector<float> samples;
        auto it = std::ranges::lower_bound(blocks_, first_seq, {}, &core::SampleBatch::sequence_id);
        const core::SampleBatch* prev = nullptr;
        for (size_t i = 0; i < count; ++i) {
            if (it == blocks_.end() || it->sequence_id != first_seq + i) {
                is_continuous = false;
                break;
            }
            if (channel >= it->channels.size()) {
                is_continuous = false;
                break;
            }
            if (it->has_discontinuity || (prev && (it->sample_rate_hz != prev->sample_rate_hz ||
                                                   it->configuration_segment_id != prev->configuration_segment_id))) {
                is_continuous = false;
            }
            const auto& ch_data = it->channels[channel];
            samples.insert(samples.end(), ch_data.begin(), ch_data.end());
            prev = &(*it);
            ++it;
        }
        return samples;
    }

private:
    static size_t block_bytes(const core::SampleBatch& batch, bool capacity) {
        size_t total = sizeof(batch) + batch.session_id.capacity() + 1;
        auto size = [capacity](const auto& data) {
            return (capacity ? data.capacity() : data.size()) * sizeof(typename std::decay_t<decltype(data)>::value_type);
        };
        for (const auto& channel : batch.channels) total += size(channel);
        for (const auto& channel : batch.raw_channels) total += size(channel);
        return total + size(batch.trailing_adc_words);
    }
    mutable std::mutex mutex_;
    core::SampleBatchPool pool_;
    std::deque<core::SampleBatch> blocks_;
    size_t budget_{0}, bytes_{0}, peak_bytes_{0};
    uint64_t evicted_{0};
    std::atomic<uint64_t> generation_{0};
    std::atomic_uint64_t missed_{0};
};

// A display consumer may miss a frame. Recording always receives the full batch.
class Preview {
public:
    AcquisitionHistory history;
    static constexpr size_t display_points = 512;
    static constexpr size_t measurement_points = 65536; // Expanded from 4000 to 65536 for deep DSP (C06/C10)
    void publish(const core::SampleBatch& batch, const std::array<core::ChannelConfig, 8>& config) {
        const auto now = std::chrono::steady_clock::now();
        if (now < next_) {
            preview_drops_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock) {
            preview_drops_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        next_ = now + std::chrono::milliseconds(100);
        latest_.sequence_id = batch.sequence_id;
        latest_.timestamp_seconds = batch.timestamp_seconds;
        latest_.sample_rate_hz = batch.sample_rate_hz;
        latest_.source = batch.source;
        latest_.time_quality = batch.time_quality;
        latest_.trigger_sample_index = batch.trigger_sample_index;
        latest_.transforms = batch.transforms;
        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
            if (config[ch].probe_attenuation != 1.0f) {
                latest_.transforms[ch].probe_attenuation = config[ch].probe_attenuation;
            }
            const auto& source = batch.channels[ch];
            if (source.empty() && !batch.raw_channels[ch].empty()) {
                const auto counts = std::span(batch.raw_channels[ch]);
                core::convert_adc_to_volts(counts.first(std::min(counts.size(), measurement_points)),
                                           config[ch], latest_.channels[ch]);
                continue;
            }
            const auto points = std::min(source.size(), measurement_points);
            latest_.channels[ch].assign(source.begin(), source.begin() + points);
        }
        ++revision_;
    }

    std::pair<std::string, std::optional<core::SampleBatch>> read(size_t limit, std::string_view known) const {
        std::lock_guard lock(mutex_);
        auto revision = std::to_string(revision_);
        if (revision == known) return {std::move(revision), std::nullopt};
        if (limit == 0) {
            return {std::move(revision), latest_};
        }
        return {std::move(revision), dsp::decimate_sample_batch(latest_, limit)};
    }

    enum class State {
        Disconnected,
        Ready,
        Configuring,
        Armed,
        Acquiring,
        Stopping,
        Completed,
        Error
    };

    std::atomic<State> state{State::Ready};
    std::atomic_bool is_single{false};
    std::atomic_uint64_t single_acquisitions_completed{0};
    std::atomic_bool record_enabled{true};

    void set_state(State s) { state.store(s); }
    [[nodiscard]] State get_state() const { return state.load(); }

    static constexpr const char* state_to_string(State s) noexcept {
        switch (s) {
            case State::Disconnected: return "disconnected";
            case State::Ready: return "ready";
            case State::Configuring: return "configuring";
            case State::Armed: return "armed";
            case State::Acquiring: return "acquiring";
            case State::Stopping: return "stopping";
            case State::Completed: return "completed";
            case State::Error: return "error";
        }
        return "ready";
    }

    void reset() {
        std::lock_guard lock(mutex_);
        latest_ = {};
        diagnostics_ = {};
        gaps_ = {};
        next_ = {};
        preview_drops_.store(0, std::memory_order_relaxed);
        state.store(State::Ready);
        is_single.store(false);
        single_acquisitions_completed.store(0);
        ++revision_;
    }

    [[nodiscard]] uint64_t preview_drops() const noexcept {
        return preview_drops_.load(std::memory_order_relaxed);
    }

    std::atomic_bool recording{false};
    std::atomic_uint64_t blocks{0};
    std::atomic<core::IDevice*> active_device{nullptr};
    struct GapStatus {
        std::optional<uint64_t> pending;
        std::optional<std::pair<uint64_t, uint64_t>> last;
    };

    // Called after joining the producer, before starting a new USB session.
    void begin_usb_recovery(uint64_t expected) {
        std::lock_guard lock(mutex_);
        gaps_.pending = expected;
        latest_ = {};
        next_ = {};
        ++revision_;
    }

    void mark_gap(uint64_t expected, uint64_t resumed) {
        std::lock_guard lock(mutex_);
        gaps_.last = std::pair{expected, resumed};
        gaps_.pending.reset();
    }
    GapStatus gap_status() const {
        std::lock_guard lock(mutex_);
        return gaps_;
    }

    void set_recording_diagnostics(RecordingDiagnostics diagnostics) {
        std::lock_guard lock(mutex_);
        diagnostics_ = diagnostics;
    }

    RecordingDiagnostics recording_diagnostics() const {
        std::lock_guard lock(mutex_);
        return diagnostics_;
    }

private:
    mutable std::mutex mutex_;
    RecordingDiagnostics diagnostics_;
    GapStatus gaps_;
    core::SampleBatch latest_;
    uint64_t revision_{};
    std::chrono::steady_clock::time_point next_{};
    std::atomic_uint64_t preview_drops_{0};
};

int run_acquisition(int argc, char** argv, std::atomic_bool& running, Preview* preview,
                    std::ostream& errors, std::stop_token stop = {});

} // namespace hantek::service
