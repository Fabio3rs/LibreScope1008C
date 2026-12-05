# LSREC v2 Integrity and Verifiable Shutdown (G14)

## 1. Overview and Motivation

The file format **LSREC** (*LibreScope Recording*) is the binary streaming and datalogging format of the LibreScope1008C, designed to support long recordings (continuous hours or days), aggregate rates up to 2.4 MSa/s, low CPU overload, and strict data integrity assurance.

G14 extends the format to support verifiable shutdown and deterministic anomaly detection.
1. **Identification of Incomplete vs. Complete Sessions:**Distinguishing a session that was normally completed from a recording that was interrupted prematurely (by power drop, forced process closure, or physical disconnection), even when the interruption occurred at the very end of a sample block.
2. **Integral Metadata and Sample Protection:** Immediate detection of corruption or tampering of payloads, block counts, time sequence discontinuities or clock inversion of the host.
3. **Pre-allocation Strict Limit Validation:**Immunity against *out-of-memory*(OOM) or gigantic allocations forced by forged or corrupted files.
4. **Non-Destructive Recovery with Preservation of Origin:**Ability to redeem all intact prefix data from damaged recordings generating a new certified file without changing any byte from the original file.
5. **Retrocompatibility with Previous Versions:**Total support for reading legacy files (V1 and V2 without trailer), explicitly informing the user what warranties the respective version allows to demonstrate.

---

## 2. Binary File Structure LSREC

The LSREC file has an append-only structure consisting of three sections:

```
┌─────────────────────────────────────────────────────────────┐
│  Cabeçalho Fixo do Arquivo (CaptureFileHeader - 64 bytes)    │
│  - Magic: 'LSREC01\0' ou 'LSREC02\0'                        │
│  - Versão, sample_rate_hz, channel_mask, formato (raw/volts)│
│  - Taxas por canal, primeira sequência, ranges analógicos   │
│  - header_crc32 (CRC32 dos primeiros 60 bytes)              │
├─────────────────────────────────────────────────────────────┤
│  Bloco 0 (BlockHeader 36B + Payload N bytes)                │
│  - Marcador de sincronismo (0xAA55BEEF)                      │
│  - seq_id, host_timestamp_ns, points_per_channel            │
│  - flags (Gap, Overrun, Truncated, HardwareError)           │
│  - block_crc32 (CRC32 calculado sobre o payload)            │
├─────────────────────────────────────────────────────────────┤
│  Bloco 1 (BlockHeader 36B + Payload N bytes)                │
├─────────────────────────────────────────────────────────────┤
│  ...                                                        │
├─────────────────────────────────────────────────────────────┤
│  Bloco K (BlockHeader 36B + Payload N bytes)                │
├─────────────────────────────────────────────────────────────┤
│  Registro Final de Encerramento (Trailer - 64 bytes)         │
│  - Magic: 'LSEND01\0'                                       │
│  - Motivo do encerramento (ClosureReason)                   │
│  - Contagem total de blocos e amostras por canal            │
│  - Timestamp Unix de conclusão (ns)                         │
│  - trailer_crc32 (CRC32 dos primeiros 60 bytes do trailer)  │
└─────────────────────────────────────────────────────────────┘
```

---

## 3. End-Release (Complete Trailer) Specification

The trailer has exactly 64 bytes packaged (`#pragma pack(push, 1)`):

| Campo | Type | Tamanho | Offset | Description |
| :--- | :--- | :--- | :--- | :--- |
| `magic` | `uint8_t[8]` | 8 B | 0 | Assinatura ASCII fixa: `'L','S','E','N','D','0','1', 0` |
| `version` | `uint32_t` | 4 B | 8 | Version of the trailer specification (1) |
| `trailer_size` | `uint32_t` | 4 B | 12 | Total trailer size (64) |
| `closure_reason`| `uint32_t` | 4 B | 16 | Ground for closure (`ClosureReason`) |
| `gaps_count` | `uint32_t` | 4 B | 20 | Total registered gaps and discontinuities |
| `total_blocks` | `uint64_t` | 8 B | 24 | Exact amount of recorded data blocks |
| `total_samples_per_channel` | `uint64_t` | 8 B | 32 | Total accumulated samples per active channel |
| `end_timestamp_ns` | `uint64_t` | 8 B | 40 | Timetamp Unix Epoch completion in nanoseconds |
| `first_sequence`| `uint64_t` | 8 B | 48 | Number sequence of the first block |
| `overruns_count`| `uint32_t` | 4 B | 56 | Total buffer overrun events |
| `trailer_crc32` | `uint32_t` | 4 B | 60 | CRC32 (IEEE 802.3) calculated on the first 60 bytes |

### 3.1 Formal Closure Reasons (`ClosureReason`)
- `Normal` (0): Operator or application requested regular termination of the recording.
- `SingleCompleted` (1): Single shot capture successfully completed.
- `MaxSamplesReached` (2): Configured sample limit or duration reached.
- `DiskSpaceLow` (3): Preemptive closure by budget or disk exhaustion.
- `DeviceDisconnected` (4): USB equipment disconnected by the operator or bus failure.
- `IoError` (5): I/O error in writing.
- `Recovered` (6): File reconstructed by recovery tool from rescued data.
- `Interrupted` (7): Abrupt closure signal (SIGINT / SIGTERM / abort).

---

## 4. Formal Classification of Integrity

The reader and audit tool (`CaptureReader::audit_integrity()`) evaluate and classify the file into one of four strict categories:

### 4.1 `Complete` (Completo)
- Valid and supported header with checked CRC32.
- All blocks have valid payload synchronization marker `0xAA55BEEF` and CRC32.
- Contiguous monotonic sequence without unannounced gaps.
- Monotonic timestamps without temporal inversion.
- End-to-end registration (`LSEND01\0`) intact, with CRC32 of the verified trailer.
- Accurate coincidence between `trailer.total_blocks` and actual block count present in the file.

### 4.2 `InterruptedRecoverable` (Recoverable interrupted)
- The file has a valid header and all blocks to the breakpoint have valid structure and CRC32.
- **No completion trailer:** Even if the file ends perfectly aligned on the edge of the last data block, the absence of the trailer indicates that the recording was not closed cleanly by the recorder.
- All data up to the cut are reliable and usable 100% for analysis and replay.

### 4.3 `Corrupted` (Corrompido)
- Divergence of CRC32 in the header, any data block or trailer.
- Partial truncation within a block (incomplete block header or payload with missing bytes).
- Block removal: If blocks were removed while maintaining the trailer, the block count of the file differs from `trailer.total_blocks`.
- Temporal inversion detected in the host clock between successive blocks.
- Corrupted blocks or unsynchronized spurious bytes.

### 4.4 `UnsupportedVersion` (Unsupported Version)
- Unknown header magic or `version` field incompatible with available parsers.

---

## 5. Warranty by Format Version (Retrocompatibility)

| Version | Magic | Block Protection | Encerramento | Demonstrable Guarantees |
| :--- | :--- | :--- | :--- | :--- |
| **V1** | `LSREC01\0` | CRC32 in header and payload | Absent | Valid samples checked per block; no demonstrable closure. |
| **V2 (legado)** | `LSREC02\0` | CRC32 extended, analog ranges | Opcional | Rate metadata per channel and verified analog ranges; recoverable. |
| **V2 (G14)** | `LSREC02\0` + `LSEND01` | CRC32 extended + trailer 64B | Verifiable | End-to-end integrity; conference of block counts and guaranteed closure. |

---

## 6. Non-destructive Recovery Tool (`recover_capture`)

The `recover_capture(input_path, output_path)` function implements secure data rescue:
1. **Strict Preservation of Origin:** The `input_path` input file is opened exclusively in binary read mode (`std::ios::in`). No byte of the original file is modified.
2. **Block Resilient Extraction:** Uses resilient scan by `0xAA55BEEF` markers. Damaged or truncated blocks are discarded and counted; valid blocks are copied fully to `output_path`.
3. **Conclusion Trailer Generation:** The recovered file in `output_path` receives an identical header and is closed with a formal `CaptureCompletionTrailer` (`ClosureReason::Recovered`), making it immediately classified as `Complete`.
4. **Structured Report:** Returns `CaptureRecoveryReport` detailing recovered blocks, discarded blocks, sample count and original vs. integrity recovered.
