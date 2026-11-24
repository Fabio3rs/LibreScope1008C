#pragma once

#include <string_view>
#include <system_error>

namespace hantek::core {

enum class DeviceError {
    None = 0,
    DeviceNotFound,
    AccessDenied,
    DeviceBusy,
    Timeout,
    CommunicationFailed,
    InvalidParameter,
    InvalidState,
    BufferOverflow,
    NotSupported,
    HardwareFault,
    IoError,
    InvalidAdcData,
    OperationCancelled,
    DiskSpaceLow
};

[[nodiscard]] constexpr std::string_view to_string(DeviceError err) noexcept {
    switch (err) {
        case DeviceError::None: return "No error";
        case DeviceError::DeviceNotFound: return "Device not found";
        case DeviceError::AccessDenied: return "Access denied (permission or driver issue)";
        case DeviceError::DeviceBusy: return "Device busy";
        case DeviceError::Timeout: return "Operation timed out";
        case DeviceError::CommunicationFailed: return "USB communication failed";
        case DeviceError::InvalidParameter: return "Invalid parameter";
        case DeviceError::InvalidState: return "Invalid state for requested operation";
        case DeviceError::BufferOverflow: return "Buffer overflow";
        case DeviceError::NotSupported: return "Operation not supported";
        case DeviceError::HardwareFault: return "Hardware fault or unexpected response";
        case DeviceError::IoError: return "I/O error";
        case DeviceError::InvalidAdcData: return "Invalid ADC data in triggered capture";
        case DeviceError::OperationCancelled: return "Operation cancelled";
        case DeviceError::DiskSpaceLow: return "Free disk space below recording reserve";
    }
    return "Unknown device error";
}

} // namespace hantek::core
