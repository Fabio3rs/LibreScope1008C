# LibreScope1008C

[![CI](https://github.com/Fabio3rs/LibreScope1008C/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Fabio3rs/LibreScope1008C/actions/workflows/ci.yml)

LibreScope1008C is an open-source C++23 automotive oscilloscope and data recorder for the eight-channel **Hantek 1008C**. The headless service can record continuously on a Raspberry Pi. The optional Qt Quick interface lets you view live signals, analyze waveforms, and replay captures.

> [!WARNING]
> This is a personal project and has had limited testing under real-world conditions.

![LibreScope in the dark theme with eight simulated channels and measurements](docs/screenshots/LibreScope-Live.png)

## Features

- Hardware acquisition in Triggered, Roll, Scan, and Single modes, with a channel mask and configurable input range, probe, and trigger.
- Float32 recording in volts or Raw16 recording of ADC counts, with time- or size-based rotation, CRC32 auditing, and recovery of interrupted recordings.
- Live preview through the local service, acquisition with or without recording, indexed session navigation, and range export.
- Measurements, FFT, MATH, X–Y mode, cursors, reference traces, and automotive presets.
- Manual USB zero and amplitude calibration, with local affine or multipoint profiles.

## Platforms

| Platform | Status |
|---|---|
| Raspberry Pi 4 ARM64 | Primary target. Tested on hardware with Raspberry Pi OS Bookworm, Clang 22.1.8, Qt 6.4.2, the Hantek, and a 1024×600 display. The manifest audit found zero gaps in a one-hour, eight-channel Roll recording. The GUI ran on the physical display, and touch was exercised with synthesized events. [Round 2](docs/goal/raspberry-pi4-production-validation-round2.md) |
| Raspberry Pi 3B+ | Secondary target. ARM32 builds use GCC 13.3 and were tested in QEMU. Testing on the board with the Hantek is pending. [Compatibility](docs/architecture/raspberry-pi-compatibility.md) |
| Linux x86-64 | CI uses Ubuntu 24.04, GCC 14, and Qt 6.4.2. WSL2 testing also covers USB/IP. [Workflow](.github/workflows/ci.yml) |
| Windows x64 | CI uses MinGW GCC 13.1 and Qt 6.7. Hardware acquisition uses WinUSB. [Installation and USB](docs/setup/portable-installation-and-usb-guide.md) |

## Installation and first capture

Use CMake ≥ 3.20, Ninja, libusb-1.0, and a compiler with C++23 support. On Linux, install the dependencies and select a compiler available for your distribution. This example uses the headless preset.

```sh
sudo apt install build-essential cmake ninja-build pkg-config libusb-1.0-0-dev git
git clone --recurse-submodules https://github.com/Fabio3rs/LibreScope1008C.git
cd LibreScope1008C
cmake --preset headless-release
cmake --build --preset headless-release
ctest --preset headless-release

mkdir -p "$HOME/recordings"
./build/headless-release/librescope_acqd --device sim --channels 2 --duration 3 \
    --rotate-seconds 1 --output "$HOME/recordings/test.lsrec" --verify
```

The simulated capture creates segments and the `test.lsrec.manifest.json` manifest. To build the GUI, install Qt 6 with Qt Quick, Qml, and Quick Controls. Run `cmake --preset qt-release` and `cmake --build --preset qt-release`, then launch `build/qt-release/hantek_quick`. The installation guide covers package requirements, Raspberry Pi installation, udev permissions, and the WinUSB SDK. [Installation guide](docs/setup/portable-installation-and-usb-guide.md)

The test suites use Google Test and CTest. The build uses the bundled copy in `vendor/googletest` by default. Set `-DLIBRESCOPE_USE_SYSTEM_GTEST=ON` to use a system installation of Google Test. On Linux without a display, run `xvfb-run -a ctest --test-dir build/qt-release --output-on-failure`.

## Headless recording

Set up USB access and check the device with `librescope_doctor`. With the Hantek available, this command starts an eight-channel Raw16 Roll session and synchronizes five-minute segments.

```sh
./build/headless-release/librescope_acqd --device usb --mode roll --channel-mask 255 \
    --storage raw --duration 0 --rotate-seconds 300 --sync-on-close \
    --output "$HOME/recordings/session.lsrec"
```

Stop with **Ctrl+C** or `SIGTERM` to drain the queue and publish the final manifest. The default queue has 4,096 slots and a RAM limit calculated for the session. With `--sync-on-close`, rotated segments are synchronized in the background. The manifest is marked `final: true` after all required syncs finish. A power loss can affect data still in the queue or in segments awaiting synchronization. [Queue and memory](docs/architecture/queue-and-memory-budget.md) · [Durability](docs/architecture/capture-durability-and-recovery.md)

Readers support **LSREC01–06**. The current recorder uses v3 as the base format, v4 for Raw16 affine transforms, v5 for rotation identity, and v6 when a Raw16 multipoint curve is present. Float32 stores converted physical values. Raw16 preserves ADC codes and any available range and transform metadata for later conversion. Use `librescope_recovery --audit`, `librescope_acqd --verify-file`, or `librescope_export` to check or export a recording. [LSREC format](docs/architecture/recording-format.md) · [Export](docs/architecture/streaming-export.md)

## Interface, analysis, and replay

In Qt Quick, select **Simulador** (Simulator) to try the interface. For hardware acquisition, select **Serviço local** (Local service) and connect to the daemon. Use the start button when available, or run `librescope_acqd --serve librescope "$HOME/recordings"`. In the acquisition panel, start a live preview or choose a destination folder to record the session. The daemon keeps recording if the GUI disconnects. [Local service](docs/architecture/local-service.md)

![Analysis of simulated channels with waveforms, MATH, and cursors](docs/screenshots/LibreScope-Analysis.png)

Open an LSREC file or manifest to browse the capture and export time ranges. The GUI can also recover segments and rebuild manifests while preserving the original files. It can read AMR, CSV, and DRC/DFR sessions from Scope.exe. [Interface](docs/architecture/consolidated-instrument-ui.md) · [Indexed replay](docs/architecture/indexed-capture-replay.md)

![Replay of a simulator recording in the 1024×600 interface](docs/screenshots/LibreScope-Replay-1024x600.png)

The screenshots show the current interface with simulator data and a synthetic recording in replay.

## Calibration

With the Hantek idle and all signals disconnected, open **Funções → Calibração USB** (Functions → USB calibration) and select **Ajustar zero** (Adjust zero). For amplitude calibration, connect a measured DC source and enter the voltage measured at the BNC connector. One positive and one negative point enable a multipoint curve for the selected channel and range. The CLI provides `--calibrate-zero`, `--calibrate-amplitude`, and `--calibrate-point`.

The service uses nominal values or applies the selected profile, which can contain an affine gain and piecewise curves. Profiles are stored on the host. The software can read the factory tables for inspection. Direct application of those tables is still under investigation. Amplitude calibration still requires independent metrological validation. [Calibration procedure and evidence](docs/architecture/hantek-calibration-implementation-plan.md)

## Performance and compression

In the earlier Pi 4 hardware test, a one-hour, eight-channel Roll capture delivered **88.82 Sa/s per channel**, with 117,015 valid blocks. This is the throughput measured at the host for that configuration. In Triggered mode, the nominal rate describes the spacing of the samples inside each window. [Pi 4 hardware results](docs/goal/raspberry-pi4-production-validation-round2.md)

In the synthetic eight-channel Raw16 benchmark with sync on close, median CPU time fell from **1.49 s to 1.38 s** across five paired runs on WSL2 with GCC 14. Standard recordings use LSREC. To try the optional lossless compression prototypes, enable `LIBRESCOPE_BUILD_BENCHMARKS` and install Zstd and LZ4. [Performance study](docs/benchmarks/performance-optimization-study.md) · [Compression and real-time policy](docs/benchmarks/lsrec-compression-realtime-policy.md)

## Limitations and documentation

- The electrical outputs of the D0–D7 digital generator still require bench measurements. Protocol-level upload, readback, and commands have been verified.
- The automotive features have been exercised with test signals. Validation with real sensors and a vehicle remains pending.
- The Pi 4 validation plan lists the remaining tests for physical touch, USB cable removal and reconnection, and eight-hour operation with the Hantek.

[Feature matrix](docs/parity/feature-matrix.md) · [Touch and kiosk guide](docs/architecture/raspberry-pi-touch-kiosk.md) · [Protocol and legacy formats](docs/reverse-engineering/) · [License inventory](docs/licenses/license-inventory.md)

## TODO

- [ ] Migrate Qt Quick translations to Qt Linguist. Mark strings with `qsTr()` in QML and `tr()` in C++, update `.ts` catalogs with `lupdate`, and generate `.qm` files with `lrelease` in the GUI's CMake build.
- [ ] Load catalogs with `QTranslator` and test language switching, fallback strings, and numeric formatting in the UI. Preserve units and export formats.

## License

Project code is available under the [MIT License](LICENSE). LibreScope1008C is an independent project and is unaffiliated with Hantek.
