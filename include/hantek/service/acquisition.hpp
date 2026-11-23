#pragma once
#include <stop_token>

#include "hantek/core/samples.hpp"
#include "hantek/protocol/packets.hpp"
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
};

// A display consumer may miss a frame. Recording always receives the full batch.
class Preview {
public:
    static constexpr size_t display_points = 512;
    static constexpr size_t measurement_points = 4000;
    void publish(const core::SampleBatch& batch, const std::array<core::ChannelConfig, 8>& config) {
        const auto now = std::chrono::steady_clock::now();
        if (now < next_) return;
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock) return;
        next_ = now + std::chrono::milliseconds(100);
        latest_.sequence_id = batch.sequence_id;
        latest_.timestamp_seconds = batch.timestamp_seconds;
        latest_.sample_rate_hz = batch.sample_rate_hz;
        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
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
        core::SampleBatch out{};
        out.sequence_id = latest_.sequence_id;
        out.timestamp_seconds = latest_.timestamp_seconds;
        out.sample_rate_hz = latest_.sample_rate_hz;
        for (size_t ch = 0; ch < out.channels.size(); ++ch) {
            const auto& source = latest_.channels[ch];
            out.channels[ch].assign(source.begin(), source.begin() + std::min(source.size(), limit));
        }
        return {std::move(revision), std::move(out)};
    }

    void reset() {
        std::lock_guard lock(mutex_);
        latest_ = {};
        diagnostics_ = {};
        gaps_ = {};
        next_ = {};
        ++revision_;
    }

    std::atomic_bool recording{false};
    std::atomic_uint64_t blocks{0};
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
};

int run_acquisition(int argc, char** argv, std::atomic_bool& running, Preview* preview,
                    std::ostream& errors, std::stop_token stop = {});

} // namespace hantek::service
