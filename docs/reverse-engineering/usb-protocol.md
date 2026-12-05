# USB Protocol Specification and Cross-Validation Matrix (Hantek 1008C)

This document consolidates the exact and exhaustive specification of the **Hantek 1008C** USB protocol, audited and proven by cross-validation between:
1. **Decompilation of `Scope.exe` in Ghidra MCP.**
2. **Disassembly of functions exported from `HTNTLVDll.dll` via LLVM `llvm-objdump`.**
3. **`libsigrok` (PR #301 - `protocol.c` / `api.c`).**
4. ** Real hardware laboratory records of the `vk4tmz/hantek-1008c` (`protocol.md`) project.**

---

## 1. USB Transport Parameters

* **Vendor ID (VID):** `0x0783`
* **Product ID (PID):** `0x5725`
* **Interface:** `0` (Vendor-specific Class `0xFF`)
* **Endpoint de Envio (Comandos):** `EP 0x02 OUT` (Bulk transfer, packet max 64 bytes)
* **Reception endpoint (Dados/Respostas):**`EP 0x81 IN` (Bulk transfer, pack max 64 bytes)
* **Business Speed:**USB Full-Speed (12 Mbit/s)
* **Typical Timeout:** 1000 ms

---

## 2. Exhaustive Command Matrix

| Opcode | Original Symbolic Function (`HTNTLVDll.dll`) | Formato TX (Bytes) | RX response | Timeout/Cadence | Evidence Ghidra / LLVM | Upstream Evidence (`libsigrok`) | Degree of Trust |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `0xB0` | `dsoInitDevice` | `[B0]` (1B) | `[B0]` (1B) | Startup (espera 700 ms) | `0x10004F80`: `movb $-0x50` | `b0`: transport boot | **Confirmado** (100%) |
| `0xF3` | `dsoStartWatch` | `[F3]` (1B) | `[F3]` (1B) | Periodic (medians of 15,829 and 30,131 ms in both catches) | `0x10008060`: `movb $-0xd` | `f3`: keepalive/watchdog ping | **Confirmado** (100%) |
| `0xF4` | `dsoEndWatch` | `[F4]` (1B) | `[F4]` (1B) | Closure of sitting | `0x10003B80`: `movb $-0xc` | Monitoring end | **Confirmado** (100%) |
| `0xF5` | `dsoSetGND` | `[F5]` (1B) | `[F5]` (1B) | Self-zero calibration | `0x10006A60`: `movb $-0xb` | Toggle analog inputs for GND | **Confirmado** (100%) |
| `0xF6` | `dsoExitGND` | `[F6]` (1B) | `[F6]` (1B) | End of calibration | `0x10003BF0`: `movb $-0xa` | Returns entries to external signal | **Confirmado** (100%) |
| `0xA0` | `dsoSetCHNum` | `[A0, ch_count]` (2B) | `[A0]` (1B) | When reconfiguring channels | `0x10005E50`: `movb $-0x60` | Set up amount of physical channels | **Confirmado** (100%) |
| `0xAA` | `dsoSetCHOpen` | `[AA, en0..en7]` (9B) | `[AA]` (1B) | When reconfiguring channels | `0x10005F10`: `movb $-0x56` | Active channel mask (0 or 1) | **Confirmado** (100%) |
| `0xA2` | `dsoSetCHVolt` | `[A2, v0..v7]` (9B) | `[A2]` (1B) | When changing range (0..3) | `0x10006160`: `movb $-0x5e` | Analog Channel Gain | **Confirmado** (100%) |
| `0xA3` | `dsoSetSampleRate` | `[A3, rate_code]` (2B)| `[A3]` (1B) | When changing timebase | `0x10007860`: `movb $-0x5d` | Timebase selector / base rate | **Confirmado** (100%) |
| `0xAC` | `dsoSetHTrigPos` | `[AC, p1..p8]` (9B) | `[AC]` (1B) | Changing timebase and position | `0x10006CC0`: `movb $-0x54` | 3 big-endian integers: `[16b, 24b, 24b]` | **Confirmado** (100%) |
| `0xAB` | `dsoSetTrigLevel` | `[AB, lev_h, lev_l]` (3B) | `[AB]` (1B) | Ao mudar trigger | `0x10007A60` | Trigger level (ADC code 12-bit) | **Confirmado** (100%) |
| `0xC1` | `dsoSetTriggerInfo`| `[C1, src, slope]` (3B) | `[C1]` (1B) | Changing fonte/borda | `Scope.exe`: `dsoSetTriggerInfo` | `src`: 0..8, `slope`: 0 (subida), 1 (descida)| **Confirmado** (100%) |
| `0xA4` | `dsoStartCaptureData`| `[A4, mode]` (2B) | `[A4]` (1B) | Catch start | `0x10007FD0`: `movb $-0x5c` | `mode`: 1 (Triggered ou Scan), 2 (Roll) | **Confirmado** (100%) |
| `0xC0` | `dsoTriggerEnable` | `[C0]` (1B) | `[C0]` (1B) | Trigger Precapture | `0x10008180`: `movb $-0x40` | Weapon firing detection circuit | **Confirmado** (100%) |
| `0xC2` | `dsoForceTrigger` | `[C2]` (1B) | `[C2]` (1B) | Autotrigger / Forced | `0x10003C60`: `movb $-0x3e` | Transition force firing | **Confirmado** (100%) |
| `0xA5` | `dsoCaptureFinish` | `[A5, 5A]` (2B) | `[A5, estado]` (2B) | Consultation after arming | `0x10003520` | 2 status releases normal bank reading | PCAP and caller on `Scope.exe` |
| `0xC6` | `dsoReadNormalData`| `[C6, bank]` (2B) | `[len_h, len_l]` (2B)| Modo Triggered | `0x10005480`: `movb $-0x3a` | Please consult 2 and 3 bank size | **Confirmado** (100%) |
| `0xA6` | `dsoReadNormalData`| `[A6, bank]` (2B) | 64B per package | Modo Triggered | `0x10005480`: `movb $-0x5a` | Download sample packages from 16-bit | **Confirmado** (100%) |
| `0xC7` | `dsoHTMiniReadRollData`| `[C7]` (1B) | `[len_h, len_l]` (2B)| Continuous Roll Mode | `Scope.exe` import | Check bytes ready in ring buffer | **Confirmado** (100%) |
| `0xC8` | `dsoHTMiniReadRollData`| `[C8]` (1B) | 64B per package | Continuous Roll Mode | `Scope.exe` import | Reads continuous sample block | **Confirmado** (100%) |
| `0xC9` | `dsoHTMiniReadScanData`| `[C9]` (1B) | `[len_h, len_l]` (2B)| Continuous Scan Mode | `Scope.exe` import | Scan ready bytes query | **Confirmado** (100%) |
| `0xCA` | `dsoHTMiniReadScanData`| `[CA]` (1B) | 64B per package | Continuous Scan Mode | `Scope.exe` import | Read continuous scan block | **Confirmado** (100%) |
| `0xB7` | `dsoSetGeneratorOutput`, `dsoHTMiniFlash` | `[B7, seletor]` (2B) | `[B7]` (1B) | Gerador | `0x10006AD0`, `0x10004630` | Seleciona slot | Binary and PCAP for 0 slot |
| `0xBB` | `dsoSetGeneratorOutput` | `[BB, trilhas, habilitar]` (3B) | `[BB]` (1B) | Gerador | `0x10006AD0` | Configures the output state | Binary and PCAP for eight tracks, ON and OFF |
| `0xB9` | `dsoSetGeneratorTimeUS` | `[B9, modo, contagem LE32]` (6B) | `[B9]` (1B) | Gerador | `0x10006B90` | Adjusts temporization without resending states | Binary and PCAP in 1 mode; 2 mode in binary |
| `0xBF` | `dsoHTMiniFlash` | `[BF, posições LE16]` (3B) | `[BF]` (1B) | Generator Download | `0x10004630` | Announces length | Binary and PCAP for 40 and 300 positions |
| `0xB8` | `dsoHTMiniFlash` | `[B8, índice, dados]` (64B) | `[B8]` (1B) | Generator Download | `0x10004630` | Index starts at 1, up to 62 useful positions per block | Binary and PCAP, including zero fill in the last block |
| `0xBA` | `dsoHTMiniFlash` | `[BA]` (1B) | 64B on request | Generator Reading | `0x10004630` | First response starts with length LE16 | Binary; pending in PCAP |
| `0xBC` | `dsoSetIOEnableProgram` | `[BC, modo]` (2B) | `[BC]` (1B) | Gerador | See generator report | Sends the less significant bit of argument | Binary; pending physical effect |
| `0xEA` | `dsoSaveToDevice` | `[EA]` (1B) | `[EA]` (1B) | Save Speed to device | `0x10005AF0` | Separate Command from Download | Binary and PCAP; pending persistence |
| `0xA1` | `dsoDownload` | `[A1, (N−1) LE16 com bit 15 ligado]`, 64B and `[A1, (N−1) LE16 com bit 15 limpo]` blocks | Reading 1B after header and each block, value not compared | Separate Flow from Editor Download | `0x100035C0` | 16 bit words with 12 data bits and flags | Binary; pending interface function |
| `0xE9` | `dsoGetARMVersion` | `[E9]` (1B) | `[maj, min]` (2B) | Identification | `0x10003CE0`: `movb $-0x17` | ARM firmware version (Major, Minor) | **Confirmado** (100%) |
| `0xB5` | `dsoReadCalData` (Banco 1) | `[B5]` (1B) | 64B pacote | Factory Calibration | `dsoReadCalData @ 0x10005360` | First 32 calibration words | **Confirmado** (100%) |
| `0xB6` | `dsoReadCalData` (Banco 2) | `[B6]` (1B) | 64B pacote | Factory Calibration | `dsoReadCalData @ 0x10005360` | Latest 32 calibration words | **Confirmado** (100%) |
| `0xF7` | `dsoReadAmpCalData` (B1) | `[F7]` (1B) | 64B pacote | Calibration amplitude | `dsoReadAmpCalData @ 0x100050A0` | First 32 amplitude calibration words | **Confirmado** (100%) |
| `0xF8` | `dsoReadAmpCalData` (B2) | `[F8]` (1B) | 64B pacote | Calibration amplitude | `dsoReadAmpCalData @ 0x100050A0` | 32 intermediate words | **Confirmado** (100%) |
| `0xFA` | `dsoReadAmpCalData` (B3) | `[FA]` (1B) | 56B pacote | Calibration amplitude | `dsoReadAmpCalData @ 0x100050A0` | Latest 28 amplitude calibration words | **Confirmado** (100%) |

---

The generator report brings together the formulae for B9, conditions for interruption and validation of packages BF/B8 in capture. [Gerador digital](generator.md)

## 3. Acquisition Geometry and Sample Divisors

### 3.1. Treatment of Odd Channels ("Dummy Lanes")
The `A0` command configures the amount of paths per scan. In Triggered to the 0x17 base, three, five and seven active channels occupy four, six and eight paths, respectively. The reception discards the completion path. In Triggered 0x18 and 0x19, `dsoSetCHNum` (DLL, 0x10005E50) bases it sends the literal amount and `dsoHTMiniReadNormalData` (0x10004A60) uses the same width to separate the channels. Roll and Scan have their own geometry.

On the bench, we kept the calibration signal in CH1 and compared the literal and rounded widths with three, five and seven channels. Two captures per configuration in each of the two slow bases. With three channels and 50% of pre-fire, using four paths positioned the division of the banks in 5328/2672 bytes. Using three paths positioned it in 3996/4004. With five and seven pathways, the division was in 4000/4000 and 4004/3996 bytes.

The daemon recorded two blocks by combination of base and quantity of channels. In each block, the three-way width produced 1333 points per channel and a final word. Five tracks produced 800 points per channel. Seven tracks produced 571 points per channel and three final words. The independent reading confirmed all 4000 words per block, the nominal clock divided by width, sequence and CRC. The tour between the 5 and 95 percentiles of CH1 was in 197–198 codes ADC and reached two codes in the other entries. The reference of 1 kHz exceeds Nyquist in these settings and served to distinguish the active pathway. The old recordings continue to describe the width and rate programmed at the time. Records in `.work/slow-odd-20261123-081725/`.

#### Masks with interspersed channels

DLL uses its own strategy when A0 roundes the width. `dsoSetCHOpen` (0x10005F10), AA also includes the first disabled channel. The `dsoHTMiniReadNormalData` (0x10004A60) routine skips this path by publishing the later channels. LibreScope sends in AA only the requested channels. With this mask, the device delivered the active pathways in increasing physical order, followed by the completion route.

In 0x11 with CH1 in the reference of 1 kHz, we compared the two masks in five selections of three, five or seven channels. For CH2/CH4/CH8 with AA literal, the excursion between the 5 and 95 percentiles was up to two counts on all roads. Enable CH1 as completion introduced a 198 tour counts on the first track. In the selections that included CH1, the signal appeared on the first track with both masks.

A second series identified the channels by the effect of A2, switching individual channels between ±20 V and ±400 mV. With CH2/CH4/CH6 and the literal AA command, changing CH2 shifted the first lane mean by −115.4 counts. Changing CH4 shifted the second lane by −100.9 counts. Changing CH6 shifted the third and fourth lanes by −100.7 counts. Changing CH8 produced variations of up to 0.1 count. The last lane also followed the last selected channel in CH2/CH4/CH8. These measurements show how this unit responds to a range change. The protocol test retains two raw CH2/CH4/CH8 rows and checks the mask, index assignment, and removal of padding. Scripts and banks are in `.work/sparse-trigger-20261123-082233/`.

### 3.2. ADC format and resolution
* **Resolution:**12 bits (`0x000` to `0x0FFF`, i.e. 0 to 4095).
* **Word Structure:** 16 bits in Little-Endian (`sample = byte0 | (byte1 << 8)`).
* **Effective Mask:** `sample & 0x0FFF`. The upper 4 bits (`bits 12..15`) are descartados/reservados.

In Triggered with A3=0F and six physical pathways (five or six active channels), the backend checks the high nibble of each word before applying the mask, including in the incomplete final scan. When finding a word above 4095 in a fully drained window, discards the window, consumes the next sequence and weapon in the same session. The next valid block records discontinuity. The válido/inválido/válido replay test delivers the 0 and 2 sequences. The verification is specific to the configuration where repeated contents were observed with high bits. A repeat of samples that remain in the 12 bit domain goes through this criterion.

In the previous version, in the replay of the C6 lengths and the actual A6 packages of the 63 mask acquisition, the first window delivered 666 points per channel and four final words. The second ended in error with 8,000 bytes received and not published. A synthetic test covers the limit of 4095 and an invalid word in the tail. In a new four-second physical acquisition, the daemon recorded and verified 70 blocks and 280 final words, with zero gaps and overruns reported. Local log on `.work/adc-reject-20261123-091738/`.

In the previous closure test after `InvalidAdcData`, the two banks have been drained and the protocol allows the end of the session with F4. The backend reserves this transaction for closing. A previous transport error continues to prevent further commands because there may be a pending response. The strict replay covers F4 and reopening on the same object. To test physical recovery on Windows, a probe changed in the host a bit of the A6 response of the second block after libusb returned. The daemon reported `InvalidAdcData` and 8,000 bytes unpublished, preserved a verified block and obtained exactly an echo F4 of the device. Then the production executable reopened Hantek in the same configuration and checked 58 blocks. Probe, transactions and records on `.work/adc-endwatch-20261123-092023/`.

### 3.3. Sampling Rates Table in Triggered Mode

| Code `A3` | Hardware Aggregated Rate | Rate with 1 Active Channel | Rate with 4 Active Channels | Rate with 8 Active Channels | GUI Nominal Time Base |
| :---: | :---: | :---: | :---: | :---: | :---: |
| `0x0F` | **2.4 MSa/s** | 2.4 MSa/s | 600 kSa/s | 300 kSa/s | 100 $\mu$s/div |
| `0x11` | **800 kSa/s** | 800 kSa/s | 200 kSa/s | 100 kSa/s | 500 $\mu$s/div |
| `0x12` | **400 kSa/s** | 400 kSa/s | 100 kSa/s | 50 kSa/s | 1 ms/div |
| `0x13` | **200 kSa/s** | 200 kSa/s | 50 kSa/s | 25 kSa/s | 2 ms/div |
| `0x14` | **75 kSa/s** | 75 kSa/s | 18.75 kSa/s | 9,375 kSa/s | 5 ms/div |
| `0x15` | **37,037 kSa/s** | 37,037 kSa/s | 9,259 kSa/s | 4,630 kSa/s | 10 ms/div |
| `0x16` | **17,857 kSa/s** | 17,857 kSa/s | 4,464 kSa/s | 2,232 kSa/s | 20 ms/div |
| `0x17` | **7,937 kSa/s** | 7,937 kSa/s | 1,984 kSa/s | 992,063 Sa/s | 50 ms/div |
| `0x18` | **4 kSa/s** | 4 kSa/s | 1 kSa/s | 500 Sa/s | 100 ms/div |
| `0x19` | **2 kSa/s** | 2 kSa/s | 500 Sa/s | 250 Sa/s | 200 ms/div |

> [!NOTE]
> In the original application, 500 ms/div (`A3 1A`) marks the input to Scan. The boot sequence and read commands also depend on the mode.

In 23/11/2026, Windows daemon recorded four Triggered blocks per configuration, with natural firing in the CH1 square reference. We measured the period within each block between edges of the same polarity, using hysteresis between 35% and 65% of the excursion. With A3=0F, we measured 2.400, 1.200, 600 and 300 points per period for 1, 2, 4 and 8 channels. This confirms the 2.4 MSa/s scale aggregated in relation to the internal reference of 1 kHz. The 11, 12 and 13 codes also coincided with the table for 1, 4 and 8 channels. The absolute precision of the clock requires an independent external reference.

In the maximum setting (0x0F), Windows also measured CH1 with 137, 181, 189 and 253 masks. In the first four-second series per mask, the medians were 600, 400, 400 and 300 points per period. They correspond to 600, 400, 400 and 300 kSa/s per active channel in relation to the internal reference of 1 kHz. With five and six channels, each block brought 666 points per channel and four final words of a partial scan. In the six sessions of the series, including one- and eight-channel controls, the rate delivered between the first and last writing represented 3,15–3.20% of the rate within the window. This result includes the rearming and transfer intervals in this VM.

**Anomalia in CH1 in the USB response.** In 23/11/2026 the Windows probe recorded the bytes returned by `libusb_bulk_transfer` in three 15 sessions in the 0 index (2.4 MSa/s), followed by three in the 1 index (800 kSa/s). CH1 remained connected to the internal square reference, with natural shooting. For each published block, C6 informed 4,000 bytes per bank. We compared the 4,000 words returned by A6 with the payload LSREC, respecting the order of CH1 pairs. All the blocks coincided and passed the independent rereading with the expected count.

To measure the edges directly in the USB responses, we add the two ADC codes of each pair. This operation maintains the same value by inverting the two words and reduces temporal resolution to two points. We applied hysteresis to 35% and 65% of the distance between the quartiles of the window and compared edges of the same polarity.

| CH1 | Blocks per session | Blocks with some period more than two pairs than expected |
| --- | --- | --- |
| 2.4 MSa/s | 283, 289, 282 | 4, 4, 2 |
| 800 kSa/s | 288, 219, 264 | 0, 0, 0 |

Of the ten anomalous windows in the index 0, nine already contain a short pulse entirely in the seat 2. In the tenth, the final edge falls on the first pair of the bench 3Seven windows show a period of 840 pares (1,680 points) where expected 1.200 The other three have additional edges on the first seat. 800 kSa/s, 5.891 periods were 400 The discrepancy observed in Windows is already present at the exit of libusb. The junction in the recorder, queue and disk writing do not explain the nine pulses contained in the first bank. The origin prior to this point remains open. `.work/peak-bank-ch1-20261123-105945/` (`compare.py`, `pairs.py`, `control.py`). The probe is the executable of `.work/bank-overlap-20261123-092133/`, with the optional pause disabled.

**Anomalia in six channels.**With the 189 mask, two of the 77 blocks of the first session contained consecutive CH1 rises separated by 280 points. The six additional sessions alternated the masks 189, 63 and 181. The 280 range reappeared with the 189 mask. The 53 block of the second repetition of 189 and the 15 block of the second repetition of 63 also contained numerous spurious transitions in the second half. When reintercalating the six paths and the four final words, the two distinct sections of sessions ended with 1.753 identical ADC words, including 1.196 distinct values. The respective CRCs and sequence numbers were correct. The origin of this repetition needs to be located between the USB reading and the file. The median period characterizes the clock in the regular windows and does not guarantee continuity of all windows. Saved banks, scripts and comparisons in `.work/peak-clock-20261123-090609/`.

A second measurement located the repeated suffix in the libusb response. The bench executable reused the production daemon objects and intercepted the output of `libusb_bulk_transfer` with the linker. He kept the successful transfers in memory and wrote the log on his way out. Two six-second sessions produced 112 blocks with 189 mask and 113 with 63 mask. In all 225 blocks, the concatenation of valid data of A6 responses from 2 and 3 banks, with 12 bits mask, coincided word by word with the reintercalated LSREC, including the four final words. C6 reported 4.008 and 3,992 bytes, respectively, in each block.

In the second session, sequence 1, the last 1,753 words of the A6 responses, after the mask, coincided with the suffix of the previous bench session. Before the mask, 1,620 words in this block surpassed 4095. The first was the 2008 index (base zero), the fifth word of the 3 bank. No other block of the two sessions contained high bits. The short range of 280 points also appeared in two distinct windows with all words inside 12 bits. In the three cases A5 indicated readiness with `A5 02`. The record places both symptoms at the backend entry, before channel separation and recording. To distinguish content returned by the instrument and behavior of virtual transport, it is still necessary to observe the same event in another layer. Instrumented Executable, responses and comparison in `.work/libusb-bank-20261123-090905/`.

In USBPcap's VM collection, the analysis recomposed banks by C6 counts and bytes useful for A6. The 2.008 were full banks in `captura1.pcapng`, 675 in `captura2.pcapng`, 1.038 in `teste.pcap` and 12 in the local USB profile. None of the 3.733 complete and non-empty seats contained a word above 4095 or the known suffix of 1,753 words after the mask. The capture 2 contained 493 banks in A3=0F with A0=8. No bank in the collection had A3=0F and A0=6 confirmed simultaneously. Therefore, the occurrence with six pathways remains located until the entrance of libusb. Comparison with USBPcap in the same session requires access to the USBPcap1 filter. Windows identified Hantek at the 2 address and returned denied access (5) when opening the filter. Scripts e contagens em `.work/archive-banks-20261123-091225/`.

In the two previous windows with 280 points period and all words in 12 bits, the rises of CH1 occurred in the 53 and 333 indexes, and 49 and 329. The two pairs fit entirely in the 4,008 bytes of the 2 bank (334 six-way scans). When moving the raw sequence in 280 scans, the largest contiguous passage identical was 10 and 11 words, respectively. The distance between borders does not itself demonstrate a literal copy of 280 scans.

In six new five-second physical sessions, the probe alternated normal reading with a requested pause of 10 ms between the return of A5 ready and the length query of the 2 bank. All used A3=0F, 63 mask, natural CH1 firing and the same instrumented executable. Without additional pause, two of 293 windows presented the short period. With the pause, two of 220 presented the same symptom. In the four, the second rise also occurred within the bank 2. All 513 blocks passed the sequence checks and CRC, and their USB words were in the range of 12 bits. This specific pause reduced the number of windows delivered at the same time and did not eliminate the anomaly. The frequency of occurrence has few observations to compare probabilities. USB replies, files and analysis in `.work/bank-overlap-20261123-092133/`.

The capture 2 also contains 12 complete bank pairs for A3=10, A0=8, between the C6 responses from the 45497 and 51629 frames. In each pair, the 2 bank had 1,600 bytes and the 3 bank had 6.400. This code appears in the official software traffic and is missing from the table above. Its rate and continuity between banks need characterization before offering it as a time base.

**A3=10 physical reproduction with eight channels.**In 23/11, the libusb probe applied the horizontal position of the frame 45458 (`AC 00 C8 00 02 BD 00 02 BD`), used the natural trigger in the internal reference of CH1 and read the two banks to the announced counts. On 36 windows in 0x10, C6 always returned 1.600 and 6,400 bytes. With eight tracks, the first bank contains only 100 points per channel. In none of these windows there were two rises of CH1 inside the first bank to measure a full period.

To check if the second database contained data from the previous session, the probe acquired 12 windows in 0x11, closed the session and acquired 12 in 0x10. Repeated the sequence using 0x0F as the previous base. Compared as 16 bit words in the order USB, all 24 3 banks in 0x10 contained a contiguous sequence identical to a part of the last window of the previous session. The matching lengths were 1,496–1,507 words after 0x11 and 1.356–1.720 after 0x0F. Each comparison used the last window of the respective previous base, acquired in another handle. The final control in 0x11 measured 100 points in the 35 entire periods between climbs contained in the same bank.

These data prevent attributing a sampling rate to 0x10 from the periods in the concatenated window of this configuration. The daemon selector continues without offering this base. The test establishes the repetition between sessions in the USB response observed in the VM. The mechanism and possible relationship with the 6-way anomaly to 0x0F remain open. Banks, probe and calculation of the largest identical sequence in `.work/rate10-20261123-091421/`.

In the 4 index (historical label 80k, A3=14), the repetition series found averages of 75, 37,5, 18,75 and 9,375 points per period. The acquisition USB now uses 75.000 Sa/s aggregated to that code. In the rereading of 16 new blocks, the LSREC header registered the corresponding aggregate rate and channel rate. Previous USB files that recorded 80.000 Sa/s in this configuration overestimate derived frequencies by about 6.67%. The simulator maintains the synthetic 80.000 Sa/s. watch

With the horizontal window configured by base, we measure four full banks by combination of A3=15/16/17 and one, two, four or eight channels. In two channels, the averages between CH1 climbs, multiplied by width, were in 37,028–37,047, 17,857 and 7,936 aggregated words by period of internal reference of 1 kHz. USB headers use the corresponding ranges of 27, 56 and 126 μs. Previous recordings using 40, 20 and 8 kSa/s overestimate derived frequencies in approximately 8%, 12% and 0.8%. The 18 and 19 bases remain nominal.

In a channel, exchange adjacent words of each pair during the analysis recovered the same periods in the 12 seats. In the order USB, there were rises separated by only two samples. With four and eight channels in 0x17, the reference exceeds Nyquist. These widths are not used to directly estimate the clock by the distance between borders. Banks and measurements in `.work/center-vendor-20261123-075540/` and `.work/clock-position-20261123-080100/`.

In `HTNTLVDll.dll`, the `dsoReadNormalData` (0x10005480) routine concatenates 2 and 3 banks in order USB. The `dsoHTMiniReadNormalData` (0x10004A60) routine exchanges neighboring words after channel separation when there is a single active channel and the base is lower than 0x18. The condition is independent of the edge and firing position. The backend applies this rule before publishing ADC gross or volts. Files from a channel recorded by the previous backend on these databases retain the order USB.

After correction, the headless daemon recorded four blocks of 4000 samples in each of the ten Triggered bases with CH1 in the reference of 1 kHz. In the 5, 6 and 7 indices, the mean periods between edges of the same polarity were 37,0397, 17,8569 and 7,9364 samples. The lowest interval was 36, 16 and 6, respectively. At the maximum base, the four complete intervals observed measured 2400 points. In the 8 and 9 indexes, the apparent periods were 3,984 and 2,0043 points. This last rehearsal is near Nyquist. Recordings, verifier and results in `.work/pair-order-20261123-080504/`.


### Timeliness and integrity of a Triggered acquisition

#### Samples of previous capture in slow benches

In 23/11/2026, a libusb probe recorded the reference of CH1 first in ±400 mV (saturated upper patamar) and then in ±20 V (upper patamar close to 2,200 counts). We search for ADC words above 3.000 on the two banks of the second capture. In eight channels, only CH1 changed track. Each result below corresponds to 4,000 words. The probe maintained the same handle and used natural firing.

| Channels | Markers with previous AC, A3=16 | Markers with previous AC, A3=17 | Bookmarks with AC from the selected base |
| --- | ---: | ---: | ---: |
| 1 | 1.722 | 1.635 | 0 in four catches |
| 4 | 340 | 378 | 0 in four catches |
| 8 | 121 | 51 | 0 in four catches |

The initial capture used `AC 01 F4 00 09 C5 00 09 C5` and A3=11. The probe left this AC applied to the control. In the repetitions, before arming the second capture, applied the three fields AC registered in the official scan for A3=16 (0, 1, 199777) or A3=17 (0, 1, 503969). For a channel, readiness has gone from 31 to 229–233 ms in A3=16 and from 56 to 515–517 ms in A3=17. In a separate test, delay the reading of the seats in 350 or 650 ms**after** A5 indicate readiness left markers.

A Triggered recording of the current backend in these two codes may contain previous samples even with valid sequence, dimensions and CRC. The absence of the marker in the tests with AC demonstrates the removal of detectable contamination by this method. There is still a need to validate the edge position for the standard pretrigger and the transition back to a quick basis before adopting these AC in the backend. A3=15 needs separate investigation. The official scan records are in `.work/references/hantek-1008c/docs/windows-official-timebase-map.md`. Probes and banks of this test in `.work/bank-marker-20261123-022031/`, `.work/bank-ac-20261123-022120/` and `.work/bank-ac-widths-20261123-022144/`.

#### Words from the previous turn at the end of the window (A3=0x12 and 0x13)

In full 4,000-word windows with A3=0x12 or 0x13, the last words of bank 3 can come from outside the current capture. They contain a conversion from before row 0 or the code 0. In the November 28, 2026 measurements, the affected region covered the last two complete scans with six and eight lanes and the last scan with four lanes. With one or two lanes, no words were affected. With eight lanes, up to the last 10 words were affected at 0x12 and up to the last 12 at 0x13. At 0x11, 0x14, 0x15, and 0x16, no words were affected. The test record includes counts by position and the limitations of the measurements. [Consolidation record](../goal/consolidation-evidence.md#words-from-the-previous-turn-at-the-end-of-the-triggered-window-28112026)

USB traffic does not signal these words:

- In the capture of the `Scope.exe` (`hantekOndaQuadrada.pcapng`), C6 informed 4,000 bytes on the two banks of all windows. A5 answered `A5 02` in the second query, and the last A6 was read from 50 to 74 ms later, with no difference between affected and intact windows.
- The 63rd A6 package of each bank has valid 32 bytes and 32 bytes `0x00`. With eight tracks, these 32 bytes of the 3 bank are exactly the last two lines of the window. All the affected words were in this package.
- Zeros are exact `0x0000`, equal to fill. The high four bits, which could signal something, are zeroed in all words. An open channel, about −0.6 V, does not produce the code 0 (−20.48 V in the ±20 V track). This indicates an unsaved memory position.

`HTNTLVDll.dll` does not treat this region. In `dsoHTMiniReadNormalData` (0x10004A60), the number of useful words comes from the table in FUN_100015a0 (0x100015A0), indexed by A3 adjusted to the number of channels. For 0x11 to 0x13 with eight channels, the value is 0xFA0, the entire window. The routine only changes the first zero of each channel, from the second sample, for the previous sample. In `Scope.exe`, the normal path in 0x0043E3A0 passes to each channel the length returned by DLL (`CHard+0x170F4`). A diagnostic block calculates the minimum and maximum of the CH1 without the first three and the last four points, but only writes in `OutputDebugStringW`.

In the backend, `protocol::triggered_stale_final_scans` makes `UsbDevice::publish` rule out the complete scans covering this region. It is two with six or eight pathways and one with four pathways, only in 0x12 and 0x13 and only in 8,000 bytes windows. With six paths, the two discarded scans are before the four words of the partial scan. These four words are also in the affected region, but remain in `trailing_adc_words`, outside the samples.

The 1 and 2 capture command lists contain 4.643 and 871 transfers OUT from `F3`, respectively. The medians of the intervals between consecutive shipments were 15,829 ms and 30,131 ms. The firmware expiration time remains unknown. The backend uses 30 ms as a nominal keepalive range and completes the OUT/IN pair in progress before sending another command. A readout of the two banks may postpone the next ping.

In the capture 1, the frames 26269–26288 register `A4 01 → A4`, `C0 → C0`, `A5 5A → A5 00`, `F3 → F3` and `A5 5A → A5 02`. The 2 and 3 banks follow, without diagnostic commands between your packages. In Ghira, `HTNTLVDll.dll` in `0x10005480` reads two bytes after `C6` and 64 bytes by `A6`. The functions in `0x10008060` and `0x10003B80` check the echoes of a byte of `F3` and `F4`. The `F4` completion of the replay is based on binary. The two command lists end without registering this option.

The strict replay combines the configuration of the backend with the 47 batch cycle. The replay clock advances 35 ms in the pending polling response to exercise the payout of the watchdog. The idle session integration tests the real timer separately. The tests check the command order, the consumption of the responses, the 500 samples per channel, the 100 kSa/s metadata and the frequency of the CH1 reference wave. A synthetic test distributes 4,000 words between six physical positions and preserves the four words of the last incomplete group in order of acquisition. This specific distribution looks forward to physical verification with five and six active channels.


#### Pending reading and ready capture indication

The USB descriptor of the tested unit exposes two data endpoints in the 0 interface, both bulk of 64 bytes: OUT `0x02` and IN `0x81`. To check if the firmware sends a spontaneous indication, we arm the acquisition in Triggered mode with eight channels to 800 kSa/s aggregates, we send the shooting by `C2` software and consume your ACK. Then we leave a reading of 64 bytes pending on `0x81`, with requested timeout of 22 ms and without sending another command.

In the four repetitions with libusb/WinUSB, the reading ended with `LIBUSB_ERROR_TIMEOUT` and zero bytes. The times observed in VM were 30,87, 33,71, 30,95 and 36.17 ms. In each repetition, the subsequent first query `A5 5A` returned `A5 02`, and the bank reading delivered 8,000 bytes.

In this way, the backend query `A5 5A` to detect completion, reads the banks and delivers the block by callback. An asynchronous USB read allows you to wait for completion of the transfer, but no spontaneous prompt capture notification was observed in the tested window.

### Roll e Scan

The `dsoReadScanRollData` function in `HTNTLVDll.dll:0x100055E0` interprets the two bytes of `C7` or `C9` as a big-endian count and the words ADC as a little-endian. Routines in `0x10004C00` and `0x10004E30` separate channels enabled in ascending order. In Roll, the number of words per line is the physical width programmed by A0 plus one. Active channels occupy the first positions. Scan uses the physical width programmed by A0. In tests with 3, 5 and 7 active channels, an additional position completed each line.

| Mode | Initialization | Reading | Aggregated nominal rate used by the backend |
|---|---|---|---|
| Roll | `A3`, 10 ms, `F3`, `A4 02`, `C0`, `C2` | `F3`, contagem `C7`, pacotes `C8` de 64 bytes | 4.012, 2.006 or 802 palavras/s for `A3=18,19,1A`, respectively. Channel splitter equals the physical width of A0 plus one. |
| Scan | `A3 1A`, `AC 0/1/1`, `F3`, `A4 01`, `E4/E6`, `C0`, 1.87 s of `F3/A5`, `C2` | `F3/A5`, `C9` count, one `CA` per group up to 64 bytes announced | 800 palavras/s for `A3=1A`. Channel splitter equals the physical width of A0. |

No PCAP Reference number Horizontal_TriggerScan_Boundary, six sequences A4 01 tiveram C2 after ACK de C0, nos frames OUT 2132, 4900, 6794, 7939, 9287 e 10414- The break. C0 ACK → C2 OUT was of 1865,14 to 1871.65 ms. As 709 respostas A5 observed in this interval were A5 00, including immediately before C2. A4 01 also appears in read sequences by banks. C2 nos frames 4900, 6794 e 7939 (A3 1A, 1B and 1A), the software started to consult C9- After you. C2 nos frames 2132 e 10414, consultou C6 02/03 e leu A6 03- After you. C2 no frame 9287 (A3 19), the next change observed was A3 18, without C9 nem C6 So, A4 01 and wait before C2 not enough to identify a Scan window with FIFO. The time limit for 1870 ms of the backend is compatible with this sample. Expect a transition of A5 before C2 It would change the behavior observed and could prevent the shooting.

In the three sequences with FIFO of the same PCAP, the official software consulted A5 once after ACK of C2 and received A5 01. From the first OUT C9 and until the next A3, the three sequences had 82, 12 and 28 consultations C9, respectively, without any additional A5 queries. Between C9 queries, the software kept F3 and drained with CA when there was data. Since the `7e0f26b` commit, LibreScope will stop consulting A5 after publishing the first full batch. In an eight-second bench session with eight channels, an counter at the libusb sending point registered 122 commands A5, 590 C9, 235 CA and 712 F3. No A5 was sent after the first CA in this session. The 218 blocks passed the structure, sequence and CRC verification. Counter, capture and log on `.work/scan-poll-counter/`.

In four ten-second physical sessions with eight channels (previous, current, previous), the A5 commands after the first CA were 810, 0, 0 and 755. The CPU times of the process on Windows, in the same order, were 78,1, 140,6, 156,3 and 421.9 ms. The four sessions recorded 286–293 blocks and passed the structure, sequence and CRC validation. The dispersion of CPU between the previous two executions prevents estimating a gain of CPU with this short test. Executable, logs and LSREC in `.work/scan-poll-ab/`.

In the same hardware and configuration, four 30 sessions in the current, previous, previous, current order consumed 671,9, 843,8, 750,0 and 484.4 ms of CPU of the process. The average time dropped from 796,9 to 578.1 ms (27.5% in this trial, two observations per version). The A5 commands after the first reading CA were 0, 2563, 2633 and 0. The four recordings, with 983–1001 blocks, passed the structure, sequence and CRC validation. Excluding the first block, the delivery was on 99,96–100.00 Sa/s per channel in the four sessions. The median between deliveries was 31,06–31.11 ms. The P99 observed was 32,18–32.33 ms in the current version and 32,72–44.22 ms in the previous one. The maximum of the four sessions was between 46,45 and 47.67 ms. These measurements use host timestamps in delivering the blocks. Logs e LSREC em `.work/scan-poll-ab-long/`.

In the reference Linux files in `.work/references/hantek-1008c/evidence/linux-scan/20260829/`, the first A3=1A `20260829T052447Z_official-scan.json.gz` account announced 2992 bytes, but the probe received 64 bytes in a CA and the next query returned zero. In the other 303 records of that file and in the 352 series A3=1C (`20260829T054750Z_official-scan.json.gz`), `observed_bytes` coincided with `c9_before`. The comparison of counts confirms the exceptional character of the first indication in that series. As the probe consulted C9 again after a single CA, this record does not determine what would happen with consecutive CA. The data used by the reference tone analysis are stationary regime and do not establish continuity in the start.

In ten consecutive matches on the same handle USB on Windows, with the two-channel Scan probe configuration and 2.5 s per match, the first C9 announced from 3004 to 3012 bytes. No package was isolated and all matches delivered 988–990 points in CH1. The 2992 value is divisible by 16 and can represent complete lines in Scan widths of 1, 2, 4 and 8 pathways (in six pathways there are four bytes). Geometry therefore does not allow distinguishing the exceptional case from a common count with the same value. The test did not reproduce 2992. Source and log on `.work/scan-physical-restart/marker.cpp` and `marker.log`.

The complete sequences and the nominal values above come from the independent `hantek-1008c` project in `23d4c23` and its libsigrok driver in `cc935c7`. On the Linux bench of this project, a first `C9 = 0B B0` response was consumed by a single `CA`. The backend isolates the first indication of 2,992 bytes when there are no samples or bytes pending. An immediate repetition results in integrity error. In the other readings, the backend drains the specified bytes, gathers divided lines and signals error if counting exceeds the 8,000 bytes window.

In Ghidra, `dsoHTMiniReadScanData` in `0x10004E30` calls `dsoReadScanRollData` in `0x100055E0` with 1 mode. This routine limits the byte count of `C9` to 8.000 and sends one `CA` per group up to 64 bytes, including the last partial group. Thus, for a 96 bytes response, it requests two packages of 64 bytes and returns 48 words. Daemon informs the last count above 64 bytes.

On the eight-channel Windows bench, the probe introduced a 95 ms pause after twelve positive counts. Hantek responded `C9 = 00 B0` (176 bytes). Three consecutive `CA` commands returned 64 bytes each. The 176 bytes prefix contained eleven complete lines: CH1 ranged from 2.175 to 2,176 counts, with distinct and stable values in other channels. The last 16 bytes were zero. The probe used the previous backend, which reported overflow after registering the three packages. The correction replay separately checks a 96 bytes count, the order of the two commands, the content per channel and the deletion of the fill. Registro local: `.work/scan-count-study-20261123-001359/reconnected-002257.txt`.

The two captures of the given proprietary application do not contain `C7`, `C8`, `C9` or `CA` commands. The strict replay checks the order of transactions. The Windows bench with WinUSB also exercised both modes in eight channels with `A3 1A`, ADC gross and headless recording.

| Mode | Duration requested | Verified blocks | Samples added from the eight channels | Queue Peak |
| --- | ---: | ---: | ---: | ---: |
| Roll | 10 s | 380 | 7.224 | 1/8 |
| Roll | 30 s | 1.144 | 21.416 | 1/8 |
| Scan | 3 s | 40 | 880 | 1/8 |

In the three files, streaming verification confirmed sequence, count, structure and CRC. In a second Scan session, requested by 10 s, the backend interrupted the acquisition after 122 blocks and 2,688 samples. The process returned 1, with an isolated Scan package, 1/8 queue peak and zero discards in the queue. In the previous backend, this error occurred when the `C9` count exceeds 64 bytes during the stream. The exact value of `C9` and the contents of `CA` of this session were not recorded. The local logs and files are in `.work/roll-duration-20261123-001117/`.

After reconnecting the VM, three processes independent of the Windows daemon without Qt recorded eight channels in ADC gross in the 10 rate index. Each process reread the file and confirmed the structure, sequence and the CRCs. Maximum queue occupancy was one of the eight blocks in each session, with zero gaps and overruns reported.

| Scan, requested duration | Verified blocks | Samples added from the eight channels |
| --- | ---: | ---: |
| 3 s | 41 | 880 |
| 10 s | 292 | 6.616 |
| 30 s | 992 | 22.616 |

In the 30 s session, the daemon registered 80 bytes in the last C9 count above 64. The device remained numbered after closing. Next, Triggered to 800 kSa/s aggregates finished without blocks in two windows: five channels by 2 s and CH1 alone by 6 s. The daemon returned 1 in both, with empty queue. Windows still listed Hantek after the five-channel test. The logs do not contain individual A5 responses. To distinguish between waiting for the residual state to fire from the previous mode, the next measurement should compare the A5 responses before and after Scan with the same CH1 parameters. Local files and logs in `.work/scan-headless-20261123-005645/`.

### Wait for the trigger and return from Scan to Triggered

On the same bench, a libusb probe set Triggered to 800 kSa/s aggregates and recorded 80 respostas consecutivas `A5 00` in each configuration (1, 5, 6 e 7 channels). After a single `C2` with ACK, the following two polls returned `A5 01` e `A5 02` in all four sessions. C6 announced zero bytes in the bank 2 e 8.000 in the bank 3The probe drained the seat. 3 and found the square wave of CH1. The origin of natural waiting after Scan remains undetermined.

The backend uses the monotonic clock to apply the existing `TriggerConfig::auto_trigger` option. Each window waits for the natural shooting. If, after 500 ms from the armament, A5 still indicates zero status, the automatic mode sends C2 once and then consults A5 until the memory is ready. 500 ms are a software choice. With `auto_trigger=false`, the backend awaits the natural shooting or stopping by the client. The strict replay covers both paths and a new pending response after C2.

The headless daemon recorded and verified physical sessions of 3 s in order CH1 Triggered, Scan in eight channels and CH1 Triggered again, followed by Triggered in five, six and seven channels. Scan produced 40 blocks. Each Triggered session produced five blocks. We measured the periods between ascending edges within each block using 25% hysteresis to 75% from the CH1 tour. Each session provided twenty periods.

| Active channels | Points per channel and block | Words of the last partial line per block | Measured period of CH1 (points) |
| ---: | ---: | ---: | --- |
| 1 (before and after Scan) | 4.000 | 0 | 800 |
| 5 | 666 | 4 | 133 ou 134 |
| 6 | 666 | 4 | 133 ou 134 |
| 7 | 500 | 0 | 100 |

The periods correspond to the reference of approximately 1 kHz using the physical width of 1, 6, 6 and 8 positions, respectively. In five and six channels the file preserved the remaining four words of each last line. The instrument remained present after closing. Logs, raw banks and LSREC files in `.work/trigger-poll-20261123-010001/`.

### Natural shooting level in CH1

In the next trial, we kept the square reference in CH1, eight active channels, ±20 V range and 800 kSa/s aggregate. The probe set up and consulted A5 until 80 times by window, without forced firing. The horizontal position of the 22933 frame capture1 and the borda/fonte selection of the 22925 frame still left A5 at zero. With the 22937 frame level (`AB 07 D8`, 2008 code), the memory was ready in the second poll, with 4,000 bytes in each bank and 100 points period in the CH1. We only switch the level between 2400 and 2008 twice. Both windows to 2400 were left hanging and both 2008 fired.

In the discrete scan with 32 pass codes between 1952 and 2208, 1984 fired until 2176 included. In the two ends (1952 and 2208), the 80 polls ended on hold. These limits belong to the unit, track and signal tested. The previous value of DAC in the session that was originally pending is unknown.

When starting Triggered, the backend now converts the level into volts by the inverse of nominal channel sample conversion (track, attenuation and offset), validates the 12 bit range and applies AB. Confirmation by ACK is reused during the same connection while the calculated code remains the same. In the default setting, 0 V corresponds to the 2048 code. Absolute threshold calibration in the other tracks and channels remains pending.

Starting from the code 2400, with the wait confirmed, the corrected daemon acquired normal Triggered 49 blocks, Scan 42 and 48 when returning to normal Triggered. Each session lasted 3 s and each file passed in sequence check and CRC. Local files in `.work/natural-trigger-20261123-010602/`.

### Physical source and firing edge

#### CH1 shooting window per track

In 23/11/2026, the reference remained connected to the CH1 during the scan of the three A2 tracks. Each test opened the interface, selected eight channels to 800 kSa/s aggregates, configured CH1 ascending and armed a natural window. The probe consulted A5 up to 80 times with waiting for 5 ms between pending queries. Each shot delivered two 4,000 bytes banks. In the first series, all the periods measured in the ready windows were 100 points (1 kHz nominal).

| CH1 Track | AB codes with first-series firing | AB codes pending after 80 queries |
| --- | --- | --- |
| ±400 mV | 2048, 2304, 3072, 3840, 4080 | 1536 |
| ±2.5 V | 2048, 2304, 3072 | 1536, 3840, 4080 |
| ±20 V | 2048 | 1536, 2304, 3072, 3840, 4080 |

In ±400 mV, the ADC reached 4095 on all windows ready in the first series. In the search for the lower edge, 1872 was pending in the three attempts and 1888 shot at the three. In ±2.5 V there were mixed results near the two edges. In three attempts by code, 1856 and 3708 fired twice each and 3720 fired once. These tests delimit the firing region of this unit in codes, with saturation in the lowest range. Volt calibration requires an independent measurement of amplitude. At the end, the probe restored CH1 to ±20 V and confirmed a new shot with AB=2048. Scripts, replies and banks in `.work/range-trigger-20261123-014043/`.

#### CH1 relative gain between two tracks

In 23/11/2026, six captures alternated CH1 between ±2.5 V and ±20 V, maintaining the same bench reference, eight channels, A3=0x11 and ascending natural shooting with AB=2048. Each capture delivered 500 points of CH1 and four periods of 100 points. To reduce the influence of edges and noise, we measured the difference between the third and first quartiles of the counts of each window.

In ±2.5 V, the three tours were 1.685, 1.685 and 1,686 counts. In ±20 V, were 196 in the three catches. The ratio of the medians was 8,60, about 7.5% above the nominal ratio of 8 among the sensitivities. All CH1 codes were between 1.839 and 3.733. This test measures the relative response of this unit and leaves open the absolute gain of each range. The last capture confirmed the return to ±20 V. Banks and calculation in `.work/relative-gain-20261123-085449/`.

#### Font and border selection

In eight channels and 800 kSa/s aggregates, the probe maintained the square reference in CH1, AB=2048 and the horizontal position of the 22933 frame of capture1. Each natural window contained 500 points per channel. In the three catches with `C1 00 00`, the central transition of CH1 was up in the 248 or 249 index (zero base). In both with `C1 00 01`, it was down in the same indices. With `C1 01 00` and the reference still in CH1, the device answered A5 00 in 80 consecutive consultations. The test confirms both edges in CH1. To confirm positively the correspondence of each other physical source, the reference to the respective entry must be applied.

The backend program the source and edge of TriggerConfig before arming Triggered. Keeps the last C1 confirmed by separate unit from the last level AB. The strict replay covers five acquisitions on the same connection, including identical repetition, border change, font change, and isolated level change. On the bench, after leaving `C1 01 00` applied and confirming the wait, the daemon opened a new session with CH1 and ascending edge in normal mode. In three seconds checked 47 blocks and 188.000 aggregate samples, with zero gaps and overruns reported. In 47 blocks the largest transition of CH1 between the 235 and 264 indices was ascending, in the 248 index (16 blocks), 249 (30) or 250 (1). Local records on `.work/edge-study-20261123-010900/`.

### Roll with three, five and seven channels

With the square reference in CH1 and A3=18, direct reading of C8 showed lines of 5, 7 and 9 words for 3, 5 and 7 active channels. A0 was programming 4, 6 and 8 physical positions respectively. In each case, the first positions of the line corresponded to the enabled channels. The previous interpretation, with one word less per line, mixed the reference and auxiliary values in the channels. CRCs of LSREC check the already recorded bytes and do not detect such exchange. Roll files from previous versions with 3, 5 or 7 channels can have mixed channels and incorrect channel rate. Part of the original words were discarded during channel separation.

The daemon started using the same width to mount the lines between USB packages, separate the channels and save the rate per channel. On the Windows bench, the three five-second sessions below passed the scan. The CH1 signal occupied about 222 ADC counts from peak to peak and each of the other channels varied at maximum five counts.

| Channels | Words per line | Blocks | Nominal (Sa/s per channel) | Observed delivery (Sa/s per channel) |
| ---: | ---: | ---: | ---: | ---: |
| 3 | 5 | 370 | 802,400 | 796,802 |
| 5 | 7 | 281 | 573,143 | 569,264 |
| 7 | 9 | 265 | 445,778 | 442,800 |

The delivery rate divides the points after the first block by the writing interval between the first and last block. With eight channels, ten-second sessions delivered 442,656 Sa/s per channel in the 8 and 221,743 index in the 9 index. The deviation between delivery and nominal rate in these short tests does not constitute clock calibration. Data and logs in `.work/roll-rates-20261123-011437/`.

#### Additional words in sparse masks

In A3=18 with three active channels, the five-word grouping preserved the reference only in the CH1 column. The words 4 and 5 are out of the published channels. The fifth followed the change of the CH5 track on the masks 145 and 25, including when the published position of this channel changed from the second to the third. In nine catches, the absolute difference between the fifth word and the word of CH5 was up to 3 counts in the ±20 V range and up to 9 in the ±400 mV range. Words weren't always the same. In the control, changing the track of CH8 moved only your column. With CH5 out of the mask, the fifth word remained present. These measurements show an association with the CH5 range in this unit. The origin and sampling time of the additional words have not yet been determined. [Bench tests](../architecture/engineering-priorities.md#next-tests-in-order-of-priority)

In the 145 masked roll session in `.work/roll-sparse-wire/`, the raw dump `roll-wire.bin` and the LSREC `geometry-140459.lsrec` contain the same 3966 lines along the 327 recorded blocks. I compared each of the 11.898 values published with the first three words of the line converted by the nominal formula of ±20 V. The biggest difference was 8,11 × 10−8 V, compatible with the float32 representation. This test verifies the conversion and order in the file. The accuracy in volts depends on the device calibration.

In the nine range change captures with 145 and 25 masks, the same sample comparison covered 63.801 recorded values. We used 0.2 mV per count only in the column configured for ±400 mV and 10 mV per count in the others. The maximum difference between LSREC and the calculation from the dump was 8,59 × 10−8 V. The dumps and LSREC are in `.work/roll-sparse-wire/ranges/`, `reordered/` and `ch8-control/`.

A Windows microbenchmark with MinGW in `-O3` repeated 12.000 times the separation of the masked roll dump 145 (3966 lines per iteration), reusing the output buffers. The median of three executions was 451.44 ms before and 149.28 ms after going through the lines and skip the additional words. The six results had the same checksum. The test measures the isolated routine and does not include transport USB or writing LSREC. Source, executables and log in `.work/roll-deinterleave-ab/`.

When repeating the microbenchmark with the 327 batch sizes of the LSREC of the same session, the median of three executions dropped from 452.79 ms to 195.98 ms. Each execution made 12.000 passes on these batches. Checksum was the same in the six executions. Measurement follows isolated from transport and disk. Source and results in `.work/roll-deinterleave-ab/batches.cpp` and `batches.log`.

In the end-to-end physical comparison in Windows, four ten-second sessions in Roll, 8 index, 145 mask and ADC raw were executed in the previous, current, previous order. The current version included route by line, channel pre-allocation and stack indexes. The total CPU was 343,75, 609,38, 312,50 and 125.00 ms, respectively. All passed validation and recorded 23.829–23.871 aggregate samples. The dispersion of the total cost and the number of repetitions limit the conclusion regarding CPU in daemon. Results on `.work/roll-end-to-end-ab/`.

With new vectors for each batch, the 2500 microbenchmarks measured medians of 541.58 ms before the route by lines, 469.72 ms with the route and 128.86 ms with the reserve of space per channel. The total reduction corresponds to about 0,50 μs per batch in this dump of 327 batches. Extrapolated to the cadence of the original capture of five seconds, it is equivalent to about 0.033 ms per second of acquisition. This estimate is small in view of the time dispersion of CPU in the end to end test. Logs in `.work/roll-deinterleave-ab/alloc.log` and `reserved.log`.

### Scan with three, five and seven channels

On the bench with only CH1 connected to the reference, the probe read the raw flow of CA with A3=1A and the first 3, 5 or 7 active channels. In each test, we grouped the first batch and the rest of the flow separately. The widths of 4, 6 and 8 words kept the signal in the first position and the other stable inputs. Grouping by the number of active channels mixed levels of CH1 in all columns. The previous interpretation also affected the channel rate recorded in the Scan files of these three settings.

With the correction, three six-second headless sessions passed the sequence check and CRC. The CH1 tour was from 218 to 221 ADC counts; the other channels varied by a maximum of five counts.

| Channels | Words per line | Blocks | Nominal (Sa/s per channel) | Observed delivery (Sa/s per channel) |
| ---: | ---: | ---: | ---: | ---: |
| 3 | 4 | 224 | 200,000 | 200,048 |
| 5 | 6 | 221 | 133,333 | 133,585 |
| 7 | 8 | 152 | 100,000 | 100,157 |

The observed rate uses the points after the first block and the writing interval between the first and last block. The first block contained respectively 140, 244 and 77 points per channel. The test proves the alignment of these batches; the temporal origin of the first samples remains under investigation. Local files in `.work/scan-width-20261123-011819/`.

## Triggered Horizontal Window

The Scope.exe call in `00435135` passes 0x11 base, eight channels and position from 50% to `dsoSetHTrigPos`. In DLL, the `10006CC0` routine calculates the three AC fields. The depth used in this calculation is 3750, 3703 and 3571 in the 0x14, 0x15 and 0x16 databases, respectively, and 4000 in the other Triggered supported databases. The first field is twice the entire position per channel. Below 0x18, groups of three, five and seven channels occupy four, six and eight pathways. The 0x0F base fixes the position to 50%. From 0x18, both time fields are valid for 1. These parameters describe the shooting window. The ADC clock measurement remains separate.

In 23/11/2026, the probe marked the memory with a quick capture in ±400 mV, returned to ±20 V and applied the AC calculated for 50%. On the 0x15, 0x16 and 0x17 bases, it made two catches per edge with one and eight channels. The 24 windows contained 4000 words each, without any ADC code above the marker threshold (3000). The control capture at the fast base 0x11 also completed in both widths. With eight channels in 0x17Z, the 1 kHz reference is insufficient to validate the absolute edge position because of the aliaing.

The headless daemon recorded three blocks by combination of the same three bases, one and eight channels, normal and automatic shooting. The 12 files passed by structure, sequence and CRC. Raw banks, edge results and recordings in `.work/center-vendor-20261123-075540/`. The backend reuses the last AC confirmed by ACK until a new window requires other bytes or the connection is reopened.

With the 1 kHz reference on CH1 and an analysis threshold of 2,090 ADC counts, we measured the edge of the selected polarity closest to the boundary between banks. The series used positions of 50%, 13%, 37%, 61%, and 87%, then returned to 50%. It used two repeats per edge with one or eight channels. In the 96 windows at timebase codes 0x11 and 0x15, the edge appeared zero to ten points per channel before the boundary. With one channel at 0x11, bank 2 contained 520, 1,480, 2,440, and 3,480 words at the four off-center positions. At 0x15, it contained 482, 1,370, 2,258, and 3,222 words. The percentage refers to the useful timebase depth. Both banks together held 4,000 words in every case.

The upper limit depends on the base. With normal triggering, A3=11 and a channel to 100%, the daemon recorded zero blocks in five seconds. In two direct repetitions, A5 remained zero by 150 queries each. The 99% was fired before and after these attempts, with 7920 and 80 bytes on the banks. A3=15 fired the 100% on both repetitions with one and eight channels. The test ended with normal triggering to 50%. Scripts, banks and logs on `.work/trigger-position-20261123-080634/`.

### Pre-fire at the end of the window

On VM Windows with CH1 in the calibration reference, we switch 99%, 100% and 99% on the nine adjustable bases, with one and eight channels. With the official application AC, 100% left A5 pending at the 0x11, 0x12, 0x13 and 0x17 bases at both widths. Each pending attempt had 650 queries. The 0x14 bases at 0x16 have reserved some of the memory for the 3 bank. On the 0x18 and 0x19 databases, the banks returned 8000 and zero bytes and the capture completed. 99%, all combinations delivered data.

In 0x11, one point per off channel continued to leave A5 pending. Two points gave the 3 bank four bytes in one channel and 32 bytes in eight. In six physical pathways the original position already leaves eight bytes in that bank. In 0x13, adjusting only the first field made the last points of CH1 return to the low level immediately after the ascending edge in four and eight channels. Distribute the two time fields proportionally to the number of words in each bank regained the high level. The test alternated the two settings five times in each width. These results motivate the approach of 100% at the end of the window on the four affected bases.

With complete correction, the daemon recorded three blocks by combination of the four bases with one, four and eight channels and three in control the 50%. All the 39 blocks passed the independent verification of the expected count, sequence and CRC. On the basis 0x17 with four channels, a second session delivered 12 blocks. The reference of 1 kHz suffers aliasing in this configuration, which limits the validation of the electrical position of the edge. Raw banks, pending attempts, scripts and recordings in `.work/trigger-limits-20261123-081036/`.

### Bank readiness in Triggered mode

The DLL in `0x10003520` sends A5 5A and returns the second byte of the response. The read decision occurs in the executable. In Ghidra, `Scope.exe` consults the state by `0x00438170`, called `0x004608D9`. In the normal branch of `0x00460810`, the 1 state updates the wait and returns. The 2 state calls `0x0043E3A0`, which invokes `dsoHTMiniReadNormalData` in the USB path. The branch that calls `0x0043EFA0` uses a different condition for Scan.

I cross-referenced each OUT A5 5A with the IN response from the same address USB and the next command with data, discounting the keepalive F3. In the capture 1 there was 1.918 responses A5 00, 1.349 A5 01 and 1.004 A5 02. In the capture 2 were 424, 115 and 338, respectively. In all 1.342 cases of A5 02, followed by C6 02. No A5 00 or A5 01 was directly followed by the bank query. The state 3 did not appear in both files. Local references in Python and libsigrok accept 2 or 3. The physical significance of the state 3 remains unknown. Synthetic replay tests 0, 1 and 3 before 2 to ensure that the backend waits for normal and automatic firing.

### Where A2 waits for ACK

In the PCAPs of the official software, I associated the submission and completion of each transfer by the IRP identifiers and validated the echo A2 in the IN endpoint. 31 track commands were in the first capture and 6 in the second, in the 1 bus, address 2. Microsecond times measured in the USBPcap layer of the Windows guest.

| Fase | Minimum | Mediana | Maximum |
| --- | ---: | ---: | ---: |
| OUT submission until completion OUT | 109 | 139 | 234 |
| Conclusion OUT until reading submission IN | 14 | 27 | 54 |
| IN submission until completion with ACK | 213106 | 213136 | 213347 |
| ACK until next submission OUT | 76 | 93 | 571 |

After restarting the comparison with each B0 or file start, 3 A2 were the first observed, 24 repeated the previous payload and 10 changed at least one byte. The median IN wait was 213,130 ms in the repetitions and 213,146 ms in the changes. The 24 repeats added 5,115s waiting for the ACK. This total describes the observed traffic; the economy depends on the previous configuration remaining valid in the same session.

In Ghidra, `HTNTLVDll.dll!dsoSetCHVolt` in `0x10006160` calls the writing of the nine bytes and then read a byte. The routine checks the echo A2. Timestamps show that the application has already requested reading during the long wait. The capture in the guest does not separate the time from the firmware, the USB stack and the referral by VM.

To play each line, run `python tools/usb_trace_analysis/range_timing.py captura1.pcapng` and repeat with the second capture. The CSV output identifies the OUT frame and the configuration. An incomplete or ambiguous transaction terminates the analysis with error. If the file finishes after ACK, the interval to the next OUT is empty.

The reanalysis of `nova_saida.pcapng` found four A2 waiting IN from 213,101 to 213,164 ms. In `captura_tela_gerador.pcapng`, the first four were between 213,116 and 213,134 ms. Eight subsequent `A2 03 03 03 03 03 03 03 03` reapplications were between 227,321 and 227,402 ms, adding 1,819 s of waiting IN. In them, OUT took 129–189 μs and the next reading was submitted 18–42 μs after its completion.

In the first case of 227 ms (frame 326256), the last reading A6 ends in the frame 326247. Then appear A0, AA, A2, AC, F3, E4, E6, and a new capture A4. The gain byte in all channels was equal to the previous A2. The association establishes the order of commands and the change in the observed latency. The cause of the change remains undetermined.

The SHA-256 are `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b` for `nova_saida.pcapng` and `a9ccc9ac9540aeee82604251749473ae60f4c55bdaef0d5b15e96791bd72af35` for `captura_tela_gerador.pcapng`. The `range_timing.py` script produced the results on the 1 bus, address 2.

---

## 4. Factory Calibration and Structure of EEPROM (G07)

The calibration of the Hantek 1008C is stored directly in the internal EEPROM memory of the microcontroller and divided into two key tables:
1. **Zero Calibration Table / Offset (128 bytes / 64 words `uint16_t` little-endian)**
2. **Amplitude Calibration Table / Gain (184 bytes / 92 words `uint16_t` little-endian)**

### 4.1. Zero Calibration Table (`0xB5` and `0xB6`)
* **Reading Commands:**
  * `0xB5`: Requests the Bank 1 (words 0..31, 64 bytes).
  * `0xB6`: Requests Bank 2 (32..63, 64 bytes).
* **Writing Commands on EEPROM:**
  * `0xB1 [32 bytes]`: Saves 0..15 (64 bytes divided into two packages of 32B).
  * `0xB2 [32 bytes]`: Grava palavras 16..31.
  * `0xB3 [32 bytes]`: Grava palavras 32..47.
  * `0xB4 [32 bytes]`: Grava palavras 48..63.
  * Each writing package awaits an echo of 1 byte with its own option.

#### Layout of 64 Zero Words (Audited in `Scope.exe:0x004396D1` and `0x004378D0`):
64 words are indexed as 8 8 channel groups (`palavra = grupo * 8 + canal`):

| Grupo | Palavras | Finalidade | Values Observed in Real Hardware | Behavior and Interpretation |
| :---: | :---: | :--- | :--- | :--- |
| **0** | `0..7` | Offset Range 0 (GND / 0V) | `[2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048]` | Ideal ADC midpoint of 12 bits ($2^{11}$). |
| **1** | `8..15` | Offset Range 1 ($\pm 400\text{ mV}$) | `[1909, 1894, 1894, 1908, 1923, 1897, 1930, 1919]` | Zero shift on the most sensitive scale. |
| **2** | `16..23`| Offset Range 2 ($\pm 2.5\text{ V}$) | `[1939, 1935, 1931, 1947, 1954, 1935, 1960, 1955]` | Zero shift on the intermediate scale. |
| **3** | `24..31`| Offset Range 3 ($\pm 20\text{ V}$) | `[2005, 2011, 1995, 2010, 2014, 2001, 2009, 2014]` | Zero shift on the standard entry scale. |
| **4** | `32..39`| Divisor Escala Range 0 | `[1028, 1028, 1028, 1028, 1028, 1028, 1028, 1028]` | Base nominal de escala ($1028.0 / 1028 = 1.000$). |
| **5** | `40..47`| Divisor Escala Range 1 | `[184, 170, 175, 174, 186, 171, 182, 178]` | Analog gain coefficients of the $\pm 400\text{ mV}$ track. |
| **6** | `48..55`| Divisor Escala Range 2 | `[139, 143, 144, 148, 144, 144, 147, 147]` | Analog gain coefficients of the $\pm 2.5\text{ V}$ track. |
| **7** | `56..63`| Divisor Escala Range 3 | `[505, 505, 505, 507, 506, 507, 504, 505]` | Nominal divider 513; corrects resistive error (+1.1% to +1.8%). |

#### Winning Correction Formula (`Scope.exe:0x004378D0`):
Given the scale divider $D = \text{words}[32 + 8 \times r_{\text{idx}}} + ch]$:
$$G = \begin{cases}
\frac{1028.0}{D}, & \text{se } r_{\text{idx}} = 0 \text{ (GND)} \\
\frac{205.2}{D}, & \text{se } r_{\text{idx}} = 2 \text{ (Range 2: } \pm 2.5\text{ V)} \\
\frac{513.0}{D}, & \text{se } r_{\text{idx}} \in \{1, 3\} \text{ (Range 1 ou 3)}
\end{cases}$$
If $D = 0$ or the value exceeds the plausible calibration limits, the decoder falls back to the nominal gain $G = 1.0$.

### 4.2. Amplitude Calibration Table (`0xF7`, `0xF8`, `0xFA`)
* **Reading Commands:**
  * `0xF7`: Request Bank 1 (words 0..31, 64 bytes).
  * `0xF8`: Request Bank 2 (words 32..63, 64 bytes).
  * `0xFA`: Request Bank 3 (words 64..91, 56 bytes).
* **Writing Commands on EEPROM:**
  * `0xF1 [63 bytes]`: Save 1 block (64B OUT `[F1, 63B]` package).
  * `0xF2 [63 bytes]`: Save 2 block (64B OUT `[F2, 63B]` package).
  * `0xF9 [58 bytes]`: Save 3 block (59B OUT `[F9, 58B]` package).
  * Each writing package awaits an echo of 1 byte with its own option.

#### Bipoint Gain Calculation (`HTNTLVDll.dll:dsoGetAmpCalData @ 0x10003D60`):
$$\Delta = \text{words}[ch + 8 \times \text{group} + 32] - \text{words}[ch + 8 \times \text{group}]$$
$$G_{\text{amp}} = \begin{cases}
\frac{1028.0}{\Delta}, & \text{se group} = 0 \\
\frac{513.0}{\Delta}, & \text{se group} \neq 0
\end{cases}$$
Se $\Delta = 0$, retorna fallback nominal $1.0\text{f}$.

In PE32 `HTNTLVDll.dll` (SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117`), the export receives three battery arguments and returns with `ret 0x0c`. The first is the table pointer. The routine uses the 16 lower second bits as the channel and the 16 lower bits of `terceiro + 3` to select the group. The ranges of this value are `0–1 → 0`, `2–4 → 1`, `5–7 → 2`, `8–11 → 3` and `12–65535 → 0`.

The two readings in VA `0x10003DA5` and `0x10003DAD` use `movzx`. The difference is calculated in 32 bits and converted as integer with `0x10003DB9` signal. Float32 numerators are in `0x10045554` (1028) and `0x10045550` (513). This ABI sets the interpretation at the routine input. The origin and eventual preparation of values passed to DLL still need to be checked in the caller before applying this step to the bytes read by USB.

### 4.3. Internal Temperature Sensor and ARM Version
* ** Factory Calibration Temperature (`0xE5`):**
  * Returns 2 bytes in little-endian representing the raw word of ADC obtained in the initial calibration (e.g. 1764 counts).
* **Execution Temperature Sensor (`0xE4 01` followed by `0xE6 01`):**
  * `0xE4 01`: Starts analog conversion in the internal ARM microcontroller.
  * `0xE6 01`: Returns 10 bytes (5 words of 16 bits little-endian).
  * Calculation routine (`HTNTLVDll.dll:dsoGetNowT @ 0x10004310`):
    $$\overline{\text{ADC}} = \frac{1}{5} \sum_{i=0}^4 \text{word}_i$$
    $$V_{\text{sense}} = \frac{\overline{\text{ADC}} \times 3.3\text{ V}}{4095.0}$$
    $$T (^\circ\text{C}) = \frac{1.42\text{ V} - V_{\text{sense}}}{0.00435\text{ V/}^\circ\text{C}} + 15.0^\circ\text{C}$$
* **Microcontroller Firmware Version (`0xE9`):**
  * Returns 2 bytes: `[major, minor]` (e.g. `[1, 9]` for 1.9 version).

### 4.4. Complete Physical Conversion Equation
The transformation of a raw sample of ADC ($0 \le \text{raw} \le 4095$) into calibrated physical voltage in Volts is given by:
$$V = \left( (\text{raw} - \text{offset}_{\text{cal}}(ch, \text{range})) \times \text{volts\_per\_lsb}(\text{range}) \times G_{\text{corr}}(ch, \text{range}) \right) \times \text{atenuação\_ponta}$$

---

## 5. Chain Mapping and Acquisition

```mermaid
sequenceDiagram
    participant Host as Host (LibreScope)
    participant USB as Hantek 1008C Firmware

    Note over Host,USB: 1. Inicialização de Sessão
    Host->>USB: 0xB0 (dsoInitDevice)
    USB-->>Host: 0xB0 (ACK)
    Host->>USB: 0xF3 (dsoStartWatch keepalive)
    USB-->>Host: 0xF3 (ACK)

    Note over Host,USB: 2. Diagnóstico e Calibração
    Host->>USB: 0xE9 (dsoGetARMVersion)
    USB-->>Host: [0x01, 0x09] (v1.9)
    Host->>USB: 0xE5 (dsoGetCalT)
    USB-->>Host: [0xE4, 0x06] (Word 1764)
    Host->>USB: 0xB5, 0xB6 (dsoReadCalData)
    USB-->>Host: 64B + 64B (Tabela de Offset)
    Host->>USB: 0xF7, 0xF8, 0xFA (dsoReadAmpCalData)
    USB-->>Host: 64B + 64B + 56B (Tabela de Amplitude)

    Note over Host,USB: 3. Configuração de Aquisição
    Host->>USB: 0xA0 [physical_lanes] (dsoSetCHNum)
    USB-->>Host: 0xA0 (ACK)
    Host->>USB: 0xAA [en0..en7] (dsoSetCHOpen)
    USB-->>Host: 0xAA (ACK)
    Host->>USB: 0xA2 [r0..r7] (dsoSetCHVolt)
    USB-->>Host: 0xA2 (ACK ~213 ms)
    Host->>USB: 0xA3 [rate_code] (dsoSetSampleRate)
    USB-->>Host: 0xA3 (ACK)
    Host->>USB: 0xAC [p1..p8] (dsoSetHTrigPos)
    USB-->>Host: 0xAC (ACK)
    Host->>USB: 0xAB [lev_h, lev_l] (dsoSetTrigLevel)
    USB-->>Host: 0xAB (ACK)
    Host->>USB: 0xC1 [source, slope] (dsoSetTriggerInfo)
    USB-->>Host: 0xC1 (ACK)

    Note over Host,USB: 4. Armação e Captura
    Host->>USB: 0xA4 [0x01] (dsoStartCaptureData)
    USB-->>Host: 0xA4 (ACK)
    Host->>USB: 0xC0 (dsoTriggerEnable)
    USB-->>Host: 0xC0 (ACK)

    loop Polling de Prontidão (~5 ms)
        Host->>USB: 0xA5 0x5A (dsoCaptureFinish)
        USB-->>Host: [0xA5, status] (0: pendente, 2: pronto)
    end

    Note over Host,USB: 5. Drenagem de Dados
    Host->>USB: 0xC6 [0x02] (Query Bank 2)
    USB-->>Host: [len_h, len_l] (Tamanho em bytes, big-endian)
    loop Pacotes de 64B
        Host->>USB: 0xA6 [0x02]
        USB-->>Host: 64B dados little-endian
    end
    Host->>USB: 0xC6 [0x03] (Query Bank 3)
    USB-->>Host: [len_h, len_l]
    loop Pacotes de 64B
        Host->>USB: 0xA6 [0x03]
        USB-->>Host: 64B dados little-endian
    end
```

