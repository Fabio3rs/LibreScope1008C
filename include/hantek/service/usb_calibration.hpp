#pragma once

#include "hantek/calibration/usb_profile.hpp"

#include <expected>
#include <filesystem>
#include <string>

namespace hantek::service {

std::expected<calibration::UsbProfile, std::string>
read_usb_calibration(const std::filesystem::path& file);

std::expected<void, std::string> write_usb_calibration(
    const std::filesystem::path& file, const calibration::UsbProfile& profile);

} // namespace hantek::service
