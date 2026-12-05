# Capture Rotation, Session Manifest, and Disk Budget (G16)

## 1. Overview

Long-term continuous recordings (bank monitoring sessions or automotive diagnostics on 8h+ track) generate continuous flows of binary data that can reach dozens of gigabytes. Maintaining all recording in a single arbitrary size file presents serious operational risks:
- Difficulty transferring, viewing and archiving 20+ GB files.
- Limitations of legacy file systems (e.g. FAT32 on 4 ceiling automotive pendrives GB per file).
- Risk of total loss in case of corruption or write interruption on the operating system.
- Sudden exhaustion of disk space without safe formal closure.

The task **G16** implements `RotatingCaptureWriter`: a secure and append-only multi-segment session partitioner with automatic rotation, active disk space monitoring and session manifest generation (`captura.lsrec.manifest.json`).

---

## 2. Sequential Deterministic Nomenclature

For a session based on `captures/ensaio_ignicao.lsrec`, the segments generated follow the deterministic convention:

```
captures/
  ├── ensaio_ignicao_part0001.lsrec
  ├── ensaio_ignicao_part0002.lsrec
  ├── ensaio_ignicao_part0003.lsrec
  └── captura.lsrec.manifest.json
```

- Each segment is an autonomous, complete and valid `.lsrec` file: it has its own `CaptureFileHeader` header (64 bytes), flow of `0xAA55BEEF` synchronized blocks (36 bytes each) and final completion record `CaptureCompletionTrailer` (64 bytes, `LSEND01\0`).
- If the rotation is not configured (`max_segment_bytes == nullopt` and `max_segment_duration == nullopt`), the writing is directed directly to the base file without partitioning.

---

## 3. Rotation Policies (`RotationPolicy`)

```cpp
struct RotationPolicy {
    std::optional<uint64_t> max_segment_bytes = std::nullopt;            ///< Tamanho máximo de cada segmento (ex.: 500 MB)
    std::optional<std::chrono::seconds> max_segment_duration = std::nullopt; ///< Duração máxima de cada segmento (ex.: 3600 s)
    uint64_t min_disk_free_bytes = 100 * 1024 * 1024;                    ///< Mínimo de segurança de espaço livre (100 MB)
    bool enable_completion_trailer = true;                               ///< Emite trailer LSEND01 em todos os segmentos
};
```

1. **Size rotation (`max_segment_bytes`):**Evaluates the bytes actually written by the `CaptureWriter::telemetry().total_bytes()`. When reaching or exceeding the ceiling, closes the current segment and opens the next with the exact sequence of the subsequent batch.
2. **Time Rotation (`max_segment_duration`):** Monitors the duration from the opening of the current segment via `std::chrono::steady_clock`. When crossing the configured time, the file flip is executed immediately before the next batch.

---

## 4. Temporal Continuity and Integrity between Segments

The segment turn is strictly non-destructive and preserves global monotonic continuity:

$$\text{last\_sequence}(S_k) + 1 = \text{first\_sequence}(S_{k+1})$$

- The batch that triggers the rotation is not discarded: the segment $S_k$ é fechado com seu trailer emitido, o segmento $S_{k+1 is open with  `first_sequence = batch.sequence_id`, and the lot is immediately recorded in the new segment.
- Readers (`CaptureReader`) who run the ordered list of segments recover the complete continuous sequence of samples without discontinuities or artificial gaps.

---

## 5. Budget and Preventative Stop by Disk Space (`min_disk_free_bytes`)

To prevent abrupt write-by-full disk failures (which leave unfinished files on the operating system), `RotatingCaptureWriter` performs continuous space checking available:

1. Before starting any segment and every call of `write_batch`, consult the available free space on the partition (`std::filesystem::space`).
2. If `available_space < policy.min_disk_free_bytes` (default 100 MB security margin):
   - The active segment is immediately closed with `ClosureReason::DiskSpaceLow`.
   - The `LSEND01\0` trailer is recorded formally attesting to the `DiskSpaceLow` motive.
   - The `captura.lsrec.manifest.json` manifesto is recorded with `closure_reason = "DiskSpaceLow"`.
   - The call returns `DeviceError::BufferOverflow`, allowing clean stop of the entire acquisition pipeline.
3. In the audit with `CaptureReader::audit_integrity()`, the file is certified as integrity (`CaptureIntegrityStatus::Complete`) with closure `DiskSpaceLow`.

---

## 6. Session Manifest Specification (`captura.lsrec.manifest.json`)

The `captura.lsrec.manifest.json` file is saved in the parent directory of the capture and consolidates all the metadata of the recording:

```json
{
  "manifest_version": 1,
  "base_file_path": "captures/ensaio_ignicao.lsrec",
  "sample_rate_hz": 50000.0,
  "channel_rate_hz": 50000.0,
  "channel_mask": 255,
  "sample_format": "Float32_Volts",
  "closure_reason": "Normal",
  "total_segments": 3,
  "total_blocks": "1500",
  "total_samples_per_channel": "300000",
  "segments": [
    {
      "index": 1,
      "file_name": "ensaio_ignicao_part0001.lsrec",
      "file_path": "captures/ensaio_ignicao_part0001.lsrec",
      "file_size_bytes": "524288000",
      "file_crc32": "0x4a8f91b2",
      "first_sequence": "0",
      "last_sequence": "499",
      "total_blocks": "500",
      "total_samples_per_channel": "100000",
      "start_timestamp_ns": "1732410000000000000",
      "end_timestamp_ns": "1732410600000000000",
      "closure_reason": "Normal"
    },
    ...
  ]
}
```

---

## 7. Test and Validation Suite (`TestCaptureRotation`)

Registered in CTest as `TestCaptureRotation`, with 5 test batteries:

| Test | Description | Result |
|---|---|---|
| `test_rotation_by_size` | 8 limit KB per segment forces continuous rotation in multiple files maintaining `total_blocks == 15` and continuous sequence. | **Passed** |
| `test_rotation_by_duration` | Limit of 1s duration rotation force after time interval with preserved block counts. | **Passed** |
| `test_manifest_generation_and_validation` | Validate `captura.lsrec.manifest.json` schema, conference of sizes and conference byte a byte of CRC32 checksums of each segment. | **Passed** |
| `test_low_disk_space_clean_stop` | Simulation with sold-out disk mock (< 100 MB) preemptively closes with `ClosureReason::DiskSpaceLow` and intact trailer. | **Passed** |
| `test_adjacent_segments_data_continuity` | Full multiple-segment reading with `CaptureReader` confirms 100% of the samples in the exact order without gaps. | **Passed** |


## Recording Checkpoints

The writer generates `<nome-base>.manifest.json` next to the segments. After closing each intermediate segment, it atomically publishes a checkpoint with `final: false` and closed segments. When closing the session, it publishes the version with `final: true` and the cause of closure. Publication fails to return error. The previous checkpoint remains available when the new version cannot be published.

The `final: true` field describes the session closure. When directory synchronization is requested and fails after the final version is published, the manifest can remain visible with `final: true` and the original cause of the closure. In this case, `close()` returns `IoError` and the durability of the manifest after a power drop is unconfirmed.

The unique opening manifest refusal already existing, and the session only replaces the manifest after having successfully published one: a file that appears in the destination during the recording is preserved and the publication reports error. With `--sync-on-close`, `segments` lists only synchronized segments; after a `fsync` failure, the other closed segments appear in `unconfirmed_segments` (see `capture-durability-and-recovery.md`). Sessions with distinct base names can share a directory. A segment still open at the moment of a break may be missing from the last checkpoint. The discovery of this segment and durable synchronization continue to be validated.

## Login identity in LSREC v5 and in manifesto v2 (C07)

The v1 manifests link the files by name, order, sequence and CRC integral. The reconstruction still depends on the selection of the files by the operator. The start timestamp belongs to each segment and can change in rotation.

- The rotary recorder generates a UUID per session and preserves it until closure, including after reopening the USB transport.
- LSREC v5 adds 24 bytes after fixed header and transformation extension when present. They are 16 bytes of UUID, four of little-endian segment index from 1 and four of CRC32 little-endian over previous 20 bytes. The reader validates version, size, UUID and index before exposing the segment to the replay.
- The v2 manifesto publishes the same UUID and the replay requires matching with all segments and their indexes. The replay continues to accept v1 manifests and legacy without version field for old captures.
- The reconstruction checks the indexes with the filenames, marks gaps and refuses multiple UUIDs for the same base path. If all segments found are legacy, it emits a v1 manifest.
- Check two sessions with the same configuration and initial sequence, replacing a segment and updating the CRC in the manifest. Replay should reject the divergent UUID. Also check duplicate index, corrupted extension, manifest removed and read from previous versions.

UUID identifies the common origin of segments. CRC32 detects accidental corruption.
