# Durability, Recovery and Resilience to I/O Failures (G17)

## 1. Overview

The ecosystem of the LibreScope 1008C is designed to operate in hostile electronic bench environments and embedded vehicular diagnosis, where unplanned interruptions are frequent:
- Physical disconnection of the USB cable during acquisition.
- Battery voltage drop vehicular or abrupt reboot of the bordo/Raspberry Pi computer.
- Forced process closure by the operating system (`SIGKILL`, OOM killer or sudden terminal closure).
- Physical corruption of sectors or write interruption on pendrives and SD cards.

The **G17** task establishes strict guarantees of durability for the already downloaded data, provides the dedicated diagnostic and repair utility `librescope_recovery`, and validates the resilience of the reader and pipeline through a systematic harness with 11 failure injection scenarios.

---

## 2. Demonstrable Durability Guarantees

1. **Post-Flush Persistence:**
   - Every block that receives confirmation of `CaptureWriter::flush()` has been delivered to the operating system (`fflush`, page cache) and survives fully if the process is aborted without running `close()`. This is not `fsync`: in a power drop, only what has been synchronized (`--sync-on-close`, in rotation and closing) has persistence guaranteed by the device, and yet depends on the storage controller to respect the flush.
   - The resulting file ends at the exact edge of the last synchronized block and is classified by the auditor as `CaptureIntegrityStatus::InterruptedRecoverable`, allowing direct reading of 100% of the previous data without loss of a single sample.
2. **Block Corruption Isolation:**
   - As each append-only block has its own `0xAA55BEEF` synchroniser and independent CRC32 checksum covering the header and payload, the punctual corruption of a block (flip bit or corrupted data on the disk) does not prevent reading of the previous blocks or the later blocks.
   - The resilient reader discards only the defective block, records discontinuity (`CaptureGap`) and continues decoding the rest of the file.

3. **Synchronization in the background in rotation (`--sync-on-close`):**
   - When rotating, the closed segment goes to a proper thread, in order: `fsync` of the segment → temporary manifesto → `fsync` → publication (`rename`) → `fsync` of the directory. At most two segments await; in addition, the rotation waits.
   - A failure in this thread is not swallowed: the next `write_batch`/`flush` returns `IoError`, and the `close()` as well. Since the 2 round (02/12/2026), the manifesto published after a pending failure records `closure_reason: IoError` and `final: false`. Rather, stopping the recording while a sync failed to publish `final: true` / `Normal`, although the process reported error (regression in `CaptureRotationTest.BackgroundSegmentSyncKeepsManifestOrderAndReportsFailure`).
   - This manifesto lists in `segments` only segments with confirmed `fsync`. Jobs run in order and stop at the first failure, then confirmed ones form a session prefix. The segments closed after it (including the last, even synchronized in line in `close()`) go to `unconfirmed_segments`, and `trailing_omitted_segments` counts as many. `IndexedCaptureReader` opens the session up to the prefix and marks a terminal gap. If the first segment fails in sync, the session opens with zero samples and the gap at position zero. `total_segments`, `total_blocks` and `total_samples_per_channel` describe only what is in `segments`.
   - The possession of the manifest path only goes to the session when a publication has been confirmed. In the unique creation, if a file appears in the destination after the `open()`, the checkpoint fails and the `close()` does not replace it either; rather, the simple queue of the checkpoint released `replace` at closing.
   - CRC32 detects accidental corruption; does not authenticate the content.

---

## 3. Non-destructive Recovery Utility (`librescope_recovery`)

The `librescope_recovery` utility (installed in `build/librescope_recovery`) offers non-destructive audit and reconstruction commands:

### 3.1 Formal Integrity Audit
```bash
librescope_recovery --audit captura_interrompida.lsrec
```
Detailed exit on console:
```text
=== Relatorio de Auditoria LSREC ===
Arquivo: captura_interrompida.lsrec
Status de Integridade: InterruptedRecoverable
Versao do Formato: 2
Possui Trailer Formal: Nao
Motivo de Encerramento: Nenhum (Interrompido)
Blocos Validados: 450
Blocos Corrompidos/Truncados: 0
Amostras por Canal: 450000
Diagnostico: Arquivo sem trailer de encerramento formal, mas com blocos integros recuperaveis
Garantias: Versao 2: CRC32 por bloco e integridade estrutural verificada
```

### 3.2 Non-destructive Reconstruction with Certified Trailer
```bash
librescope_recovery captura_interrompida.lsrec captura_reparada.lsrec
```
- **Preservation of Origin:**The original file is opened strictly in read-only mode; no byte of the source file is changed.
- **Reconstruction with Trailer:** Generates an independent output file containing exclusively the blocks with validated CRC32 and ends with the formal `CaptureCompletionTrailer` (`LSEND01\0`) registry marked with `ClosureReason::Recovered`.
- **Quantitative Diagnosis Report:**
  - Amount of valid blocks recovered.
  - Total samples recovered by active channel.
  - Number of blocks discarded by corruption.
  - Discontinuities / sequence gaps detected.
  - Recovered time interval: initial timestamp (ns), final timestamp (ns) and total duration in seconds.

---

## 4. Harness of Failure and Validation Injection (`TestCaptureDurabilityAndFaults`)

The `tests/test_capture_durability_and_faults.cpp` test suite submits the storage pipeline to 11 stress and corruption scenarios:

| Injected Failure Scenario | Test Mechanism | Behaviour and Verified Warranty |
|---|---|---|
| **1. Truncation in the middle of BlockHeader** | File truncated to 18 bytes from the beginning of the last 36B header. | The reader detects clean truncation without crash; recovers 100% from the previous blocks and emits repaired trailer. |
| **2. Truncating in the middle of Payload** | File cut in the middle of the sample payload. | Reader detects payload truncation without memory leak; preserves intact anterior blocks. |
| **3. Truncation at block edge** | File without trailer ending at the exact edge of a complete block. | Identified as `InterruptedRecoverable`; recovers all blocks and generates `ClosureReason::Recovered` trailer. |
| **4. Inversion of 1 bit in payload** | 1 inverted bit via XOR on the payload of an intermediate block. | CRC32 failure detected accurately; discards only the affected block, counts gap and recovers the others. |
| **5. Sync Marker Corruption** | `0xAA55BEEF` marker changed to `0x00000000`. | Invalid marker detected without locking; the reader resynchronizes or isolates the error. |
| **6. Corrupt shutdown trailer** | Latest 20 bytes of corrupted completion trailer. | Rejects faulty trailer, retrieves all the intact data blocks and emits new intact trailer. |
| **7. Multiple corrupted alternating blocks** | 1 and 4 blocks corrupted in a sequence of 10 blocks. | Discard exactly the 2 defective blocks and recover the remaining valid 8 blocks. |
| **8. Temporal Inversion / Watch Jitter** | Timestamp of the block in the past. | Resilient treatment of timestamps without overflow or structure corruption. |
| **9. Post-flush durability (crash)** | Writer destruction without `close()` after `flush()`. | 100% of the blocks that received flush are read by `CaptureReader` with identical samples. |
| **10. Truncated header (< 64B)** | Corrupt file containing only 8 bytes. | Immediate rejection with clean descriptive error, no buffer overflow. |
| **11. Quantitative report and time interval** | Full audit and file recovery. | Validate exact calculation of `time_span_seconds`, `start_timestamp_ns` and `end_timestamp_ns`. |
### Synchronization of recovered output

A recovery with valid blocks syncs the temporary file before publishing the unique destination. The operation uses `_commit` on Windows and `fsync` on Linux. After publication, Linux also syncs the destination directory. If the file synchronization fails, the destination is missing. If the directory synchronization fails after publication, the operation reports E/S error and preserves the full output for inspection. The source is open for read only.
