# License and Third-Party Component Inventory

Revised in 28/11/2026 against `7c7c2805` checkout, `CMakeLists.txt`, `vendor/googletest` submodule, workflow `.github/workflows/ci.yml` and `tools/package_linux.sh` and `tools/deploy_windows.ps1` scripts. The source of captures, patterns, images and other materials in the repository is in [`provenance.md`](provenance.md).

This document describes what the repository contains and what the build and packaging rules copy. It does not replace a legal revision. The known gaps are in the 5 section.

## 1. Project code

| Item | Valor |
|---|---|
| License | MIT (`SPDX-License-Identifier: MIT`) |
| Texto | [`LICENSE`](../../LICENSE) |
| Assignment | `Copyright (c) 2026 LibreScope1008C Contributors` |
| Installation | `share/librescope/licenses/LICENSE` in all CPack packages |

The code was written for this project from USB captures, original software analysis, testing with the equipment, and querying open implementations listed in [`upstream-sources.md`](../reverse-engineering/upstream-sources.md). The project does not document a formal *clean room* process with separate teams. No file of these reference implementations is versioned in this repository.

## 2. Third party components

### 2.1. Resumo

| Componente | Origin and revision | License (SPDX) | Text in repository | Usage | Connection | Distributed to packages |
|---|---|---|---|---|---|---|
| json11 | [dropbox/json11](https://github.com/dropbox/json11), commit `2df9473fb3605980db55ecddf34392a2e832ad35` (25/03/2020; archived repository) | MIT | [`vendor/json11/LICENSE.txt`](../../vendor/json11/LICENSE.txt) | Manifests, session documents, probe profiles, JSON CLI outputs | Compiled source in `hantek_core` (static) | Yes, on all executables; license installed as `json11-LICENSE.txt` |
| RPC core adapted from cpp-webview-gui | [Fabio3rs/cpp-webview-gui](https://github.com/Fabio3rs/cpp-webview-gui), `src/app/binary_rpc.h` and `src/app/wire_codec.h` files | MIT | [`docs/licenses/cpp-webview-gui-LICENSE.txt`](cpp-webview-gui-LICENSE.txt) | Codec, framing and dispatch of binary RPC (`include/hantek/rpc/`) | Header-only, compiled in daemon and Qt client | Yes, as compiled code; license text is not yet installed (P1 dependency) |
| libusb-1.0 | Linux: System package via `pkg-config` (1.0.27 on Ubuntu 24.04 of this checkout). Windows: SDK official [v1.0.30](https://github.com/libusb/libusb/releases/tag/v1.0.30) | LGPL-2.1-or-later | [`vendor/libusb/COPYING`](../../vendor/libusb/COPYING) | Transporte USB (`hantek_usb`) | Dynamics in the `CMakeLists.txt` builds | Windows: `libusb-1.0.dll` and `libusb-COPYING.txt`. Linux: package dependency, not copied |
| Qt | Installation of the system or Qt Online Installer; versions exercised in the 2.4 section | LGPL-3.0-only (ou GPL-2.0/GPL-3.0, ou comercial) | [`vendor/qt/`](../../vendor/qt/) (LGPL-3.0, GPL-3.0, Qt GPL Exception 1.0) | Optional GUI and RPC Qt client | Dynamic | Windows: DLLs, QML plugins and modules copied by `windeployqt`. Linux: package dependencies |
| GoogleTest | Submodule [google/googletest](https://github.com/google/googletest), commit `a46a6012a133c7c0929fdae55b321c2fe65f3c5f` (16/11/2026, no tag; `git describe` reports `release-1.8.0-3755-ga46a6012`) | BSD-3-Clause | `vendor/googletest/LICENSE` | Apenas `test_gtest_all` | Compiled font in test executable | No |
| Runtime MinGW-w64 (GCC) | `libstdc++-6.dll`, `libgcc_s_*-1.dll` of the compiler used in Windows build | GPL-3.0-or-later WITH GCC-exception-3.1 | Unversioned; copied from `<mingw>/licenses/gcc` when directory exists | Runtime C++ of the MinGW executables | Dynamic | Sim, no ZIP Windows MinGW |
| winpthreads (MinGW-w64) | `libwinpthread-1.dll` of the used compiler | MIT AND BSD-3-Clause ([COPYING oficial](https://github.com/mingw-w64/mingw-w64/blob/master/mingw-w64-libraries/winpthreads/COPYING)) | Unversioned; copied from `<mingw>/licenses/winpthreads` when existing | Threads do runtime MinGW | Dynamic | Sim, no ZIP Windows MinGW |

### 2.2. json11

- **Files:**`vendor/json11/json11.cpp`, `json11.hpp` and `LICENSE.txt`. The original Dropbox MIT header is maintained in `json11.cpp`.
- **Review:** `2df9473f`, the last commit of the upstream repository, which is archived. The revision is also quoted in [`local-service.md`](../architecture/local-service.md).
- **Local changes**, checked by `diff` with the upstream 28/11/2026:
  - `json11.hpp` and `LICENSE.txt` are identical to the upstream.
  - `json11.cpp` includes `<cstdint>` since import (`b251149f`).
  - `8d0909f4` copies the unexhausted string snippets in block and starts checking the remaining size before detecting U+2028/U+2029.
  - `7c7c2805` exchange `snprintf("%.17g")` for `std::to_chars` and `strtod` for `std::from_chars`, making `LC_NUMERIC` independent. The changed lines are marked with `LibreScope:`.
- **Current use:**RPC between daemon and GUI does not use JSON since migration to the binary RPC ([`rpc-refactoring.md`](../architecture/rpc-refactoring.md)).Json11 continues on the `*.manifest.json` manifests, session documents and probe profiles and JSON outputs of `--inspect-*`, `--audit`, `--scan-gaps`, `--rpc-schema` and `librescope_doctor --json`.

### 2.3. RPC core adapted from cpp-webview-gui

- **Local files:**`include/hantek/rpc/wire.hpp`, `frame.hpp`, `rpc.hpp` and `schema.hpp`. The `wire.hpp` header identifies the origin, license and local extensions. `rpc.hpp` cites the origin of the FNV-1a identifier scheme.
- **Origin:** `src/app/binary_rpc.h` and `src/app/wire_codec.h` of the public repository cpp-webview-gui, of the same author, under MIT (`Copyright (c) 2025 Fabio R. Sluzala`).
- **Review:** the import commit (`4d150410`, 27/11/2026) did not register the hash used. In 28/11/2026, API of GitHub indicated that the last change of the two source files before that date was `37c127ff0fea0db93c42c25ca8840a47cb466236` (24/09/2026). The copy of the license in this directory was obtained from this revision. The identification is inferred by the history and was not registered at the time of the adaptation.
- **Local changes:** Entire from 8 to 64 bits, float32, validated enums, `std::array`, block transfer of numerical vectors, borrowed views, 20 frame header bytes, `FrameAssembler`, `Dispatcher` with identification collision detection and Qt dependency removal (commit message `4d150410`).

### 2.4. Qt

Modules used by the current `CMakeLists.txt`:

| Module | Alvos |
|---|---|
| Core, Gui, Network, Concurrent | `hantek_acquisition_client`, `hantek_presentation` |
| Qml, Quick, QuickControls2 | `hantek_quick`, `test_quick_smoke` |
| Widgets | `hantek_gui` and `test_gui_smoke` (legacy frontend, outside the installation rules) |
| Test | `test_quick_smoke` when available |

Imports QML: `QtQuick`, `QtQuick.Controls`, `QtQuick.Layouts` and `QtQuick.Dialogs`.

Versions actually used according to the records:

| Ambiente | Version | Fonte |
|---|---|---|
| CI Windows e builds Windows registrados | Qt 6.7.0 MinGW 64 bits | `ci.yml`, [`consolidation-evidence.md`](../goal/consolidation-evidence.md) |
| Ubuntu 24.04 (CI, WSL2, DEB) | Qt 6.4.2 of Ubuntu packages | `consolidation-evidence.md` |
| Building site of this review | Qt 6.11.1 | [README](https://github.com/Fabio3rs/LibreScope1008C/blob/a1009eedd41c1e2b7ae62984daa32f17fccf5718/README.md#8-verificações-desta-revisão) "Verifications" section |

The above modules are offered by Qt Company under LGPL-3.0-only, GPL-2.0-only, GPL-3.0-only or commercial license ([Qt licensing](https://doc.qt.io/qt-6/licensing.html)). The project uses the LGPL-3.0 option with dynamic connection. The `vendor/qt/` directory contains the LGPL-3.0, GPL-3.0 (the LGPL-3.0 is a set of additional permissions for the GPL-3.0) and the Qt GPL Exception 1.0. On Windows, CPack installs these texts in `share/librescope/licenses/qt`.

`windeployqt` also copies QML plugins and modules that may include third-party components embedded in Qt itself. The warnings of these components are not collected (P3 dependency). The Qt 5 build is not supported: the Qt APIs code uses 6, such as `QPromise`, and failed to compile with Qt 5.15.13 in this revision (P6 pendency).

### 2.5. libusb

- **Linux:** `pkg_check_modules(libusb-1.0)` or `find_library(usb-1.0)`, with connection to the shared object of the system. DEB declares the dependency `libusb-1.0-0` and does not copy the library.
- **Windows:** `LIBUSB_ROOT` points to the official extracted SDK. MinGW uses the `MinGW*/static/libusb-1.0.dll.a` and MSVC import library uses `VS2022/MS*/dll/libusb-1.0.lib`. Both connect dynamically to `libusb-1.0.dll`. The CI low `libusb-1.0.30.7z` of the official release and checks the SHA-256 `7FB1DFEC805B97983763D7D0AE244320DA12ADD1003D4249C96CC4D586398C79`.
- **License text:** `vendor/libusb/COPYING` has the same SHA-256 (`5df07007…f62a`) as the `COPYING` tag `v1.0.30` of the official repository.
- **Static buildings:** [`rpc-refactoring.md`](../architecture/rpc-refactoring.md) registers ARM cross-test with static binaries and 1.0.27 libusb without udev. This setting is not in `CMakeLists.txt` and does not generate package. Distribution of a binary with static libusb would require meeting LGPL-2.1, section 6, for example by providing the objects for reconnection.

### 2.6. GoogleTest

The submodule is used only if `vendor/googletest/googletest` exists. It compiles `test_gtest_all`, which is not installed. Most project tests use their own executables or Python scripts and do not depend on GoogleTest.

## 3. What each packaging rule copies

| Regra | Content of third parties | Notices included |
|---|---|---|
| CPack ZIP Windows (`cmake --install` / `cpack`) | `libusb-1.0.dll`; with MinGW, `libstdc++-6.dll`, `libwinpthread-1.dll` and `libgcc_s_{seh,dw2,sjlj}-1.dll` found in the compiler directory; Qt via `windeployqt --qmldir qml` | `LICENSE`, `json11-LICENSE.txt`, `libusb-COPYING.txt`, `licenses/mingw/{gcc,winpthreads}` when they exist in the MinGW, `licenses/qt/` distribution |
| CPack DEB/TGZ Linux | Project executables only, udev rule, soak script | `LICENSE`, `json11-LICENSE.txt`. Qt and libusb are package dependencies |
| `tools/deploy_windows.ps1` | Executable, Qt via `windeployqt`, `libusb-1.0.dll`, `.amr` files of `Hantek1008C/Auto/wfm` if any | Only `LICENSE` and `README.md` (dependencies P2 and P4) |
| `tools/package_linux.sh` | Executables and `.amr` files from `Hantek1008C/Auto/wfm` (required for the script to finish) | None (P2 and P4 dependencies) |

The executables installed by CPack are `hantek_cli`, `librescope_acqd`, `librescope_recovery`, `librescope_export`, `librescope_doctor`, `hantek_quick` (when GUI is compiled) and `librescope_driver` (Windows).

## 4. Used tools without redistribution

CMake, Ninja, GCC/Clang/MinGW, Python 3 (test and audit scripts use the default library; `tools/reverse_engineering/compare_scope_calibration.py` uses `pefile` and `unicorn`), TShark/Wireshark for analysis of PCAP and Ghidra for reverse engineering. None of them is copied to the packages. `tools/run_manual_soak.py` and `tools/audit_soak_manifest.py` are from the project and are installed in `share/librescope/soak`.

## 5. Lacunas and to-dos

| ID | Pendence | Type |
|---|---|---|
| P1 | Install `docs/licenses/cpp-webview-gui-LICENSE.txt` along with the other licenses, as the adapted code is compiled on executables | Empacotamento |
| P2 | `tools/deploy_windows.ps1` and `tools/package_linux.sh` do not copy libusb, Qt, json11 and runtimes MinGW license texts. CPack copies; manual scripts need to do the same or be replaced by CPack | Empacotamento |
| P3 | Collect third-party warnings from QML plugins and modules copied by `windeployqt` | Empacotamento |
| P4 | The two manual scripts copy `.amr` files from `Hantek1008C/Auto/wfm`, which come from installing the manufacturer's software and have no registered redistribution license. See [`provenance.md`](provenance.md#4-manufacturer-materials-not-versioned) | Packaging / origin |
| P5 | Register the exact cpp-webview-gui revision in the repository itself; the current one is inferred by the history | Origin |
| P6 | `find_package(QT NAMES Qt6 Qt5 …)` accepts Qt 5, but the code only compiles with Qt 6 | Build |
| P7 | The DEB graphic declares `qml6-module-qt-labs-folderlistmodel`, that no current QML file imports | Empacotamento |
| P8 | Qt and libusb distribution packages on Linux have their own warnings; the project does not replicate them because it does not copy these libraries | Informativo |
