# Streaming Export of Sessions and Regions (G19)

## 1. Overview and Requirements

The task **G19** implements the asynchronous export mechanism by streaming continuous recordings, multi-segmented sessions (`session_manifest.json`) and selected windows and regions for industry standard formats and proprietary legacy formats.

The main requirements of the subsystem are:
1. ** Strictly Delimited Memory Consume ($O(1)$):** Processing blocks with streaming budget (4096 standard samples by iteration), ensuring that the export of multiple gigabyte recordings never bursts the available RAM.
2. **Support to Three Main Formats:**
   - **CSV with comments LibreScope:**Structured descriptive header (`# LibreScope1008C Export`), configurable accuracy, flexible time reference (`RelativeSeconds`, `AbsoluteTimestamp`, `SampleIndex`) and discontinuity column (`Gap`).
   - **Legacy TSV / TXT (Scope.exe):** Strictly compatible with the original Windows application in two modes:
     - *Monocanal (.txt):*`#CHANNEL:CHx`, `#CLOCK=`, `#SIZE=`, `#PROBE=`, `#VOLTDIV=`, `#UNITS:V`.
     - *Multicanal (.tsv):*Cola Header `CH1\tCH2\t...` with tab separated values.
   - **AMR (HTK-DSO-AM):**Hantek proprietary binary format with UTF-16LE header, channel number, sample count, analog scales min/max and contiguous float arrays IEEE-754.
3. **Region Selection and Channel Mask:** Export specific time slices `[start_sample, start_sample + count)` and arbitrary channel filtering via bitmask of 8 bits.
4. **Cooperative Callback and Unambiguous State of Partial Files:** Support periodic progress callback and atomic flags (`std::atomic<bool>`). In case of full escrita/disco cancellation or failure, the partial file is removed immediately (default) or purposely preserved (`keep_partial_on_error == true`), preventing silent corrupted files.
5. **Robust Paths with Spaces and Unicode:** Transparent handling via `std::filesystem::path` on Linux and Windows.
6. ** Command Line Tool (`librescope_export`):** Complete standalone utility with configuration options, visual progress bar and signal handling (SIGINT/SIGTERM).

---

## Publication of destination

The exporter saves it in a temporary destination brother directory and publishes the file without replacing an existing path. This protects the input capture when the path indicated for output is an alias of it, including if a competitor creates the output during export. Publication uses unreplaced drive on Windows and a physical link on the other platforms. In the latter case, the file system needs to offer physical links.

With `keep_partial_on_error`, a partial content can be published under the same exclusivity rules. Export return continues to indicate failure or cancellation.

## Time and channels in multi-block sessions

A relative `file_path` in the manifest is resolved from the JSON folder. When `file_name` identifies a segment in that same folder, this file has priority and allows to move the entire session.

To open the legible snippets of a session with damaged segments, run `librescope_recovery --rebuild-manifest base.lsrec --skip-damaged` and save the output to a new JSON next to the segments. The manifesto lists the deleted segments in `omitted_segments`. If there is a legible segment after the loss, the first sample of it receives the gap mark. If the loss reaches the end, the CSV records `TerminalGapAtSampleIndex`. The original segments are available for individual block recovery.

The CSV uses spans aligned to the recorded blocks. Each span identifies position in the window and block, segment, effective rate, mask and gap start. The `Gap` column marks the first sample after a registered discontinuity, even when it is in the middle of an export batch. The channels present in the region define the columns. An empty cell indicates missing channel in that stretch or sample without finite value.

`RelativeSeconds` starts at zero in the first sample of the selection and sums up the lengths of the samples recorded with the rate of each span, excluding the time lost in the gaps. `AbsoluteTimestamp` combines the recorded host stamp with an estimated shift by the block rate and writes seconds with nine fractional digits. The current LSREC does not encode the clock domain of each stamp. The values can overlap or regress, including by transport delay. `SampleIndex` identifies the logical position in the stored samples. The `StartSampleIndex` and `SelectedSamplesPerChannel` comments identify the start and extension of the selection in any time mode.

When API disables the `Gap` column, each discontinuity generates a `GapBeforeSampleIndex` comment immediately before the first line after the gap. The `TerminalGapAtSampleIndex` comment marks a segment border without resuming in the segment itself. The comments are related to the session start.

TSV and AMR require uniform rate and finite values on the selected channels. A gap at the beginning, inside or at the end of the selection invalidates export in these formats, as well as a missing channel or a sample without finite value. Partial file policy continues to be applied.

The headless exporter accepts `--replay-cache-mib N` to set the block cache budget. The default is 32 MiB and zero disables the cache. The size of the window per batch is controlled by `--chunk`.

## 2. Export Flow Diagram

```mermaid
flowchart TD
    A["Entrada: .lsrec ou session_manifest.json"] --> B["IndexedCaptureReader"]
    B --> C["StreamingExporter::export_to_file()"]
    C --> D{"Formato Escolhido"}
    D -->|CSV| E["export_csv()"]
    D -->|Legacy TSV| F["export_tsv()"]
    D -->|AMR| G["export_amr()"]
    E --> H["Loop de Streaming (Chunks)"]
    F --> H
    G --> H
    H --> I["Leitura por Janela: reader.read_window()"]
    I --> J["Escrita Bounded em Disco (std::ofstream)"]
    J --> K{"Cancelamento / Erro?"}
    K -->|Sim| L["Limpeza: remove arquivo parcial"]
    K -->|Não| M["Progresso: progress_cb()"]
    M -->|Mais Amostras| H
    M -->|Concluído| N["Flush + Close + ExportSummary"]
```

---

## 3. Generated File Format

### 3.1. CSV with comments

Configure the importer to ignore lines started by `#` when reading only tabular data.

The example shows three samples from the 128 position of a simulated two-channel capture.

```csv
# LibreScope1008C Export
# Format: CSV RFC 4180
# InitialSampleRateHz: 200000.000
# StartSampleIndex: 128
# SelectedSamplesPerChannel: 3
# TimeReference: RelativeSeconds (from selection start, excluding gaps)
# Units: Volts
# ActiveChannels: CH1,CH2
Time_s,CH1_V,CH2_V,Gap
0.000000000,0.49927,5.00000,0
0.000005000,0.50312,5.00000,0
0.000010000,0.50697,5.00000,0
```

### 3.2. Scope.exe Legacy TXT (Monocanal)
```txt
#CHANNEL:CH1
#CLOCK=0.000020000
#SIZE=500
#PROBE=1
#VOLTDIV=1.0000
#UNITS:V

0.5000
0.5100
0.5200
```

### 3.3. Scope.exe Legacy TSV (Multicanal)
```tsv
CH1	CH2	CH3
0.5000	1.0000	1.5000
0.5100	1.0200	1.5300
```

---

## 4. Automated Test Coverage

The `tests/test_streaming_export.cpp` (`TestStreamingExport`) suite validates:
1. `test_csv_export_counts_and_values`: Numerical validation and line-by-line header in CSV.
2. `test_single_channel_legacy_tsv`: Validation of `#CHANNEL:CHx` headers and Scope.exe format data.
3. `test_multichannel_legacy_tsv`: Multichannel tab-separated column validation.
4. `test_amr_export_and_roundtrip`: Round-trip validation by exporting to binary AMR and rereading via `AmrParser`.
5. `test_region_selection_and_channel_mask`: Offset slicing validation and channel mask (e.g. CH1 and CH3).
6. `test_cooperative_cancellation_and_partial_cleanup`: Cooperative cancellation with partial file deterministic cleaning.
7. `test_unicode_and_spaces_in_path`: Operation with directories and files with spaces and accentuation UTF-8 on Windows.
8. `test_large_streaming_bounded_memory`: Continuous Streaming of 25,000 samples with 512 samples chunks ensuring stability and constant memory $O(1)$.
