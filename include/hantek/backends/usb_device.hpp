#pragma once

#include <thread>
#include <atomic>
#include <mutex>
#include <vector>
#include <array>
#include <memory>
#include "hantek/core/device.hpp"
#include "hantek/backends/usb_transport.hpp"
#include "hantek/protocol/commands.hpp"
#include "hantek/protocol/packets.hpp"

namespace hantek::backends {

class UsbDevice : public core::IDevice {
public:
    UsbDevice();
    explicit UsbDevice(std::unique_ptr<protocol::ITransport> transport);
    ~UsbDevice() override;

    // Proíbe cópia
    UsbDevice(const UsbDevice&) = delete;
    UsbDevice& operator=(const UsbDevice&) = delete;

    std::expected<void, core::DeviceError> open() override;
    void close() override;
    [[nodiscard]] bool is_connected() const noexcept override;

    [[nodiscard]] std::expected<core::DeviceInfo, core::DeviceError> get_device_info() const override;

    std::expected<void, core::DeviceError> configure_channel(uint8_t ch, const core::ChannelConfig& config) override;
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

    // Diagnósticos e propriedades de hardware auditadas no protocolo USB
    std::expected<double, core::DeviceError> read_temperature();
    std::expected<protocol::ArmVersion, core::DeviceError> read_arm_version();
    std::expected<uint16_t, core::DeviceError> read_cal_temperature();

private:
    void triggered_acquisition_loop(std::stop_token stop_tok);
    void roll_acquisition_loop(std::stop_token stop_tok);
    std::expected<void, core::DeviceError> sync_hardware_configuration();
    std::expected<std::vector<uint8_t>, core::DeviceError> read_bank(uint8_t bank_id, std::stop_token stop_tok);

    std::unique_ptr<protocol::ITransport> transport_{nullptr};
    std::atomic<bool> connected_{false};
    std::atomic<bool> acquiring_{false};
    std::atomic<bool> generator_running_{false};

    core::AcquisitionMode mode_{core::AcquisitionMode::Triggered};
    core::SampleRateCode sample_rate_{core::SampleRateCode::Rate_200kSa};
    core::TriggerConfig trigger_config_{};
    std::array<core::ChannelConfig, 8> channels_config_{};

    mutable std::mutex config_mutex_;
    DataCallback data_callback_{nullptr};

    std::jthread worker_thread_;
};

} // namespace hantek::backends
