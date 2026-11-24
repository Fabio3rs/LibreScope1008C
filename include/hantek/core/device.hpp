#pragma once

#include <cstdint>
#include <functional>
#include <expected>
#include <memory>
#include <span>
#include <vector>
#include "hantek/core/errors.hpp"
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::core {

class IDevice {
public:
    virtual ~IDevice() = default;

    // Gerenciamento de ciclo de vida da conexão
    virtual std::expected<void, DeviceError> open() = 0;
    virtual void close() = 0;
    [[nodiscard]] virtual bool is_connected() const noexcept = 0;

    // Metadados do dispositivo
    [[nodiscard]] virtual std::expected<DeviceInfo, DeviceError> get_device_info() const = 0;

    // Configuração dos canais analógicos
    virtual std::expected<void, DeviceError> configure_channel(uint8_t channel_idx, const ChannelConfig& config) = 0;
    virtual std::expected<void, DeviceError> configure_sample_rate(SampleRateCode rate) = 0;
    virtual std::expected<void, DeviceError> configure_trigger(const TriggerConfig& trigger) = 0;

    // Callbacks de streaming de dados
    using DataCallback = std::function<void(const SampleBatch&)>;
    virtual void set_data_callback(DataCallback callback) = 0;

    // Controle de aquisição
    virtual std::expected<void, DeviceError> start_acquisition(AcquisitionMode mode) = 0;
    virtual std::expected<void, DeviceError> stop_acquisition() = 0;
    [[nodiscard]] virtual bool is_acquiring() const noexcept = 0;

    // Gerador de sinais programável
    virtual std::expected<void, DeviceError> configure_generator(uint32_t period_us, std::span<const uint8_t> pattern) = 0;
    virtual std::expected<void, DeviceError> start_generator() = 0;
    virtual std::expected<void, DeviceError> stop_generator() = 0;
    [[nodiscard]] virtual bool is_generator_running() const noexcept = 0;
    virtual std::expected<std::vector<uint8_t>, DeviceError> readback_generator_pattern() {
        return std::unexpected(DeviceError::NotSupported);
    }
};

} // namespace hantek::core
