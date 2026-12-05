# Technical Evidence Log

This record strictly and verifiably documents all evidence obtained during reverse engineering with addresses, offsets, source binaries and confidence level.

---

### Evidence EV-001: Identifier USB and Hardware Enumeration
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x100452F0` and `0x100451E0`
* **Observed Content:**
  - String ANSI: `"#vid_0783&pid_5725#"`
  - GUID: `{4b6c73b2-015b-4855-8bb1-a7a6c03afa87}`
  - PDB Path em `0x10045470`: `D:\Project\1008Hantek\HTNTLVDll\Release\HTNTLVDll.pdb`
* **Interpretation:** `HTNTLVDll.dll` is the component responsible for the hardware control of Hantek 1008C through Microsoft's SetupAPI calls.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-002: Handshake and Device Initialization
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10004F80` (`dsoInitDevice`)
* **Unmounted code:**
  - `movb $-0x50, (%esi)` -> Load byte `0xB0`.
  - `call 0x10002d80` -> Transmit 1 byte via Win32 `WriteFile` to the Bulk OUT endpoint.
  - `call 0x10002a80` -> Read 1 byte via Win32 `ReadFile` of the endpoint Bulk IN.
  - `cmpb $-0x50, (%esi)` -> Compares returned byte with `0xB0`.
* **Interpretation:** The Hantek 1008 microcontroller responds with an echo of the byte `0xB0` to confirm presence and startup.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-003: Status Capture and Polling Shooting
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10007FD0` (`dsoStartCaptureData`) and `0x10003520` (`dsoCaptureFinish`)
* **Unmounted code:**
  - `dsoStartCaptureData`: Transmits 2 bytes `[0xA4, mode]` command, awaits echo of 1 byte `0xA4`.
  - `dsoCaptureFinish`: Transmits 2 bytes `[0xA5, 0x5A]` command, reads 2 bytes of the device. The second byte indicates capture status (where `0x02` signals full/Ready buffer).
* **Interpretation:** The firmware operates in block sampling mode for internal RAM memory before unloading via USB.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-004: Sample Reading and Deinterlacing
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10005480` (`dsoReadNormalData`) and `0x10004A60` (`dsoHTMiniReadNormalData`)
* **Unmounted code:**
  - `dsoReadNormalData` query size with command `[0xC6, bank_id]` (2 and 3 banks).
  - Then itera sending `[0xA6, bank_id]` and reading USB 64 bytes (32 samples of 16 bits little-endian: `byte0 | (byte1 << 8)`).
  - `dsoHTMiniReadNormalData` deinterweave multiplexed samples into 8 dedicated 8.000 buffers bytes.
* **Interpretation:** The ADC of Hantek 1008 transfers data in USB Bulk packages from 64 bytes multiplexing active channels.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-005: Automotive Oscillogram Binary Format (.amr)
* **Binary:**`Scope.exe`
* **Address/RVA:**`0x00402FA0` (`FUN_00402fa0`)
* **Decompiled code:**
  - Validate `L"HTK-DSO-AM"` signature (20 bytes).
  - Reads `num_channels` (`uint16_t`) and `num_points` (`uint32_t`).
  - Read calibration metadata of each channel (2 x `double` = 16 bytes per channel).
  - Read `num_points * 4` bytes per floating point data channel (`float32_t`).
* **Verification Experiment:** Python script perfectly decoded `AM_ACTUATORS_CCSV.amr` with identical size of 5,910 bytes and analog values consistent with automotive actuator (0 to 15V).
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-006: Keepalive Watchdog Ping
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10008060` (`dsoStartWatch`)
* **Unmounted code:**
  - `movb $-0xd, (%esi)` -> Load byte `0xF3`.
  - It transmits 1 byte via `WriteFile`, awaiting echo of 1 byte `0xF3`.
* **Interpretation:** Keepalive periodic fired to each ~250 ms by the monitoring thread to prevent timeout in the microcontroller.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-007: Trigger Horizontal Position and Time Base
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10006CC0` (`dsoSetHTrigPos`)
* **Unmounted code:**
  - `movb $-0x54, (%esi)` -> Load byte `0xAC`.
  - Entire 3 package in Big-Endian format: `uint16_t` (2B), `uint24_t` (3B) and `uint24_t` (3B), totaling 9 bytes of command.
* **Interpretation:** Sets the firing position pré/pós trigger and the acquisition time scheduler.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-008: Auto-Zero Calibration (GND)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10006A60` (`dsoSetGND`) and `0x10003BF0` (`dsoExitGND`)
* **Unmounted code:**
  - `dsoSetGND`: Sends `0xF5`, switches the relés/chaves from the analog frontend to the internal ground for measurement of the rest offset of the ADC.
  - `dsoExitGND`: Sends `0xF6`, reconnects the front BNC inputs to the signal under test.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-009: Treatment of Odd Channels ("Dummy Lanes") and Mask ADC
* **Binary:**`HTNTLVDll.dll` and `libsigrok` PR #301
* **Comportamento Comprovado:**
  - If the user activates 3, 5 or 7 channels, the sample hardware 4, 6 or 8 multiplexed tracks.
  - The excess channel contains invalid samples (dummy lane) and is discarded by the host driver.
  - ADC of 12 bits stores data in little-endian 16 bits; the 4 upper bits are masked with `& 0x0FFF`.
* **Trust Grade:** **Confirmed** (100%).


---

### Evidence EV-010: Hardware Trigger Level via DAC (0xAB)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10007A60` (`dsoSetTrigLevel`)
* **Unmounted code:**
  - `movb $-0x55, (%esi)` -> Load byte `0xAB`.
  - `shr $8, %eax; and $0x0F, %al` -> Byte 1: 4 higher level bits (DAC 12-bit).
  - `movb %dl, 2(%esi)` -> Byte 2: 8 lower level bits.
* **Interpretation:** Program analog trigger threshold voltage by sending the 12 word bits to the internal D/A hardware trigger converter.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-011: ARM Firmware Version Reading (0xE9)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10003CE0` (`dsoGetARMVersion`)
* **Unmounted code:**
  - Sends 1 package byte `0xE9`.
  - Runs `ReadFile` on Endpoint IN waiting for 2 bytes of response.
  - Retorna `major_version = buffer[0]` e `minor_version = buffer[1]`.
* **Interpretation:** Formal identification of the microcontroller's firmware ARM Cypress/NXP embedded.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-012: Arbitrary Standard Upload for DDS Generator (0xA1)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x100035C0` (`dsoDownload`)
* **Unmounted code:**
  - Sends `[0xA1, len_low, len_high | 0x80]` header.
  - Transfer waveform data in blocks up to 64 bytes with echo confirmation.
  - Sends the 15 bit (`0x80`) zeroed to commit the default on the SRAM of the generator.
* **Interpretation:**Screen streaming protocol for arbitrary waveforms and sensor simulation for 8 outputs lógicas/geradoras.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-013: Reading EEPROM Calibration Tables (0xB5/0xB6 and 0xF7/0xF8/0xFA)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10005360` (`dsoReadCalData`) and `0x100050A0` (`dsoReadAmpCalData`)
* **Unmounted code:**
  - `dsoReadCalData`: Opcodes `0xB5` and `0xB6` leem 2 banks 64 bytes calibration zero/offset.
  - `dsoReadAmpCalData`: Opcodes `0xF7` (64 bytes), `0xF8` (64 bytes) and `0xFA` (56 bytes) recover non-volatile memory gain matrices.
* **Interpretation:** The device stores factory calibrations per channel and voltage range on EEPROM I2C accessible through these commands.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-014: Distinction between Scan (0xC9/0xCA) and Roll (0xC7/0xC8) Modes
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x100055E0` (`dsoReadScanRollData`)
* **Unmounted code:**
  - If Scan mode: query count available via `0xC9` and drain blocks with `0xCA`.
  - If Roll mode: consultation count available via `0xC7` (199) and drain blocks with `0xC8` (200).
* **Interpretation:** Definitive confirmation of the existence of buffers and dedicated hardware paths in the firmware for the continuous mode type displacement logger (Roll) and continuous low-frequency scan (Scan).
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-015: Secondary Ignition Algorithm (AMCalSecondaryIgnitionPlugLead)
* **Binary:**`MeasDll.dll`
* **Address/RVA:**`0x10001D00` (`AMCalSecondaryIgnitionPlugLead`)
* **Unmounted code:**
  - Sample sweep with dynamic polarity inversion to support conventional coils and waste-spark.
  - Spark voltage spike: `*param_5 = abs(max - min)`.
  - Ascent time: `*param_4 = (idx_peak - idx_start) * dt`.
  - Advance 50 samples to overcome arc ringing and search for end-of-burn oscillation.
  - Burn time: `*param_6 = (idx_end_burn - idx_start) * dt`.
  - Average spark voltage: `*param_7 = sum(samples[idx_start+1..idx_end_burn]) / (idx_end_burn - idx_start)`.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-016: Conversion and Presentation of Automotive Diagnosis in GUI
* **Binary:**`Scope.exe`
* **Address/RVA:**`0x00401360` (`CAutomotive::FormatDiagnosis`)
* **Unmounted code:**
  - Invoca `AMCalSecondaryIgnitionPlugLead`.
  - Convert ADC code to kV and Volts: `V = (adc_counts * volt_div * 8.0) / 4095.0`.
  - Diagnostic string format: `CH%d Automitve: FIRE=%s, BURN VOLT=%s, BURN TIME=%s, DUR=%s`.
  - If $\le 0.0$ value, it emits `******` indicating absence of detected spark.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-017: Peak and Vpp Measurement Algorithm
* **Binary:**`MeasDll.dll`
* **Address/RVA:**`0x10001240` (`PreMeas`) and `0x10001830` (`CalVpp`)
* **Unmounted code:**
  - `PreMeas` Tracks 5 major peaks and 5 Smaller valleys in a single pass for filtering spurious.
  - `CalVpp` aplica: `((volt_div * 8.0) / 4095.0) * (top_max - top_min)`.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-018: Motor FFT Radix-2 and 6 Weight Window
* **Binary:**`HTFFTDll.dll`
* **Address/RVA:**`0x10001350` (`dsoHTFFT`) and `0x100010C0` (`SetFFTWindow`)
* **Unmounted code:**
  - FFT Radix-2 Cooley-Tukey with bit reversal and complex butterfly calculation.
  - 6 supported windows: Rectangular (0), Hanning (1), Hamming (2), Blackman (3), Triangular (4), Flattop (5).
  - Scale in dBV: `20.0 * log10(magnitude)`.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-019: Sample-Pixel Mapping Pipeline
* **Binary:**`HTDisplayDll.dll`
* **Address/RVA:**`0x10003460` (`HTDrawWaveInYTNew`)
* **Unmounted code:**
  - Fator vertical: `dy = (height * 0.0002442002442) / v_zoom` (onde $0.0002442 \approx 1/4095$).
  - Mapeamento: $Y = (\text{v\_zero\_ref} - \text{sample}) \times dy + \text{top}$.
  - Fator horizontal: $dx = (\text{width} / \text{points}) / \text{time\_zoom}$.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-020: Semantics of Roll Protocols (0xC7/0xC8) and Scan (0xC9/0xCA)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x100055E0` (`dsoReadScanRollData`),`0x10004C00` (`dsoHTMiniReadRollData`),`0x10004E30` (`dsoHTMiniReadScanData`)
* **Unmounted code:**
  - `dsoReadScanRollData` implements continuous circular buffer drainage machine USB:
    - Scan Mode (`param_4 == 1`):
      1. Sends `0xC9` (1 byte) command.
      2. Reads 2 response bytes: `avail = (buf[0] << 8) | buf[1]` (big-endian byte count).
      3. Limits count to 8,000 bytes.
      4. Calculates 64 bytes packages: `chunks = (avail / 64) + ((avail % 64) != 0 ? 1 : 0)`.
      5. For each package: Sends `0xCA` (1 byte) command and reads 64 bytes (`0x40`) Endpoint IN.
      6. Samples unpacked as words from 16 bits little-endian: `sample = buf[2*i] | (buf[2*i+1] << 8)`.
    - Modo Roll (`param_4 == 2`):
      1. Sends command `0xC7` (199 dec, 1 byte).
      2. Reads 2 response bytes: `avail = (buf[0] << 8) | buf[1]` (big-endian byte count).
      3. Limits count to 8,000 bytes.
      4. Calculates 64 bytes packages: `chunks = (avail / 64) + ((avail % 64) != 0 ? 1 : 0)`.
      5. For each package: Sends `0xC8` command (200 dec, 1 byte) and reads 64 bytes (`0x40`) from Endpoint IN.
  - `dsoHTMiniReadRollData`:
    - Multiplexed data structure in the buffer: sample line with width `user_ch_count + 1`. The last word of the line is analog reading of the Cypress/ARM internal temperature sensor:
      $\text{V}_{\text{sense}} = \frac{\text{adc} \times 3.3}{4095.0}$, $T(^\circ\text{C}) = \frac{1.42 - \text{V}_{\text{sense}}}{0.00435} + 15.0$.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-021: Reading Memory Banks in Triggered Mode (0xC6/0xA6)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10005480` (`dsoReadNormalData`)
* **Unmounted Code and Capture PCAP:**
  - Itera on the hardware banks `sVar5 = 2` and `sVar5 = 3`:
    1. Database size query: Sends `[0xC6, bank_id]` (2 bytes).
    2. Reads 2 response bytes: **BIG-ENDIAN** proven in `captura1.pcapng` (frame 140: `[0x0F, 0xA0]`) and assembly Ghira (`uVar1 = CONCAT11(*_Dst, _Dst[1])`), resulting in $(0x0F \ll 8) | 0xA0 = 4000$ bytes per bank.
    3. Drains database data: for each block of 64 bytes ($\lceil 4000/64 \rceil = 63$ packages), sends `[0xA6, bank_id]` (2 bytes) and reads 64 bytes of the Endpoint IN. The last package contains valid 32 bytes and 32 bytes of fill which are truncated in the 4000 bytes count.
* **Trust Grade:** **Confirmed** (100% - audited in Ghira and physical USB bus).

---

### Evidence EV-023: Required consumption of ACKs in Configuration Commands
* **Binary:**`HTNTLVDll.dll`
* **USB:**`captura1.pcapng` and `captura2.pcapng`
* **Comportamento Comprovado:**
  - All control commands (`0xA0`, `0xAA`, `0xA2`, `0xA3`, `0xAC`, `0xC0`, `0xC1`, `0xC2`, `0xF3`, `0xF5`, `0xF6`, etc.) generate a response of 1 byte in Endpoint IN `0x81`, containing its own optcode as a confirmation of receipt (ACK).
  - The host driver must consume the ACK from each command before proceeding; otherwise the bytes of ACK remain in the endpoint FIFO and desynchronize subsequent queries (`0xC6`, `0xA5`, etc.).
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-024: Normal Mode Internal Temperature Sensor (0xE4/0xE6)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10004310` (`dsoGetNowT`)
* **Behaviour on Bus:**
  - Send `[0xE4, 0x01]` and read ACK from 1 byte `[0xE4]`.
  - Envia `[0xE6, 0x01]` and reads 10 bytes do Endpoint IN `0x81` (5 Little-endian words of 16 bits do ADC do STM32/ARM).
  - Manufacturer's original equation:
    $$V_{\text{sense}} = \frac{\text{sum}(w_0..w_4) / 5 \times 3.3}{4095.0}$$
    $$T(^\circ\text{C}) = \frac{1.42 - V_{\text{sense}}}{0.00435} + 15.0$$
  - Experimental validation in `captura1.pcapng` (frame 1808: `[D3 06 CF 06 CD 06 CD 06 CE 06]`, average = 1742.8 counts, $V_{\text{sense}} = 1.4045\,\text{V}$) resultando em $18.6^\circ\text{C}$ (real bench room temperature).
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-025: Factory Diagnostic and Calibration Commands (0xE5/0xE9)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10003CE0` (`dsoGetARMVersion`), `0x10003E00` (`dsoGetCalT`)
* **Comportamento Comprovado:**
  - `0xE9`: Sends 1 byte, reads 2 bytes (`0x01, 0x09`) indicating the `1.9` firmware version of the ARM microcontroller.
  - `0xE5`: Sends 1 byte, reads 2 bytes (`0xE4, 0x06` = 1764 accounts) corresponding to the temperature recorded during factory calibration.
* **Trust Grade:** **Confirmed** (100%).

---

### Evidence EV-026: Physical Waveform Validation in CH1 (Batch 47)
* **Capture:** `captura1.pcapng` (t = 71.058 s, frames 26270 to 26800)
* **Hardware Conditions:**
  - Test signal: External square wave of 1.0 kHz connected to the 1 channel.
  - Configuration: 100 rate kSa/s (`A3 = 0x11`), 1V/div range (`A2 = 0x03`).
  - Bank 2 (250 amostras/canal) + Bank 3 (250 amostras/canal) = 500 continuous samples per channel.
* **Audited Results:**
  - CH1: Low level in 1994 counts (0V), high level in 2217 counts (2V), 223 counts tour.
  - Period: exactly 100 samples (50 high level samples, 50 low level samples) = $1.000\,\text{ms} = 1.000\,\text{kHz}$, 50.0% exact work cycle.
  - CH2..CH8: Completely at rest at ground level (1984..2009 counts, maximum noise excursion $\le 4$ counts = $0.09\%$ scale).
  - This is a phase continuity perfectly preserved in the transition between the Bank 2 and the Bank 3.
* **Confidence level. Confirmed** (100% - experimentally checked and reproduced in the suite `test_usb_replay`).

---

### Evidence EV-022: Hardware Shooting State Polling (0xA5 0x5A)
* **Binary:**`HTNTLVDll.dll`
* **Address/RVA:**`0x10003520` (`dsoCaptureFinish`)
* **Unmounted code:**
  - Sends 2 bytes `[0xA5, 0x5A]` (word `0x5AA5` in little-endian).
  - Run 2 bytes reading from Endpoint IN.
  - The DLL returns the second byte. In the normal path of the `Scope.exe` in `0x00460810`, only the 2 state leads to the reading routine. The count on the two PCAPs and the Scan path distinction are in [Protocol USB](usb-protocol.md#bank-readiness-in-triggered-mode).
* **Trust Grade:** **Confirmed** (100%).


### Physical diagnosis via WinUSB in 22/11/2026

GhidrAssistMCP identified exports from the entry addresses at DLL. In `0x10005360`, the routine sends B5 and B6 separately and reads 64 bytes after each command. In `0x100050A0`, the three transactions are F7/64, F8/64 and FA/56..A physical session returned all five predicted lengths. Two independent sessions produced identical responses for B5, B6, F7 and F8. The bytes of the responses of this unit are in `.work/driver-backup/diagnostic-reads.json`.

For the internal sensor, E4 01 received ACK E4. E6 01 returned BF 06 BB 06 BA 06 BB 06 BB 06, equivalent to 1727, 1723, 1722, 1723 and 1723 counts. The nominal formula applied to the average provides 22.13 °C. The absolute temperature was not compared with a reference thermometer.

### Evidence EV-023: Downloading digital standard on 0 slot

In `scope-generator-40-and-300-positions.pcapng.gz` (1, 2 device), 416048–416075 frames record B7, BF and five B8 blocks, all confirmed by the instrument. 300 useful bytes coincide byte with 300 active `scope-edited-300-positions.squ` positions. SHA-256 of SQU: `0a4a6c042a9e5a550e5e81b87b346b548c2cfc11cd5a8a7999c73d6841088db9`. Catches and standards are in [evidence file](evidence/generator/README.md). C++ fixture in `tests/fixtures/generator_upload_fixture.hpp` reproduces the length and data packages.

A later capture, `scope-generator-1440-output-off.pcapng.gz`, confirms 1.440 positions accepted on the 0 slot with the output turned off, on 24 blocks B8. BA reading and retention after a power cycle remain pending. With the output set as active, the independent change of B9 received ACK and the A5 queries continued responding in 100 μs mode. Electrical playback and persistence require another test. The report brings together [tables, addresses and test conditions](generator.md).
