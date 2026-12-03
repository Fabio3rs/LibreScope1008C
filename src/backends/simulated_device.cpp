#include "hantek/backends/simulated_device.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include <array>
#include <numbers>
#include <random>
#include <chrono>
#include <condition_variable>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace hantek::backends {

#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
namespace {
class SimulationTimer {
public:
    ~SimulationTimer() {
        if (timer_) {
            CloseHandle(timer_);
        }
        if (stop_) {
            CloseHandle(stop_);
        }
    }

    void cancel() const {
        if (stop_) {
            SetEvent(stop_);
        }
    }

    bool wait_until(std::chrono::steady_clock::time_point deadline) const {
        if (!timer_ || !stop_) {
            return false;
        }
        // SetWaitableTimer takes signed counts of 100 ns intervals.
        constexpr int WAITABLE_TIMER_TICKS_PER_SECOND = 10'000'000;
        using TimerTick = std::chrono::duration<LONGLONG, std::ratio<1, WAITABLE_TIMER_TICKS_PER_SECOND>>;
        const auto ticks = std::chrono::ceil<TimerTick>(deadline - std::chrono::steady_clock::now()).count();
        if (ticks <= 0) {
            return true;
        }
        LARGE_INTEGER due{};
        due.QuadPart = -ticks;
        if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
            return false;
        }
        const HANDLE handles[] = {stop_, timer_};
        const DWORD result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        return result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1;
    }

private:
    HANDLE timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          SYNCHRONIZE | TIMER_MODIFY_STATE);
    HANDLE stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
};
}
#endif

SimulatedDevice::SimulatedDevice() {
    // Inicialização padrão dos canais sintéticos
    constexpr float SYNTHETIC_CHANNEL_FREQUENCY_STEP_HZ = 50.0F;
    constexpr float SYNTHETIC_CHANNEL_AMPLITUDE_STEP_V = 2.5F;
    for (size_t i = 0; i < channels_config_.size(); ++i) {
        channels_config_[i].enabled = (i < 2); // Ch0 e Ch1 ativados por padrão
        channels_config_[i].range = core::VoltageRange::Range_20V;
        channels_config_[i].name = "CH" + std::to_string(i + 1);

        synthetic_params_[i].waveform = (i % 2 == 0) ? SyntheticWaveform::Sine : SyntheticWaveform::Square;
        synthetic_params_[i].frequency_hz = SYNTHETIC_CHANNEL_FREQUENCY_STEP_HZ * static_cast<float>(i + 1);
        synthetic_params_[i].amplitude_volts = SYNTHETIC_CHANNEL_AMPLITUDE_STEP_V * static_cast<float>(i + 1);
        synthetic_params_[i].offset_volts = 0.0F;
    }
}

SimulatedDevice::~SimulatedDevice() {
    SimulatedDevice::close();
}

std::expected<void, core::DeviceError> SimulatedDevice::open() {
    if (connected_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }
    connected_ = true;
    return {};
}

void SimulatedDevice::close() {
    if (acquiring_) {
        (void)stop_acquisition();
    }
    generator_running_ = false;
    generator_configured_ = false;
    connected_ = false;
}

bool SimulatedDevice::is_connected() const noexcept {
    return connected_;
}

std::expected<core::DeviceInfo, core::DeviceError> SimulatedDevice::get_device_info() const {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    core::DeviceInfo info{};
    info.manufacturer = "Hantek (Simulated)";
    info.product = "1008C Virtual DSO";
    info.serial_number = "SIM1008C202611";
    info.firmware_version = "v1.0.14-SIM";
    return info;
}

std::expected<void, core::DeviceError> SimulatedDevice::configure_channel(uint8_t ch, const core::ChannelConfig& config) {
    if (ch >= static_cast<int>(channels_config_.size())) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    std::scoped_lock lock(config_mutex_);
    channels_config_[ch] = config;
    return {};
}

std::expected<void, core::DeviceError> SimulatedDevice::configure_sample_rate(core::SampleRateCode rate) {
    std::scoped_lock lock(config_mutex_);
    sample_rate_code_ = rate;
    return {};
}

void SimulatedDevice::set_enabled_channels(uint8_t mask) {
    std::scoped_lock lock(config_mutex_);
    for (size_t ch = 0; ch < channels_config_.size(); ++ch) {
        channels_config_[ch].enabled = (mask & (1U << ch)) != 0;
    }
}

std::expected<void, core::DeviceError> SimulatedDevice::configure_trigger(const core::TriggerConfig& trigger) {
    if (trigger.channel >= static_cast<int>(channels_config_.size())) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    std::scoped_lock lock(config_mutex_);
    trigger_config_ = trigger;
    return {};
}

void SimulatedDevice::set_data_callback(DataCallback callback) {
    std::scoped_lock lock(config_mutex_);
    data_callback_ = std::move(callback);
}

std::expected<void, core::DeviceError> SimulatedDevice::start_acquisition(core::AcquisitionMode mode) {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (acquiring_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }

    mode_ = mode;
    {
        std::scoped_lock lock(config_mutex_);
        if (replay_cursor_ == replay_doc_.points_per_channel) {
            replay_cursor_ = 0;
        }
    }
    acquiring_ = true;
    acquisition_thread_ = std::jthread([this](std::stop_token stop_tok) {
        acquisition_loop(stop_tok);
    });

    return {};
}

std::expected<void, core::DeviceError> SimulatedDevice::stop_acquisition() {
    if (!acquiring_) {
        return {};
    }
    acquiring_ = false;
    if (acquisition_thread_.joinable()) {
        acquisition_thread_.request_stop();
        acquisition_thread_.join();
    }
    return {};
}

bool SimulatedDevice::is_acquiring() const noexcept {
    return acquiring_;
}

std::expected<void, core::DeviceError> SimulatedDevice::configure_generator(uint32_t period_us, std::span<const uint8_t> pattern) {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (period_us == 0 || pattern.empty() || pattern.size() > protocol::DigitalPattern::editor_position_limit) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    generator_period_us_ = period_us;
    generator_pattern_.assign(pattern.begin(), pattern.end());
    generator_configured_ = true;
    return {};
}

std::expected<void, core::DeviceError> SimulatedDevice::start_generator() {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    generator_running_ = true;
    return {};
}

std::expected<void, core::DeviceError> SimulatedDevice::stop_generator() {
    generator_running_ = false;
    return {};
}

bool SimulatedDevice::is_generator_running() const noexcept {
    return generator_running_;
}

std::expected<std::vector<uint8_t>, core::DeviceError> SimulatedDevice::readback_generator_pattern() {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (!generator_configured_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    return generator_pattern_;
}

std::expected<void, core::ParseError> SimulatedDevice::load_amr_file(const std::filesystem::path& file_path) {
    auto parsed = core::AmrParser::parse_file(file_path);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }

    std::scoped_lock lock(config_mutex_);
    replay_doc_ = std::move(*parsed);
    replay_cursor_ = 0;
    synthetic_mode_ = false;

    // Habilita canais conforme presentes no arquivo
    for (size_t i = 0; i < channels_config_.size(); ++i) {
        channels_config_[i].enabled = (i < replay_doc_.channel_count);
    }

    return {};
}

void SimulatedDevice::set_synthetic_channel(uint8_t ch, const SyntheticChannelParams& params) {
    if (ch >= static_cast<int>(synthetic_params_.size())) {
        return;
    }
    std::scoped_lock lock(config_mutex_);
    synthetic_params_[ch] = params;
}

void SimulatedDevice::acquisition_loop(std::stop_token stop_tok) {
    uint64_t sequence = 0;
    const size_t batch_size = (mode_ == core::AcquisitionMode::Triggered) ? 4000 : 1000;
    double sim_time = 0.0;
    std::condition_variable_any pace;
    std::mutex pace_mutex;
    std::unique_lock pace_lock(pace_mutex);
    auto deadline = std::chrono::steady_clock::now();
#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
    SimulationTimer timer;
    std::stop_callback cancel_timer(stop_tok, [&timer] { timer.cancel(); });
#endif

    while (!stop_tok.stop_requested() && acquiring_) {
        const auto start_time = std::chrono::steady_clock::now();
        const auto sample_rate = core::aggregate_sample_rate_hz(sample_rate_code_.load(std::memory_order_relaxed));

        size_t emitted_points = batch_size;
        if (synthetic_mode_) {
            emit_synthetic_batch(sequence++, sim_time, batch_size, sample_rate);
        } else {
            emitted_points = emit_replay_batch(sequence++, sim_time, batch_size, sample_rate);
            if (!emitted_points && !loop_playback_) {
                acquiring_ = false;
                break;
            }
        }

        if (single_shot_) {
            acquiring_ = false;
            break;
        }

        const double batch_duration_sec = static_cast<double>(emitted_points) / sample_rate;
        sim_time += batch_duration_sec;

        // Keep the 10 ms dispatch floor, but do not speed up slower captures.
        const auto interval = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(std::max(batch_duration_sec, 0.010)));
        deadline += interval;
        if (deadline <= start_time) {
            deadline = start_time + interval;
        }
#if defined(_WIN32) && defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
        if (timer.wait_until(deadline)) {
            continue;
        }
#endif
        pace.wait_until(pace_lock, stop_tok, deadline, [] { return false; });
    }
}

void SimulatedDevice::emit_synthetic_batch(uint64_t seq, double timestamp, size_t batch_size, double sample_rate) {
    core::SampleBatch batch{};
    batch.sequence_id = seq;
    batch.source = core::SignalSource::Simulated;
    batch.timestamp_seconds = timestamp;
    batch.sample_rate_hz = sample_rate;

    decltype(channels_config_) local_cfg;
    decltype(synthetic_params_) local_params;
    DataCallback local_callback = nullptr;

    {
        std::scoped_lock lock(config_mutex_);
        local_cfg = channels_config_;
        local_params = synthetic_params_;
        local_callback = data_callback_;
    }

    if (!local_callback) {
        return;
    }

    constexpr int SYNTHETIC_NOISE_SEED = 1337;
    static std::mt19937 rng(SYNTHETIC_NOISE_SEED);
    std::normal_distribution<float> noise_dist(0.0F, 1.0F);

    const double dt = 1.0 / batch.sample_rate_hz;

    for (size_t ch = 0; ch < local_cfg.size(); ++ch) {
        if (!local_cfg[ch].enabled) {
            continue;
        }

        batch.channels[ch].resize(batch_size);
        const auto& p = local_params[ch];
        const double two_pi_f = 2.0 * std::numbers::pi * p.frequency_hz;

        for (size_t i = 0; i < batch_size; ++i) {
            const double t = timestamp + static_cast<double>(i) * dt;
            float val = 0.0F;

            switch (p.waveform) {
                case SyntheticWaveform::Sine:
                    val = p.amplitude_volts * std::sin(static_cast<float>(two_pi_f * t + p.phase_rad));
                    break;
                case SyntheticWaveform::Square:
                    val = (std::sin(static_cast<float>(two_pi_f * t +
                                                       p.phase_rad)) >= 0.0F)
                              ? p.amplitude_volts
                              : -p.amplitude_volts;
                    break;
                case SyntheticWaveform::Triangle: {
                    double phase = std::fmod(p.frequency_hz * t, 1.0);
                    val = static_cast<float>(p.amplitude_volts * (2.0 * std::abs(2.0 * phase - 1.0) - 1.0));
                    break;
                }
                case SyntheticWaveform::Sawtooth: {
                    double phase = std::fmod(p.frequency_hz * t, 1.0);
                    val = static_cast<float>(p.amplitude_volts * (2.0 * phase - 1.0));
                    break;
                }
                case SyntheticWaveform::Pulse: {
                    constexpr double PULSE_DUTY_CYCLE = 0.2;
                    double phase = std::fmod(p.frequency_hz * t, 1.0);
                    val = (phase < PULSE_DUTY_CYCLE) ? p.amplitude_volts : 0.0F;
                    break;
                }
                case SyntheticWaveform::Noise:
                    val = p.amplitude_volts * noise_dist(rng);
                    break;
            }

            batch.channels[ch][i] = val + p.offset_volts;
        }
    }

    local_callback(batch);
}

size_t SimulatedDevice::emit_replay_batch(uint64_t seq, double timestamp, size_t batch_size, double sample_rate) {
    core::SampleBatch batch{};
    batch.sequence_id = seq;
    batch.source = core::SignalSource::RecordingReplay;
    batch.timestamp_seconds = timestamp;
    batch.time_quality = core::TimeQuality::InterpolatedOrInferred;
    batch.sample_rate_hz = sample_rate;

    DataCallback local_callback = nullptr;
    size_t count = 0;

    {
        std::scoped_lock lock(config_mutex_);
        local_callback = data_callback_;
        const auto total_points = replay_doc_.points_per_channel;
        const auto num_ch = replay_doc_.channel_count;
        if (!local_callback || total_points == 0 || num_ch == 0) {
            return 0;
        }
        if (replay_cursor_ == total_points) {
            if (!loop_playback_) {
                return 0;
            }
            replay_cursor_ = 0;
        }

        count = std::min(batch_size, static_cast<size_t>(total_points) - replay_cursor_);
        batch.has_discontinuity = seq != 0 && replay_cursor_ == 0;
        for (size_t ch = 0; ch < std::min<size_t>(num_ch, batch.channels.size()); ++ch) {
            const auto first = replay_doc_.channels[ch].samples.begin() + replay_cursor_;
            batch.channels[ch].assign(first, first + count);
        }
        replay_cursor_ += count;
    }

    local_callback(batch);
    return count;
}

} // namespace hantek::backends
