# IPC benchmarks: JSON line protocol and binary RPC

`librescope_ipc_bench` starts `librescope_acqd --serve`, configures a simulated acquisition and repeats the request the Qt client makes for each displayed frame: the preview with display positions and, unless `--no-analysis`, the complete analysis window of every channel. A second connection sends `service.status` every 100 ms during the run. Each scenario ran for 10 s after a 0.5 s warm-up.

- **JSON:** commit `aa1d1ea8`, with its `bench_ipc_client.hpp` (QLocalSocket, QJsonDocument, Base64 decoding, as the Qt client did).
- **Binary:** commit `81f6ba1f` and later, with the same load through `AcquisitionClient`.

Environment: Windows 10 VM, MinGW 13.1, Qt 6.7.0, Release, simulated device (no USB hardware). CPU percentages are one core = 100 %, and they include the simulator, which generates 8 channels × 4,000 samples per block. The preview publishes at most 10 revisions per second, so a fresh frame arrives about every 100 ms whatever the request rate.

## Request/response at the Qt client's cadence (50 ms)

| Scenario | Protocol | Fresh frame bytes | Round trip P50 / P95 / P99 (ms) | Client decode P95 (ms) | Daemon CPU | Daemon peak RSS |
|---|---|---:|---:|---:|---:|---:|
| 8 ch, 200 kSa/s, analysis | JSON | ≈246,000 | 0.51 / 6.78 / 8.25 | 1.75 | 5.8 % | 25.2 MiB |
| | binary | ≈161,700 | 0.33 / 0.77 / 1.01 | 0.10 | 5.6 % | 24.4 MiB |
| 8 ch, 2.4 MSa/s, analysis | JSON | ≈246,000 | 0.56 / 6.64 / 7.43 | 1.76 | 11.7 % | 25.0 MiB |
| | binary | ≈161,700 | 0.37 / 0.79 / 1.06 | 0.13 | 11.1 % | 24.4 MiB |
| 1 ch, 200 kSa/s, analysis | JSON | ≈37,700 | 0.51 / 1.67 / 2.10 | 0.41 | 0.2 % | 15.9 MiB |
| | binary | ≈20,800 | 0.31 / 0.47 / 0.59 | 0.03 | 0.0 % | 15.9 MiB |
| 8 ch, preview only | JSON | ≈74,700 | 0.51 / 4.92 / 5.49 | 0.76 | 6.7 % | 24.6 MiB |
| | binary | ≈33,000 | 0.31 / 0.48 / 0.58 | 0.03 | 5.8 % | 24.1 MiB |
| 8 ch, analysis, recording | JSON | ≈246,000 | 0.51 / 6.36 / 7.88 | 1.91 | 6.9 % | 33.8 MiB |
| | binary | ≈161,700 | 0.38 / 0.70 / 0.97 | 0.10 | 6.6 % | 33.3 MiB |

"Fresh frame bytes" is estimated from the mean bytes per reply and the share of replies with a new revision (unchanged revisions cost about 1.3 KB in JSON and 1.1 KB in binary). The P95 and P99 round trips are the fresh frames: binary cuts them by about 9×. Client decoding falls by about 17×. Daemon CPU at this cadence changes little because the simulator dominates it.

## Polling as fast as possible versus subscribing

| Scenario | Mode | Requests or frames/s | Fresh frames/s | Daemon CPU | Client CPU |
|---|---|---:|---:|---:|---:|
| 8 ch, 200 kSa/s, analysis | JSON, back-to-back polling | 4,758 | 9.0 | 29.7 % | 84.1 % |
| | binary, back-to-back polling | 5,166 | 9.0 | 23.6 % | 89.5 % |
| | binary, subscription (`--push`) | 9.3 | 9.3 | 6.4 % | 0.2 % |
| 8 ch, 2.4 MSa/s, analysis | JSON, back-to-back polling | 4,604 | 9.6 | 36.4 % | 83.1 % |
| | binary, back-to-back polling | 5,275 | 9.6 | 31.1 % | 87.5 % |
| | binary, subscription | 9.5 | 9.5 | 9.5 % | 0.5 % |
| 8 ch, analysis, recording | binary, subscription | 9.1 | 9.1 | 6.2 % | 0.8 % |

Polling delivers no more fresh frames than the preview publishes. With a subscription the daemon sends each revision once, when the client can take it, and the client does nothing between frames. The Qt client now subscribes.

## Command latency during streaming

`service.status` on the second connection, excluding its first call:

| Scenario | JSON P95 / P99 / max (ms) | Binary P95 / P99 / max (ms) |
|---|---:|---:|
| 8 ch analysis, 50 ms requests | 0.78 / 1.66 / 1.69 | 0.44 / 0.80 / — |
| 8 ch analysis, subscription | — | 0.53 / 0.64 / 0.76 |

The first command of a binary connection took 6.8 ms. It includes creating that connection's reader and writer threads in the daemon, and is reported separately (`status first call`). The JSON runs included their first call in the table; their maximum was 1.7 ms.

## Not measured

- Raspberry Pi or other ARM hardware: no device was available. The numbers above say nothing about FPS or CPU on a Pi.
- Physical USB acquisition: the load is the simulator's; USB adds its own transfer cost on the producer side.
- Allocation counts: not instrumented. On the binary path the daemon encodes analysis windows straight from the preview snapshot and retained history blocks; it allocates the decimated display buffers once per connection and reuses them.

Reproduce with `librescope_ipc_bench <librescope_acqd> --seconds 10 [--channels N] [--rate CODE] [--interval-ms MS] [--no-analysis] [--record] [--push]`.
