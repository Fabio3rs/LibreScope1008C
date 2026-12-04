#pragma once

#include <thread>
#include <optional>
#include <condition_variable>
#include <atomic>
#include <mutex>
#include <vector>
#include <array>
#include <memory>
#include "hantek/core/device.hpp"
#include "hantek/calibration/usb_profile.hpp"
#include "hantek/backends/usb_transport.hpp"
#include "hantek/protocol/commands.hpp"
#include "hantek/protocol/packets.hpp"

namespace hantek::backends {

class UsbDevice : public core::IDevice {
public:
    enum class Samples { RawAndVolts, RawOnly, VoltsOnly };
    explicit UsbDevice(Samples samples = Samples::RawAndVolts,
                       core::AcquisitionMode initial_mode = core::AcquisitionMode::Triggered);
    explicit UsbDevice(std::unique_ptr<protocol::ITransport> transport, Samples samples = Samples::RawAndVolts,
                       core::AcquisitionMode initial_mode = core::AcquisitionMode::Triggered);
    ~UsbDevice() override;

    // Proíbe cópia
    UsbDevice(const UsbDevice&) = delete;
    UsbDevice& operator=(const UsbDevice&) = delete;

    std::expected<void, core::DeviceError> open() override;
    std::expected<void, core::DeviceError> open_for_diagnostics();
    void close() override;
    [[nodiscard]] bool is_connected() const noexcept override;

    [[nodiscard]] std::expected<core::DeviceInfo, core::DeviceError> get_device_info() const override;

    std::expected<void, core::DeviceError> configure_channel(uint8_t ch, const core::ChannelConfig& config) override;
    std::expected<void, core::DeviceError> configure_sample_rate(core::SampleRateCode rate) override;
    std::expected<void, core::DeviceError> configure_trigger(const core::TriggerConfig& trigger) override;

    void set_data_callback(DataCallback callback) override;

    std::expected<void, core::DeviceError> start_acquisition(core::AcquisitionMode mode) override;
    std::expected<void, core::DeviceError> start_acquisition(core::AcquisitionMode mode, uint64_t first_sequence);
    std::expected<void, core::DeviceError> stop_acquisition() override;
    [[nodiscard]] bool is_acquiring() const noexcept override;

    std::expected<void, core::DeviceError> configure_generator(uint32_t period_us, std::span<const uint8_t> pattern) override;
    std::expected<void, core::DeviceError> start_generator() override;
    std::expected<void, core::DeviceError> stop_generator() override;
    [[nodiscard]] bool is_generator_running() const noexcept override;
    std::expected<std::vector<uint8_t>, core::DeviceError> readback_generator_pattern() override;

    // Diagnósticos e propriedades de hardware auditadas no protocolo USB
    struct FactoryCalibration {
        std::array<uint8_t, protocol::ZERO_CALIBRATION_BYTES> offset_bytes{};
        std::array<uint8_t, protocol::AMPLITUDE_CALIBRATION_BYTES> amplitude_bytes{};
    };
    std::expected<FactoryCalibration, core::DeviceError> read_factory_calibration();
    using Calibration = calibration::UsbProfile;
    std::expected<Calibration, core::DeviceError> calibrate_zero(std::stop_token stop);
    std::expected<void, core::DeviceError> calibrate_point(Calibration& profile, uint8_t channel,
        core::VoltageRange range, double reference_volts, std::stop_token stop);
    std::expected<void, core::DeviceError> calibrate_amplitude(Calibration& profile, uint8_t channel,
        core::VoltageRange range, double reference_volts, std::stop_token stop);
    std::expected<void, core::DeviceError> set_calibration(const Calibration& profile);
    [[nodiscard]] core::ChannelTransform channel_transform(uint8_t channel) const;
    std::expected<double, core::DeviceError> read_temperature();
    std::expected<protocol::ArmVersion, core::DeviceError> read_arm_version();
    std::expected<uint16_t, core::DeviceError> read_cal_temperature();
    struct ContinuousUsbTiming {
        uint64_t queries;
        uint64_t drains;
        uint64_t max_query_ns;
        uint64_t max_drain_ns;
    };
    void enable_usb_timing() noexcept { usb_timing_enabled_ = true; }
    [[nodiscard]] ContinuousUsbTiming continuous_usb_timing() const noexcept {
        return {continuous_queries_.load(std::memory_order_relaxed),
                continuous_drains_.load(std::memory_order_relaxed),
                max_continuous_query_ns_.load(std::memory_order_relaxed),
                max_continuous_drain_ns_.load(std::memory_order_relaxed)};
    }

    struct RangeUsbTiming {
        uint64_t attempts;
        uint64_t max_out_ns;
        uint64_t max_in_ns;
    };
    [[nodiscard]] RangeUsbTiming range_usb_timing() const noexcept {
        return {range_attempts_.load(std::memory_order_relaxed),
                max_range_out_ns_.load(std::memory_order_relaxed),
                max_range_in_ns_.load(std::memory_order_relaxed)};
    }

    struct FailedUsbExchange {
        uint8_t opcode;
        bool inbound;
    };
    [[nodiscard]] std::optional<FailedUsbExchange> failed_usb_exchange() const noexcept {
        const auto failure = failed_exchange_.load();
        if (!failure) {
            return std::nullopt;
        }
        return FailedUsbExchange{static_cast<uint8_t>(failure), (failure & FAILED_EXCHANGE_IN_FLAG) != 0};
    }

    // Valid after stop, including failed sessions. Reset on the next start.
    [[nodiscard]] size_t unpublished_stream_bytes() const noexcept { return unpublished_stream_bytes_.load(); }
    [[nodiscard]] size_t cancelled_window_bytes() const noexcept { return cancelled_window_bytes_.load(); }
    [[nodiscard]] uint16_t first_nonzero_scan_count() const noexcept { return first_nonzero_scan_count_.load(); }
    [[nodiscard]] uint16_t last_oversize_scan_count() const noexcept { return last_oversize_scan_count_.load(); }
    [[nodiscard]] uint64_t quarantined_scan_packets() const noexcept { return quarantined_scan_packets_.load(); }
    [[nodiscard]] uint64_t discarded_windows() const noexcept { return discarded_windows_.load(); }
    [[nodiscard]] bool discarded_since(uint64_t sequence) const noexcept {
        return discarded_windows() && last_discarded_sequence_.load() >= sequence;
    }

private:
    using Result = std::expected<void, core::DeviceError>;
    static constexpr int FAILED_EXCHANGE_OUT_FLAG = 0x100;
    static constexpr int FAILED_EXCHANGE_IN_FLAG = 0x200;
    static constexpr int DEFAULT_COMMAND_TIMEOUT_MS = 500;
    Result triggered_acquisition_loop(std::stop_token stop_tok, uint64_t first_sequence);
    Result start_continuous(core::AcquisitionMode mode, std::stop_token stop);
    Result continuous_acquisition_loop(core::AcquisitionMode mode, std::stop_token stop, uint64_t first_sequence);
    Result ping();
    std::expected<void, core::DeviceError> open_session(bool apply_configuration);
    std::expected<void, core::DeviceError> sync_hardware_configuration();
    std::expected<bool, core::DeviceError> append_bank(
        uint8_t bank_id, std::vector<uint8_t>& bytes, std::stop_token stop_tok);
    struct CalibrationWindow {
        Calibration::RangeValues mean{};
        Calibration::RangeValues minimum{};
        Calibration::RangeValues maximum{};
    };
    using CalibrationWindows = std::array<CalibrationWindow, 3>;
    std::expected<CalibrationWindows, core::DeviceError> measure_calibration(
        std::span<const core::VoltageRange> ranges, bool grounded, std::string& identity, std::stop_token stop);
    std::expected<CalibrationWindow, core::DeviceError> capture_calibration_window(std::stop_token stop);
    [[nodiscard]] core::ChannelTransform calibrated_transform(uint8_t channel) const;
    std::expected<FactoryCalibration, core::DeviceError> read_factory_calibration_locked();
    std::expected<std::string, core::DeviceError> calibration_identity(bool use_factory_tables);

    // Callers hold io_mutex_ through each command/response group.
    std::expected<size_t, core::DeviceError> exchange(std::span<const uint8_t> command,
        std::span<uint8_t> reply, size_t minimum_size, uint32_t timeout_ms = DEFAULT_COMMAND_TIMEOUT_MS);
    Result acknowledge(std::span<const uint8_t> command);
    Result apply_position(const std::array<uint8_t, protocol::HORIZONTAL_TRIGGER_COMMAND_BYTES>& position);
    void watchdog_loop(std::stop_token stop);
    Result keepalive_if_due();
    std::chrono::steady_clock::time_point next_keepalive_;
    void note_error(core::DeviceError error);
    void join_acquisition();
    Result publish(std::span<const uint8_t> bytes, uint64_t sequence,
                 core::AcquisitionMode mode, std::chrono::steady_clock::time_point start);
    std::mutex lifecycle_mutex_;
    mutable std::mutex io_mutex_;
    std::mutex wait_mutex_;
    std::condition_variable_any wake_;
    std::atomic<core::DeviceError> session_error_{core::DeviceError::None};
    std::jthread watchdog_;
    std::string firmware_version_;
    std::unique_ptr<protocol::ITransport> transport_{nullptr};
    const Samples samples_;
    std::atomic<size_t> unpublished_stream_bytes_{0};
    std::atomic<uint16_t> failed_exchange_{0}; // Opcode in the low byte, transfer direction in the high byte.
    std::atomic<size_t> cancelled_window_bytes_{0};
    std::atomic<uint16_t> first_nonzero_scan_count_{0};
    std::atomic<uint16_t> last_oversize_scan_count_{0};
    std::atomic<uint64_t> quarantined_scan_packets_{0};
    std::atomic<uint64_t> discarded_windows_{0};
    std::atomic<uint64_t> last_discarded_sequence_{0};
    std::atomic<bool> connected_{false};
    std::atomic<bool> acquiring_{false};
    // Enable before opening the device. A2 can be sent during initial configuration.
    bool usb_timing_enabled_{false};
    std::atomic<uint64_t> range_attempts_{0};
    std::atomic<uint64_t> max_range_out_ns_{0};
    std::atomic<uint64_t> max_range_in_ns_{0};
    std::atomic<uint64_t> continuous_queries_{0};
    std::atomic<uint64_t> continuous_drains_{0};
    std::atomic<uint64_t> max_continuous_query_ns_{0};
    std::atomic<uint64_t> max_continuous_drain_ns_{0};
    std::atomic<bool> generator_running_{false};
    std::atomic<bool> generator_configured_{false};
    uint32_t generator_period_us_{50};
    std::vector<uint8_t> generator_pattern_{};

    // Wire state confirmed in the current USB session, protected by io_mutex_.
    struct HardwareConfiguration {
        std::array<uint8_t, 2> count;
        std::array<uint8_t, protocol::CHANNEL_SETTINGS_COMMAND_BYTES> mask;
        std::array<uint8_t, 2> rate;
        std::array<uint8_t, protocol::CHANNEL_SETTINGS_COMMAND_BYTES> ranges;
    };
    std::optional<HardwareConfiguration> applied_;
    std::optional<Calibration> calibration_;
    bool ground_unconfirmed_{false}; // Protected by io_mutex_. Survives a transport reopen.
    std::optional<uint16_t> applied_trigger_level_;
    std::optional<std::array<uint8_t, 3>> applied_trigger_info_;
    std::optional<std::array<uint8_t, protocol::HORIZONTAL_TRIGGER_COMMAND_BYTES>> applied_position_;

    core::SampleRateCode sample_rate_{core::SampleRateCode::Rate_200kSa};
    core::AcquisitionMode configuration_mode_{core::AcquisitionMode::Triggered};
    core::TriggerConfig trigger_config_{};
    std::array<core::ChannelConfig, protocol::ANALOG_INPUT_CHANNELS> channels_config_{};

    mutable std::mutex config_mutex_;
    DataCallback data_callback_{nullptr};

    std::jthread worker_thread_;
};

} // namespace hantek::backends
