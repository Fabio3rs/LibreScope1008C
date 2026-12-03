#pragma once

#include <thread>
#include <atomic>
#include <mutex>
#include <vector>
#include <array>
#include <filesystem>
#include "hantek/core/device.hpp"
#include "hantek/core/amr_parser.hpp"

namespace hantek::backends {

enum class SyntheticWaveform {
    Sine,
    Square,
    Triangle,
    Sawtooth,
    Pulse,
    Noise
};

struct SyntheticChannelParams {
    static constexpr float DEFAULT_AMPLITUDE_V = 5.0F;

    SyntheticWaveform waveform{SyntheticWaveform::Sine};
    float frequency_hz{100.0F};
    float amplitude_volts{DEFAULT_AMPLITUDE_V};
    float offset_volts{0.0F};
    float phase_rad{0.0F};
};

class SimulatedDevice : public core::IDevice {
public:
    SimulatedDevice();
    ~SimulatedDevice() override;

    // IDevice lifecycle
    std::expected<void, core::DeviceError> open() override;
    void close() override;
    [[nodiscard]] bool is_connected() const noexcept override;

    [[nodiscard]] std::expected<core::DeviceInfo, core::DeviceError> get_device_info() const override;

    std::expected<void, core::DeviceError> configure_channel(uint8_t ch, const core::ChannelConfig& config) override;
    void set_enabled_channels(uint8_t mask);
    std::expected<void, core::DeviceError> configure_sample_rate(core::SampleRateCode rate) override;
    std::expected<void, core::DeviceError> configure_trigger(const core::TriggerConfig& trigger) override;

    void set_data_callback(DataCallback callback) override;

    std::expected<void, core::DeviceError> start_acquisition(core::AcquisitionMode mode) override;
    std::expected<void, core::DeviceError> stop_acquisition() override;
    [[nodiscard]] bool is_acquiring() const noexcept override;

    std::expected<void, core::DeviceError> configure_generator(uint32_t period_us, std::span<const uint8_t> pattern) override;
    std::expected<void, core::DeviceError> start_generator() override;
    std::expected<void, core::DeviceError> stop_generator() override;
    [[nodiscard]] bool is_generator_running() const noexcept override;
    std::expected<std::vector<uint8_t>, core::DeviceError> readback_generator_pattern() override;

    // Recursos específicos de simulação
    std::expected<void, core::ParseError> load_amr_file(const std::filesystem::path& file_path);
    void set_loop_playback(bool loop) noexcept { loop_playback_ = loop; }
    void set_single_shot(bool single) noexcept { single_shot_ = single; }
    [[nodiscard]] bool is_single_shot() const noexcept { return single_shot_; }
    void set_synthetic_channel(uint8_t ch, const SyntheticChannelParams& params);
    void use_synthetic_mode(bool enable) noexcept { synthetic_mode_ = enable; }

private:
    static constexpr uint32_t DEFAULT_GENERATOR_PERIOD_US = 50;

    void acquisition_loop(std::stop_token stop_tok);
    void emit_synthetic_batch(uint64_t seq, double timestamp, size_t batch_size, double sample_rate);
    size_t emit_replay_batch(uint64_t seq, double timestamp, size_t batch_size, double sample_rate);

    std::atomic<bool> connected_{false};
    std::atomic<bool> acquiring_{false};
    std::atomic<bool> generator_running_{false};
    std::atomic<bool> generator_configured_{false};
    uint32_t generator_period_us_{DEFAULT_GENERATOR_PERIOD_US};
    std::vector<uint8_t> generator_pattern_{};
    std::atomic<bool> loop_playback_{true};
    std::atomic<bool> synthetic_mode_{true};
    std::atomic<bool> single_shot_{false};

    core::AcquisitionMode mode_{core::AcquisitionMode::Triggered};
    std::atomic<core::SampleRateCode> sample_rate_code_{core::SampleRateCode::Rate_200kSa};
    core::TriggerConfig trigger_config_{};
    std::array<core::ChannelConfig, core::SampleBatch::CHANNEL_SLOTS> channels_config_{};
    std::array<SyntheticChannelParams, core::SampleBatch::CHANNEL_SLOTS> synthetic_params_{};

    core::AmrDocument replay_doc_{};
    size_t replay_cursor_{0};

    mutable std::mutex config_mutex_;
    DataCallback data_callback_{nullptr};

    std::jthread acquisition_thread_;
};

} // namespace hantek::backends
