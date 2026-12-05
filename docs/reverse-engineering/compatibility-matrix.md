# Compatibility Matrix and Provenance Comparison (G03)
## Hantek 1008C: Software Original vs Upstream Aberto vs LibreScope1008C

This document establishes the detailed confrontation between the official Hantek software, the open community reference projects and the clean-room C++23 implementation of the LibreScope1008C.

---

## 1. Reference Sources and Version Fixing (SHAs)

| Project | Repository of Origin | Branch / PR | Commit SHA Fixado | License | Role in the Study |
|---|---|---|---|---|---|
| **Hantek Original v1.0.14** | `Hantek1008C/` (Instalador local) | Release v1.0.14 | `aada415a9b86...` (`Scope.exe`) | Hantek Owner | Functional parity canonical reference |
| **vk4tmz / hantek-1008c** | `https://github.com/vk4tmz/hantek-1008c.git` | `main` | `23d4c2378622527fd3e524d1b443ff7253effb87` | GPL-3.0 | Timebase mapping, A2, A3, AC and physical testing |
| **vk4tmz / libsigrok PR #301** | `https://github.com/vk4tmz/libsigrok-forked.git` | `feature/hantek-1008c-upstream` | `cc935c700ec538538bd7886f04b18156296cd379` | GPL-3.0+ | Driver sigrok em C: deinterleave, dummy lanes, keepalive |
| **mfg92 / hantek1008py** | `https://github.com/mfg92/hantek1008py.git` | `master` | `302e45ad9d47dafec8a57c36aaca0b76647b221d` | Apache-2.0 | Python/pyusb implementation; generator limited to 62 bytes |
| **vk4tmz / pulseview PR #132** | `https://github.com/vk4tmz/pulseview_forked.git` | `feature/device-mode-selector` | `a0f5852235f910f9ef2685947942cff97a5b4b08` | GPL-3.0+ | UI Qt/PulseView: mode selectors, detail levels |
| **LibreScope1008C** | `c:\Users\Hantek1008c` | `main` | `0f7873b18dc0...` (HEAD auditado) | GPL-3.0 / MIT | Modular implementation C++23 and Qt Quick |

> [!IMPORTANT]
> **Procedent Policy and Clean-Room:**
> The LibreScope1008C code is developed autonomously in modern C++23. No line of code under license GPL of third-party projects is copied directly; open repositories serve only for cross-validation of protocol specifications and confrontation of electrical behavior.

---

## 2. Detailed Protocol and Behavior Comparative

| Area of Protocol | Hantek Original (`Scope.exe` / `HTNTLVDll`) | Driver `libsigrok` (PR #301) | `hantek1008py` | LibreScope1008C (Atual) | Divergences and Resolution |
|---|---|---|---|---|---|
| **Triggered Acquisition (`0xA4 0x01`)** | Drena bancos 2 e 3 via `0xC6`/`0xA6` (blocks of 64 bytes). Consulta `0xA5` with pause of 5 ms. | Read 64 bytes blocks until `limit_samples` fill. | Reads `read(0x86, 4096)` in synchronous loop. | Support for `A4`, `C0`, `A5` (multimedia timer on Windows), asynchronous drainage `C6`/`A6`. | LibreScope adopts high-resolution Windows timer in the first `A5` wait, increasing block rate in ~21%. |
| **Masks and Odd Channels** | Sends `A0` and `AA` rounding odd channels to par number (3->4, 5->6, 7->8). | Rounds active channel count and discards the dummy lane in deinterlacing. | It does not support odd channels transparently. | Implement hardware rounding with strict dump from dummy lane on `deinterleave`. | Physical behavior identical to the official: Cypress hardware only transfers on even channels. |
| **Modo Roll (`0xA4 0x02` + `0xC7`/`0xC8`)** | Continuous drain via `C7`/`C8` with final auxiliary word in the buffer. | It treats continuous reading, but it has instability in very slow timebases. | Can't stand dedicated Roll mode. | Implements `C7`/`C8` drain with disposal of residual words and preservation of intact lines. | Abrupt stop correction: delivers complete lines before finishing the recording queue. |
| **Scan mode (`0xC9`/`0xCA`)** | Continuous sampling for slow bases $\ge 100\text{ ms/div}$. Dren 2 to 5 points per block. | Not implemented in PR #301. | It doesn't support Scan mode. | Support for `C9`/`CA`, verified in 120s tests with 11,975 points per channel. | LibreScope supports Scan in a verified way; libsigrok and hantek1008py do not have this mode. |
| **Trigger Hardware DAC (`0xAB`)** | `0xAB` (12 bits) level adjustment with range map and calibration offset. | Send basic command `0xAB` derived from the requested voltage. | Suporta `set_trigger_level` simplificado. | Precise conversion of volts to DAC considering gain, offset and tip attenuation. | If DAC is programmed outside the actual signal tour, the natural trigger fails; auto timeout protects the flow. |
| **Watchdog / Keepalive (`0xF3`)** | Thread in the background sends `0xF3` to each ~250 ms during long wait. | Implemented periodic sending of `0xF3` to avoid timeout of Cypress firmware. | It does not implement keepalive (subject to disconnect on long waits). | Keepalive integrated into `A5` acquisition and polling state machine. | Essential for catches based on slow time or long wait per trigger. |
| **Factory Calibration** | Comandos `0xB5`/`0xB6` e `0xF7`..`0xFA` for reading tables of ganho/offset da EEPROM. | Do not read complete tables; use external calibration or standard coefficients. | Uses nominal scale factors embedded in the script. | Read calibration blocks; apply nominal calibration and user profiles; fine calibration in integration. | Conclusion of the exact decoding of the factory coefficients linked to G07/G13. |
| **Digital Generator (Commands)** | Send `B9` (μs time), `B7` (selector), `BB` (enable), `BF` (size) and `B8` (teto(N/62) blocks). | Not implemented in PR #301 oscilloscope. | Sends only 1 62 block bytes (max 62 positions)! | Supports `B9`, `B7`, `BB` sequence and uploads multiple `B8` blocks to up to 1440 points. | `hantek1008py` is wrong when truncating in 62 positions; the official DLL and the LibreScope transmit until 24 blocks `B8`. |
| **Data Storage** | proprietary format AMR (`HTK-DSO-AM`), `.set` configurations and basic export CSV. | `.sr` format (ZIP with compressed raw data and INI metadata). | Direct export to `.csv`. | Durable streaming format `LSREC v1/v2`, leitura/escrita AMR, export CSV/TXT. | LSREC supports 8h+ continuous recording without RAM burst; sigrok and AMR formats are oriented to finite frames. |

---

## 3. Evaluation of Architecture: PulseView vs LibreScope1008C

The PulseView (GUI sigrok standard) is a valuable reference for bench instruments:
1. **Detail Levels (MIP-mapping/Overview):**
   - The PulseView organizes analog signals on decreasing resolution block trees ( zoom levels with aggregate min/max). This allows zoom and pan fluids on long recordings without rereading billions of samples.
   - **Application in LibreScope (G11/G18):**The LibreScope adopts decimation with preservation of min/max envelopes (`SampleBatch` with positive and negative peak) in the `Preview` component and in the reader by `LSREC` window, avoiding the previous error that truncated the display at the beginning of the block.
2. **Sessions Organisation:**
   - PulseView uncouples the capture session of the devices (`Session`, `Device`, `SignalData`).
   - LibreScope adopts even more uncoupled model: the service daemon `librescope_acqd` manages hardware and datalogging independently, allowing you to close and reopen the graphical interface without interrupting physical recording.
3. **Graphic interface and touch:**
   - The PulseView is based on traditional Qt Widgets, with dense controls and small click targets, inadequate for touch screens or automotive workshop tablets (e.g. 800x480 or 1024x600).
   - The LibreScope1008C adopts **Qt Quick (QML) and Scene Graph** native, with GPU accelerator, multitouch gesture support ( zoom, drag to pan) and 44px minimum targets (kiosk/touch standard).

---

## 4. Rectification of Conclusion Claims

According to the technical integrity guideline of the G03 task:
- **Factory Calibration:** The claim of "reading and integral application of factory calibration" has been corrected for **Partial Integration**. The physical reading of EEPROM blocks is implemented, but the application of the tables in DSP currently operates with traceable nominal factors and user profiles until G07/G13. closure
- **Physic Digital Generator:** The claim of "ready digital generator" was corrected for **Protocol implementation and editor completed; electrical validation on standby (G31)**.
- **Single Mode:** Single support claim in the USB daemon was identified as pending state machine integration and linked to the G12 task.
