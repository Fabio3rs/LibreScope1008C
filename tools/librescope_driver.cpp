#include <windows.h>
#include <setupapi.h>

#include <iostream>
#include <string>
#include <string_view>

namespace {

int windows_error(const char* operation) {
    const auto error = GetLastError();
    std::cerr << operation << ": Windows error " << error << '\n';
    return 1;
}

bool published_inf(std::string_view name) {
    if (!name.starts_with("oem") || !name.ends_with(".inf") || name.size() <= 7)
        return false;
    return name.substr(3, name.size() - 7).find_first_not_of("0123456789") == name.npos;
}

struct DeviceSet {
    HDEVINFO handle = SetupDiGetClassDevsA(nullptr, "USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    ~DeviceSet() {
        if (handle != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(handle);
    }
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 4 || std::string_view(argv[1]) != "--dry-run" ||
        _strnicmp(argv[2], "USB\\VID_0783&PID_5725\\", sizeof("USB\\VID_0783&PID_5725\\") - 1) != 0 ||
        !published_inf(argv[3])) {
        std::cerr << "Usage: librescope_driver --dry-run <Hantek USB instance ID> <oemN.inf>\n";
        return 2;
    }

    DeviceSet devices;
    if (devices.handle == INVALID_HANDLE_VALUE) return windows_error("Enumerate present USB devices");
    SP_DEVINFO_DATA device{};
    device.cbSize = sizeof(device);
    if (!SetupDiOpenDeviceInfoA(devices.handle, argv[2], nullptr, 0, &device))
        return windows_error("Open specified device");

    SP_DEVINSTALL_PARAMS_A options{};
    options.cbSize = sizeof(options);
    if (!SetupDiGetDeviceInstallParamsA(devices.handle, &device, &options))
        return windows_error("Read device installation options");
    const auto length = GetWindowsDirectoryA(options.DriverPath, sizeof(options.DriverPath));
    const std::string suffix = std::string("\\INF\\") + argv[3];
    if (length == 0 || length >= sizeof(options.DriverPath) ||
        suffix.size() >= sizeof(options.DriverPath) - length) {
        std::cerr << "Cannot construct published INF path\n";
        return 1;
    }
    suffix.copy(options.DriverPath + length, suffix.size());
    options.DriverPath[length + suffix.size()] = '\0';
    options.Flags |= DI_ENUMSINGLEINF;
    options.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
    if (!SetupDiSetDeviceInstallParamsA(devices.handle, &device, &options))
        return windows_error("Set driver selection options");
    if (!SetupDiBuildDriverInfoList(devices.handle, &device, SPDIT_COMPATDRIVER))
        return windows_error("Build compatible driver list");
    SP_DRVINFO_DATA_A candidate{};
    candidate.cbSize = sizeof(candidate);
    if (!SetupDiEnumDriverInfoA(devices.handle, &device, SPDIT_COMPATDRIVER, 0, &candidate))
        return windows_error("Find compatible driver in specified INF");
    std::cout << argv[2] << " -> " << argv[3] << " (" << candidate.ProviderName << ")\n";
}
