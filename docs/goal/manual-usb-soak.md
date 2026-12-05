# Manual eight-hour USB recording test

The package installs both scripts and this guide under `share/librescope/soak` in the installation prefix. If you use an installed package, replace `tools/run_manual_soak.py` in the commands below with the installed script path.

Use Python 3, the `librescope_acqd` binary from the candidate revision, and a Hantek accessible through the USB backend. Run the commands from the repository root. Close other applications that are using the oscilloscope. On WSL2, confirm that `lsusb` lists `0783:5725` and record on a Linux filesystem, such as `/var/tmp`. On Windows, confirm the WinUSB association and use a local volume with sufficient free space.

## Capture

On Linux or WSL2, substitute the path to your installed or built binary.

```sh
python3 tools/run_manual_soak.py capture /caminho/librescope_acqd /var/tmp/librescope-usb-8h
```

In PowerShell, adjust the paths for your build and destination volume.

```powershell
py -3 tools/run_manual_soak.py capture .\build_qt6_official\librescope_acqd.exe "$env:USERPROFILE\librescope-usb-8h"
```

Choose a new destination directory whose parent already exists. The defaults are eight-channel Roll, Raw16, rate index 10, five-minute segments, and sync on close. The daemon's default queue has 4,096 slots and an automatically calculated RAM limit. Use `--queue-blocks N` to override the slot count. The daemon runs for 28,810 seconds to allow for at least 28,800 seconds between verified blocks. It runs in the foreground. Monitor `capture.log` in another terminal and keep the host and USB active. The output directory contains the log, `run.json` with the command line, the daemon binary's SHA-256 before capture and its exit code after shutdown, the segments, and the manifest.

Add `--usb-timing` to investigate pauses or recovery during hardware acquisition. The log records the daemon's queries, drains, and rearm attempts when available.

To compare write batching, add `--flush-ms N` to the capture command (1 to 60,000 ms). The daemon defaults to 250 ms. A longer interval can reduce write calls while retaining more data in the C buffer for longer. Sync on close stays enabled.

When a USB exchange fails during acquisition, the `[LACUNA]` line records the opcode and its direction, IN or OUT, when known. Keep this line with the manifest and the audit result.

## Validate

Run the validator after the daemon exits.

```sh
python3 tools/run_manual_soak.py validate /caminho/librescope_acqd /var/tmp/librescope-usb-8h
```

```powershell
py -3 tools/run_manual_soak.py validate .\build_qt6_official\librescope_acqd.exe "$env:USERPROFILE\librescope-usb-8h"
```

Exit status zero requires a successful daemon exit in `run.json`, a `capture.log` summary showing zero overruns and queue drops, a normal final manifest, at least eight verified hours, zero gaps, correct CRCs, consistent sequence and identity, normal trailers, and consistent totals. Keep the audit JSON, log, binary revision, and session files. The JSON reports delivery cadence and backward jumps on the time axis estimated from the host clock. ADC continuity requires additional evidence.

The current daemon also exposes each trailer's overrun count. The auditor rejects a nonzero count even when the CRCs and manifest match. Older binaries may omit this field.

During capture, add `--checkpoint --min-span-seconds 0` to check the closed segments after the first rotation. To investigate a session with one known gap, also add `--expected-gaps 1`. Checkpoint mode inspects the available data. The eight-hour acceptance test requires zero gaps and a final manifest. If the host crashes, preserve the original directory and start a new attempt in a different directory. To inspect an interrupted attempt, use `librescope_recovery --rebuild-manifest` and run `audit_soak_manifest.py` in checkpoint mode. When a write is interrupted by `SIGKILL` or power loss, the final segment often ends with an incomplete block. In that case, rebuild the manifest with `--skip-damaged` and audit with `--checkpoint --allow-interrupted-tail`. The auditor checks the omitted segment's identity, size, file CRC, sequence, and single torn final block. It reports this segment under `omitted_torn_tail` outside the totals. Recover the valid blocks from that segment separately with `librescope_recovery SEGMENTO NOVO_ARQUIVO`.

The `manifest_sha256` JSON field identifies the exact manifest bytes the auditor read. For new captures, final validation compares it with the SHA-256 saved in `run.json` at session close. Earlier captures without this field remain readable. During recording, the manifest on disk may move to the next rotation while the auditor is still checking segments from an earlier checkpoint.

## Smoke test

```sh
python3 tools/run_manual_soak.py capture /caminho/librescope_acqd /var/tmp/librescope-smoke --device sim --seconds 4 --rotate-seconds 1
python3 tools/run_manual_soak.py validate /caminho/librescope_acqd /var/tmp/librescope-smoke --device sim --min-span-seconds 3
```

The smoke test records Float32 from the simulator and exercises capture creation, rotation, and final validation. Final validation defaults to a USB capture. It checks the backend recorded in the command in `run.json` and verifies Raw16 storage and all eight channels in each segment header. Use `--device sim` to explicitly validate a simulator session.

After building the project, run `ctest --test-dir <build> -R TestManualSoakWorkflow --output-on-failure` to automate the smoke test. The test also checks that the default eight-hour requirement rejects a short session, that the script preserves a previously used directory, and that a logged overrun prevents final acceptance.

## USB recovery bench test

Run a separate two-minute session with exclusive access to the device. On Windows, run the same commands with `py -3` and Windows paths for the binaries and output directory.

```sh
python3 tools/run_manual_soak.py capture /caminho/librescope_acqd /var/tmp/librescope-usb-retomada --seconds 120 --rotate-seconds 10 --usb-timing
```

Run one capture for physically unplugging the USB cable and another, in a new directory, for cutting power to the instrument. If unplugging USB also cuts power, record that the test exercised both events together.

After the first rotation, interrupt the connection and wait for the log to record it. Restore the connection before the session ends. On WSL2, if the device disappears from Linux, restore USB/IP forwarding and record the intervention. Keep the same daemon running and verify that blocks start arriving again. A detach/attach-only test documents recovery of USB/IP forwarding.

After shutdown, run the auditor in final mode with the expected gap count.

```sh
python3 tools/run_manual_soak.py validate /caminho/librescope_acqd /var/tmp/librescope-usb-retomada --min-span-seconds 0 --expected-gaps 1 --verify-gap-export /caminho/librescope_export
```

Keep the log showing the opcode, expected sequence, rearm attempts, and resumed sequence. Confirm exit status zero in `run.json` and check the overrun and queue-drop counters in `capture.log`. In replay, navigate to both sides of the gap and export a range spanning the boundary. In the CSV, only the first valid sample after recovery should have `Gap=1`. Record separately whether USB/IP needed to be reattached and how long it took for the daemon to resume.

Use `librescope_acqd --scan-gaps <segmento.lsrec>` on the segment that contains the resumed data. The JSONL field `block_time_delta_ns` is the exact difference between the starting timestamps of adjacent blocks. It can be negative if timestamps move backward or null if either block is missing. In Roll with host timing, it measures the interval between deliveries. Determining how many ADC samples were lost requires additional evidence.

With `--verify-gap-export`, the auditor exports and verifies the two samples around each boundary in temporary files. To save a CSV of the boundary as evidence, use the `sample_index` in `gap_boundaries` in the audit output. This is the global index of the first resumed sample, including when it opens a new segment. Subtract 1 and pass the result to `--start`.

```sh
librescope_export /var/tmp/librescope-usb-retomada/roll.lsrec.manifest.json --time-ref sample --start INDICE_ANTERIOR --count 2 -o retomada.csv
```

For a single interruption within a session, confirm that the consecutive rows contain `Gap=0` and `Gap=1`, respectively. If two gaps resume in consecutive samples, both rows show `Gap=1`. When checking boundaries, the auditor requires a resumed sequence for each gap. If the file ends during the interruption, the recovery test fails even if the earlier data was preserved.
