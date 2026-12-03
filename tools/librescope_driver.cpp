#include <windows.h>
#include <setupapi.h>
#include <newdev.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <tlhelp32.h>

#include <iostream>
#include <bit>
#include <string>
#include <string_view>

namespace {

int windows_error(const char* operation) {
    const auto error = GetLastError();
    std::cerr << operation << ": Windows error " << error << '\n';
    return 1;
}

bool published_inf(std::string_view name) {
    constexpr std::string_view PREFIX = "oem";
    constexpr std::string_view EXTENSION = ".inf";
    constexpr auto AFFIX_LENGTH = PREFIX.size() + EXTENSION.size();
    if (!name.starts_with(PREFIX) || !name.ends_with(EXTENSION) || name.size() <= AFFIX_LENGTH) {
        return false;
    }
    return name.substr(PREFIX.size(), name.size() - AFFIX_LENGTH).find_first_not_of("0123456789") == name.npos;
}

struct DeviceSet {
    HDEVINFO handle = SetupDiGetClassDevsA(nullptr, "USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    ~DeviceSet() {
        if (handle != INVALID_HANDLE_VALUE) {
            SetupDiDestroyDeviceInfoList(handle);
        }
    }
};

bool find_present_instance(HDEVINFO devices, const char* requested, SP_DEVINFO_DATA& device) {
    for (DWORD index = 0; SetupDiEnumDeviceInfo(devices, index, &device); ++index) {
        char instance[MAX_DEVICE_ID_LEN]{};
        if (SetupDiGetDeviceInstanceIdA(devices, &device, instance,
                                        sizeof(instance), nullptr) &&
            _stricmp(instance, requested) == 0) {
            return true;
        }
    }
    return false;
}

bool acquisition_idle() {
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    bool idle = false;
    if (Process32FirstW(snapshot, &process)) {
        do {
            const std::wstring_view name(process.szExeFile);
            if (_wcsicmp(name.data(), L"Scope.exe") == 0 ||
                _wcsicmp(name.data(), L"librescope_acqd.exe") == 0 ||
                _wcsicmp(name.data(), L"hantek_cli.exe") == 0 ||
                _wcsicmp(name.data(), L"hantek_gui.exe") == 0 ||
                _wcsicmp(name.data(), L"hantek_quick.exe") == 0) {
                CloseHandle(snapshot);
                return false;
            }
        } while (Process32NextW(snapshot, &process));
        idle = GetLastError() == ERROR_NO_MORE_FILES;
    }
    CloseHandle(snapshot);
    return idle;
}

bool is_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD bytes = 0;
    const bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes) &&
        elevation.TokenIsElevated;
    CloseHandle(token);
    return elevated;
}

} // namespace

int main(int argc, char** argv) {
    const bool apply = argc == 4 && std::string_view(argv[1]) == "--apply";
    if (argc != 4 || (!apply && std::string_view(argv[1]) != "--dry-run") ||
        _strnicmp(argv[2], "USB\\VID_0783&PID_5725\\", sizeof("USB\\VID_0783&PID_5725\\") - 1) != 0 ||
        !published_inf(argv[3])) {
        std::cerr << "Usage: librescope_driver <--dry-run|--apply> <Hantek USB instance ID> <oemN.inf>\n";
        return 2;
    }
    if (apply && !is_elevated()) {
        std::cerr << "Run --apply from an elevated Windows terminal\n";
        return 1;
    }

    DeviceSet devices;
    if (devices.handle == INVALID_HANDLE_VALUE) {
        return windows_error("Enumerate present USB devices");
    }
    SP_DEVINFO_DATA device{};
    device.cbSize = sizeof(device);
    if (!find_present_instance(devices.handle, argv[2], device)) {
        std::cerr << "The specified Hantek instance is not present\n";
        return 1;
    }

    SP_DEVINSTALL_PARAMS_A options{};
    options.cbSize = sizeof(options);
    if (!SetupDiGetDeviceInstallParamsA(devices.handle, &device, &options)) {
        return windows_error("Read device installation options");
    }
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
    if (!SetupDiSetDeviceInstallParamsA(devices.handle, &device, &options)) {
        return windows_error("Set driver selection options");
    }
    if (!SetupDiBuildDriverInfoList(devices.handle, &device,
                                    SPDIT_COMPATDRIVER)) {
        return windows_error("Build compatible driver list");
    }
    // DiInstallDevice exists only as a Unicode entry point and validates
    // cbSize against SP_DRVINFO_DATA_W; the ANSI structure fails with error 87.
    SP_DRVINFO_DATA_W candidate{};
    candidate.cbSize = sizeof(candidate);
    if (!SetupDiEnumDriverInfoW(devices.handle, &device, SPDIT_COMPATDRIVER, 0,
                                &candidate)) {
        return windows_error("Find compatible driver in specified INF");
    }
    char provider[LINE_LEN * 4]{};
    WideCharToMultiByte(CP_UTF8, 0, candidate.ProviderName, -1, provider, sizeof(provider), nullptr, nullptr);
    std::cout << argv[2] << " -> " << argv[3] << " (" << provider << ")\n";
    if (!apply) {
        return 0;
    }
    if (!acquisition_idle()) {
        std::cerr << "Close Scope.exe, LibreScope and its acquisition service before switching driver\n";
        return 1;
    }
    BOOL reboot = FALSE;
    const auto library = LoadLibraryExW(L"newdev.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
        return windows_error("Load Windows device installer");
    }
    using InstallDevice = BOOL(WINAPI*)(HWND, HDEVINFO, PSP_DEVINFO_DATA, PSP_DRVINFO_DATA_W, DWORD, PBOOL);
    const auto install = std::bit_cast<InstallDevice>(GetProcAddress(library, "DiInstallDevice"));
    if (!install) {
        const int result = windows_error("Resolve DiInstallDevice");
        FreeLibrary(library);
        return result;
    }
    if (!install(nullptr, devices.handle, &device, &candidate, 0, &reboot)) {
        const int result = windows_error("Install driver on specified device (run as Administrator)");
        FreeLibrary(library);
        return result;
    }
    FreeLibrary(library);
    if (reboot) {
        std::cout << "Restart required before verifying the driver association\n";
        return 3;
    }

    DeviceSet updated;
    SP_DEVINFO_DATA updated_device{};
    updated_device.cbSize = sizeof(updated_device);
    if (updated.handle == INVALID_HANDLE_VALUE ||
        !find_present_instance(updated.handle, argv[2], updated_device)) {
        return windows_error("Reopen device to verify driver");
    }
    wchar_t installed[MAX_PATH]{};
    DEVPROPTYPE type{};
    if (!SetupDiGetDevicePropertyW(updated.handle, &updated_device,
                                   &DEVPKEY_Device_DriverInfPath, &type,
                                   reinterpret_cast<PBYTE>(installed),
                                   sizeof(installed), nullptr, 0)) {
        return windows_error("Read associated INF");
    }
    const std::string_view inf(argv[3]);
    const std::wstring expected(inf.begin(), inf.end());
    ULONG status{}, problem{};
    if (type != DEVPROP_TYPE_STRING || _wcsicmp(installed, expected.c_str()) != 0 ||
        CM_Get_DevNode_Status(&status, &problem, updated_device.DevInst, 0) != CR_SUCCESS ||
        problem != 0 || !(status & DN_STARTED)) {
        std::cerr << "Driver association or device startup could not be verified\n";
        return 1;
    }
    std::cout << "Driver association verified\n";
}
