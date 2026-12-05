# Raspberry Pi Guide and Validation Status

Raspberry Pi 3B+ and Raspberry Pi 4 are the priority targets of the project. The intended use is to purchase and record with Handek 1008C in headless mode and then analyze the recordings on Pi itself or on another machine. GUI is optional.

**State in 28/11/2026:**No execution in physical Raspberry Pi has been registered. What exists is cross-builds for ARM64 and ARM32 executed under QEMU in a PC x86-64, and tests with physical Hantek in PCs x86-64. The instructions below match what has been verified in these environments with what still needs to be confirmed in Pi.

## 1. Evidence available

| Affirmation | Type of evidence | Conditions and limits | Fonte |
|---|---|---|---|
| Build headless compiles for ARM64 and ARM32 | Cross compilation | GCC 13.3, static binaries, libusb 1.0.27 without udev | [`rpc-refactoring.md`](rpc-refactoring.md#tests) |
| The headless suite passes in ARM64 and ARM32 | Automated test under QEMU user mode | 39/39 in each architecture, in WSL2 | `rpc-refactoring.md` |
| The build with GUI Qt Quick passes on ARM64 and ARM32 | Automated test under QEMU, Qt offscreen | Ubuntu Qt 6.4.2 multiarch, 60/60 in each architecture | `rpc-refactoring.md` |
| DEB headless ARM64 records, scans, recovers and exports | Emulated execution of the extracted package | Ubuntu 24.04 as sysroot; binaries require glibc 2.38 and `GLIBCXX_3.4.32`; simulated device | [`consolidation-evidence.md`](../goal/consolidation-evidence.md) (C20) |
| The exporter and auditor ARM64 read physical catches | Emulated execution on files saved in x86-64 | CSVs and JSONs identical to x86-64 | `consolidation-evidence.md` (C04/C09/C20) |
| Acquisition USB with Hantek | Physical testing only in x86-64 | Windows with WinUSB, WSL2 with USB/IP and a short test on native Linux (28/11/2026) | `consolidation-evidence.md` |
| Native build, testing, USB, recording, recovery and GUI in **Pi 4** | Physical test in Pi 4 (8 GB, Bookworm ARM64, Handek 1008C, 1024×600 screen) | Native build with Clang 22; CTest 320/336/462; USB matrix of 15 cases without loss; physical soak of 1 h in eight-channel Roll with 13 segments, 0 gaps, peak queue 82/4096; GUI ↔ service with physical Handek; ~31 quadros/s on screen | [`raspberry-pi4-validation.md`](../goal/raspberry-pi4-validation.md), [`raspberry-pi4-production-validation-round2.md`](../goal/raspberry-pi4-production-validation-round2.md) |
| Performance in Pi 3B+ | Nenhuma | Times under QEMU include translation of the emulator and do not estimate Pi | Section 6 |

In Pi 4, compile, access Hantek by native libusb, rotate, check, recover and export were physically tested (see the two reports above). Pi 3B+ continues without testing.

## 2. Operating system and compiler

The code requires C++23. Complete builds were registered with GCC 13.1 (MinGW), 13.3 and 14.2 and, in this review, Clang 23.1.2. The GCC 16.2 and Clang 23 also compiled the RPC core on Windows. No GCC previous to 13 has been tested.

- **Raspberry Pi OS based on Debian 12 (Bookworm):**The default GCC is 12. In Pi 4, the native build with Clang 22 and the system's libstdc++ 12 compiled and passed all suites, and the GCC 12 compiled the headless tree with ASan/UBSan ([round 2](../goal/raspberry-pi4-production-validation-round2.md)). A DEB generated in the Pi itself with `cpack -G DEB` requires glibc 2.34 and `GLIBCXX_3.4.30`, attended by Bookworm (glibc 2.36). The torques of the DEB **cross** registered require glibc 2.38; Don't use those packages in Bookworm.
- **Debian-based GCC distributions ≥ 13** (e.g. Raspberry Pi OS based 13 or Ubuntu 24.04 for Pi): compatible with exercise compilers, but without running registered in Pi.
- **Pi 3B+:** accepts 32 bits (ARM32) or 64 bits (ARM64). Both architectures have built and testing under QEMU. RAM 1 GB has not been profiled with the project.

## 3. Percurso headless no Pi

Build dependencies (names Debian/Ubuntu):

```bash
sudo apt install -y build-essential cmake ninja-build pkg-config libusb-1.0-0-dev git python3
```

Compile without Qt, even if it is installed:

```bash
git clone --recurse-submodules https://github.com/Fabio3rs/LibreScope1008C.git
cd LibreScope1008C
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLIBRESCOPE_BUILD_GUI=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

The `vendor/googletest` submodule is optional; without it, only `GoogleTestSuite` is not registered. On a card with little RAM, `cmake --build build -j 2` reduces the use of build memory.

Permission USB:

```bash
sudo bash udev/install_udev.sh
```

O script instala `udev/99-hantek1008c.rules` (VID `0783`, PID `5725`; the rule also accepts `1008`, whose origin has not been confirmed), creates the `plugdev` group if necessary and includes in it the user who called the `sudo`. Start a new session and reconnect the device. Then check with `./build/librescope_doctor`. The rule was checked in WSL2 with `udevadm test` and with an account with and without `plugdev` (C15), and in Linux x86-64 native to 28/11/2026. In Pi 4 with Bookworm, the `librescope_doctor` without root claimed the interface and read the firmware with the user in the `plugdev` group.

The recording, verification and export flow is the same as the [README](../../README.md#headless-recording). Record on a SD or SSD card with enough space and use `--disk-reserve-bytes` to close the recording before exhausting the volume.

## 4. optional GUI in Pi

GUI build dependencies (the same as CI Ubuntu 24.04):

```bash
sudo apt install -y qt6-base-dev qt6-base-dev-tools qt6-declarative-dev \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-templates \
    qml6-module-qtquick-layouts qml6-module-qtquick-window qml6-module-qtquick-dialogs \
    qml6-module-qt-labs-folderlistmodel qml6-module-qtqml-workerscript libgl1-mesa-dev \
    qt6-wayland fonts-symbola
```

```bash
cmake -S . -B build-gui -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-gui
./build-gui/hantek_quick
```

Options relevant to Pi, checked in `qml/main.cpp`: `--kiosk` (full screen), `--no-cursor`, `--software` (Scene Graph by software), `--endpoint NOME` (local service) and `--settings ARQUIVO` (INI preferences). The possible graphics platforms and backends are those of Qt: `-platform eglfs` ou `xcb`/`wayland`, e `QSG_RHI_BACKEND=opengl` ou `vulkan`. In Pi 4 with Wayland (wayfire), OpenGL, Vulkan and software renderer ran around 31 quadros/s useful, with 37–46% of a core ([measurements](../goal/raspberry-pi4-production-validation-round2.md#10-interface-on-the-1024600-screen)); `eglfs` and Pi 3B+ were not executed. Starting points:

| Modelo | GPU | Start point to test |
|---|---|---|
| Pi 3B+ | VideoCore IV (Mesa `vc4`, OpenGL ES 2.0) | `QSG_RHI_BACKEND=opengl`; `--software` if the driver does not answer |
| Pi 4 | VideoCore VI (Mesa `v3d`, OpenGL ES 3.1; Vulkan via `v3dv`) | `QSG_RHI_BACKEND=opengl` ou `vulkan` |

To save to Pi and view on GUI, start the daemon with `librescope_acqd --serve librescope DIRETORIO` and select **Local service** on GUI ([local service](local-service.md)). The recording continues if GUI is closed.

## 4.1 End-to-end workflow on Pi 4

On December 2, 2026, the package built on Pi 4 with Bookworm passed a simulated installation. The extracted binaries were used from the command line to record, audit, recover, and export a simulator capture.

1. **Install.** Run `cmake --build build-gui && (cd build-gui && cpack -G DEB)`, then `sudo apt install ./build-gui/LibreScope1008C-*-Linux.deb`. The package declares its QML dependencies and `fonts-symbola` and recommends `qt6-wayland`. It installs binaries in `/usr/bin`, the **LibreScope 1008C** menu launcher, systemd units that are disabled by default, and the udev rule under `/usr/share/librescope/udev`.
2. **Connect the Hantek.** Run `sudo bash /usr/share/librescope/udev/install_udev.sh`, start a new login session, reconnect the instrument, and confirm zero errors with `librescope_doctor`.
3. **Record from the GUI.** Open **LibreScope 1008C → Conectar ao serviço local** (Connect to local service). If the daemon is stopped, tap **Iniciar serviço** (Start service). In **Aquisição** (Acquisition), select **usb**, set the channels, mode, and rotation, and optionally choose a **Pasta de gravação** (Recording directory). Use **Visualizar** (Preview) to check the signal, **Parar** (Stop) to end preview, and **Gravar** (Record) to start capture. **Parar gravação** (Stop recording) ends the session. Use **Abrir última gravação** (Open last recording) for replay or **Mostrar na pasta** (Show in folder) to locate the files. Closing the window leaves the recording running in the service.
4. **Start the service or record headless.** If the service is stopped, start it with `librescope_acqd --serve librescope ~/gravacoes`. For a direct recording without a GUI, run `librescope_acqd --device usb --mode roll --channels 8 --storage raw --duration 0 --rotate-seconds 300 --sync-on-close --queue-policy drop --output ~/gravacoes/sessao.lsrec`. Ctrl+C ends the session. To record at boot, see the configuration for `librescope-record@`. [Headless service](../../installer/linux/systemd/record.conf.example)
5. **Verify integrity.** Under **Funções → Ferramentas da captura** (Functions → Capture tools), select a session or segment and tap **Verificar integridade** (Verify integrity). From a terminal, audit the full session with `python3 /usr/share/librescope/soak/audit_soak_manifest.py /usr/bin/librescope_acqd ~/gravacoes/sessao.lsrec.manifest.json --min-span-seconds 0`, or audit an individual segment with `librescope_recovery --audit sessao_part0001.lsrec`.
6. **Recover an interrupted recording.** In **Ferramentas da captura** (Capture tools), use **Recuperar sessão** (Recover session) with a segment or manifest from the rotated recording. Review the block count and save the manifest alongside the segments. To save the valid blocks of one segment in a new file, use **Recuperar arquivo** (Recover file). In a terminal, run `librescope_recovery --rebuild-manifest ~/gravacoes/sessao.lsrec --skip-damaged > ~/gravacoes/sessao.rebuilt.manifest.json`. The torn segment appears in `omitted_segments`. Recover its valid blocks separately with `librescope_recovery SEGMENTO NOVO.lsrec`. [Manual test guide](../goal/manual-usb-soak.md)
7. **Replay and export.** Use **Funções → Abrir Captura** (Functions → Open capture) to select the manifest or an `.lsrec` file. **Exportar captura** (Export capture) in the replay status bar saves the full capture or the displayed block as CSV. From a terminal, `librescope_export ~/gravacoes/sessao.lsrec.manifest.json -o sinais.csv --channels 1,8` lets you choose channels, a range (`--start`, `--count`), and formats including TSV and AMR (`-f tsv|amr`).
8. **Compression.** Experimental compression is available in the benchmark build (`-DLIBRESCOPE_BUILD_BENCHMARKS=ON`). Standard package recordings use `.lsrec`. [Validation status](../benchmarks/lsrec-compression-realtime-policy.md#81-pi-validation-4-in-02122026)

## 5. Outros modelos

The Raspberry Pi 5 appeared in the previous version of this guide. It is not a priority target and has no evidence of its own other than the common ARM64 architecture.

## 6. Emulated Numbers

Under QEMU user mode in WSL2 (GCC 13.3 Release, ARM64), the synthetic benchmark registered P95 432.6 ms for 20 measured in eight channels × 250 thousand samples, 49.5 ms for FFT Hann of 65,536 points and 8.5 ms for eight-channel decimation × 100 thousand samples. These times include the translation of QEMU, serve only to compare versions in this same environment and do not indicate the performance of a Pi. [ARM64 test log](../goal/consolidation-evidence.md#c20--pacote-headless-arm64-emulado)

## 7. Pendencies

- First test in Pi 3B+: native build or package installation, `librescope_doctor`, USB recording with rotation, verification and export.
- Pi 4: eight-hour physical soak (the 1 h passed), real touch on the panel (including clamps) and reconnect by pulling the cable.
- Generate ARM packages with the sysroot of the target distribution instead of Ubuntu 24.04.
- The units `librescope-record@` and `librescope-serve` passed `systemd-analyze verify` in the Pi 4, and the recording one also in an emulation with `systemd-run --user` (restart after SIGKILL and stop by SIGINT), but have not yet been installed and enabled in the boot of a real system.
