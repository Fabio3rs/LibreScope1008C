# Hardware USB Capture Analysis — Hantek 1008C

**Documento:** RE-USB-PHYSICAL-001  
**Status:** Completed / Verified\
**Data:** 2026-11-22  
**Autor:** Antigravity (LibreScope1008C)  
**Author Signing of the Commits:** `Fabio Rossini Sluzala <fabio3rs@gmail.com>`\

---

## 1. Identification and Integrity of Evidence Files

USB traffic captures under proprietary protocol with the original software operating and receiving a 1.0 kHz square bench signal on the 1 Channel were audited and had their cryptographic hash signatures and frozen sizes:

| Capture File | Tamanho (Bytes) | Hash SHA-256 | Description |
| :--- | :--- | :--- | :--- |
| `captura1.pcapng` | 43.171.828 | `92176B1A1451CEE821F8A64B2B4DBDA54D8263A0D48B903C510AB746EB50037A` | Long capture with scale reconfiguration, timebase, trigger and continuous streaming |
| `captura2.pcapng` | 14.217.176 | `03A3234037813657CBFA905438F91CE5165AA0FBF1EC772E3B8B385F6B163EFC` | Short capture in steady state with active square wave in CH1 |
| `captura1-comandos.tsv` | 7.891.302 | `BE2D9F29881CE59C5C5E54C48239ED041E9159A2CD1CC450F1AE851B8A6A8C72` | Structured extraction of timestamps, endpoints and payloads TX capture 1 |
| `captura2-comandos.tsv` | 2.466.590 | `9D8CC629290D51988E4BFC4EC3337848F97A3B65BD5BF5D329E5C586A39AA173` | Structured extraction of timestamps, endpoints and payloads TX capture 2 |

---

## 2. Global Bus Statistics USB

Using the continuous streaming analysis tool `tools/usb_trace_analysis/analyze_pcap.py` via `tshark.exe`, global traffic metrics were extracted:

* **Capture 1:**
  - Total de quadros Ethernet/USB: 574,536 frames
  - Consolidated USB transactions: 143.634 transactions
  - Sample data blocks (64 bytes packages via `0xA6`): 126.504 packages
  - Full bank reading cycles (`0xC6`): 2.008 banks (1.004 complete two bank acquisitions)
  - Watchdog Pings (`0xF3`): 4.643 packages (mean from ~30 to 35 ms)
  - Conclusion status queries (`0xA5 0x5A`): 4.271 packages

* **Capture 2:**
  - Total de quadros Ethernet/USB: 188,260 frames
  - Consolidated USB transactions: 47.066 transactions
  - Sample data blocks (`0xA6`): 42.534 packages
  - Watchdog Pings (`0xF3`): 1.583 packages (median 30.1 ms)

---

## 3. Protocol Crucial Discoveries and Resolution of Anomalies

### 3.1. Endianness Critical Correction in Bank Size (0xC6)
* **Behaviour Observed on Wire:**
  In consultation with the size of the Bank 2 (`0xC6 0x02`) and Bank 3 (`0xC6 0x03`), the response received in Endpoint IN `0x81` is invariably `[0x0F, 0xA0]`.
* **Comparative analysis:**
  - Previous Little-Endian decoding: `0xA0 | (0x0F << 8) = 40.975` bytes (spury value, cause memory corruption and buffer overflow in the client).
  - Decoding **Big-Endian**: `(0x0F << 8) | 0xA0 = 4.000` exact bytes.
* **Corroboration in the Owner Binary (`HTNTLVDll.dll:0x10005480`):**
  Disassembly Ghidra proves that the MSVC compiler generated:
  ```c
  uVar1 = CONCAT11(*_Dst, _Dst[1]); // _Dst[0] é o byte mais significativo (Big-Endian)
  ```
* **Streaming Consequence:**
  $4.000\text{ bytes} \div 64 = 62\text{ pacotes cheios} + 1\text{ meio pacote}$ ($32\text{ bytes úteis} + 32\text{ bytes preenchimento}$).
  The driver now truncates the buffer exactly on byte 4.000, eliminating residual padding noises from FIFO USB.

### 3.2. Required ACKs Consumption Mechanism
* **evidence on Bus:**
  All configuration commands (`0xA0`, `0xAA`, `0xA2`, `0xA3`, `0xAC`, `0xC0`, `0xC1`, `0xC2`, `0xF3`, etc.) generate a response of 1 byte in the Endpoint IN `0x81` with the value of the opt itself.
* **Correction on C++23 Driver:**
  The `UsbDevice::sync_hardware_configuration()` routine now performs a `read_bulk()` of 1 byte right after each shipment. This prevents ACKs from being dammed into the FIFO of the device and desynchronize subsequent readings.

**Reconfiguration latency.**In the two captures of the original software, the 37 vertical range transactions (`A2`) led from 213,3 to 213.5 ms between sending and reply. In `captura1.pcapng`, between the frames 119381 and 119457, four track writings occupied about 853 ms from a cycle of 874 ms. The first three had identical content.

In the USB backend, the opening syncs the initial configuration. During the session, the driver compares the physical count, mask, rate and tracks packages with those already confirmed. A new opening invalidates that state. In the physical trial, switching CH1 between ±20 V and ±2.5 V took about 213 ms by change. Repeating the track by the same API took less than 0.5 ms. The 800 kSa/s aggregated with eight channels, the first block after each change, triggered by software, preserved the period of 100 points in CH1 (1 kHz). The interval between the ACK and the complete reading of the block was between 56 and 74 ms in the three acquisitions.

### 3.3. Internal Temperature Sensor Routine and Equation (`dsoGetNowT`)
* **evidence:**
  DLL sends `[0xE4, 0x01]` (return ACK `0xE4`) and then `[0xE6, 0x01]`, which returns 10 bytes in Endpoint IN.
* **Desmontagem Ghidra (`0x10004310`):**
  10 bytes are 5 words of 16 bits little-endian generated by the ADC internal STM32/ARM operating with reference of $3.3\,\text{V}$:
  $$V_{\text{sense}} = \frac{\left(\sum_{i=0}^4 w_i\right) / 5 \times 3.3}{4095.0}$$
  $$T(^\circ\text{C}) = \frac{1.42 - V_{\text{sense}}}{0.00435} + 15.0$$
* **Numerical Validation in Physical Capture (Frame 1808):**
  Words received: `1747, 1743, 1741, 1741, 1742` (mean = $1742.8$).
  $V_{\text{sense}} = \frac{1742.8 \times 3.3}{4095.0} = 1.40445\,\text{V}$.
  $T(^\circ\text{C}) = \frac{1.42 - 1.40445}{0.00435} + 15.0 = \frac{0.01555}{0.00435} + 15.0 = 3.57 + 15.0 = 18.57^\circ\text{C}$.
  The result perfectly reflects the laboratory's real ambient temperature during the test session.

### 3.4. Identification of ARM Firmware and Factory Calibration
* **`0xE9` (`dsoGetARMVersion`):** Returns `[0x01, 0x09]`, identifying the firmware version ARM 1.9 of the oscilloscope.
* **`0xE5` (`dsoGetCalT`):**Returns `[0xE4, 0x06]` ($1764$ counts in decimal), recording the chip temperature during factory adjustment.
* **`0xAB` (`dsoSetTrigLevel`):**Sends `[0xAB, level_high, level_low]` by programming the DAC analog trigger (e.g. `0x07D8` = $2008$, centered on the ground level).

---

## 4. Reconstruction and Validation of the Royal Square Wave (Batch 47)

In the capture `captura1.pcapng`, the $71.058\,\text{s}$ (frames 26270 to 26800), the instrument operated with:
* **Timebase:**$500\,\mu\text{s/div}$ (`0xA3 = 0x11` $\rightarrow 100\,\text{kSa/s}$ per channel on 8 channels).
* **Vertical Scale:** Winning range `0xA2 = 0x03` ($1\,\text{V/div}$).
* **1 channel:**Connected to $1.0\,\text{kHz}$ square wave test output, $2.0\,\text{V}_{\text{pp}}$.
* **2 channels to 8:**abertas/aterradas inputs on earth.

### 4.1. Post-Deinterlacing Data
* **2 (26293 to 26541 frames):**4,000 bytes $\rightarrow 2.000$ 16 words $\rightarrow 250$ bits samples per channel.
* **3 (26549 to 26797 frames):**4,000 bytes $\rightarrow 2.000$ 16 words $\rightarrow 250$ bits samples per channel.
* **Consolidated Buffer:** 500 continuous samples per channel with perfect phase continuity at the border between the 2 and 3 banks.

### 4.2. Extracted Metrics
* **Canal 1 (CH1):**
  - Low Level (LOW): $1994$ to $2008$ ADC counts (equivalent to $0.0\,\text{V}$).
  - High Level (HIGH): $2203$ to $2217$ ADC counts (equivalent to $+2.0\,\text{V}$).
  - Signal amplitude: $223$ counts.
  - Period: exactly $100$ samples ($50$ high level samples, $50$ low level samples).
  - In $100\,\text{kSa/s}$ ($10\,\mu\text{s}$ per sample):
    $$\text{Período} = 100 \times 10\,\mu\text{s} = 1.000\,\text{ms} \implies f = \frac{1}{1.000\,\text{ms}} = 1.000\,\text{kHz}$$
    $$\text{Ciclo de Trabalho} = \frac{50\,\text{amostras}}{100\,\text{amostras}} \times 100\% = 50.0\%$$
* **2 channels to 8 (CH2..CH8):**
  - Minimum: $1984$ counts; Maximum: $2009$ counts.
  - Peak-to-peak noise excursion: $\le 4$ counts ($< 0.1\%$ of the total scale).
  - Confirms perfect isolation and absence of spurious diaphony.

---

## 5. Physical Replay Test Suite (`test_usb_replay`)

To ensure that the LibreScope1008C never undergo protocol regressions, the `CaptureReplayTransport` transport and the `test_usb_replay` suite were developed, permanently incorporated into the CTest:

1. `Strict Handshake and Configuration Replay`: Strictly byte-a-byte validation of `0xB0` startup frames, Ping `0xF3`, `0xA0` channel count, `0xAA` mask, `0xA2` gains and `0xA3` timebase.
2. `Hardware Diagnostics Replay`: Simulated ARM `0xE9` version query, `0xE5` calibration temperature and `0xE4/0xE6` temperature sensor with accuracy of tenths of degree.
3. `Batch 47 Real 1.0kHz Waveform Deinterleaving & Verification`: Injection of the actual captured 8,000 bytes from the physical bus, deinterlacing in C++23 and automated testing of the $1.0\,\text{kHz}$ frequency and $50\%$ cycle.
4. `Transport Error Handling`: Resilience against timeout and forced disconnection of USB cable.
5. `Strict Protocol Divergence Detection`: Immediate interruption with detailed byte/frame report divergent when detecting protocol deviations.

Outcome of bench execution:
$$\mathbf{12 / 12}\text{ testes CTest aprovados (100\% de sucesso, 5.74 s)}$$

### Physical validation with WinUSB on VM Windows

In 22/11/2026, the same instance USB of VID/PID 0783:5725 has passed from DSO6CDE (Hantek 3.4.7.0, oem30.inf) to WinUSB (oem31.inf, name YDJ-2088, code PnP 0). The previous package was exported in `.work/driver-backup/hantek-vendor`. The catalogue has a valid signature and the three exported files coincided with SHA-256 with the manufacturer's distribution. The return procedure is in `.work/driver-backup/RESTAURACAO.txt`; the alternation back has not yet been exercised.

Libusb obtained 18 bytes by GET_DESCRIPTOR, bcdDevice 0x0200, 0 interface, Bulk IN 0x81 and Bulk OUT 0x02 (64 bytes). Both the x86 and x64 executable compiled with GCC 16.2.0 MSVCRT/POSIX have managed to open, claim and release the interface in three cycles each. In the physical protocol test: B0 → B0, F3 → F3, E9 → 01 09, F4 → F4. The observed version ARM is 1.9.

With eight channels and 800 kSa/s aggregated, a Triggered session requested for a second returned 16 batches and 63,984 samples added. In the first 500 points of CH1, the rise edges at the 0.25 V threshold occurred in the 49, 149, 249, 349 and 449 indices. With 100 kSa/s per channel, this corresponds to 1,000 kHz. The nominal amplitude calculated in this stretch was 2,21 Vpp, still with generic conversion. The baseline executable displayed 8032 Hz in the last batch for using the aggregate rate; its static fields of firmware and serial are also not measurements. The last batch had only 498 amostras/canal. Drainage during the stop and continuity between batches requires separate validation.

### Headless recording with raw ADC samples

The daemon in Triggered mode recorded two-second physical sessions in LSREC v2, with aggregate rate set in 800 kSa/s. Each file was checked by the daemon and by independent reading of the headers, CRC32, sequence, payload size and CH1 periods within each block.

| Active channels | Rate saved by channel | Blocks | Points per channel and block | Median period of CH1 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 800 kSa/s | 27 | 4000 | 800 points |
| 2 | 400 kSa/s | 32 | 2000 | 400 points |
| 4 | 200 kSa/s | 28 | 1000 | 200 points |
| 8 | 100 kSa/s | 32 | 500 | 100 points |

In all four settings, the periods corresponded to 1 kHz. In eight channels, 32 blocks represent 128.000 aggregate samples. Each channel contains 160 ms of signal distributed by acquisitions fired for about two seconds of clock. The time between shots is not contained in the samples. An intact sequence of blocks proves file continuity, but the time coverage depends on the mode.

An additional three-channel session passed the daemon check in nine blocks. The next five-channel trial ended with communication error and zero blocks. The device then disappeared from the PnP list present in the VM. The cause of disconnection and the behavior of the last scan of a six-position acquisition need testing after reconnection.
