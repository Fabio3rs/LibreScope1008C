#include "acquisition_session.hpp"

#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/service/acquisition_options.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>

// AcquisitionSession: the digital pattern generator (configure, start, stop,
// readback), through the acquisition device or a dedicated one when idle.
namespace hantek::service {
namespace {
using api::State;
using rpc::reject;

std::string device_error(std::string_view prefix, core::DeviceError error) {
    return std::string(prefix) + std::string(core::to_string(error));
}
} // namespace

core::IDevice* AcquisitionSession::generator_device(std::string& error) {
    if (worker_.joinable() || calibration_status_.busy) {
        error = "stop acquisition or calibration before accessing the generator";
        return nullptr;
    }
    if (!idle_device_) {
        if (config_.device == api::Device::Usb) {
            idle_device_ = std::make_unique<backends::UsbDevice>();
        } else {
            idle_device_ = std::make_unique<backends::SimulatedDevice>();
        }
        if (auto opened = idle_device_->open(); !opened) {
            error = device_error("failed to open device: ", opened.error());
            idle_device_.reset();
            return nullptr;
        }
    }
    return idle_device_.get();
}

void AcquisitionSession::release_generator_device() {
    if (idle_device_) {
        idle_device_->close();
        idle_device_.reset();
    }
    generator_.configured = false;
    generator_.points = 0;
    generator_.period_us = 0;
    generator_pattern_.clear();
    generator_.origin = api::GeneratorOrigin::Unknown;
    generator_.error.clear();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::generator_failure(std::string message) {
    generator_.origin = api::GeneratorOrigin::Unknown;
    generator_.error = message;
    return reject(std::move(message));
}

rpc::Result<api::ServiceStatus> AcquisitionSession::configure_generator(const api::GeneratorConfig& c) {
    std::scoped_lock lock(mutex_);
    refresh();
    if (generator_.output_uncertain) {
        return reject("confirm generator stop before configuring");
    }
    if (c.period_us < 1 || c.pattern.empty() ||
        c.pattern.size() > protocol::DigitalPattern::editor_position_limit) {
        return generator_failure("invalid generator configuration parameters");
    }
    std::string error;
    auto* device = generator_device(error);
    if (!device) {
        return generator_failure(error);
    }
    if (auto configured = device->configure_generator(c.period_us, c.pattern); !configured) {
        generator_.configured = false;
        return generator_failure(device_error("configure failed: ", configured.error()));
    }
    generator_.period_us = c.period_us;
    generator_.points = static_cast<std::uint32_t>(c.pattern.size());
    generator_pattern_ = c.pattern;
    generator_.configured = true;
    generator_.origin = api::GeneratorOrigin::InferredConfirmed;
    generator_.error.clear();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::start_generator() {
    std::scoped_lock lock(mutex_);
    refresh();
    if (generator_.output_uncertain) {
        return reject("confirm generator stop before starting");
    }
    if (!generator_.configured) {
        return reject("configure the generator before starting");
    }
    std::string error;
    auto* device = generator_device(error);
    if (!device) {
        return generator_failure(error);
    }
    if (auto started = device->start_generator(); !started) {
        generator_.output_uncertain = true;
        return generator_failure(device_error("start failed: ", started.error()));
    }
    generator_.running = true;
    generator_.origin = api::GeneratorOrigin::InferredConfirmed;
    generator_.error.clear();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::stop_generator() {
    std::scoped_lock lock(mutex_);
    refresh();
    if (idle_device_ && !idle_device_->is_connected()) {
        release_generator_device();
    }
    std::string error;
    auto* device = generator_device(error);
    if (!device) {
        return generator_failure(error);
    }
    if (auto stopped = device->stop_generator(); !stopped) {
        generator_.output_uncertain = true;
        return generator_failure(device_error("stop failed: ", stopped.error()));
    }
    generator_.running = false;
    generator_.output_uncertain = false;
    generator_.origin = api::GeneratorOrigin::InferredConfirmed;
    generator_.error.clear();
    return status_locked();
}

rpc::Result<api::GeneratorReadback> AcquisitionSession::readback_generator() {
    std::scoped_lock lock(mutex_);
    refresh();
    if (generator_.output_uncertain) {
        return reject("confirm generator stop before readback");
    }
    std::string error;
    auto* device = generator_device(error);
    if (!device) {
        generator_.origin = api::GeneratorOrigin::Unknown;
        generator_.error = error;
        return reject(error);
    }
    auto pattern = device->readback_generator_pattern();
    if (!pattern) {
        if (pattern.error() == core::DeviceError::NotSupported) {
            return api::GeneratorReadback{status_locked(), false, {}};
        }
        generator_.origin = api::GeneratorOrigin::Unknown;
        generator_.error = device_error("readback failed: ", pattern.error());
        return reject(generator_.error);
    }
    if (generator_pattern_ != *pattern) {
        generator_.configured = false;
    }
    generator_pattern_ = std::move(*pattern);
    generator_.points = static_cast<std::uint32_t>(generator_pattern_.size());
    generator_.origin = api::GeneratorOrigin::DeviceReported;
    generator_.error.clear();
    return api::GeneratorReadback{status_locked(), true, generator_pattern_};
}

} // namespace hantek::service
