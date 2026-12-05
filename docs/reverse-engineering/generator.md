# Signal Generator Protocol

The Handek 1008 manual describes a programmable square wave generator with eight digital outputs D0–D7, LVTTL level and nominal range from 0 to 250 kHz. The digital connector and the output compensation of the test tip appear separated in the 1.9 section, p. 9. The generator specifications are in the appendix, p. 43.

The 3.13 section, pp. 31–33, describes patterns with 3, 5 or 8 tracks, number of pulses, high or low initial level and editable width per pulse. The manual presents these functions of the application. Correspondence with arguments USB, units and table limits comes from the analysis of DLL and PCAPs. In this project, the virtual generator remains available. Since then, the USB backend has been implemented (B9/BF/B8), start, stop (B7/BB) and read BA (`UsbDevice::configure_generator`, `start_generator`, `stop_generator`). The exchange of protocol and the reading of the table were confirmed in the apparatus; the electric output D0–D7 was not measured ([matrix](../parity/feature-matrix.md#6-gerador-digital-d0d7)).

Local source: `Hantek1008_Manual.pdf`, SHA-256 `66a921dd17dd17a5d06395007d63bbfd494564acf6231553ec929a48f562a577`. Printed numbering starts two pages after opening the PDF.

## Results and limits of evidence

| Question | Current result | Evidence |
| --- | --- | --- |
| Capacity and greater transfer | 1.440 positions accepted in the 0 slot in 24 blocks with the output turned off. This is also the limit of the editor. Total physical capacity is open. | PCAP and binary. |
| Unit, bits and headers | A position in BF equals a byte in B8, with a bit per track. Each B8 has an option, index and 62 bytes reserved for states. | Decompiled and comparison SQU/PCAP. |
| Duration, frequency and clock | The same argument B9 configures the complete table. The electric scale, the timing between pins and the jitter still require measurement. | Binary and ACKs; nominal range up to 250 kHz in manual. |
| Frequency change | B9 was from 50 to 100 μs without referring to the table, with ACK and output enabled in the protocol. | PCAP. |
| Repetition and autonomy | The host sends the table in finite blocks. The electrical repetition without continuous reference still requires observation of the pins. | Download PCAP; electrical test pending. |
| Type of memory and persistence | EA has ACK and is connected to **Save Speed to device**. Persisted content and storage medium are still unknown. | Menu, binary and PCAP; BA reading and pending power cycle. |
| Revisions | The tested unit has ARM 1.9 and `bcdDevice 0x0200` firmware. References with E9 response also show 1.9. | PCAPs; comparison between pending revisions. |
| Simultaneous acquisition | A4 and A5 responded with the output enabled in the protocol to 100 μs. The electrical output along with the transfer of samples remains to be observed. | PCAP and quick branch analysis in binary. |

## 1. Hardware Commands (`HTNTLVDll.dll`)

### 1.1. Generator Output Activation (`dsoSetGeneratorOutput` - RVA `0x6AD0`)
The activation sends two sequential commands to the device:
1. **Comando 1:**
   - Envia: `[0xB7, arg2]` (2 bytes)
   - You get confirmation.
2. **Comando 2:**
   - Envia: `[0xBB, arg4, arg3]` (3 bytes)
   - Receives 1 byte confirmation: `0xBB`.

### 1.2. Microsecond Timer Configuration (`dsoSetGeneratorTimeUS` - RVA `0x6B90`)
- **Command Sent:**`[0xB9, flag, t0, t1, t2, t3]` (6 bytes)
  - `0xB9`: Instruction code.
  - `flag`: Timer mode (1 or 2).
  - `t0..t3`: 32 bit count in little-endian, calculated from the time argument by DLL. The 3 section details the formulas.
- **Waited Response:**`[0xB9]` (1 byte confirmation).

### 1.3. Frequency Adjustment (`dsoSetFrequency` - RVA `0x6630`)
In `HTNTLVDll.dll:0x10006630`, the `dsoSetFrequency` export calculates the geometry of a table up to 4,096 words. Saves the number of words and the number of cycles in the 12 bytes record per device in `DAT_1004FA60`, in the +4 and +8 offsets. `dsoDownload` (`0x100035C0`) reads the same fields and uses the quotient to calculate the 12 bit phase of each word A1.

The function sends a seven-byte package started by A0 and requests 10 bytes of response. The splitter word in the 5–6 offsets of the package is zeroed to frequency above 100.000. In the lower branch, the calculation uses `trunc(200.000.000 / frequência / 4.096)`, converted to 16 bits. Numerical factors document the arithmetic of DLL. Physical clock frequency requires measurement.

The analyzed `Scope.exe` imports `dsoSetGeneratorTimeUS` by the IAT `0x00486258`, and **Set Speed** follows the `0x35` event to B9. `dsoSetFrequency` is not included in the executable import table. Shared status links export to the A1 transfer family in binary, with use in the instrument and interface yet unconfirmed.

## 2. Automotive Diagnostic Standards
The editor represents automotive patterns in a grid of 0° to 720°. Scope generates and transmits a table of digital states. The implementation of playback in firmware, synchronism and precision in pins still need electrical evidence.

## 3. Cross references in Ghdra

- `HTNTLVDll.dll` (base `0x10000000`), SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117`.
- `Scope.exe` (base `0x00400000`), SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9`.

| Symbol | VA DLL | RVA | IAT and calls on Scope.exe |
| --- | --- | --- | --- |
| `dsoSetGeneratorTimeUS` | `0x10006B90` | `0x6B90` | IAT `0x00486258`, chamadas `0x0043A000`, `0x0043A0D0` |
| `dsoSetGeneratorOutput` | `0x10006AD0` | `0x6AD0` | IAT `0x0048625C`, chamadas `0x0043A026`, `0x0043A070`, `0x0043BFA4`, `0x0043BFF8`, `0x0043C05A`, `0x0043C098` |
| `dsoSetIOEnableProgram` | `0x100072B0` | `0x72B0` | IAT `0x00486260`, chamada `0x0043C0D3` |
| `dsoSetFrequency` | `0x10006630` | `0x6630` | Exported by DLL, absent from the Scope import table |
| `dsoDownload` | `0x100035C0` | `0x35C0` | Exported by DLL, absent from the Scope import table |

USB auxiliaries from DLL are in `0x10002D80` (written) and `0x10002A80` (reading). Initialization in `0x00439F90` sets up time before output. Fields accessed in the Scope object are in `+0x17C70` (time), `+0x17C78` and `+0x1712C` (output arguments) and `+0x17C94` (argument associated with track number).

The static analysis of `B9` showed that the 32 bits field contains a calculated count. For time of at least 20 μs, the 1 truncated mode `24 × tempo`. Below 20 μs, the 2 Truncate `12 × tempo − correção` mode, with zero floor and 14,68 fixes for three tracks, 22 for five and 32,98 in the remaining branch. DLL reads a response after `B7` and explicitly tests ACK `BB` when deciding the success of `dsoSetGeneratorOutput`. The programming mode routine sends `BC` with the less significant bit of the argument and checks the ACK `BC`. Formulas and references are evidence of binary. The electrical effect is still pending. The 4 section identifies the function used by the Editor Download command.

## 4. Digital editor path in the original application

The `0x34` internal event of `Scope.exe:0x0043B2A0` calls the `0x00439F60` wrapper, which invokes `dsoHTMiniFlash` on the `0x00439F84` website via IAT `0x00486254`. The wrapper passes the buffer on `this + 0x1712E`, the `this + 0x17C80` count, the `this + 0x17C78` selector and the operating argument. The function name of the DLL itself does not identify the storage medium.

`HTNTLVDll.dll!dsoHTMiniFlash` is in VA `0x10004630`, RVA `0x4630`. Requires selector up to 19 and checks ACK for B7 before running the branches below.

| Comando | Static evidence in the editor's branch |
| --- | --- |
| B7 | OUT of two bytes, with the selector. DLL requires B7 response. |
| BF | In the writing branch (1 operation), OUT of three bytes with the part of 16 bits of the count in little-endian. DLL requires BF response. |
| B8 | The DLL calculates the number of transfers as the count ceiling divided by 62. Each OUT has 64 bytes, with option, index starting with 1 and 62 bytes area. Copy the low byte of each word of 16 bits of the Scope object. Awaits B8 response to each block. |
| BA | In the reading branch (0 operation), requests 64 bytes blocks. The first two bytes of the initial response provide the count. |

The local code of `hantek1008py` (`hantek1008.py`, `get_generator_waveform_max_length` and `set_generator_waveform`) declares 1.440 positions, represents D0–D7 in the bits of a byte and limits the submission to 62 positions. The original DLL confirms the multiple block transfer and the compaction of each word in one byte. For 1.440 positions, the formula results in 24 blocks B8, with 14 positions in the last. This characterizes the unity and fragmentation in the software. The effective capacity of the device and the association of each bit with the physical pin still require own evidence. The distance of 2,882 bytes between the `+0x1712E` buffer and the `+0x17C70` time field is compatible with 1.440 16 words plus two bytes, without proving the declared buffer extension.

The internal event `0x38` on the same dispatcher calls `dsoSaveToDevice` (VA `0x10005AF0`, RVA `0x5AF0`), which sends EA and checks ACK EA. This operation is distinct from the sending BF/B8. Your presence in the binary does not confirm the type of memory or that the patterns survive the power loss. No commands were sent to the device in this analysis.

The separate export `dsoDownload` uses A1 and 16 bits with 12 bits of data and bits of control. The above call chain identifies BF/B8 as the digital editor's path in the analyzed binary. Objdump did not list nominal import of dsoDownload in EXEs and DLLs in the main directory of the installation. Scope.exe imports dsoHiniFlash by IAT 0x00486254. The search for calls and direct jumps to VA 0x100035C0 in DLL did not find any occurrences. The evidence covers nominal imports and direct references, and leaves in open dynamic resolution or use by other DLL clients.

## 5. Coverage of existing USB catches

The two captures of the original software contain three complete configuration sequences, always with B9 in 1 mode and little-endian 1.200 count, followed by B7 with 0 and BB selector with 8 and 0 arguments. Each command received ACK from a byte with the same optode. In the static formula of DLL, 1.200 is equivalent to an argument of 50 μs. The capture does not measure the electrical output duration.

| File | B9 OUT/IN | B7 OUT/IN | BB OUT/IN |
| --- | --- | --- | --- |
| `captura1.pcapng` | 25/28 | 29/32 | 33/36 |
| `captura1.pcapng` | 21185/21188 | 21189/21192 | 21193/21196 |
| `captura2.pcapng` | 13678/13681 | 13682/13685 | 13686/13689 |

The inspection of the payloads OUT in the 0x02 endpoint did not find A1, B8, BA, BC, BF or EA in these two captures. Therefore, the files prove the configuration and the ACKs above. Maximum length accepted, completion of the last block and reading back from the table remain supported only by static analysis or need another capture.

## 6. Limit and representation in Scope.exe

The CHard (`0x00434170`) builder bootes exactly `0xB40` bytes into the `+0x1712E` buffer (call site `0x0043457B`) and writes the initial length of 40 in `+0x17C80` (`0x00434597`). Serialization routines `0x0043F5E0` and `0x00442FC0` also use `0xB40` bytes for this buffer and four bytes separated for length. They are 2,880 bytes of storage in the application, sufficient for 1.440 16 words bits. The `0x0042ECB0` routine limits the local field `+0x280` to the 1–1.440 range, compared to `0x0042ECC4`. The field belongs to CDlgSetParameters and is copied to the object containing CHard, as per section 10.

In `0x0043A160`, Scope runs the tracks, reads the initial level of each one in `+0x17C84 + 2 × trilha`, and alternates that level to each position when starting the table. The zero index track uses the zero bit, the following uses the bit one and so on. The routine uses the `+0x17C80` count to advance by the 16 bit words in `+0x1712E`. This is the same buffer passed to `dsoHTMiniFlash`, which only transports the low byte by position. Thus, 1.440 positions correspond to 2,880 bytes in the host and 1.440 useful bytes in BF/B8. The hardware memory capacity follows without confirmation.

## 7. Offline BF/B8 Serializer

The same module encodes B9 from the time argument and the selection of 3, 5 or 8 tracks. The 50 μs test reproduces the six bytes of the captures of the 5 section. Mode limits and zero saturation cases were derived from the decompiled. The encoder rejects non-finite, negative or out of the range represented by the conversion of the DLL. This arithmetical validation does not determine the supported electric range.

`include/hantek/protocol/digital_pattern.hpp` represents each position by an eight-bit mask. The encoder uses the editor limit and produces only BF length packages and B8 data. Synthetic 63 fixture positions announces `BF 3F 00`, generates a block started in `B8 01` with 62 positions and another started in `B8 02` with a position and 61 bytes zeroed. Filling derives from clean buffer before each ACK in the `dsoHTMiniFlash` decompiled. The origin of the 1.440 limit is the application. Tests check bytes via `MockTransport`; there is no physical backend call.

The offline BA decoder uses the little-endian count in the first two bytes of the initial response, followed by up to 62 positions. In the following responses there are up to 64 positions from byte zero. For a table of 1.440 positions, would be 23 responses BA, with 34 positions in the last, by the arithmetic of the reading branch in `dsoHTMiniFlash`. Synthetic tests check the transition in 62/63 and 126/127 positions, rejection of absent or surplus responses and byte clipping after declared count. The restriction to 1–1.440 positions is from the editor. There is still to confirm the reading back in an independent USB capture.

## 8. Change of time and output status

Dispatcher `Scope.exe:0x0043B2A0` deals with the change of time in the `0x35` event (comparation in `0x0043C00D`). The block saves the new value in `+0x17C70` in the `0x0043C063` statement and calls `0x0043A0B0` in `0x0043C06B`. This wrapper only calls `dsoSetGeneratorTimeUS` (B9). If the output was active and the previous time was lower than 20 μs, the dispatcher disables the output before B9 and restores the state later, with calls in `0x0043C05A` and `0x0043C098`. The branch does not call the BF/B8. wrapper. Therefore, the application supports changing the time argument without resending the table in this stream. It is not possible to confirm the electrical effect, including phase continuity.

The `0x36` event saves the state in `+0x1712C` and calls the output wrapper; this identifies the ligation value in the last BB byte on the path observed. The `0x37` event calls `dsoSetIOEnableProgram` in `0x0043C0D3`. The identifiers are internal events of the dispatcher, yet unaffected with the IDs menu.

## 9. Evidence of pending capacity and test

Sigrok loomdown identifies a STM32F103C8T6 and a HC244 buffer in the digital outputs of the Mini DSO V1.00.14. STM32F103C8 has 64 KiB flash and 20 KiB SRAM. A 1,440 bytes table would fit in either of the two memories in terms of raw capacity. The firmware allocation and revision of the PCAP drive board remain unknown. [Teardown do sigrok](https://sigrok.org/wiki/Hantek_1008C) · [Datasheet da STMicroelectronics](https://www.st.com/resource/en/datasheet/stm32f103c8.pdf)

The local installation of Hantek does not contain a separate firmware image between the files examined by name and extension. This does not exclude built-in features or firmware delivered by another installer. 21 compressed captures of the local reference `hantek-1008c/evidence/windows-usbpcap` also did not show OUT acquisition A1, B8, BA, BC, BF or EA. The search used TShark in the 0x02 endpoint and checked the expected lengths of each option. These sources do not provide instrument memory confirmation.

To measure editor-accessible capacity, the next trial should capture the original application with disabled outputs and use a pattern that also varies at block borders. Check the BF count, the ACKs B8 indexes, then compare byte to byte with the BA read if the interface offers this operation. Preserve the original capture and identify the firmware before comparing revisions. ACK alone demonstrates transaction acceptance. The compatible back-reading shows that the default has been accessible in that session.

| Table positions | Expected B8 blocks | Positions in last B8 |
| ---: | ---: | ---: |
| 8 | 1 | 8 |
| 16 | 1 | 16 |
| 40 | 1 | 40 |
| 62 | 1 | 62 |
| 63 | 2 | 1 |
| 64 | 2 | 2 |
| 128 | 3 | 4 |
| 256 | 5 | 8 |
| 720 | 12 | 38 |
| 1.440 | 24 | 14 |

Numbers are predictions of the BF/B8 branch, conditioned to the sizes that the interface allows. A correct reading in 1.440 would set a lower limit of 1,440 bytes for an accessible table. To distinguish the total capacity of memory, persistence and storage technology, evidence of firmware, board inspection or subsequent measurements would be required. Keep Save to Device and the output activation out of that test.

### Criteria for the remaining physical tests

| Pergunta | Required remark | What the result establishes |
| --- | --- | --- |
| Download with Off Output | Confirm `BB 08 00`, use **Set Parameters → Download**and count ACKs B8 without new BB enabling. Prioritise 63 and 1.440 positions. | Acceptance with disabled output and editor limit check, with 2 or 24 blocks. |
| Slot accessible table | In an authorized test session, obtain BA responses and compare length and all useful bytes with the known pattern. | Ability accessible in that slot. A 1,440 bytes reading provides a lower limit even if the total memory is larger. |
| Repetition and autonomy | In a posterior electric test, observe several cycles of a table with single marker per pass and correlate with a USB stretch without B8. | Repeat and independence of continuous referral of the table. |
| Interval, sync and jitter | Measure the edges of two identified outputs with independent time reference, using a pattern with simultaneous transitions and known separations. Repeat above and below 20 μs. | Real interval, difference between channels, period variation and mode exchange effect. |
| Simultaneous generation and acquisition | Register the digital signal and confirm analog sample transfers in the same window. Compare B9 modes. | Overlay between reproduction and transfer of samples, in addition to the polling already observed. |
| Persistence and memory medium | In an authorized test, compare the accessible content before and after a complete power cycle. To identify the medium, correlate with firmware or board inspection. | Table retention after shutdown. Memory type requires additional evidence. |

Tests with active outputs, direct access by BA or power cycle are later steps. For the next PCAP by the original application, the verifiable milestone is Download with disabled output. The analyzed English menu does not offer the BA reading action.

The synthetic files `synthetic-63-positions.squ` and `synthetic-1440-positions.squ` are in [patterns](evidence/generator/patterns) with the signature of the original file, eight tracks and 100 μs. The index word `i` is `(73*i + 19*(i//256)) & 255`, for indexes from zero. The reserved words beyond the length are filled with zeros. The content changes at all block borders. To use the synthetic pattern, with the output turned off, open **Load From File** and then **Download**. **Set Parameters** would rebuild the local table.

| File | SHA-256 | BF esperado | Last B8 |
| --- | --- | --- | --- |
| `synthetic-63-positions.squ` | `7c59bfd56b15f3cd60f8198a43f4d5ddeff0c9aa746b35e1959d7f5e60a6c2f4` | `BF 3F 00` | Index `02`, a useful position |
| `synthetic-1440-positions.squ` | `24366dca49b6bec03094ff8269197e2392fbdfd6ed79531605d3c2b731babaea` | `BF A0 05` | `18` index in hex, 14 useful positions |

To check a new capture, run `python tools/usb_trace_analysis/generator.py ARQUIVO.pcapng --bus BUS --device ENDERECO` with the bus and address USB of this session. In a complete download with the output turned off since BF, `output_enabled_at_bf: false` is expected, the expected amount of blocks and the hash below in the `payload_sha256` field. Also check that no BB enable appears between BF and the last ACK B8.

| Positions | SHA-256 of useful bytes B8 |
| ---: | --- |
| 63 | `3b9826fb764226035205d6749222f3f8e33fb6f7badff037ac658a2440da4173` |
| 1.440 | `3c59f83eb9869e5bfba876cf75d707272521983dbb2b718712c774d3b88892f1` |

## 10. From Set Parameters box to BF length

The `CDlgSetParameters` builder is in `Scope.exe:0x0042EA80` (RVA `0x2EA80`) and uses the `0xE4` dialog feature. DDX in `0x0042EBF0` connects the entire field `+0x280` to the `0x566` control; the clamp in `0x0042ECB0` imposes 1–1.440. The `0x0042EF60` routine copies this field to `+0x17D58` of the parent object (instruction `0x0042EF7F`). The `0x00428AF0` handler passes the CHard sub-object into `pai + 0xD8` for the `0x0043A160` assembly routine. Therefore, `pai + 0x17D58` is the same address as `CHard + 0x17C80`, the count used to mount the table and passed to DLL in the `0x00439F60` wrapper. This closes the static string between the limited field in the dialogue and the BF count.

The CHard constructor saves zero to `+0x1712C` in the `0x004345C2` statement. The status corresponds to the output disabled on the documented B7/BB path. It is evidence of the initial memory value. The capture of a concrete operation must still confirm the state in traffic.

### Conversion of RPM into official application

In `Scope.exe:0x0042F2B0` (RVA `0x2F2B0`), the dialog calculates the argument for B9 as `min(30.000.000, 120.000.000 / N / RPM)` in microseconds, where `N` is the count in `pai + 0x17D58`. The speed value is in `diálogo + 0x460`, and the calculated time in `diálogo + 0x470`. The comparison in `0x0042F40B` avoids enfilaring `0x35` if the calculated time coincides with that stored in `pai + 0x17D48`. The path in `0x0040D140` uses the same formula with 6.000 in the RPM divisor and also compares the time before enfiler `0x35`.

The inverse conversion appears in `0x0042FBB5–0x0042FC0A` and `0x0042FC6C–0x0042FCBF`: `60.000.000 / (N × tempo_us × 0,5)`, with 0,01 floor at calculated speed. The objdump confirms the doubles of `0x00490C58` (60.000.000), `0x0048C098` (0,5) and `0x0048C070` (0,01). The 0,5 factor implies that the application models the full pattern as two laps. With 40 positions and 6.000 RPM, the calculation gives 500 μs per position, 20 ms by default and B9 count of 12.000 in 1 mode. Initialization on `0x00428BD0` saves 40 positions and 50 μs. For this count, 50 μs equal 60.000 RPM in the interface formula. The boot capture confirms the argument of 50 μs in USB. The duration by position, repetition period and behavior below 20 μs still depend on electrical measurement.

### Track selection and transition to fast mode

The Set Parameters dialog uses `CB_GETCURSEL` (`0x147`) in `Scope.exe:0x0042EF60`. The 0, 1 and following indexes select 3, 5 and 8 tracks, respectively, in `pai + 0x17D6C` (`CHard + 0x17C94`). When confirming 5 or 8 tracks, `0x0042EFE0–0x0042EFF1` raises the time stored to 2 μs if it is below that value. The selection of 3 tracks skips this operation. The `0x0043A0B0` wrapper passes this track count to the DLL along with time. In 2 μs, the DLL encodes 2 count for five tracks and 0 for eight. Thus, dialogue validation and count saturation are distinct stages. The slope of both modes is equivalent to increments of approximately 41.67 ns and 83.33 ns in the argument to increase the count in one unit, in regions outside saturation. These values describe the encoder and do not measure the physical clock.

When crossing from at least 20 μs to less than 20 μs, with the active output, the RPM (`0x0042F2B0`) dialog asks for confirmation. If the user refuses, the dialogue recovers the previous time. With active confirmation and acquisition, calls `0x00464440`, which ranks the `0x26` event, and disables a control before lining the time change. In the `0x0043B2A0` dispatcher, `0x26` calls `0x00442D30`, which zeros the acquisition status in `CHard + 0x11804` and adjusts auxiliary flags according to the mode. This path shows a restriction applied by the original software when entering the fast mode. The electrical coexistence of generation and acquisition in each mode still requires verification in the instrument.

### Download with output disabled

The MFC message map of `Scope.exe` contains two `WM_COMMAND` (`0x111`) entries in `0x0048EBA8` and `0x0048EBC0`. The ID `0x80CC` calls `0x00428CD0`, which saves zero in `pai + 0x17D50` (`CHard + 0x17C78` selector) and ranks `0x34` with 1 operation. The ID `0x80CD` calls `0x00428D50`, which asks for confirmation and if accepted, records the chosen selector and queue `0x34` with 0 operation.

Dispatcher executes `0x00439F60` unconditionally within the branch `0x34` (call site `0x0043BFAB`). The output state in `CHard + 0x1712C` only conditions calls that disable and restore an already active output with a range below 20 μs. Thus, once the writing handler is activated, with the output disabled the application goes to B7/BF/B8 without sending BB to enable it. This establishes the condition in the binary. Visual availability of the menu item and acceptance of the transfer by the instrument can still be verified in the capture of the application.

### Menu labels and correlation with PCAP

The PE `RT_MENU` feature of ID `0xDB`, language `0x0409`, contains the labels below. The RVAs point to the UTF-16LE text in `.rsrc`. Manipulator addresses come from the `WM_COMMAND` entries in `.rdata`.

| Label | ID | Label RVA | Manipulator VA | Operation observed in binary |
| --- | --- | --- | --- | --- |
| Load From File | `0x80DD` | `0x44AE64` | `0x00428E90` | Opens local file `.squ`. |
| Save to File | `0x80DC` | `0x44AE86` | `0x004291C0` | Save local file `.squ`. |
| Edit On / Edit Off | `0x80CE` / `0x80CF` | `0x44AEB6` / `0x44AEEC` | `0x00428D40` / `0x00428D30` | Editing commands. |
| Set Parameters | `0x80DE` | `0x44AECA` | `0x00428AF0` | Refresh the local table when you confirm. |
| Default Set | `0x80DF` | `0x44AF08` | `0x00428BD0` | Generates the 40 position pattern, write queue and dispatches `0x80D1` (Output ON). |
| Download | `0x80CC` | `0x44AF24` | `0x00428CD0` | Line written B7/BF/B8 with zero selector. |
| Output ON / OFF | `0x80D1` / `0x80D2` | `0x44AF5C` / `0x44AF66` | `0x00429010` / `0x00428FC0` | Outgoing state commands. |
| Set Speed | `0x80D0` | `0x44AF72` | `0x00429350` | Open the speed adjustment. |
| Save Speed to device | `0x80E0` | `0x44AF8A` | `0x00429170` | Row `0x38`, which calls the export `dsoSaveToDevice` and sends EA. |

The `0x00429A80` download update handler is only `ret 4`. The feature includes Download, but does not include the ID `0x80CD` of the read handler. The name **Save Speed to device** connects EA to interface speed and does not demonstrate that EA saves the table. For unchecked output capture, the action identified in the feature is **Download**. **Default Set** triggers Output ON after queue writing and stays out of this trial.

### Local standard file `.squ`

`Scope.exe:0x004291C0` calls the writer `0x00463FA0` and `0x00428E90` calls the reader `0x00461730`. File operations have the same order of fields and total 2,926 bytes without filling in between them. The addresses below are offsets in relation to the parent object in the process.

| Offset in file | Bytes | Content | Memory source |
| --- | ---: | --- | --- |
| `0x00` | 16 | `HTK-DSO` signature in UTF-16LE, completed at zero | Buffer local |
| `0x10` | 8 | Intervalo em µs, double IEEE 754 little-endian | `+0x17D48` |
| `0x18` | 2 | Number of trails, whole little-endian | `+0x17D6C` |
| `0x1A` | 4 | Number of positions, whole little-endian | `+0x17D58` |
| `0x1E` | 16 | Eight initial levels of 16 bits little-endian | `+0x17D5C` |
| `0x2E` | 2.880 | 1,440 words from 16 bits little-endian | `+0x17206` |

The local file `scope-default-40-positions.squ` (SHA-256 `686f379547a499694de8ca54d0232759b5e0f9c57ad2577708ff01acff6efea9`) confirms signature, size, 50 μs, eight tracks, 40 positions and eight initial levels equal to zero. The 40 active words alternate `0x0000` and `0x00FF`. The 1.400 remaining words are zero in this sample. The Scope recording rule saves the entire reserved area regardless of the count. For this file, the Download preview is `BF 28 00` followed by a B8 index 1 with 40 useful bytes alternating `00` and `FF`. This preview combiness file evidence with the decompiled. The confirmed Download section capture verifies this preview in the bar.

### Additional coverage of workspace catches

The `tools/usb_trace_analysis/generator.py` parser, executed on `teste.pcap` with `--bus 1 --device 2`, confirmed two more boot sequences. The OUT/IN pairs were 25/28, 29/32 and 33/36 in the first sequence, and 14509/14512, 14513/14516 and 14517/14520 in the second. The commands were `B9 01 B0 04 00 00`, `B7 00` and `BB 08 00`, all with ACK of the same option.

The TShark inspection of OUT payloads of the `0x02` endpoint confirmed that `teste.pcap` only contains these occurrences between A1, B7, B8, B9, BA, BB, BF and EA. The same filter did not find any of these options in `.work/profile-20261122-233423/hantek.pcap`. Therefore, additional catches still leave the first observation of a table sent or read by the instrument open.

### ACKs, failure and partial progress

In `HTNTLVDll.dll:0x10004630`, selector above 19, fails to open the device or different response of the option in B7/BF terminate the operation. For each B8 block, DLL writes once in `0x100048A8` and repeats the reading of a byte in `0x100048C6`. The counter is tested after incrementing (`0x100048CF`). If it reaches 1.001 readings, the branch fails before testing the byte of that last reading. The index only advances after ACK B8. This loop repeats readings without retransmitting the block or sending rollback to the previous blocks.

The `0x10002A80` helper uses `ReadFile` with I/O overlay and a 1.000 ms wait. This value is from the helper wait, not a measurement of the total Download time. The `0x00439F60` Scope wrapper discards the return of `dsoHTMiniFlash`. By the way analyzed, an interface that appears to have completed the Download is insufficient evidence of success. To measure acceptance in PCAP, count each confirmed B8 and record at which index the conversation has stopped. After partial failure, the content that the device preserves remains unknown.

In the BA branch, after ACK of B7, the DLL zeros the buffer before each reading, ignores the return of `0x10002A80` and uses the length of the first response to control the copy. Thus, a reading that does not fill the buffer can be interpreted as empty table in the first block, or as zeroed positions in a continuation. The branch marks success in `0x100047AA`. To validate a physical reading, require complete responses of 64 bytes and compare the content to a known pattern. The offline decoder rejects zero length, counting above 1.440 and lists with missing or surplus frames. The reading layer will need to confirm the actual length before delivering each array to the decoder.

### Graphic editor quantization

The movement handler in `Scope.exe:0x00429410` (RVA `0x29410`, associated with `WM_MOUSEMOVE` in the `0x0048EBD8` input) uses `PtInRect` to locate the track under the cursor. Within the rectangle, the index is the entire division `N × (x − esquerda) / (direita − esquerda)`, where `N` comes from `pai + 0x17D58`. The point editing routine in `0x004284B0` also uses the horizontal scale in positions. The interpolal editing movement fills all positions between the previous index (`editor + 0x5B94`) and the current one (`editor + 0x5B98`), including even when the cursor skips several indexes.

The level comes from the vertical half of the track. Above or over the midline, the routine does OR with `1 << trilha`. Below, it cleans this bit with AND. In both cases it preserves the other bits of the word in `pai + 0x17206 + 2 × posição`. For example, in a 40 table positions with 400 pixels width, a drag from the 30 column to the 52 relative to the left edge covers the 3 to 5. A sequence of three high positions will have a nominal duration of three times the argument of the pattern. The graphical flow edits states into a shared grid and these routines do not write an individual duration per position. The width conversion by the numerical dialogue still requires a proper reference.

### Meaning of the Set Waveform Parameters dialog fields

`RT_DIALOG` ID `0xE4` starts with RVA `0x4437D0` Scope.exe. DDX `0x0042EBF0` and the boot handlers (`0x0042ED00`) and confirmation (`0x0042EF60`) link the labels to the fields used to mount the table.

| Label | Controles | Meaning in binary |
| --- | --- | --- |
| Pulse | Label `0x560`, `0x566` text box | Total position count, from 1 to 1.440. The field is `diálogo + 0x280` and goes to BF. |
| Wave Num. | Label `0x567`, `0x568` combo | Number of tracks. The selection is converted to 3, 5 or 8. |
| Start Level | Label `0x562`, `0x563` combo, `0x565` and `0x564` buttons | Track selection and initial level. `0x0042F080` consults the track bit in the first word to update the visual status of the buttons. Confirmation copies the local `diálogo + 0x390` levels to the vector in `pai + 0x17D5C`. |

When confirming, `0x00428AF0` reconstructs the alternate pattern by means of `0x0043A160`. Thus, Pulse defines the length of the table. The width of a pulse in the drawing is given by consecutive positions at the same level, according to the quantization above. The `0xE4` dialog does not contain an individual-width numeric field.

### Capture the original application with confirmed Download

PCAP `scope-generator-40-and-300-positions.pcapng.gz` (SHA-256 `a9ccc9ac9540aeee82604251749473ae60f4c55bdaef0d5b15e96791bd72af35`) is archived with SQU standards in [evidence/generator](evidence/generator/README.md). The parser was executed with `--bus 1 --device 2`. Each command below received a ACK from a corresponding byte, three frames after OUT.

| Positions | B7 OUT | BF OUT | B8 OUT | File matching |
| ---: | ---: | --- | --- | --- |
| 40 | 204812 | 204816 (`BF 28 00`) | 204820 | `scope-default-40-positions.squ` |
| 40 | 217704 | 217708 (`BF 28 00`) | 217712 | Same standard 40 positions |
| 300 | 416048 | 416052 (`BF 2C 01`) | 416056, 416060, 416064, 416068, 416072 | `scope-edited-300-positions.squ` |

Concatenation of useful areas B8 coincides byte a byte with the byte bass of each active word in the specified files. The last blocks of the three Downloads have 22, 22 and 10 bytes of zero fill, respectively. The 300 standard positions have four complete blocks of 62 and one of 52 positions. `scope-edited-100-positions.squ` contains 100 positions and 100 μs without BF of 100 positions observed. The capture confirms acceptance in the protocol of at least useful 300 bytes in the 0 slot. Catches of 1.440 positions are in the final sections. The BA reading remains pending.

The last confirmed BB prior to the three Downloads indicates enabled output (`BB 08 01`). Therefore, this capture does not verify physical transfer with off-loaded output. Also appear B9 in 1 mode with 2.400 count (100 μs), and EA with ACK in 414124/414127. frames ACK EA determines that the command has been accepted and does not determine persistence or recorded content. Screenshots show eight tracks, a grid of 0° to 720° and the two angular cursors. As CH1 was connected to the calibration signal in the reported configuration, the analog trace was not used as measurement of the digital output.

### Download Latency in Catch USB

The following times were calculated with `frame.time_relative` of TShark, in the OUT/IN pairs of the previous table. These intervals are observed by the USBPcap between the submission of the command and the completion of the reading of the ACK.

| Positions | B7 OUT → last B8 ACK | B8 final OUT → ACK |
| ---: | ---: | ---: |
| 40, first Download | 158,101 ms | 156,704 ms |
| 40, segundo Download | 148,831 ms | 147,404 ms |
| 300 | 159,487 ms | 156,832 ms |

In the pattern of 300 positions, the four ACKs B8 intermediates took 0,255–0.347 ms each. The last OUT (416072) was completed USB after 0.143 ms (416073). The host submitted the reading of the ACK 0.018 ms later (416074), and it was pending by 156,671 ms until completion (416075). The final wait concentrates more than 98% of the time of the three Downloads. This locates the delay in completing the read transaction observed by the USB stack. The capture alone does not separate internal processing from the instrument, delay of the USB controller and delay of completion in the driver, nor does it identify the memory medium.

### Acquisition with the output enabled in protocol

In the same PCAP, ACK of `BB 08 01` in 411403 (117,150363 s) precedes the Download of 300 positions. The next output state command is `BB 08 00` in 429680, confirmed in 429683 (131,529700 s). The window observed between ACKs lasts 14,379337 s. Among them, the last B8 is confirmed in 416075 and the application sends `A4 01` in 416088, 1,422 ms later, with ACK in 416091. Poll `A5 5A` returns `A5 01` in 416099 and `A5 02` in 416107. Filtering from 416076 to 429675, there are 340 responses `A5 02` in the 1 bus, 2 device, `0x81` endpoint.

This demonstrates that the instrument continued to respond to the beginning and acquisition queries with the output configured as active in B9 mode of 100 μs. In this passage there are no IN loads of 64 samples bytes or more in the filtered address. The electric match with the pattern, the traffic-free repetition USB and the simultaneity with sample reading still require measurement with an identified digital output.

### Timer change without Download in the capture

In the 1 bus, 2 device, Scope configured 50 μs in `B9 01 B0 04 00 00` (102024/102027), selected the 0 slot and enabled eight outputs with `BB 08 01` (102032/102035). In 130866 sent `B9 01 60 09 00 00`, changing the 1.200 count to 2.400 (100 μs in the application formula). ACK arrived at 130869, 0.552 ms after OUT. Between the enable and start of Download on 204812, this change appears without associated B7, BB, BF or B8 transactions. The first B7 of the following download occurs 18,134 s after the change.

The capture confirms in 1 mode that the instrument accepts to change the timing with the output configured as active, without turning it off in the protocol and without retransmitting the table. The observation in USB does not yet determine the moment when the change appears in the pins or whether the firmware preserves the phase.

### Identification of the instrument in the generator capture

The USB descriptor of the 8 frame identifies `0783:5725` with `bcdDevice = 0x0200`. In the same bus and address of the Downloads, the 1849 frame sends `E9`, and the 1852 frame returns `01 09`. By exporting `dsoGetARMVersion` (`HTNTLVDll.dll:0x10003CE0`), these bytes identify the firmware ARM 1.9. Thus, the acceptance of 300 positions and the time of the ACK final recorded above apply to this observed combination. The descriptor USB does not by itself identify the review of the board. The comparison between revisions remains pending.

Of the 21 local catches of the independent reference `hantek-1008c/evidence/windows-usbpcap`, two contain together three responses of two bytes soon after E9 on the same bus and address. All return `01 09`. In the capture `20260829_Hantek1008_Startup_Filtered_Dev15.pcapng.gz`, the descriptor in the table 2 brings `bcdDevice = 0x0200`, and E9 and its response are in the tables 1763 and 1766. Thus, independent catches with available identification show the same version ARM and do not allow delimiting capacity differences between revisions.

### Export framework A1

In `HTNTLVDll.dll:0x100035C0`, the original `N` count enters the header as `N−1` in little-endian with the 15 bit on. DLL roundes the data area to a multiple of 64 **words**, filling in additional words from the last input value. Each word keeps 12 bits of value, receives the 12 bit as calculated by the DLL phase and receives the 13 bit until the penultimate original value, including. The transmission divides the area into 64 blocks**bytes**, equivalent to 32 words per block, without B8 index. At the end it sends another A1 with the 15 bit clean.

The header and each block are followed by reading a byte. The routine tests the return of the read helper to the blocks, without comparing the content with the A1 opcode. After the final A1, closes the handle without reading a response in that stream. For example, 63 original words give `A1 3E 80` and `A1 3E 00` headers, with two blocks of 64 bytes between them. This is a static preview. Download the 63 editor positions uses `BF 3F 00` and two indexed B8 blocks with distinct layout and confirmation.

### Download 1.440 confirmed positions

In `scope-generator-1440-output-state-unknown.pcapng.gz` (SHA-256 `33b8519dec8137c24bc2122c35570945307f00cc17275205adada6710505aa27` PCAPNG uncompressed), the 1 bus and 2 device confirmed `BF A0 05` in 131697/131700. frames The 24 B8 blocks received ACK. The last one, with 14 useful positions and 48 bytes of zero fill, was sent in the 131793 frame and confirmed in 131796. The SHA-256 of useful bytes matches the synthetic pattern of 1.440 positions. The capture demonstrates acceptance of at least 1.440 positions by the USB protocol. The initial output state remains undetermined in PCAP, as there is no BB registered for the device. Reading back is still needed to prove the content accessible after transfer.

### Download 1.440 positions with output off

Em `scope-generator-1440-output-off.pcapng.gz` (SHA-256 `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b`), the Hantek on the bus 1, address 2, confirma `BB 08 00` in the tables 33/36 e `BF A0 05` in the tables 30013/30016. Os 24 blocks B8 receberam ACK, including the last 30109/30112. There's no BB driving or requesting BA for this device in capture. Useful bytes match the synthetic pattern of 1.440 positions. E9 retorna `01 09` in the table 1800, identificando firmware ARM 1.9. O PCAPNG hashs of the captures are from the uncompressed content.

## 11. Summary of conclusions and responses to the G08 criteria

This analysis consolidates the formal responses required by the task **G08**:

### 11.1. How much fits the confirmed pattern
- **Editor and application limit:** 1 to 1.440 positions. The host application allocates `0xB40` (2.880) bytes to `CHard+0x1712E` up to 1.440 16 words bits (each word stores the 8 bits mask D0....D7 in the lower and zero byte in the upper byte).
- **USB protocol limit:**The `0xBF` framework accepts little-endian 16 bits count.`0xB8` blocks carry 62 useful positions per block (with an opcode header and sequential index of 1 to 24).The 1.440 pattern positions consumes exactly 24 blocks `0xB8` ($23 \times 62 + 14 = 1.440$ useful positions with 48 bytes zed out of padding in the last package of 64 bytes).
- **Physical Evidence USB:** Captures with firmware ARM 1.9 have proven successful transfers with full ACK to 40, 300 and 1.440 positions, both with previously enabled output and disabled output (`BB 08 00`).
- **Physical memory:** Teardown identifies a STM32F103C8T6 and a HC244 in the observed review. The allocation of the table by firmware remains unknown.

### 11.2. How long do you play and watch model
- **Standard duration:** $T_{\text{pattern}} = N \times t_{\text{pos}}}$, onde $N \in [1, 1440]$ e $t_{text{pos}}$ is step timing in microseconds.
- **Timer track $t_{\text{pos}}$:** de $1\,\mu\text{s}$ a $30.000.000\,\mu\text{s}$ (30 seconds per step).
- ** Hardware timer arithmetic (`0xB9`):**
  - **Modo normal ($t_{\text{pos}} \ge 20\,\mu\text{s}$):** Flag `1`, contagem de ticks de timer $T = \text{trunc}(24 \times t_{\text{pos}})$. Cada incremento de 1 tick corresponde a $\approx 41,67\,\text{ns}$ ($1 / 24\,\text{MHz}$).
  - **Fast mode ($t_{\text{pos}}} < 20\,\mu\text{s}$):** Flag `2`, contagem de ticks $T = \max(0, \text{trunc}(12 \times t_{\text{pos}}})$, with keyage delay corrections:
    - 3 active tracks: correction = $14,68$
    - 5 active tracks: correction = $22,00$
    - 8 active tracks: correction = $32,98$
- **Automotive model (720° / 4 cycle 2 laps):**
  $$t_{\text{pos}} = \min(30.000.000, 120.000.000 / (N \times \text{RPM}))$$
  $$\text{RPM} = \frac{60.000.000}{N \times t_{\text{pos}} \times 0,5}$$
- **Result frequency:**The full cycle frequency is $f_{\text{pattern}}} = 10^6 / (N \times t_{\text{pos}}}\,\text{Hz}$. A frequência de emissão de passos é $f_{\text{step}}} = 10^6 / t_{\text{pos}}\,\text{Hz}$.

### 11.3. How to Repeat and Stream Autonomy
- **Repetition:** BF/B8 loads the table and BB requests activation. Electric repetition, non-referral autonomy and internal mechanism remain pending proof.
- **Competition with acquisition:** Catches show acquisition commands during the generator session. Electric coexistence remains pending.
- **Persistence (EA):** The original calls EA in the speed saving operation. Persistence after power cycle remains unknown.
- **Readback (BA):** The original's read path uses blocks up to 64 bytes, counting in the first two bytes of the initial response.

### 11.4. Questions remaining for bench check (G31)
- subida/descida instrumental time measurement (rise/fall time), propagation delay and skew between D0..D7 tracks under different electrical loads.
- STM32 internal timer electric Jitter in 1 and 2 modes.
- Retention of the pattern after disconnecting the power supply, in separate authorised test.

The original files teste3.squ (SHA-256 884fabff438d1b914d1199ccfa4a32c5d1345389f4c2a954aec0b041d4d403c2) and teste4.squ (0a4a6c042a9e5a550e5e81b87b346b548c2cfc11cd5a8a7999c73d6841088db9) also have 2,926 bytes and eight initial levels zeroed. The LibreScope now preserves the eight values of the 0x1E offset on the import and recording SQU. Synthetic regression checks non-zero words, little-endian order and preservation in the model. The content sent in the protocol remains determined by the active positions. The electrical effect of the initial levels has not been verified.

In the f11ac88 review, the production path DigitalPatternModel::load_squ_file and save_squ_file rewrote the three original samples byte a byte in WSL2. hantek_save_generator_screen.squ has 40 positions and step of 50 μs. teste3.squ has 100 positions and teste4.squ has 300, both with 100 μs step. The SHA-256 of the copies coincided with the originals. Probe local em .work/test-real-squ-roundtrip.cpp.

In the b21f150 review, Windows x64 MinGW 13.1 / Qt 6.7 passed legacy format tests, digital pattern, generator backend and session document. The probe with atomic recording rerecorded the three original SQU with identical SHA-256 on Windows as well. The backend test uses simulation and transport mock; the electrical validation remains pending.

### Physical reading of 1.440 standard positions

In WSL2 via USB/IP, a probe connected to the LibreScope backend opened Hantek in two sessions and called only the generator's standard reading, which selects the 0 slot with B7 and reads via BA. The probe did not send BF, B8, B9, BB or EA. The two readings returned the same 1,440 bytes, SHA-256 3c59f83eb9869e5bfba876cf75d707272521983dbb2b718712c774d3b88892f1. The entire sequence corresponded to the formula of synthetic standard of 1.440 positions published above, including all package borders. The test confirms the accessible content of the device at that time. The temporal origin of this content and persistence after shutdown were not measured. Sonda e dumps em /var/tmp/librescope-generator-ba-J5qsyZ.

The libusb instrumentation in the same Handek showed 22 passive readings expiring, with accumulated 11,097, and 23 commands BA. After reusing the requested mode for the rest of the reading, the same 23 commands BA returned the identical 1,440 bytes with a single passive wait for 505 ms. The backend still tries to accept spontaneous continuations when starting each readback. TestGeneratorBackend passed the WSL2. Traces in /var/tmp/librescope-generator-ba-J5qsyZ.

In the WSL2 with the updated daemon, two requests generator_readback by the local socket returned 1.440 positions on 782 and 554 ms. The two responses coincided with the synthetic pattern formula and the direct probe hash. The first request includes opening the USB device. The client sent only configure to select the USB and generator_readback backend. Answers and log on /var/tmp/librescope-generator-service-thLXAU. The test validates the IPC used by GUI, without visual interaction.

The Qt --exercise-service-generator-readback smoke opened the generator panel in Service mode and enabled Reading to the editor in the WSL2 offscreen with physical Hantek. The interface received device_reported status and the editor presented the 1.440 positions of the known pattern, bit-by-bit checked on the eight tracks. The test didn't trigger the exit. Daemon log on /var/tmp/librescope-generator-qt-DLpDVj.

In a new physical session in WSL2, the probe checked the existing 1.440 positions pattern, confirmed the shutdown of the output and sent the exact same table with 100 μs step. The backend confirmed ACKs BF, 24 B8 and B9 commands. The later BA read coincided byte to byte with the previous one. The trace records a single BB, shutdown, and no EA. The previous step is not reported by BA. Source and trace in /var/tmp/librescope-generator-upload-WtTaWe.

With the same physical pattern and the output off, the probe changed the step from 100 to 125 μs, repeated 125 μs and restored 100 μs. Each change sent a single B9 of six bytes and received ACK B9 of a byte, without BF/B8. The repetition did not send generator commands; there was only one F3 maintenance in the marked interval. The final BA reading confirmed the 1,440 bytes. The test checks traffic and ACKs, with electrical period and phase still pending. /var/tmp/librescope-generator-b9-1egYob. dash
