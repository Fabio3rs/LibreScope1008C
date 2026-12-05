# Portable Installation, Drivers, and USB Access (G38)

## 1. Overview

This guide covers installation, USB permissions, the WinUSB driver, and diagnostics for Linux x86-64, Windows 10/11, and Raspberry Pi. Hardware acquisition has been tested on Windows, WSL2 with USB/IP, native Linux x86-64, and Raspberry Pi 4. The feature matrix and validation report describe the tested configurations and remaining gaps. [Feature matrix](../parity/feature-matrix.md#8-platforms-performance-and-distribution) · [Raspberry Pi 4 validation](../goal/raspberry-pi4-production-validation-round2.md)

## 2. Paths used by the applications

- **Recordings** use the path supplied to `librescope_acqd --output` or `--serve NOME DIRETORIO`. Create the service directory before starting the daemon.
- **Service endpoint** on Linux is a socket at `$XDG_RUNTIME_DIR/librescope-v1/NOME` or in a private per-user directory under the temporary directory. On Windows it is `\\.\pipe\librescope-v1-NOME`. [Local service](../architecture/local-service.md#multiple-instances)
- **GUI preferences** use the default `QSettings` storage or an INI file selected with `hantek_quick --settings ARQUIVO`.
- **AMR reference waveforms** are looked up at the supplied path, under `LIBRESCOPE_RESOURCE_DIR`, and under `Hantek1008C/Auto/wfm` and `replay-tests/` relative to the working directory (`PresetDatabase::resolve_reference_path`). The GUI also checks `..`, `../..`, and the executable directory. The waveforms come from the manufacturer's software and are absent from the repository. [Provenance](../licenses/provenance.md#4-manufacturer-materials-not-versioned)
- The current code uses neither `$XDG_DATA_HOME` nor `%LOCALAPPDATA%`. The `librescope_doctor` **User Environment** stage always reports OK and performs no directory checks.

## 3. USB access on Linux and Raspberry Pi

### 3.1. Hardware identifiers

- **Vendor ID (VID)** is `0x0783`.
- **Product ID (PID)** is `0x5725`, observed on the device and in the manufacturer's INF. The udev rule, the project's INF, and the doctor also accept `0x1008`, whose origin is undocumented.
- **Endpoints** are `0x81` (Bulk IN) and `0x02` (Bulk OUT), confirmed by hardware enumeration on WSL2 (C15).
- **USB interface** is interface #0 (bulk transfer).

### 3.2. Install the udev rule (`udev/99-hantek1008c.rules`)

Install the rule to give regular users access to the oscilloscope.

```bash
sudo bash udev/install_udev.sh
```

For a CMake installation, run the same script under the installation prefix, for example `sudo bash /usr/local/share/librescope/udev/install_udev.sh`. The package installs the rule alongside the script under `${CMAKE_INSTALL_DATADIR}/librescope/udev`. The script applies the rule with administrative privileges.

The script performs three steps.

1. Copies the rule to `/etc/udev/rules.d/99-hantek1008c.rules`.
2. Reloads the rules with `udevadm control --reload-rules && udevadm trigger`.
3. Adds the user to the `plugdev` group, which has read and write access to the Hantek USB nodes through mode `0660`.

### 3.3. Raspberry Pi

Use the same udev script. The earlier guide removed its USB power and graphics driver recommendations because they had yet to be tested on the Pi. If the device re-enumerates or the recording shows gaps, try a powered USB hub and note the configuration. The compatibility guide covers procedures and validation status. [Raspberry Pi compatibility](../architecture/raspberry-pi-compatibility.md)

## 4. Windows driver setup (WinUSB)

### 4.1. Native WinUSB package (`installer/windows/hantek1008c_winusb.inf`)

LibreScope uses Microsoft's standard driver, `WinUSB.sys`. The INF in the repository is a packaging template that requires the signed `hantek1008c.cat` catalog, which the project does not currently distribute.

### 4.2. Register the package with PowerShell

With the complete signed package, run the command in an administrator PowerShell session. Add `-Inspect` to check the current association without elevating privileges. Use `-ListCompatible` to list compatible packages already registered in Windows. Use `-BackupDirectory <nova-pasta>` to export the active OEM package with a device instance manifest and SHA-256 file hashes. Use `-InstanceId` to select the device if multiple units are connected.

```powershell
powershell -ExecutionPolicy Bypass -File installer\windows\install_driver_win.ps1
```

The path above is relative to the checkout. In the installation ZIP, the script is at `share/librescope/windows/install_driver_win.ps1` and `librescope_driver.exe` is in `bin`.

The script registers the package in the Windows driver store. It returns 1 if a connected Hantek is still using another driver. Use Device Manager or the procedure below to change the driver for that instance.

### 4.3. Install WinUSB manually with Zadig

1. Download Zadig (https://zadig.akeo.ie/).
2. Connect the Hantek 1008C and open Zadig.
3. Select `Options` → `List All Devices`.
4. Select `Hantek1008C` (VID `0783`, PID `5725`).
5. Choose `WinUSB` and click `Replace Driver`.

### 4.4. Switch between registered driver packages

Use `-Inspect` to identify the USB instance and the original driver's INF. Use `-ListCompatible` to find the published name of the WinUSB package. The exact `oemN.inf` name varies between computers.

```powershell
librescope_driver --dry-run '<ID da instância USB>' '<INF publicado do WinUSB>'
librescope_driver --apply '<ID da instância USB>' '<INF publicado do WinUSB>'
librescope_doctor --protocol --json
```

Run `--apply` in an elevated terminal after closing the manufacturer's software, LibreScope, and the acquisition service. To restore the original driver, repeat the command with the original INF. Exit code 3 indicates that Windows requested a restart before verification. The installed distribution places the PowerShell script and INF template in `share/librescope/windows`.

## Install from a Debian package

Choose the headless or GUI package that matches the system architecture and distribution. Use `apt install ./arquivo.deb` to resolve declared dependencies. On a minimal Ubuntu Noble system, enable the `universe` component in the APT repositories before installing the GUI package. Its Qt and QML packages come from that component.

For a native DEB build, install `dpkg-shlibdeps` from `dpkg-dev` so CPack can derive the minimum versions of the linked libraries. For a cross-build, pass the target distribution's dependencies in `CPACK_DEBIAN_PACKAGE_DEPENDS` when configuring CMake.

Check required symbols with `readelf --version-info` and package dependencies with `dpkg-deb -f pacote.deb Depends`. The ARM64 cross-build validated with the Ubuntu 24.04 runtime required `GLIBC_2.38` and `GLIBCXX_3.4.32`. Its declared dependencies were `libusb-1.0-0, libc6 (>= 2.38), libstdc++6 (>= 13.1)`. For a target with older libraries, use its sysroot or build natively.

## Kiosk mode for touchscreens

Run `hantek_quick --kiosk` to start in full screen. Add `--no-cursor` to hide the pointer or `--software` to use software rendering. Tap **Janela** (Window) in the toolbar to return to windowed mode. **Esc** also exits full screen and **F11** toggles between the two modes. To close the application by touch, return to windowed mode and use the system close button.

Qt Quick tests cover layouts at 800 × 480 and 1024 × 600. On Linux, the Qt platform backend depends on the display session and the installed Qt plugins. The GUI Debian package recommends `qt6-wayland` for Wayland sessions. Install that module to use Wayland if you used `--no-install-recommends`. See the Pi 4 report for the configurations exercised on hardware. [Raspberry Pi 4 validation](../goal/raspberry-pi4-production-validation-round2.md)

## 5. Diagnostic tool (`librescope_doctor`)

By default, `librescope_doctor` enumerates the Hantek without opening the interface. To test opening the device and claiming its USB interface, stop any other acquisition sessions and run `librescope_doctor --claim --json`. The command returns 1 if the device is missing, cannot be opened, or cannot be claimed.

With `--protocol --json`, the tool also queries the ARM firmware version with USB command `E9` after claiming the interface. Send or receive failures and invalid responses return 1.

```bash
# Execução direta
./build/librescope_doctor

# Ou via CLI principal
./build/hantek_cli --doctor

# Saída estruturada para scripts de integração
./build/librescope_doctor --json
```

### 5.1. Diagnostic stages

1. **Host and OS.** Reports the operating system, executable architecture, and the Linux hardware model from `/proc/device-tree/model` where available.
2. **User Environment.** Informational stage that currently always reports OK.
3. **libusb subsystem.** Reports the USB library version and checks initialization.
4. **Hardware enumeration.** Searches the USB bus and handles missing or multiple devices.
5. **Permissions and driver.** Distinguishes these failure modes.
   - `LIBUSB_ERROR_ACCESS` indicates access was denied. Check udev access on Linux or the WinUSB association on Windows.
   - `LIBUSB_ERROR_NOT_SUPPORTED` indicates an incompatible driver, such as the manufacturer's Windows driver.
   - `LIBUSB_ERROR_BUSY` indicates the device is in use by another process or acquisition daemon.
6. **Protocol and handshake.** Claims interface #0 and validates bidirectional communication.

## 6. Automated verification

- `TestPortableDiagnostics` checks the udev rule, WinUSB INF, transport constants, and file lookup.
- `TestDoctorPassive` runs the doctor without a device. `TestDoctorUsbStages` (Linux) exercises 18 combinations with simulated libusb responses.
- `TestLinuxInstalledHeadless` and `TestWindowsInstalledHeadless` install the build under a temporary prefix and record from the simulator.
