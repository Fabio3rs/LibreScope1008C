#pragma once

#if __has_include(<libusb-1.0/libusb.h>)
#include <libusb-1.0/libusb.h>
#elif __has_include(<libusb.h>)
#include <libusb.h>
#else
#error "libusb header not found"
#endif

#include <algorithm>
#include <array>
#include <expected>
#include <string>
#include <span>
#include <limits>
#include "hantek/protocol/transport.hpp"
#include "hantek/core/errors.hpp"
#include "hantek/core/types.hpp"

namespace hantek::backends {

class UsbTransport : public protocol::ITransport {
public:
    static constexpr uint16_t VENDOR_ID  = core::DeviceInfo::HANTEK_1008C_VENDOR_ID;
    static constexpr uint16_t PRODUCT_ID = core::DeviceInfo::HANTEK_1008C_PRODUCT_ID;
    static constexpr uint8_t  EP_BULK_OUT = 0x02;
    static constexpr uint8_t  EP_BULK_IN  = 0x81;
    static constexpr int      INTERFACE_NUMBER = 0;

    UsbTransport() = default;
    ~UsbTransport() override {
        close();
    }

    // Proíbe cópia
    UsbTransport(const UsbTransport&) = delete;
    UsbTransport& operator=(const UsbTransport&) = delete;

    std::expected<void, core::DeviceError> open(uint16_t vid = VENDOR_ID, uint16_t pid = PRODUCT_ID) {
        if (dev_handle_) {
            return std::unexpected(core::DeviceError::DeviceBusy);
        }

        int rc = libusb_init(&ctx_);
        if (rc < 0) {
            return std::unexpected(device_error(rc));
        }

        libusb_device** devices = nullptr;
        const auto count = libusb_get_device_list(ctx_, &devices);
        if (count < 0) {
            close();
            return std::unexpected(device_error(static_cast<int>(count)));
        }
        rc = LIBUSB_ERROR_NO_DEVICE;
        for (ssize_t i = 0; i < count; ++i) {
            libusb_device_descriptor descriptor{};
            if (libusb_get_device_descriptor(devices[i], &descriptor) == 0 &&
                descriptor.idVendor == vid && descriptor.idProduct == pid) {
                rc = libusb_open(devices[i], &dev_handle_);
                break;
            }
        }
        libusb_free_device_list(devices, 1);
        if (rc < 0) {
            close();
            return std::unexpected(device_error(rc));
        }

#ifdef __linux__
        // libusb reattaches the original kernel driver on release.
        rc = libusb_set_auto_detach_kernel_driver(dev_handle_, 1);
        if (rc < 0 && rc != LIBUSB_ERROR_NOT_SUPPORTED) {
            close();
            return std::unexpected(device_error(rc));
        }
#endif
        rc = libusb_claim_interface(dev_handle_, INTERFACE_NUMBER);
        if (rc < 0) {
            close();
            return std::unexpected(device_error(rc));
        }
        claimed_ = true;
        return {};
    }

    void close() {
        if (dev_handle_) {
            if (claimed_) {
                libusb_release_interface(dev_handle_, INTERFACE_NUMBER);
            }
            claimed_ = false;
            libusb_close(dev_handle_);
            dev_handle_ = nullptr;
        }
        if (ctx_) {
            libusb_exit(ctx_);
            ctx_ = nullptr;
        }
    }

    [[nodiscard]] bool is_open() const noexcept {
        return dev_handle_ != nullptr;
    }

    [[nodiscard]] std::string serial_number() const {
        if (!dev_handle_) {
            return {};
        }
        libusb_device_descriptor descriptor{};
        if (libusb_get_device_descriptor(libusb_get_device(dev_handle_),
                                         &descriptor) < 0 ||
            descriptor.iSerialNumber == 0) {
            return {};
        }
        constexpr int SERIAL_DESCRIPTOR_BUFFER_BYTES = 256;
        std::array<unsigned char, SERIAL_DESCRIPTOR_BUFFER_BYTES> serial{};
        const auto length = libusb_get_string_descriptor_ascii(
            dev_handle_, descriptor.iSerialNumber, serial.data(), static_cast<int>(serial.size()));
        if (length <= 0 || static_cast<size_t>(length) > serial.size()) {
            return {};
        }
        const auto end = serial.begin() + length;
        // The ASCII descriptor can contain control bytes on this device.
        if (!std::all_of(serial.begin(), end, [](unsigned char byte) {
                return byte >= 0x20 && byte <= 0x7e;
            })) {
            return {};
        }
        return {reinterpret_cast<const char*>(serial.data()), static_cast<size_t>(length)};
    }

    std::expected<void, core::DeviceError> write_bulk(
        std::span<const uint8_t> data,
        uint32_t timeout_ms = DEFAULT_BULK_TIMEOUT_MS
    ) override {
        if (!dev_handle_) {
            return std::unexpected(core::DeviceError::InvalidState);
        }

        if (data.size() >
            static_cast<size_t>(std::numeric_limits<int>::max())) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }

        int transferred = 0;
        int rc = libusb_bulk_transfer(
            dev_handle_,
            EP_BULK_OUT,
            const_cast<unsigned char*>(data.data()),
            static_cast<int>(data.size()),
            &transferred,
            timeout_ms
        );

        if (rc < 0) {
            return std::unexpected(device_error(rc));
        }
        if (static_cast<size_t>(transferred) != data.size()) {
            return std::unexpected(core::DeviceError::CommunicationFailed);
        }

        return {};
    }

    std::expected<size_t, core::DeviceError> read_bulk(
        std::span<uint8_t> buffer,
        uint32_t timeout_ms = DEFAULT_BULK_TIMEOUT_MS
    ) override {
        if (!dev_handle_) {
            return std::unexpected(core::DeviceError::InvalidState);
        }

        if (buffer.size() >
            static_cast<size_t>(std::numeric_limits<int>::max())) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }

        int transferred = 0;
        int rc = libusb_bulk_transfer(
            dev_handle_,
            EP_BULK_IN,
            buffer.data(),
            static_cast<int>(buffer.size()),
            &transferred,
            timeout_ms
        );

        if (rc < 0) {
            return std::unexpected(device_error(rc));
        }
        return static_cast<size_t>(transferred);
    }

private:
    static core::DeviceError device_error(int rc) noexcept {
        using E = core::DeviceError;
        switch (rc) {
        case LIBUSB_ERROR_ACCESS: return E::AccessDenied;
        case LIBUSB_ERROR_BUSY: return E::DeviceBusy;
        case LIBUSB_ERROR_NO_DEVICE: return E::DeviceNotFound;
        case LIBUSB_ERROR_TIMEOUT: return E::Timeout;
        case LIBUSB_ERROR_NOT_SUPPORTED: return E::NotSupported;
        case LIBUSB_ERROR_INVALID_PARAM: return E::InvalidParameter;
        case LIBUSB_ERROR_OVERFLOW: return E::BufferOverflow;
        default: return E::CommunicationFailed;
        }
    }

    bool claimed_{false};
    libusb_context* ctx_{nullptr};
    libusb_device_handle* dev_handle_{nullptr};
};

} // namespace hantek::backends
