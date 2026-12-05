# Hantek 1008C calibration implementation plan

The production target is Linux with libusb. The reference binary is Scope.exe 1.0.30 (PE32 x86). Addresses in this document are virtual addresses in the original binary images. The analysis used GhidrAssistMCP with the `hantek1008C` project. The plan covers USB communication, zero and amplitude calibration, thermal compensation, and persistence.

## Evidence and limitations

| Evidence | What it establishes |
|---|---|
| Scope.exe SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9` | Initialization, thermal control, menu, capture loop, point calculations, ranges, and write dispatch |
| HTNTLVDll.dll SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117` | Mapping from vertical index to hardware range and the grounding, temperature, and write protocols |
| MeasDll.dll SHA-256 `b082bf76496ceb78aaef167399d5c3d532857f7474e6986edf72fc9f0eef1365` | `CalAverage` at `0x10001040` sums signed Int16 values in a 64-bit accumulator and divides by the count |
| `nova_saida.pcapng` SHA-256 `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b` | Startup autozero on hardware. Frames 37–1744 include three eight-channel windows and no calibration write commands. |
| MENU resource 128, dialogs 230 and 215, `language/Lan_English.lug` | Command identity, calibration options, and the DC voltages shown at each step |

USB traffic corroborates the startup routine. The wizard, thermal trigger, and write procedure were reconstructed from code and resources. The instance running in demo mode gave no visual confirmation of the wizard. These paths still need hardware testing. [Evidence and conversion analysis](../reverse-engineering/uncertainties.md#source-from-zero-on-startup-path).

### CAL square-wave output

The help file `Hantek1008C/DSOHelp-English.chm` documents **CAL** as the probe compensation output. `FunctionalCheck.htm` specifies approximately 1 kHz and 2 Vpp for the functional check. `ProbeCompensation.htm` instructs the user to connect the probe to CAL, display the waveform with AUTOSET, and manually adjust the trimmer. `Calibration.htm` instructs the user to disconnect the probes before performing signal-path self-calibration. The binary is consistent with these uses. Autozero measures ground, and the amplitude wizard asks for DC references. The CAL capture on CH1 and CH8 checked frequency, duty cycle, and relative repeatability. It used no independent voltage or clock reference.

The separate **ETS Calibration** command (`0x805D`) opens the `CDlgETSCal` dialog at `0x0040D6A0`. The dispatcher at `0x0043B2A0` forwards event `0x0A` to routines `0x0043AE10` and `0x00438630`, which select the TDC through `HTETSDll.dll:dsoHTSetTDCSel` and trigger captures. This path is for equivalent-time sampling. The `Acquire.htm` help page says the 1008 does not support ETS. Static inspection of this path found no dependency on the CAL output.

## 1. Startup autozero

1. `0x00439F90` initializes the instrument, sets up the watchdog, and loads the tables through `0x00439610`. `0x00434D60` calls the zero routine at `0x00435020`.
2. The original software sends `F5` to ground the inputs internally, selects eight channels (`A0 08`), opens all eight (`AA`), configures `A3 11`, and programs the trigger. The position sent in the PCAP was `AC 01 F4 00 09 C5 00 09 C5`.
3. For each hardware range code (1, 2, and 3), it sends `A2` with the same code on all eight channels, arms with `A4 01`, enables with `C0`, and forces the trigger with `C2`. It polls `A5` until state 2 and drains banks 2 and 3 through `C6/A6`. The executable calls `Sleep(5)` before both `C0` and `C2` on this path. Use the PCAP as the reference for actual timing and ACKs.
4. The DLL returns 500 samples per channel from each 4,000-word window. The host computes the truncated integer mean for each channel and writes the 24 results to RAM. With `ch` from 0 to 7 and `faixa` (range) from 1 to 3, the word index is `faixa * 8 + ch` in the table based at `CHard+0x118AA`.
5. `F6` reconnects the signal inputs. The host updates the thermal reference, reads the amplitude points, and restores channels, ranges, rate, position, and trigger configuration. The original polling loop limits the wait to 1,001 queries. In the timeout branch observed in assembly, it sends `F6` and returns 0. The wrapper rereads the factory coefficients.

In the PCAP, `F5` appears in frame 61, the windows end in frames 652, 1188, and 1724, and `F6` appears in frame 1725. The 24 truncated means were within one count of the factory zero words. On the 20 V range, CH1/CH8 means were 1988/1971, compared with 1987/1970 in the EEPROM. The calibration temperature returned by `E5` was 1731 before and after. Use `tools/usb_trace_analysis/startup_calibration.py` to repeat the calculation. [Replay script](../../tools/usb_trace_analysis/startup_calibration.py).

## 2. Thermal compensation

`0x00460870` calls `0x00436320` in a branch gated by the acquisition state. `0x00439F30` updates the current reading through `dsoGetNowT`, which uses `E4 01` and `E6 01`. The DLL computes the integer mean of the first five little-endian words, then applies `(1.42 − mean × 3.3 / 4095) / 0.00435 + 15`. `E5` reads the factory reference separately.

`0x00436320` compares the current reading (`CHard+0x17CA8`) with the reference from the last adjustment (`+0x17CB0`). An absolute difference of at least 2 units triggers autozero. A difference of at least 1 unit also triggers it if the original program's monotonic clock shows more than 120 s since the last adjustment. The path calls the same autozero wrapper as at startup. The actual `E6` response and thermal stability still need Linux validation.

## 3. Menu-driven calibration

The **Utility → Calibration** command is `0x8004`. The handler at `0x0040D330` opens **Calibration Mode** (resource 230) with argument 0. Initialization at `0x004200A0` selects **Zero Calibration** and, for this argument, hides **Amplitude Calibration** (control ID 1389, associated with `+0x180` at `0x0041FFA0`). The menu updater at `0x0040C4F0` enables the item only when two state fields both equal 1. The English zero-step message asks the user to warm up the instrument and ground the inputs.

After the user confirms the mode with **OK**, the software opens the procedure dialog (215). Initialization at `0x0042B870` displays **Step 1**, dispatches event `0x23`, and disables **OK** while measuring the zero. Opening the dialog begins the first step. The button handler at `0x0042B9C0` advances subsequent steps.

Accelerator resource 128 contains **Ctrl+Alt+Shift+C** (`0x80E1`, virtual key `0x43`, flags `0x1F`). This command goes through `0x0040D4C0`, which passes 1 to the same dialog and displays **Amplitude Calibration**. The resources and code establish both paths. No wizard was started on the instrument during this inspection.

| Scope.exe routine | Observed responsibility |
|---|---|
| `0x0042B870` or `0x0042B9C0` → `0x0043B2A0` → `0x0043D730` | Dialog initialization requests the first step. The button posts the same `0x23` event for later steps. The consumer selects the step, enables all eight channels, and configures the range and rate `0x11`. |
| `0x00435B90`, step 1 | Submits the grounded capture and computes eight means per range. It cycles through all three ranges, releases ground, and publishes the result. |
| `0x00435B90 → 0x0043B0A0`, steps 2–19 | Before reading the external voltage, the helper updates the zeros for that range with a grounded capture and reconnects the inputs. The external step measures the selected channel, truncates and clamps the mean to 0–4095, and subtracts the range zero. |
| `0x0043B2A0 → 0x00436550` | Event `0x24` handles the result. On success it advances the channel or step and calls the write routine. The rejection branch rereads the tables. In zero-only mode, step 1 can advance straight to completion (state 20). |
| `0x0042BA50` | Updates the DC reference text, enables the next step, and handles completion. |

### Reference points, ranges, and acceptance criteria

The dispatcher at `0x0043D730` indexes the vertical selectors initialized at `0x004344B1/0x004344BB` as `[1, 3, 6, 6]`. `dsoGetRealVoltDIV` (VA `0x10004410`) maps the three distinct selectors to hardware ranges 1, 2, and 3. The table combines the dialog text, the validation branches at `0x00435B90`, and the destination indices. `ch` is the physical channel index from 0 to 7. The acceptance intervals are inclusive. Steps 2–4 test the **raw mean**. Steps 5–19 test the **zero-centered mean**.

| Step | Reference | Hardware range | Acceptance range in counts | Destination words |
|---:|---:|---:|---:|---|
| 1 | GND | 1, 2, 3 | Mean per channel | B5/B6, `8+ch`, `16+ch`, `24+ch` |
| 2 | +50 mV | 1 | 1951 to 2999, raw | B5/B6, `40+ch` |
| 3 | +200 mV | 2 | 1951 to 2999, raw | B5/B6, `48+ch` |
| 4 | +5 V | 3 | 1951 to 2999, raw | B5/B6, `56+ch` |
| 5 | −7 V | 3 | −1368 to −370 | F7/F8/FA, `0` |
| 6 | −10 V | 3 | −1740 to −742 | F7/F8/FA, `1` |
| 7 | −12 V | 3 | −1988 to −990 | F7/F8/FA, `2` |
| 8 | −15 V | 3 | −2361 to −1363 | F7/F8/FA, `3` |
| 9 | +30 mV | 1 | 51 to 174 | F7/F8/FA, `4+ch` |
| 10 | +100 mV | 1 | 251 to 599 | F7/F8/FA, `12+ch` |
| 11 | +160 mV | 1 | 441 to 1039 | F7/F8/FA, `20+ch` |
| 12 | −30 mV | 1 | −199 to −51 | F7/F8/FA, `28+ch` |
| 13 | −100 mV | 1 | −449 to −151 | F7/F8/FA, `36+ch` |
| 14 | −160 mV | 1 | −619 to −221 | F7/F8/FA, `44+ch` |
| 15 | −200 mV | 2 | −249 to −51 | F7/F8/FA, `52+ch` |
| 16 | −600 mV | 2 | −599 to −201 | F7/F8/FA, `60+ch` |
| 17 | +500 mV | 2 | 201 to 499 | F7/F8/FA, `68+ch` |
| 18 | +800 mV | 2 | 301 to 749 | F7/F8/FA, `76+ch` |
| 19 | −1.2 V | 2 | −991 to −401 | F7/F8/FA, `84+ch` |
| 20 | Finish | — | — | Closes the procedure |

Steps 2–4 also store the centered value, even though validation uses the raw mean. Steps 5–8 write to four shared words without adding the channel index. An accepted result advances through the channels at `0x00436550`. Because the address is shared, consecutive accepted results for one step overwrite the same word. Before reproducing this behavior, confirm what wiring instructions the wizard gives for these steps. The code uses signed points for local interpolation and little-endian encoding for transport.

## 4. Observed persistence and proposed integration

`0x00439CC0` calls `dsoWriteCalData` (`0x10008360`), updates the reference temperature, and calls `dsoWriteAmpCalData` (`0x10008200`). The first routine sends `B1–B4` with 32 data bytes per block and checks each opcode echo. The second sends `F1` and `F2` with 63 bytes each and `F9` with the remaining 58 bytes. The binary compares the final reply byte with `F1` after sending `F9`. Static inspection established this behavior. The firmware response still requires verification. Readback uses B5/B6 for 128 bytes and F7/F8/FA for 184 bytes. The read and write bank boundaries differ.

| Deliverable | LibreScope integration | Acceptance criteria |
|---|---|---|
| **1. Volatile autozero** | Provide an exclusive operation in the USB backend. Reuse Triggered capture and bank reads in a private window. Publish all 24 zeros together after validating all ranges. Confirm `F6` and configuration restoration on success, cancellation, and timeout. If synchronization is lost, mark the session unavailable until recovery is confirmed. | Replay reproduces the 24 PCAP means. Exercise a wrong ACK, missing data, a concurrent attempt, `F6` failure, timeout, cancellation, and reopening. Repeat on Linux with grounded inputs and confirm that Triggered, Roll, and Scan resume. |
| **2. Apply calibration during acquisition** | Build an effective transform per device, channel, and range in `UsbDevice`. Use it to publish samples, compute the inverse trigger level, and populate the Raw16 header. Fix the transform for each segment. Preserve device identity during recovery and report a gap if the transform changes. | The preview, replay, and CSV for a new capture report the same physical value. Older files retain their original interpretation. Verify polarity, probe setting, and triggering with the square wave on CH1 and CH8. |
| **3. Thermal repeat** | Initially schedule autozero with acquisition stopped. Use a monotonic clock, store the current reference after success, and expose the result in the daemon. Recalibration during recording requires a coordinated interruption and a new segment if the coefficients change. | Replay verifies the thresholds and the 120 s interval. Bench tests verify repeatability during warm-up and preservation of active sessions. |
| **4. Amplitude wizard** | Implement the steps and validation in the daemon. CLI and Qt consume the same progress information and offer repeat and cancel operations. Save a profile on the host first. The piecewise curve needs a versioned Raw16 representation. At this stage, the format stores an affine transform. Use the emulation test of the original interpolation function as the oracle. | Use a measured DC source, exercise points inside and outside each limit, compare corrected codes with the original, and verify conversion, replay, and export on Linux. |
| **5. Explicit write to the device** | Export both original tables before writing. Validate the reply for the firmware, reread both complete blocks, compare them byte for byte, and provide recovery from an interruption between banks. Require separate authorization for writing a computed profile. | A controlled bench test confirms the `F9` ACK, readback, and restoration following a partial write. |

Existing entry points include the USB backend, recorder initialization, Raw16 metadata, service contracts, and emulated comparison. [USB backend, trigger, and publication](../../src/backends/usb_device.cpp) · [Recorder initialization](../../src/service/acquisition_run.cpp) · [Raw16 metadata](../../include/hantek/recording/capture_format.hpp) · [Service contracts](../../include/hantek/service/rpc_contracts.hpp) · [Emulated comparison](../../tools/reverse_engineering/compare_scope_calibration.py)

Integration tests should exercise USB replay, capture rotation, and the local service. The Hantek's 1 kHz square wave covers acquisition and triggering. Use grounded inputs for zero validation and a measured DC source for amplitude references. [USB replay](../../tests/usb/usb_replay_test.cpp) · [Capture rotation](../../tests/recording/capture_rotation_test.cpp) · [Local service](../../tests/presentation/local_service_test.cpp)

## 5. Multipoint conversion, compensation during acquisition, and triggering

### Curve used by the executable

`Scope.exe:0x00406910` subtracts the session zero before calling `0x00406380`. In the interpolated regions, the routine interpolates the **gain**. For two centered points `a` and `b`, the gains at the ends are `gₐ = yₐ/a` and `gᵦ = yᵦ/b`, where `y` is the reference corrected count. The intermediate result is `x × [gₐ + (x − a)/(b − a) × (gᵦ − gₐ)]`. This produces a quadratic term between the points when the gains differ. Linear interpolation of voltage between two references matches at the endpoints and can differ within the segment.

Outside the measured points, the behavior depends on range and polarity. Hardware range 1 extends the gain at the nearest endpoint. On the negative side of range 3, the last branch continues interpolating the gain from the final two points beyond the last point. The original path also truncates to an integer and applies vertical zoom in a later step. Preserve the Float32 operation order when matching the original count results.

The x86 oracle was rerun with both binaries verified by SHA-256. The `double` reconstruction matched 12,285 of 12,288 centered CH1 inputs across the three ranges. The three differences were one count each in the known truncation cases. A separate caller test matched all 73,728 output words across the nine vertical indices, with and without inversion. These tests verify digital conversion under controlled parameters. Measuring the device's voltage curve requires an independent DC sweep. [x86 oracle](../../tools/reverse_engineering/compare_scope_calibration.py)

### Autozero in the acquisition loop

At `Scope.exe:0x00460810`, the routine reads the pending-processing flag at offset `+0x118EC` of the outer object. On completion of a normal window, `0x004609B0` calls `0x0043E3A0` and rearms the flag at `0x004609B5`. When the flag is set and the internal mode at `CHard+0x114` is 0, `0x00460857` calls the temperature reader. The branch at `0x00460870` calls compensation only if `CHard+0x1187C` and `CHard+0x17EB0` both equal zero. The first field also guards the `dsoGetNowT` read at `0x00439F30`. Internal mode 1 queries temperature through a separate branch, but its subsequent call to `0x00435A80` returns immediately in this version.

If the thermal difference reaches the thresholds in section 2, `0x00436320` stores the tick and calls the same autozero wrapper used at startup. The wrapper restores the configuration and resends the trigger threshold using the updated zero. The binary supports autozero from the acquisition routine, with its own grounding and capture. Its cadence and effect on the interval between windows still need hardware measurements. A USB capture of this path should correlate `E4/E6`, `F5/F6`, all three windows, and the first `AB` after restoration.

Across the six local PCAPNG files, traffic sent to endpoint `0x02` included 10,257 `E6 01` requests and ten `F5/F6` pairs. Each `F5` began 6–11 ms after the last `B0` for the same device, matching the observed startup pattern. `nova_Captura.pcapng` contains 642 `E4/E6` query pairs and no `F5/F6` pair. The captures confirm that the original software reads the sensor during real sessions. Thermal autozero outside startup remains unconfirmed.

Starting at frame 5997 in `hantekOndaQuadrada.pcapng`, the session yielded 2,080 five-word `E6` replies over 165.17 s. The DLL formula gives 17.796 units on the first reading, with a minimum of 17.055 and a maximum of 18.537. The largest change from the first reading was 0.741 units. The first reading in the PCAP does not establish the value stored at `CHard+0x17CB0`. The public manual recommends warming up for 20 minutes and repeating manual calibration after an ambient change of at least 5 °C. The internal routine compares the sensor reading with its reference in RAM. [Hantek manual V1.0.5, section 1.7](https://www.hantek.com/Product/Hantek1008/Hantek1008_Manual.pdf#page=8)

### Trigger threshold conversion

The threshold setting at `Scope.exe:0x00439C19` and restoration after autozero at `0x00435011` pass the DLL the level in internal screen units, the vertical index, the channel/range zero, and the linear gain from `0x004378D0`. At `HTNTLVDll.dll:0x10007A60`, an SSE sequence calculates `trunc(Float32(zero + level / zoom / gain))`, with division in that order. The DLL sends the lower 12 bits in `AB`. This path applies no saturation. Multipoint conversion is used for the displayed samples.

An isolated DLL test in Unicorn ran the original arithmetic on six vectors. An electrical zero yielded the zero code. On CH1 at vertical index 4, an internal level of `1250` yielded ADC code `2259`. In the display conversion, the delta `2259 − 1921` yielded `473` corrected counts before the 2.5× zoom. After truncation, the resulting screen value was `1182` for a requested level of `1250`. Another vector yielded `6019` in the threshold arithmetic, whose lower 12 bits equal `1923`. These results come from isolated arithmetic. They establish no UI behavior for out-of-range levels.

LibreScope needs to test a multipoint curve for monotonicity over the useful domain before using its inverse for triggering. A 4,096-entry LUT per channel and range makes it possible to check monotonicity and compare forward conversion with its inverse before choosing a runtime strategy for Raspberry Pi. Raw16 can still represent the affine profile. A multipoint curve needs a recorded transform version for consistent replay and export.

### Independent evidence and hardware testing

The libsigrok pull request was submitted on September 6, 2026 and was open when consulted. It uses a zero and a volts-per-count factor for each channel and range, with a trigger threshold selected in volts. On the development unit, similar count drift appeared across all three ranges after the instrument had been powered for days. A common offset is consistent with this result. The cause and whether thermal autozero can correct it remain open. Results from the CAL output use its nominal amplitude as the reference. [libsigrok PR #301](https://github.com/sigrokproject/libsigrok/pull/301) · [Independent zero and scaling test](https://github.com/vk4tmz/hantek-1008c/blob/main/docs/a2-range-calibration.md)

To characterize the LibreScope test unit, first record the distribution of externally and internally grounded zeros through warm-up. For the DC sweep, measure the voltage at the loaded BNC, save Raw16 data, and log temperature, range, channel, and sweep direction. Reserve voltages between the wizard's reference points to validate affine gain, the reconstructed Scope.exe curve, and direct voltage interpolation. Measure saturation, nonmonotonic regions, and channel repeatability. In the binary, steps 5–8 use shared words. The wiring instructions and the effect on each channel still need hardware confirmation.

## 6. Initial implementation and remaining work

### Manual calibration in LibreScope

The CLI supports affine calibration. To adjust amplitude with one reference point, use a zero profile from the same device and specify the channel, input range, and measured DC voltage. The next section describes the multipoint procedure in Qt Quick.

```sh
librescope_acqd --calibrate-zero zero.json
librescope_acqd --calibrate-amplitude zero.json calibrado.json 1 20V 5.0
librescope_acqd --device usb --usb-calibration calibrado.json --storage raw --output captura.lsrec
```

The zero command measures three windows with the inputs grounded internally. The amplitude command computes an affine gain from the previous zero and one DC reference. The host stores the coefficients in a file associated with the device by its serial number or factory tables. Reproducing the Scope.exe piecewise curve and writing to the EEPROM remain future work. The LSREC field `cal_gain` stores the effective gain from the profile. Calibration starts in response to an explicit command or click.

When you select a profile in the service, it reads the coefficients from a regular file and keeps them in memory for subsequent acquisitions. The service uses those same coefficients to validate the trigger before creating a recording. If the Qt service is still holding the USB interface for the generator, the calibration button requests that the service release it. Stop the generator first, and reload its previous configuration after the release. When opening a hardware acquisition session, the backend checks `F6` before publishing samples. Ghidra shows that the original DLL checks the `F6` echo separately from the `B0` handshake.

In the December 3, 2026 bench test, autozero produced all 24 coefficients with the device grounded. The three Raw16 recordings from the Windows run stored the zero and gain values exactly as saved in the profile. The largest absolute channel median in the CSV exports was within one nominal count in each range. On the 20 V range, the first two-second run at a 0 V threshold produced no blocks. Repeated four-second runs yielded six valid blocks at 0.5 V and 41 at 0 V. On Linux under WSL2, the same device generated a profile and recorded 58 valid Roll blocks with it applied, with zero gaps or overruns. Replay exercised linear gain and recovery after capture failure. Hardware amplitude validation still requires a measured DC source.

The Scope.exe PCAP provides the startup autozero sequence, the three grounded windows, and all 24 reference results for replay. LibreScope saves the autozero profile on the host. Hardware recovery on Linux has been verified in Roll. Triggered and Scan still need the same bench test.

### Custom multipoint profile

With the signals disconnected and acquisition and the generator stopped, open **Funções → Calibração USB** (Functions → USB calibration) and select **Ajustar zero** (Adjust zero). Then select **Calibrar amplitude** (Calibrate amplitude), the range, and the channel. Connect the DC source to that channel and put the multimeter in parallel with the BNC input. Select V or mV and enter the measured voltage, including its sign. The service measures the internal zero for that range before sampling the source. Repeating a reference voltage replaces the existing point at that voltage. After you measure at least one point on each side of 0 V, select **Usar perfil** (Use profile) to apply the curve for that channel and range.

Qt Quick saves each result in the application's profile directory and remembers the most recently saved profile. Use **Abrir perfil** (Open profile) to choose another file, **Exportar perfil** (Export profile) to save a copy, and **Usar valores nominais** (Use nominal values) to deactivate the profile in the daemon. During a measurement, **Cancelar** (Cancel) requests restoration of the inputs and discards the pending measurement. **Conferir temperatura** (Check temperature) compares the internal reading with the value recorded at zero calibration and indicates when it is worth repeating the adjustment. The user initiates each adjustment.

```sh
librescope_acqd --calibrate-zero zero.json
librescope_acqd --calibrate-point zero.json negativo.json 1 2.5V -0.201
librescope_acqd --calibrate-point negativo.json curva.json 1 2.5V 0.498
librescope_acqd --device usb --usb-calibration curva.json --storage raw --output captura.lsrec
librescope_acqd --calibrate-zero curva-zero-novo.json curva.json
librescope_acqd --inspect-usb --calibration > tabelas-de-fabrica.json
```

The v2 JSON profile stores up to eight pairs of centered ADC count and voltage, plus the origin, for each combination of the three hardware ranges and eight channels. Each voltage must have the same sign as its count delta. The points must be strictly increasing on both axes. An incomplete set leaves the affine scale in effect for that channel and range. The custom model joins the points with line segments and extends the end slope for display outside the measured range. The trigger uses the curve within the measured points, with separate handling for rising and falling edges. To verify the scale, apply intermediate voltages that were excluded from the fit and compare LibreScope's measurements with the voltage at the BNC.

Multipoint Raw16 uses LSREC v6 to store the curve points in the segment. Reproducing the interpolated gains of Scope.exe, applying the factory tables directly, and verifying the original sequence for steps 5–8 remain under investigation. The inspection command can export a copy of the original tables for analysis.

On December 3, 2026, LibreScope in the Windows VM recorded three Triggered windows of 500 samples per channel in each range, with all eight inputs grounded externally. Channel medians were 7 to 16 counts below the factory words. Repeating the ±400 mV capture kept the CH6 median at 1855 and showed up to 26 counts peak-to-peak in one window. Use the externally grounded capture as the baseline for this unit and compare it with the `F5`/`F6` autozero in the same Linux run. The earlier startup capture used internal ground in a separate session. Further measurements are needed to identify the cause of the offset and set an absolute tolerance.

| Future work | What to check in the original Scope.exe |
|---|---|
| Thermal compensation | Trace the state that permits the call during warm-up and the cadence of `E4/E6`. Confirm when acquisition is interrupted and how it resumes. The initial LibreScope implementation can defer the operation until the instrument is idle. |
| Amplitude wizard | Observe the instructions and wiring sequence for steps 5–8, whose four words are shared between channels. Capture the acquisition and resulting values with a measured DC source to validate scaling and interpolation end to end. |
| Writing to the device | Run a dedicated test of the `F9` ACK, rereading both tables, and recovery from a partial write. The original software can write after an accepted step, so bench observations of this path must account for changes to the EEPROM. |
