#pragma once

#if __has_include(<libusb-1.0/libusb.h>)
#include <libusb-1.0/libusb.h>
#elif __has_include(<libusb.h>)
#include <libusb.h>
#else
#error "libusb header not found"
#endif

#include <expected>
#include <span>
#include <string_view>
#include "hantek/protocol/transport.hpp"
#include "hantek/core/errors.hpp"

namespace hantek::backends {

class UsbTransport : public protocol::ITransport {
public:
    static constexpr uint16_t VENDOR_ID  = 0x0783;
    static constexpr uint16_t PRODUCT_ID = 0x5725;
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
            return std::unexpected(core::DeviceError::CommunicationFailed);
        }

        dev_handle_ = libusb_open_device_with_vid_pid(ctx_, vid, pid);
        if (!dev_handle_) {
            libusb_exit(ctx_);
            ctx_ = nullptr;
            return std::unexpected(core::DeviceError::DeviceNotFound);
        }

#ifndef _WIN32
        // Em Linux, se o kernel tiver anexado um driver padrão, desconecta
        if (libusb_kernel_driver_active(dev_handle_, INTERFACE_NUMBER) == 1) {
            libusb_detach_kernel_driver(dev_handle_, INTERFACE_NUMBER);
        }
#endif

        rc = libusb_claim_interface(dev_handle_, INTERFACE_NUMBER);
        if (rc < 0) {
            libusb_close(dev_handle_);
            dev_handle_ = nullptr;
            libusb_exit(ctx_);
            ctx_ = nullptr;
            return std::unexpected(core::DeviceError::AccessDenied);
        }

        return {};
    }

    void close() {
        if (dev_handle_) {
            libusb_release_interface(dev_handle_, INTERFACE_NUMBER);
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

    std::expected<void, core::DeviceError> write_bulk(
        std::span<const uint8_t> data,
        uint32_t timeout_ms = 1000
    ) override {
        if (!dev_handle_) {
            return std::unexpected(core::DeviceError::InvalidState);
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

        if (rc == LIBUSB_ERROR_TIMEOUT) {
            return std::unexpected(core::DeviceError::Timeout);
        }
        if (rc < 0 || static_cast<size_t>(transferred) != data.size()) {
            return std::unexpected(core::DeviceError::CommunicationFailed);
        }

        return {};
    }

    std::expected<size_t, core::DeviceError> read_bulk(
        std::span<uint8_t> buffer,
        uint32_t timeout_ms = 1000
    ) override {
        if (!dev_handle_) {
            return std::unexpected(core::DeviceError::InvalidState);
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

        if (rc == LIBUSB_ERROR_TIMEOUT) {
            return std::unexpected(core::DeviceError::Timeout);
        }
        if (rc < 0) {
            return std::unexpected(core::DeviceError::CommunicationFailed);
        }

        return static_cast<size_t>(transferred);
    }

private:
    libusb_context* ctx_{nullptr};
    libusb_device_handle* dev_handle_{nullptr};
};

} // namespace hantek::backends
