# Feature and Evidence Matrix

Reviewed in 28/11/2026 at checkout `7c7c2805`. Each line indicates what is implemented and what evidence exists. The physical column uses only the trials registered in [`consolidation-evidence.md`](../goal/consolidation-evidence.md), [`rpc-refactoring.md`](../architecture/rpc-refactoring.md) and [`local-service.md`](../architecture/local-service.md). The previous version of this matrix, with "Passed" in the physical validation of almost all lines, belongs to the historical round of G40 and can be consulted in the git history up to `7c7c2805`.

The identifiers in backticks in the evidence are the working revisions cited in the test record. Most do not exist in the current git history, and the test artifacts are not versioned ([details](../goal/consolidation-evidence.md)).

## Vocabulary

| Coluna | Values |
|---|---|
| Implementation | `Integrated`, `Partial`, `Absent` |
| Software | `Passed`: there is automated testing in the current CTest suite. `Partial`: only part of the functionality has testing |
| Physics | `Passed`: Exercised with the physical Handek 1008C under the conditions of the last column. `Partial`: only part was exercised. `Pending`: no physical test registered. `N/A`: does not depend on the device |

**Recorded physical environments.**All physical trials used a single Handek 1008C (firmware ARM 1.9) in PCs x86-64: Windows with WinUSB and WSL2 Ubuntu 24.04 with the device routed by USB/IP. In 28/11/2026 there was a short trial in Linux x86-64 native (section 8).There is no physical test in Raspberry Pi. Unless indicated, the signal was the internal reference output of about 1 kHz, without independent instrument to measure amplitude or time.

## 1. Acquisition and channels

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-ACQ-01 | Eight Analog Channels | Integrated | Passed | Passed | Roll Raw16 with eight channels per hour on WSL2; Single with sparse masks (`8c732977`) |
| PAR-ACQ-02 | Tracks 400 mV, 2.5 V and 20 V | Integrated | Passed | Partial | Tracks applied and registered in the header in physical captures (`c4ef010e`, `4a07454e`). Accuracy of unmeasured amplitude |
| PAR-ACQ-03 | Tip factors (1X, 10X, 20:1, 100X, 1000X) | Integrated | Passed | Partial | 10× tip and inversion checked in WSL2 (C03). Other factors only in software |
| PAR-ACQ-04 | CC-65 and CC-650 current clamps | Integrated | Passed | Pending | Conversion tested in software. No forceps were used in the tests |
| PAR-ACQ-05 | Modo Triggered | Integrated | Passed | Partial | 1.000 and 4,000 points, pre-trigger 25/50/75% (`8c732977`, `f26883be`). With a known signal on native Linux, a channel has passed sample to sample; in 0x12 and 0x13 with four or more tracks, the last words of the buffer come from the previous lap or with 0 code. This was also seen in the capture of `Scope.exe`. LibreScope discards the affected scans, one with four pathways and two with six or eight, and the confirmation on the device is on [registro](../goal/consolidation-evidence.md#words-from-the-previous-turn-at-the-end-of-the-triggered-window-28112026). 0x0F, 0x18 and 0x19 were not measured |
| PAR-ACQ-06 | Scan Mode | Integrated | Passed | Partial | 5 to 9 s recordings in WSL2 and Windows. Continuity and rate of ADC without independent reference |
| PAR-ACQ-07 | Modo Roll | Integrated | Passed | Passed | Capture of 5 h 25 min and 1 h checkpoints in WSL2. Rate of ADC without independent reference |
| PAR-ACQ-08 | Single | Integrated | Passed | Passed | IPC, CLI and Qt window button (offscreen) in WSL2 |
| PAR-ACQ-09 | Ascent and descent edge | Integrated | Passed | Passed | `f26883be` |
| PAR-ACQ-10 | Trigger level | Integrated | Passed | Passed | 0,4, 0,6 and 2.4 V in CH1 (`f26883be`, `3a327b5d`) |
| PAR-ACQ-11 | Trigger Auto e Normal | Integrated | Passed | Passed | `3a327b5d` |
| PAR-ACQ-12 | Factory Calibration | Partial | Passed | Partial | The B5/B6 and F7/F8/FA tables are read (`--inspect-usb --calibration`), but the USB conversion uses nominal gain and offset. See [calibration](../architecture/traceable-calibration-and-probes.md) |
| PAR-ACQ-13 | Channel Inversion | Integrated | Passed | Passed | C03 |
| PAR-ACQ-14 | DC/GND (DC only hardware) | Integrated | Passed | N/A | — |
| PAR-ACQ-15 | Autoset | Absent | — | — | There is no Autoset implementation in the current code; the historical version of this matrix gave it as integrated |
| PAR-ACQ-16 | Display Interpolation | Partial | Passed | N/A | The display uses min/max (`decimation.hpp`, `TestPreviewEnvelope`). No Linear/Min-Max interpolation selector |
| PAR-ACQ-17 | Deep window beyond 512 dot preview | Integrated | Passed | Partial | 65,000 samples via IPC with simulator; 4.000 windows physical points in Single (C10) |

## 2. Automatic measurements

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-DSP-01, 05, 13 | Vpp, Vrms, frequency | Integrated | Passed | Partial | Same live and replay values, checked by CSV (`3ea4a975`). Internal reference signal without independent instrument |
| PAR-DSP-02 to 04, 06 to 12, 14 to 20 | Other measurements (Vmax, Vmin, Vmean, Vcrms, Vtop, Vbase, Vmid, Vamp, overshoot, period, climb, descent, duty, widths) | Integrated | Passed | Pending | `TestTwentyMeasurements`, `TestMeasurementCorrections` and partial comparison with the original `MeasDll.dll` ([behavior-corpus](../reverse-engineering/behavior-corpus.md)) |

## 3. FFT, MATH, X–Y, cursors and reference

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-TOOL-01 | FFT | Integrated | Passed | Partial | 976,5625 Hz peak with 48.8 Hz resolution at 4,096 points (`38b90b6b`) |
| PAR-TOOL-02, 03 | FFT windows and scales | Integrated | Passed | N/A | — |
| PAR-TOOL-04 | FFT na GUI Qt Quick | Integrated | Passed | N/A | Smokes offscreen |
| PAR-TOOL-05, 06 | MATH A±B, A×B, A/B | Integrated | Passed | Partial | CH1 − CH3 equals the physical CSV within 0,3 μV (`47dd54b4`). |
| PAR-TOOL-07 | X–Y com deskew | Integrated | Passed | Partial | Physical CH1/CH3 mapping (`55c8470b`). Phase and deskew without reference on both channels |
| PAR-TOOL-08, 09 | Manual and tracking cursors | Integrated | Passed | Partial | Equal reads live and replay (`cbaff3b3`), without manipulation by window |
| PAR-TOOL-10 | Capture and overlap of REF | Integrated | Passed | Partial | Live stream in Single physical via Qt on WSL2 (C13) |
| PAR-TOOL-11 | RFC files | Integrated | Passed | N/A | — |

## 4. Recording and formats

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-REC-01 | LSREC headless recording (v5 rotation writing, v3/v4 single file; v1–v5) | Integrated | Passed | Passed | Catches USB minutes to about 5 h 25 min. The eight-hour test is manual procedure ([roteiro](../goal/manual-usb-soak.md)) |
| PAR-REC-02 | CRC, trailer e auditoria | Integrated | Passed | Passed | Audit of physical manifests with hundreds of thousands of blocks |
| PAR-REC-03 | Rotation and manifest | Integrated | Passed | Passed | Up to 87 reconstructed physical segments |
| PAR-REC-04 | Replay indexado | Integrated | Passed | Passed | Physical catch replay in GUI and CLI under memory roofs (C09) |
| PAR-REC-05 | CSV/TSV Export | Integrated | Passed | Passed | Identical CSVs between Windows, WSL2 and ARM64 under QEMU for the same physical segments |
| PAR-REC-06, 07 | AMR (`HTK-DSO-AM`, `HTK-NEW-AM`) | Integrated | Passed | N/A | Synthetic Fixture Versioned. Manufacturer files are only tested when present locally |
| PAR-REC-08 | JSON native session; SET import | Partial | Passed | N/A | Native round-trip. SET only imports vertical adjustments (C13) |
| PAR-REC-09 | Reports PNG, HTML and PDF | Integrated | Passed | N/A | `TestReportGenerator` |

## 5. Automotive functions

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-AUTO-01 to 05 | Catalog of ignition procedures, sensors, actuators, nets and load | Integrated | Passed | Pending | No test with vehicle or real sensor. Typical values of the catalogue without registered source ([origin](../licenses/provenance.md)) |
| PAR-AUTO-06 | Presets configuram o hardware | Integrated | Passed | Partial | Inductive Preset CKP applied to Hantek and confirmed in the header (`db3616ec`), with internal reference signal |
| PAR-AUTO-07 | Secondary ignition analysis | Integrated | Passed | Pending | Only synthetic signals and AMR files |
| PAR-AUTO-08 | Procedure guidelines | Integrated | Passed | N/A | — |

## 6. Gerador digital D0–D7

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-GEN-01 | Pattern Editor | Integrated | Passed | N/A | — |
| PAR-GEN-02 | SQU file | Integrated | Passed | N/A | Byte-byte rewriting of three files saved by `Scope.exe` |
| PAR-GEN-03 | Time step (B9) | Integrated | Passed | Partial | ACK and change of step without reference of the table (`4a3636e4`). |
| PAR-GEN-04 | Output Enabled (B7/BB) | Integrated | Passed | Partial | ACK protocol. Electrical output not observed |
| PAR-GEN-05 | Upload BF/B8 and read BA | Integrated | Passed | Passed | 1.440 positions with output off, read equal to sent (`d3295f04`, `624727b9`) |
| PAR-GEN-06 | Operation by daemon and GUI | Integrated | Passed | Partial | BA Reading by the service and the Qt editor (`94baf863`, `f347752b`) |
| PAR-GEN-07 | Electric output D0–D7 up to 250 kHz | Integrated | Passed | Pending | G31 open: pinning, levels, period and repetition without reference not yet measured ([counter](../architecture/generator-physical-bench-and-local-replay.md)) |

## 7. Interface

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-UI-01 | Layout em 800×480, 1024×600 e desktop | Integrated | Passed | Pending | Smokes offscreen, XCB and Wayland (WSLg). No small physical screen |
| PAR-UI-02, 03 | Touch targets and tweezers gesture | Integrated | Passed | Pending | Input synthesized by Qt Test. No physical touch screen |
| PAR-UI-04 | Sessions and preferences | Integrated | Passed | N/A | — |
| PAR-UI-05 | Idiomas pt-BR, en-US, es-ES | Integrated | Passed | N/A | — |
| PAR-UI-06 | Channel Themes and Colors | Integrated | Passed | N/A | — |

## 8. Platforms, performance and distribution

| ID | Funcionalidade | Impl. | Software | Physics | Evidence and limits |
|---|---|---|---|---|---|
| PAR-SYS-01 | Windows com WinUSB | Integrated | Passed | Passed | Physical capture in Windows x64 and x86. Switch to WinUSB proven; return to original pending driver (C16) |
| PAR-SYS-02a | Linux x86-64 | Integrated | Passed | Partial | Hantek via USB/IP in WSL2, including DEB binaries. Linux nativo: `check-hantek-usb.sh` with Triggered, Roll and Scan 5 s in CH1 and udev access without `sudo` ([README](../goal/consolidation-evidence.md#first-acquisition-in-native-linux-28112026)). No long recording or native Linux rotation |
| PAR-SYS-02b | Raspberry Pi 3B+ and 4 (priority targets) | Integrated | Partial | Pending | Crossed buildings ARM64 and ARM32 and suites under QEMU. No physical Pi execution ([guide](../architecture/raspberry-pi-compatibility.md)) |
| PAR-SYS-03 | Graphics ≥ 30 quadros/s | Integrated | Partial | Pending | 38 swaps/s (OpenGL) and 52 (software) in the WSL2 Xvfb in 800×480 with simulator; 12,3–12,6 swaps/s on Windows offscreen with daemon recording. No physical screen measurement |
| PAR-SYS-04 | Interaction response P95 < 100 ms | Integrated | Partial | Pending | Synthesized tap to layout: P95 of 6,7–18.9 ms on Windows offscreen (`9e187a71`) |
| PAR-SYS-05 | Stable memory on long recording | Integrated | Partial | Partial | RSS of 5.372 KiB after 1 h of physical Roll in WSL2. No profile in Pi |
| PAR-SYS-06 | Packages per platform | Integrated | Passed | Partial | DEB amd64 installed in Ubuntu 24.04 minimum; ZIP extracted Windows; DEB ARM64 executed under QEMU. Installation ARM64 in pending target distribution |
