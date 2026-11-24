#pragma once
#include <stop_token>

#include "hantek/core/device.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/dsp/decimation.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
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

// A display consumer may miss a frame. Recording always receives the full batch.
class Preview {
public:
    static constexpr size_t display_points = 512;
    static constexpr size_t measurement_points = 4000;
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
