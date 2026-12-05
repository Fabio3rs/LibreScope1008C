# Specification of Legacy File Formats and Settings

**Status:** Partial evidence of interoperability (G06 and C13)

**Engineered Targets:** `Hantek1008C/Scope.exe` v1.0.14, `Hantek1008C/MeasDll.dll`, original data files (`Default.set`, `Auto/wfm/*.amr`, `*.squ`)\
**Parity modules:**`hantek::storage::SquFormat`, `hantek::storage::RfcFormat`, `hantek::core::AmrParser`, `hantek::core::AmrWriter`, `hantek::storage::LegacyTsvExporter`.

---

## 1. Owner Format Overview

The original Hantek 1008C ecosystem uses five proprietary binary extensions and a set of disguised textual exports:

| Extension | Main Function | Typical Size | Magic Signature | Module LibreScope |
| :--- | :--- | :--- | :--- | :--- |
| `.amr` | Automotive reference waveforms (87 presets in `Auto/wfm/`) | Variable ($26 + 16C + 4CP$) | `HTK-DSO-AM` / `HTK-NEW-AM` | `hantek::core::AmrParser` |
| `.squ` | Programmable logic signal generator (8 tracks D0..D7) | Exatos 2,926 bytes | `HTK-DSO\0` (16B UTF-16LE) | `hantek::storage::SquFormat` |
| `.rfc` | Reference waveforms for oscilloscope overlap | $8 + 2P$ bytes | No magic string (header 8B) | `hantek::storage::RfcFormat` |
| `.set` | Original application settings (`Default.set`) | 3,074 bytes in the sample described | `HTK-DSO\0` (16B UTF-16LE) | Partial import of vertical adjustments for JSON session via CLI and in GUI Synthetic mode. |
| `.dfr`/`.drc` | Basename and Recorder Date segments | Segment variable | Record and replay DRC checked in Demo, including the DFR base name | Headless export to CSV and segment inspection in Qt Quick. |
| `.csv`/`.txt`| Export of tabular data and sampling metadata | Texto ASCII/UTF-8 | Tags `#CHANNEL:`, `#CLOCK=` | `hantek::storage::LegacyTsvExporter` |
| `.xls`/`.doc`| Direct export to Excel/Word (pure tabulated text TSV) | Texto ASCII/UTF-8 | Tags `#CHANNEL:`, `#CLOCK=` | `hantek::storage::LegacyTsvExporter` |

---

## 2. SQU Format (Signal Generator Sequencer)

Identified in Routines `FUN_004589d0` e `FUN_00458bf0` de `Scope.exe`. The file has **always exactly 2,926 bytes**, divided into 46 bytes of header and 2,880 bytes of point table.

### Header 2.1 Layout (46 bytes)

| Offset (Hex) | Offset (Dec) | Tamanho | Tipo (Little-Endian) | Field / Description |
| :--- | :--- | :--- | :--- | :--- |
| `0x0000` | 0 | 16 bytes | `wchar_t[8]` (UTF-16LE) | Magic: `48 00 54 00 4B 00 2D 00 44 00 53 00 4F 00 00 00` (`L"HTK-DSO\0"`) |
| `0x0010` | 16 | 8 bytes | `double` (IEEE-754 float64)| `speed_us`: Período/duração of each step in microseconds (e.g. 50.0, 100.0) |
| `0x0018` | 24 | 2 bytes | `uint16_t` | `num_tracks`: Number of active digital tracks (always 8 for D0..D7) |
| `0x001A` | 26 | 4 bytes | `uint32_t` | `num_points`: Number of subsequent active points ($1 \le N \le 1440$) |
| `0x001E` | 30 | 16 bytes | `uint8_t[16]` | `reserved`: Zero Bytes reserved for alignment |

### Sample Block 2.2 Layout (2.880 bytes)

Starting at the `0x002E` offset (46 bytes), there are exactly 1.440 16 bit words (`uint16_t` little-endian), totaling $1440 \times 2 = 2880$ bytes:
- Each word corresponds to a step in time.
- O bit $k$ ($0 \le k \le 7$) no byte menos significativo representa o nível lógico da trilha $D_k$ ($0 = \text{Baixo/0V}$, $1 = \text{Alto/5V}$):
  $$\text{Bit } 0 = D_0, \quad \text{Bit } 1 = D_1, \quad \dots, \quad \text{Bit } 7 = D_7$$
- The most significant byte of the word remains zero.

---

## 3. RFC format (Oscilloscope Reference Curves)

Decompiled in `Scope.exe` in `0x004619c0` (opening), `0x004626d0` (data reading) and `0x00442e80` (data recording).

### Header 3.1 Layout (8 bytes)

| Offset | Tamanho | Tipo (Little-Endian) | Field / Description |
| :--- | :--- | :--- | :--- |
| `0x00` | 4 bytes | `uint32_t` | `num_points`: Quantity of recorded samples (typical: 512, 4000) |
| `0x04` | 2 bytes | `uint16_t` | `volt_div`: Voltage base code ($V/\text{div}$) at capture time |
| `0x06` | 2 bytes | `uint16_t` | `zero_pos`: Baseline zero position ADC (zero offset) |

### 3.2 Data Layout ($N \times 2$ bytes)

Immediately after the `0x08` offset:
- `num_points` integer array signaled 16 bits (`int16_t` little-endian).
- Each value represents the ADC count of the captured sample.
- In the case of inverted channel, the values are stored denied (`-sample`), as routine `0x00442f58`.
- Total file size formula:
  $$\text{Tamanho}_{\text{RFC}} = 8 + (2 \times \text{num\_points}) \text{ bytes}$$

---

## 4. AMR format (Automotive Waveforms)

Documented in `docs/reverse-engineering/waveform-formats.md` and verified against 87 files from `Auto/wfm/*.amr`:
1. **Header (26 bytes):**
   - Magic: 20 bytes UTF-16LE `L"HTK-DSO-AM"` (simple precision format) or `L"HTK-NEW-AM"` (raw count format).
   - `num_channels`: 2 bytes (`uint16_t`).
   - `num_points`: 4 bytes (`uint32_t`).
2. **Escalas ($16 \times C$ bytes):**
   - Par `double` ($V_{\max}, V_{\min}$) for each channel.
3. **Samples:**
   - Float32 in Volts (`HTK-DSO-AM`) or int16 ADC (`HTK-NEW-AM`) per contiguous channel.

---

## 5. Formato SET (`Default.set`)

The local and installed copies of `Default.set` have **3,074 bytes** and the first 36 bytes coincide. Hashes are distinct and are registered in [inventory](binary-inventory.md). The first difference in content is in `0x66`. In all, 1,437 bytes differ.
- **0x00..0x0F (16 bytes):**Magic signature UTF-16LE `L"HTK-DSO\0"`.
- **0x10..0x23 (20 bytes):**The sequence contains `00 00 02 00`, followed by three words of 32 bits in little endian compatible with `192.168.1.20`, `255.255.255.0` and `192.168.1.1`, and `50 C3 03 00`. The word 16 bits `0xC350` is compatible with the 50.000 port. The function of the other bytes depends on the reading routine.
- **0x24..0xC01 (3,038 bytes):** The content varies between the two samples. In the stretch from `0xB4`, several alternate bytes change together.

The Ghidra showed two paths to the same name in the PE32 `Scope.exe` inventory based on `0x00400000`. The literal UTF-16 path is in VA `0x0048BF90` and the signature in `0x00491E84`.

- The short reader in `0x004597D0` (RVA `0x597D0`) gives seven UTF-16 units and reads only until `0x21`, including. The writer in `0x0045A0C0` uses the same width sequence. The `0x12`, `0x14`, `0x18`, `0x1C` and `0x20` fields correspond in this order to the `+0x264`, `+0x268`, `+0x270`, `+0x274` and `+0x26C` offsets in the object of that reader.
- The opening path in `0x0046C200` calls `0x00461BB0`, which confers the signature and calls `0x00462790` and, by this function, `0x0043F5E0`. The complete reader consumes the same widths up to `0x21`, reads a word in `0x22` to the `+0x115F8` field, and starts reading conditional records from `0x24`. The word of `0x22` is worth 3 in both samples and appears as a fallback channel index in the reader. The writing path calls `0x004641A0` → `0x00464520` → `0x00442FC0`.

The chaining and the above widths have been checked statically. Matching the acquisition fields and the rest of the file still requires recordings with one change at a time in the original.

### Eight channel logs

In `0x00442FC0`, the writer goes through eight indexes. For each, he writes a DWORD from `this + 0x17EEC + índice * 0xA0`. When the DWORD is zero, the record ends after four bytes. When it is different from zero, follow 26 bytes, with the sequence of widths below. The `0x0043F5E0` player calls `0x004417E0` with DWORD and the index and only reads the rest when the DWORD is non-zero.

| Offset no registro | Width in bytes | Field of origin in the writer, without stride |
|---:|---:|---:|
| `0x00` | 4 | `+0x17EEC` |
| `0x04` | 2 | `+0x17EF0` |
| `0x06` | 2 | `+0x17EF2` |
| `0x08` | 2 | `+0x17EF4` |
| `0x0A` | 4 | `+0x17EFC` |
| `0x0E` | 4 | `+0x17F00` |
| `0x12` | 2 | `+0x17EF6` |
| `0x14` | 2 | `+0x17EF8` |
| `0x16` | 4 | `+0x17F04` |
| `0x1A` | 4 | `+0x17F08` |

The two copies of `Default.set` contain the same first record of 30 bytes in `0x24`, followed by seven records of four bytes with DWORD zero. This sequence ends in `0x5E`, where the writer issues a word of `+0x183E0` and a DWORD of `+0x117F4`. The table identifies the observed serialization. The values shown in the interface still need differential validation.

The `+0x17EF0` field passes the `0x00441A90` setter, which accepts 0–8 indexes and consults the vertical scale table in `this + 0x11600 + índice * 8`. The `+0x17EF4` field feeds `0x00438920`, which maps, for example, 0 to 1× and 1 to 10× tip. These uses support the interpretation of the indices. The inspection still shows the raw fields.

Execute `python tools/reverse_engineering/inspect_scope_set.py arquivo.set` to inspect this section in JSON. The two copies produced the same result, with reference 3, first record with flag 1, `[8, 0, 0, 0, 1, 2923, 2923, 65535, 65535]` fields and end of section in 94. The inspector rejected all 94 cuts before the end of the section. The later content remains out of inspection.

In Scope.exe with version title 1.0.30, the File menu displays Load Setup (ID `0x8056`) and Save Setup (`0x8057`). Copies that alone change the scale index of the first channel in `0x28` (8 to 6) and the tip index in `0x2C` (0 to 1) have been prepared. In Demo mode, on the private desktop, the attempts to boot and select by dialog did not reach the reading breakpoints `Scope+0x61BB0`, `Scope+0x3F5E0`, `Scope+0x3F72D` and `Scope+0x3F7DA`. The local `set-run-*.log` and `set-explicit-*.log` logs are in `.work/generator-evidence/scope-csv-index-probe`. This execution identifies the entry point of the menu, without confirming that the selected file has reached the reader. The differential validation is still open.

The MFC message map starts to record these two commands in VA `0x0048AA78` (offset PE `0x89E78`). The first entry associates `WM_COMMAND (0x111)` and ID `0x8056` to VA `0x0040A600`. The next entry, 24 bytes below, associates `0x8057` to `0x0040A720`. Reading only calls `0x00461BB0` if the “Load Setup File...” dialog returns `IDOK (1)`, tested on `0x0040A683`. The recording takes the dialogue path and calls `0x004641A0`. In the additional Demo attempt, CDB listed the manipulator and return test points as enabled after the address resolution by the loaded module, but none of them registered execution. Log local `set-menu-hw-baseline.log`.

The repetition fixed two automation problems. Handles were explicitly compared with `IntPtr.Zero`, and files were placed in the current directory of the dialog. The inspection on `Scope+0x61CF1` showed that the dialogue solved the name in that directory. In the first attempt with the file in another location, `CFile::Open` returned zero.

With the three fixtures in the correct directory, the dialog returned 1, `CFile::Open` returned 1, and the debugger confirmed the UTF-16 signature. In `Scope+0x3F72D`, before the call to setter, the first word in the stack was 8, 6 and 8. In `Scope+0x3F7DA`, before writing CX in the cutting field, the words were 0, 0 and 1, with EBX=0 for CH1. Each variant changed only one byte of the original fixture.

| Fixture | Byte alterado | SHA-256 |
|---|---:|---|
| Controle | — | `0e3ddba59905f10a1a5b39a317592322120d11be94dc50180f8eb72303e7c5c7` |
| Escala | `0x28` | `a0f37638e0559bd0e03edbf31e11a44146cf564a9f3006ec7b122ed07b715555` |
| Ponta | `0x2C` | `31176afc025687ef7bfc767d01ad4821d10c003cea8e151f8359b9754ad4e4c9` |

The `set-differential-{baseline,scale,probe}.log` logs confirm the transfer of the indexes by the Demo reader. The rendered scale and hardware application still need verification.

In new execution at the same point, CDB read the nine doubles of `ECX+0x11600`, used by `0x00441A90`: 10, 20, 50, 100, 200, 500, 1.000, 2.000, and 5.000. Log `set-tables-baseline.log`. The inspector identifies `vertical_scale_index` and `probe_index` in each record with a non-zero flag, and keeps the raw values. He does not apply the display scale nor changes the configuration of the device.

In the round-trip in Demo, each of the three fixtures was opened by Load Setup and saved in a new name by Save Setup. The three output files had 3,074 bytes and were identical to the respective entries in all bytes, including the index pairs `(8,0)`, `(6,0)` and `(8,1)`. The table of SHA-256 above also applies to these outputs. The modern “Save Setups As...” dialog exposed the name field with ID 1001 and confirmed the recording by the 1 button. Local Logs `set-save-{baseline,scale,probe}.log`, run by the local script `run-set-roundtrip.ps1` in the probe directory. The test covers the three files in Demo.

To edit a copy of an existing SET, run `python tools/reverse_engineering/inspect_scope_set.py entrada.set --channel 1 --vertical-scale-index 6 --output saida.set`. It is possible to inform `--probe-index` together or separately. The tool requires a channel that already has the fields in the file, saves them exclusively and copies the other bytes. Validation covers the channel section and the presence of the beginning of the next section. Files generated with CH1 changes coincided byte to byte with the two variants verified in Scope.exe. Existing destination rejection, channel without fields, tip index outside the track and absence of the next section was also verified. The flow operates over a SET reference and does not apply settings in LibreScope.

A two-channel fixture was built by replacing the four bytes of CH2 in `0x42` with the 30 bytes of the CH1 record and preserving the later bytes. The Scope.exe in Demo reached the setter of scale and the cutting edge writing for both records. In `Scope+0x3F7DA`, EBX was 0 and 1, respectively. Load Setup followed by Save Setup preserved 3,100 bytes, SHA-256 `c559d6b207cde6b0f96633e1591f9e6a4973339d2b902ab4c58adf895719b6a5`. The inspector found CH3 in `0x60` and end of section in `0x78`. Change the tip of CH2 in this fixture for the tool has only changed the byte in `0x4A`. Local log `set-save-two-channel.log` and `set-{roundtrip,saved}-two-channel-*.set` files. The duplication served to validate the layout and does not determine which parameters of CH1 are suitable for CH2 on a bench.

In the Scope.exe 1.0.30 Vertical Setup dialog in Demo, the channel selector (1008 control) opened in CH1 after adjusting the reference in `0x22` to zero in all three fixtures. Pairs of `(8,0)`, `(6,0)` and `(8,1)` indexes produced `5.00V / x1`, `1.00V / x1` and `50.0V / x10` in the 1076 and 1154 controls. The inspector divides the `+0x11600` table by 1.000 to express the nominal entry scale in V/div, and multiplies by the decoded factor by the `0x00438920` table to inform the scale displayed. The calculation coincided with the three interface readings. This result describes the display of the scale, without electrical measurement. Probe local `run-set-vertical.ps1`.

With the 8 scale index (5 V/div in the input), the same Demo test checked all the cutting-edge indices in SET. The 1076 and 1154 controls returned:

| Contents | Ponta | Escala exibida |
| --- | --- | --- |
| 0 | x1 | 5.00V |
| 1 | x10 | 50.0V |
| 2 | x100 | 500V |
| 3 | x1000 | 5.00kV |
| 4 | x10000 | 50.0kV |
| 5 | 20:1 | 100V |
| 6 | CC65(1mV/10mA) | 50.0A |
| 7 | CC65(1mV/100mA) | 500A |
| 8 | CC650(1mV/100mA) | 500A |
| 9 | CC650(1mV/1A) | 5.00kA |
| 10 | CC1100(100A) | 500A |
| 11 | CC1100(1100A) | 5.00kA |

The inspector's JSON keeps `input_volts_per_division` for entry and informs `display_amps_per_division` for 6–11 indexes. For 0–5 indices, it reports `display_volts_per_division`. The values represent the nominal scales observed in the interface.

The `read_scope_set_channels()` headless reader in `hantek_core` consumes prefix and eight channel records. It preserves raw indexes, returns nominal input scale and tip metadata when the index is known and leaves the rest of the file in the stream.

The WORD coupling is in `+0x06` in the channel record (`+0x17EF2` in the Scope object, `0x2A` in the first record). In Demo, keeping the other bytes equal and the channel reference in CH1, the 0, 1 and 2 displayed DC, AC and GND in ComboBox 1078 in the Vertical Setup dialogue. Local logs are `set-save-field-control.log`, `set-save-field-2a.log` and `set-save-field-2a-2.log`. The Python inspector and the C++ reader preserve the index and decode these three values. The scale and tip import still leaves the coupling out of the application to the session. The Demo trial checks the display, without confirming the electric behavior of the Hantek.

DWORD in `+0x0A` (`+0x17EFC`, CH1 in `0x2E`) controls **BW Limit**. In Demo, the 0 change → 1 marked the 1030 button. DWORD in `+0x0E` (`+0x17F00`, CH1 in `0x32`) controls **Invert**. The 1 → 0 unscrew the 1150 button. In both cases, `BM_GETCHECK` confirmed the status and the ON/OFF 1075 button remained marked. `set-save-check-{control,2e,32}.log` loading logs and local script `run-set-checks.ps1`. Band limit is available as metadata. The inversion is applied to the channel configuration and session calibration profile.

The initial DWORD of the record also corresponds to the ON/OFF state of the channel in the Vertical Scope Setup dialog. With selected CH1, 1 and 2 markers displayed ON and preserved the 5 scale V/div. Replace the full CH1 registry with a DWORD zero, as in the seven empty records of the original file, displayed OFF and 1 V/div. The test used `BM_GETCHECK` on the 1075 button in Demo, with the rest of the preserved file. The inspector informs `enabled` for this state and the C++ reading represents it by the presence of the record. Synth mode import restores channel selection by eight markers and keeps the remaining channel settings without active logging. Logs locais `set-save-marker-{control,zero,two}.log`.

In `ac15c446`, the local probe `.work/set-import-activation-audit.cpp` was connected to `hantek_core` Release in WSL2. The JSON of the imported session coincided with the Python inspector in the selection of the eight channels and in the scale and inversion of the active channels in 17 Scope Demo (16 hashes distinct). The set includes the 12 cutting-edge options and a two-channel active file, SHA-256 `c559d6b207cde6b0f96633e1591f9e6a4973339d2b902ab4c58adf895719b6a5`. The dialog tells when SET contains a different coupling from DC or bandwidth limit that are left unapplied.

To import the vertical settings verified in an existing session, run `hantek_cli --import-set-vertical entrada.set sessao.json > nova-sessao.json` into a shell with redirection UTF-8, using a different destination from the source session. CLI writes the session in stdout and the diagnoses in stderr. Import applies the display scale and the tip profile to the channels present. The non-catalogue profiling tips are represented as custom, with observed unit and factor. The tip switch clears the tara, vertical displacement and shooting level if the channel is the trigger source. The session's ADC coefficients are preserved. Unknown indices interrupt the entire import. The operation only covers the verified vertical fields.


---

## 6. Export Formats (TXT, CSV, XLS, DOC)

The decompiled routine in `0x004630f0` and `0x00462b90` proves that **XLS and DOC are text files ASCII/UTF-8 with tab separation (TSV)**, without any binary structure OLE or XML:

### 6.1 Metadata and Sample Format by Channel

```text
#CHANNEL:CH1
#CLOCK=0.000001000
#SIZE=4000
#PROBE=1
#VOLTDIV=1.0000
#UNITS:V

0.0000
0.0520
0.1040
...
```

### 6.2 Formato Multicanal Tabular (CSV / TSV)

- For **CSV**: Comma separator `,`.
- For **TXT / XLS / DOC**: tab tab separator `\t\t`.
- Header line: `CH1\tCH2\tCH3\tCH4\tCH5\tCH6\tCH7\tCH8`.
- Samples formatted with 4 decimal places: `%.4f`.

---

## 7. Gravador DRC e DFR

The x86 `Scope.exe` 1.0.30 (SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9`) executable has two file selectors. The `0x00420B90` routine uses the `*.dfr` filter and the `0x0045D9C0` routine uses `*.drc`. The Record button, `0x80EA` command, points to `0x0040B400` in the MFC table (offset PE `0x8AD48`). The handler alternates the display of the recorder controls by `0x0045F9B0`. The `0x803C` command (offset PE `0x89F34`) calls `0x0040D850`, which builds the `0x00420970` Recorder dialog (resource 214).

In the Data Recorder dialog, the manual entry `legacy-record.dfr` in the 1355 field and the Start 1137 button reached `0x00420D60`, `0x00418520`, `0x00442FC0` and `0x00442E80`. Scope produced only `legacy-record.0.drc` (1,732,956 bytes, 27 frames, SHA-256 `5c8b5f309d15f2a033a6582ff50d25e00ca04bb4d82d3990ba0c17d93098ad69`). When selecting Play Back (1359), the same `legacy-record.dfr` base name, without physical file with this extension, reached the `0x0043F5E0` metadata reader and the `0x0043DC00` data reader. Logs `set-save-dfr-write.log` e `set-save-dfr-replay.log`. This execution demonstrates the use of DFR as the base name of the DRC segments in the flow verified in Demo.

In the private desktop Demo mode, the path was filled in the 1407 control and the recording started by the 1399 button. After confirmation of the recording mode and about three seconds, the Scope produced `demo-record.0.drc`, with 2,309,532 bytes and SHA-256 `270eba7df4dcd3f847a80e5ddd630f592538ba0cfe9b7dda9b461471b4a45452`. CDB reached the segment creation routine in `0x00418520`, called `0x0043BE7B` in the order of the operation `0x4C`. The composition routine of the name `0x00418880` uses the `.drc` extension.

When selecting Play Back (1401) and opening the generated segment, CDB confirmed calls to `0x004407B0` and the `0x0043F5E0` reader. Scope reached the message “Play back stop!”. In `0x00440979`, after the first search, the position was zero. In `0x00440992`, after reading the metadata, it was `0xC9C` (3,228 bytes). In the second recording, the search for the end immediately before the first metadata writing (`0x00440E07`) also returned zero.

The `0x00442FC0` metadata writer emits acquisition fields with widths of 2, 2, 4, 4, 4, 2 and 2 bytes. Channel logs come from `0x14`, with the same object offsets used by SET. The two samples have the eight active markers. The `0xC9C` limit has been confirmed in this profile and depends on the serialized configuration.

The `0x00440A70` routine calls `0x00442E80` for each active channel, in ascending order. The second routine records `uint32_t` with counting, two `uint16_t` from the `+0x17F1A` and `+0x17F18` channel fields, and the indicated amount of samples `int16_t` in little-endian. With active inversion, the writer denies the samples before recording. In the second execution, CDB recorded calls to the 0, 1 and 2 indexes, 4.000 count, and auxiliary words 6 and 17. The eight samples of CH1 read from the buffer at the entry point, `20, 32, 45, 60, 72, 85, 100, 112`, were identical to those of the file after the prefix of eight bytes.

| Sample DRC | Bytes | Records per channel of 4,000 samples (sounds) | Eight-channel frames |
| --- | ---: | ---: | ---: |
| `demo-record.0.drc` | 2.309.532 | 288 | 36 |
| Second recording | 1.476.700 | 184 | 23 |

A scan of both files ran through all 8,008 bytes logs and ended exactly on EOF. The second recording has SHA-256 `3d5c854f75784e8721b8404677fa2e24e5f81518eb8b159e59ad938e7370c15e`. Logs `set-save-recorder-offsets.log` and `set-save-recorder-write.log`.

The words after counting are the vertical scale indices and record time base. The acquisition path copies the scale index of the `+0x17EF0` channel to `+0x17F1A` in `0x00442012`. In `0x00441FCC`, copy the horizontal index from `+0x17F54` to `+0x17F18`. The reader checks the limits of 9 and 41 indices in `0x0043DC84` and `0x0043DCAC`. When selecting 1,000 ms/div in ComboBox 1002 before recording, CDB recorded that the second word went from 17 to 18 and the first remained 6. The `(6, 18)` pair also appears in the file of the third recording. Log local `set-save-recorder-time.log`. The time base is a display adjustment, and the acquisition cadence still requires validation to convert the records into a timeline.

A Demo recording after opening a SET with active CH1 and index scale 4 confirmed the `(4, 21)` pair. The playback cursor returned `0xBE6` (3,046 bytes) after the metadata. The difference of 182 bytes compared to eight channel recordings is equal to the seven reduced records from 30 to 4 bytes. The scan found 125 CH1 frames and closed at the end of the 1,004,046 bytes file, SHA-256 `acd9e8575775a95c7ce05809d111930780a94ec309bfc84a489712aa679c3acc`. Artefato `scale-record.0.drc` e logs `set-save-recorder-scale.log` e `set-save-recorder-scale-offsets.log`. The agreement in these profiles does not yet determine the general size of the metadata.

Local artifacts in `.work/generator-evidence/scope-csv-index-probe`. The initial sample is in `demo-record.0.drc`, with `set-save-recorder.log` and `set-save-recorder-replay.log` logs. The comparison covers the raw signal in Demo. Physical conversion and continuity validation are still open.

Run `python tools/reverse_engineering/inspect_scope_drc.py demo-record.0.drc` to inspect the segment. After the channels, the writer `0x00442FC0` issues the 2 bytes firing mode and a 4 bytes field. The mode is stored in `+0x183E0` by the `0x004424E0` setter, and `0x0043C6E0` uses the value when preparing the trigger configuration. In global 0–2 modes, follow the options (2 bytes for 0 mode, 6 for 1 or 2) and 22 bytes common. In 3 mode, follow 2 bytes selection and eight bytes of channel shooting, each with 2 bytes mode, 2 or 6 bytes options and 14 bytes common. The original `0x0043F5E0` reader runs through the same branches. Then come FFT 4 bytes, 28 bytes additional if FFT is active and 2,934 bytes finals.

The calculated offsets coincided with CDB in the eight-channel and CH1 files. The 1 and 2 modes, the records of the 3 mode and the FFT section were tested with synthetic data based on the reader and writer. The 3 mode has not yet been observed in a Scope recording. For unknown variant diagnostics, please enter an address confirmed with `--waveform-offset`.

The inspector runs the tables in active channel order, refuses incomplete records and informs in JSON the count and the first raw samples per channel, the scale and time base indexes and the SHA-256 of the bytes of each channel. The reading uses lots of up to 64 KiB and keeps the values in the `int16` domain. The first two Demo recordings produced 36 and 23 frames. Three cuts were also rejected in each recording and a fixture was read with CH1 and CH8 active and a record larger than 64 KiB.

To extract the saved values of CH8, use `python tools/reverse_engineering/inspect_scope_drc.py demo-record.0.drc --raw-channel 8 --raw-output ch8.s16le`. The output concatenates the payload `int16` little-endian from the channel logs, without timestamps or frame markers. It is published after validating the records of all channels, in a new destination on a file system with physical link support. In the Demo file, the 288,000 bytes of CH8 coincided with an independent extraction. Existing destination preservation and absence of output in case of truncation or deactivated channel were verified.

In signal export, the Scope calls `0x00442E00` with signed sample, vertical index and tip factor. The routine evaluates `(((raw + 2048) * 3.3 / 4095 - 1.65) * 10 / fator_vertical) * fator_ponta` and rounds the result to Float32. CDB captured eight entries and eight Float32 results in TXT export of CH1 in Demo, 6 scale and 1 tip. The eight entries coincided with the beginning of the second recording DRC. The eight results passed in bit-to-bit comparison with `scope_export_raw_to_physical()` in `scope_csv.hpp`. Log `set-save-voltage-probe.log`. This is the nominal conversion of the Scope exporter. The reader and exporter DRC use this nominal conversion. The electrical validation is still pending.

The C++ `read_scope_drc()` reader in `hantek_core` delivers raw samples in batches of up to 8.192 values, with table index, channel, tip, vertical scale and time base. The visitor can cancel the reading. The reader rejects incomplete records and scale or time base indexes outside the known table. An independent probe in Windows confirmed 36 frames and 144,000 samples per channel in the eight-channel file, and 125 frames and 500,000 samples in the CH1 file.

`librescope_export --drc-csv entrada.drc -o saida.csv` exports a segment with frame, channel, sample index in the table, configuration indices, gross sample and nominal value with unit. CSV preserves the original order and does not assign timestamps. Fate needs to be new. In the event of cancellation, truncation or unit of unknown tip, the exporter discards the temporary. The Windows output of the eight-channel Demo recording had 1.152.000 sample lines, all compared with a DRC independent decoding. SHA-256 `7d6fc4b507378ea49e8b899fc7b4bada131d056ea6ddcdd0ba5b90215262069f`.

The Interval(S) (1402) selector delivers `CBN_SELCHANGE` to the `0x0045F1A0` handler, which stores the index in `+0x1168C`. In the Demo repetition, the control displayed `0.5` before recording. The 2,565,788 bytes segment and 40 frames had the same 3,228 bytes of metadata in the Fastest selected segment. SHA-256 `94257bc4d3504cf9ac462fbd78bb184ee58db1856937df209307df8e1ab37552`. This comparison verifies that the change of the selector did not appear in the metadata of these files. The test, made with different debugger and recording times, does not measure whether the selected interval was respected.

In the replay, `0x004404A0` looks for the position of the frame, calls `0x0043DC00` for each channel enabled and memorizes the next file position in `+0x115B0`. When reaching the EOF, it looks for the next segment. The verified path advances by frames and segments, without reading a time stamp per frame. The observed format supports an axis per frame and sample index. The duration of gaps and temporal continuity between frames cannot be established by these fields.

`IndexedScopeDrc` in `hantek_core` indexes the offsets of an immutable segment. The opening checks the boundaries of each record and skips its payloads without decoding them. The search only decodes the frame requested by the same reader in batches used in export. A probe in Windows read all the frames in reverse order and compared the samples with sequential reading. 36 eight-channel frames and 125 of CH1 matched.

`IndexedScopeDrc::read_display_frame()` delivers a `SampleBatch` with nominal values and cutting edge units of available channels, frame-based sequence and unknown time quality. The caller passes a total sample limit of the frame. The legacy format test checks the converted values, reading in more than one batch, the absence of a valid rate and the rejection of a frame that exceeds that limit.

In Qt Quick, **Open capture** accepts DRC segments. When selecting a `nome.N.drc` file, the application brings together the segments with the same prefix in the folder, orders by the number and opens the first table available. Indexation occurs in the background. The selector uses a global frame index and signals a gap in the resume after a missing or damaged segment. The duration of the gap remains unknown. The view accepts up to 1,048,576 samples per frame, added to the channels.

The **Export capture** button saves the DRC session completes in the background, with the same `--drc-session-csv` format. CSV contains frame and sample indexes, gross and nominal values and gap marks before and after the frame. The operation can be cancelled and requires a new destination.

Opening for inspection keeps the prefix of structurally complete frames when reading a segment fails and resumes in the next numbered segment. The interface tells how many segments have been wrong and indicates a terminal gap when the failure occurred after the last readable frame. Segment export continues to require an integral file. Original files are open only for reading.

`librescope_export --drc-session-csv nome.N.drc -o saida.csv` exports the readable frames of the sequence using the same recovery policy as GUI. The `GapBeforeFrame` and `TerminalGapAfterFrame` columns indicate gap limits on all rows of the corresponding frame. `Frame` is the global frame index, starting at zero. The `--drc-csv` option maintains strict file validation and the previous layout.

The session command also accepts `nome.dfr` as the base name to search for `nome.N.drc` files. If there is a selectable DFR file, the **Open capture** dialog also uses its base name. When Scope generates only the segments, select any DRC file that exists in GUI.

In `75bdaa63`, the three sets recorded by Scope in Demo were exported by DFR base name on Windows x64 and WSL2. Each pair of CSVs coincided byte a byte, including configuration, samples and nominal values. CSVs are in `.work/drc-cross-platform-audit-2620d36e54224414a6b145a74a8086e2`.

| Session | Quadros | SHA-256 of CSV of session |
|---|---:|---|
| `demo-record` | 36 | `c31bcdc4a03284072fb59cec3ec3da5d68daf2ab532d5f802bc1039b8abb38f2` |
| `legacy-record` | 27 | `ffa8308fd31188d86fc6f46aadaf58d1f94b14d218e531de9ab293c45463e78f` |
| `scale-record` | 125 | `54d56c0499fb940d928263b90b8389474d4c57a581ca5c480b6a1b4563aece50` |

The trial confirms the equivalence between platforms for the available Demo files. Validation of other layouts produced with the connected Hantek remains pending.

When exporting the `demo-record` session, an output buffer of 64 KiB reduced the median of 1,027 s to 0.987 s with input into DrvFs and output into ext4. With input and output in ext4, the medians were 0.595 s and 0.568 s. Each comparison used eight alternate pairs after a warm-up pair in WSL2, GCC 13.3 Release, with `a2511280` as base. Times include indexing, formatting and writing, without durable flush or system cache cleaning. All outputs maintained the SHA-256 of the table. The reduction of 3,8–4.6% refers to this file and environment. The functional test of legacy formats has also passed on Windows.

With the 64 KiB buffer in both variants, the replacement of formatting of each field by the `std::to_chars` reduced the median for the `demo-record` session of 0.547 s for 0.131 s. Eight alternate pairs were after one heating, with input and output in ext4, WSL2 GCC 13.3 Release and `86616fbc` as base. The comparison of SHA-256 between the two variants covered the three Demo files in segment and session export. The six pairs coincided.

The differential test in `353d320c` also used synthetic 12 DRCs of a channel, one per cutting edge profile. Each file had nine frames, one by scale, with the 4.096 ADC codes signed and the two ends of Int16. The 442.584 data lines produced the same SHA-256 per file in both variants. `TestLegacyFormats` passed with ASan and UBSan in WSL2.

The DRC index starts to calculate the displacements from the headers and the validated size of each payload. The median opening of 100.000 synthetic frames with eight channels and 32 samples per channel (57,603,228 bytes) dropped from 1,080 s to 0.829 s in ext4 on WSL2 GCC 13.3 Release. Eight pairs were alternated after one heating, with `fb09eee2` as base and without clearing the system cache. Measurement covers indexing, without decoding samples for display. The three CSVs Demo maintained the hashes above and `TestLegacyFormats` passed on Windows and WSL2.

## 8. Implementation and Testing in LibreScope1008C

The SET import covers activation, vertical scale, tip and channel inversion. In Synthetic mode, the session dialogue also accepts SET and applies these settings to the open session, which can then be saved in JSON. The dialog and CLI warn when a request for coupling other than DC or band limit is left unapplied. CLI writes the warnings in stderr and the JSON session in stdout. The DRC integration covers the inspection by frame, the export of sessions on the interface, and the export of sessions or segments headless. For settings and references, use [JSON session document](../architecture/session-persistence-and-migration.md). For continuous recording and replay, use [LSREC](../architecture/capture-durability-and-recovery.md).

The modules were implemented in C++23 with strict semantics of types, `std::expected` for safe error propagation and zero tolerance to memory corruption:
- `include/hantek/storage/squ_format.hpp` (`SquFormat::read`, `SquFormat::write`)
- `include/hantek/storage/rfc_format.hpp` (`RfcFormat::read`, `RfcFormat::write`)
- `include/hantek/storage/legacy_tsv_export.hpp` (`LegacyTsvExporter`)
- Integrated automated tests in `tests/test_legacy_formats.cpp`.

In Scope.exe 1.0.30 (SHA-256 aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9), the x86 disassembly confirms the writing of BW Limit in +0x17EFC in the 0x004414A4 instruction and the writing of the coupling in +0x17EF2 in the 0x004415C0 instruction. Both sets pass the code 2 to the dispatcher 0x0043DA60 (called 0x004414D1 and 0x004415E4). The file read path also writes the fields directly to 0x0043F818 and 0x0043F776, respectively. Imports dsoSetGND and dsoExitGND are in 0x00486280 and 0x0048627C. The call observed in 0x0043B0CD is part of the calibration routine and does not demonstrate GND coupling per channel. You still need to follow the 2 event to the consumer and observe USB traffic to distinguish metadata, host processing, and frontend configuration.

The consumer in 0x004409A1 calls 0x00438850 to get the event and, with code different from zero, calls 0x0043B2A0 in 0x004409CF. The code dispatch 2 is 0x0043B349–0x0043B365 and calls 0x0043C2B0. In the eight-channel loop in 0x0043C2E2–0x0043C357, the record coupling word (+0x06, 0x0043C2EF reading) is copied to +0x117C0 + 2 × channel. DWORD BW Limit is not read in this loop. In the branch USB, the wrapper 0x00439850 calls dsoSetCHNum, dsoSetCHOpen and dsoSetCHVolt respectively in 0x004398A3, 0x004398B8 and 0x004398CF. The dsoSetCHVolt call uses the +0x170D0 vector and does not receive the coupling vector as an argument. The common dispatch can therefore cause normal channel reconfiguration traffic even if the adjustment does not change the frontend. To complete the distinction it is necessary to compare payloads and the electric effect by varying one control at a time.

In the same jail, 0x0043C3D6–0x0043C3E7 copia 108 bytes de +0x11790 for the argument of 0x00439850, including distance coupling words +0x30. Wrapper copies this argument to the stack in 0x00439877- In the business. USB observed, the three calls use the object fields in +0x170E0/+0x170F8, +0x170B0 e +0x170D0, and not the coupling argument. HTNTLVDll.dll (SHA-256 c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117), dsoSetCHVolt em 0x10006160 reads exclusively the vector of informed words and converts the elements into codes 0–3 in the loop 0x100061B0–0x100061EB. Writing nine bytes occurs in 0x100061F4 and the validation of the ACK em 0x10006210. There are no explicit coupling bits or bandwidth in the A2 the conclusion is limited to the path analyzed and does not establish the electrical behavior nor covers other branches of the executable.

The transport condition in Scope.exe 0x0043987F–0x00439901 selects branch USB when the word in +0x115F4 It's worth zero. 1, the call in 0x00439901 pass a copy of the structure of 108 bytes on import 0x00486188, dsoLANSetCHAndTrigger de HTLANDll.dll (SHA-256 06c0deb36544f7e95f1446afd925cdd0995ee20aa0e6d9b9bc706797440f18ba, RVA 0x46E0). Thus, there is an explicit consumer of this structure in the field of LAN, while the branch USB This distinction is evidence of ABI and does not demonstrate that the firmware of a model connected by LAN apply each field. For Hantek 1008C, the physical comparison remains restricted to the branch USB.

Check by bridge GhidrAssistMCP 3.1.0 on the Scope.exe installed, with the same SHA-256 registered above: in 0x0043F5E0, the branch DRC in 3 reads the selection in +0x11802 and runs eight records. Each submode passes through 0x004424E0. The branch 0 reads a word used as an edge; the branch 1 reads a word and a DWORD; the branch 2 reads three words. Common fields include the level word in +0x17F4A and the horizontal base in +0x17F54, both related to the channel record with 0xA0 step in the object. The C++ 2b097821 regression uses mixed sub-modes and checks the position of the first frame with FFT turned on and off. The pseudocode confirms the structure of the original reader; there is still a real file saved in this mode.
