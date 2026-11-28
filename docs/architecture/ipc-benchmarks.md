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

## Linux (WSL2) and the reply path

The first binary transport queued each response for the connection's writer thread. On Linux (WSL2, kernel 6.18, Ryzen 9 5900X, GCC 13.3, Qt 6, offscreen) that hand-off added about 0.3 ms to every request. The JSON server wrote its replies directly. Since the "Write RPC responses from the connection's reader thread" commit the reader thread writes its own responses under the connection's write mutex; the writer thread only sends events and stream frames. The tables above were measured before that change on Windows; the rows below and the "Windows, direct replies" row are after it.

| Scenario | Protocol | Round trip P50 / P95 / P99 (ms) | Client decode P95 (ms) | Daemon CPU | Client CPU |
|---|---|---:|---:|---:|---:|
| Linux, 8 ch analysis, 50 ms requests | JSON | 0.84 / 6.16 / 6.87 | 1.97 | 7.1 % | 3.8 % |
| | binary | 0.85 / 1.21 / 2.65 | 0.04 | 4.1 % | 2.1 % |
| Linux, 8 ch, 2.4 MSa/s, 50 ms | JSON | 0.88 / 5.65 / 6.57 | 1.80 | 9.1 % | 3.8 % |
| | binary | 0.79 / 1.16 / 1.68 | 0.04 | 6.8 % | 2.1 % |
| Linux, 1 ch, 50 ms | JSON | 0.93 / 1.87 / 2.19 | 0.56 | 2.6 % | 2.3 % |
| | binary | 0.72 / 0.87 / 1.16 | 0.02 | 3.2 % | 2.0 % |
| Linux, 8 ch analysis, recording, 50 ms | JSON | 0.94 / 6.27 / 6.71 | 1.87 | 9.6 % | 4.0 % |
| | binary | 0.78 / 1.21 / 1.85 | 0.07 | 6.8 % | 2.2 % |
| Linux, back-to-back polling | JSON | 0.37 / 0.56 / 0.81 (2,328 req/s) | 0.02 | 31.2 % | 84.9 % |
| | binary | 0.37 / 0.60 / 0.84 (2,456 req/s) | 0.02 | 28.8 % | 87.9 % |
| Linux, subscription | binary | — | 0.06 | 5.2 % | 1.4 % |
| Linux, subscription, recording | binary | — | 0.05 | 7.0 % | 1.4 % |
| Windows, direct replies, 50 ms | binary | 0.35 / 0.71 / 1.07 | 0.10 | 5.5 % | 0.2 % |
| Windows, direct replies, back-to-back | binary | 0.12 / 0.19 / 0.27 (6,790 req/s) | 0.01 | 23.1 % | 99.7 % |
| Windows, direct replies, subscription | binary | — | 0.10 | 6.5 % | 0.6 % |

`service.status` on the second connection during streaming, P50 / P95: Linux JSON 0.65 / 0.95 ms, binary 0.67 / 1.01 ms (subscription); Windows binary with direct replies 0.25 / 0.35 ms. The first command of a binary connection took 1–2.5 ms on Linux and 7–11 ms on Windows; it includes the peer's thread creation and, on Windows, the next pipe instance.

Requests that change nothing cost the same in both protocols on Linux; the binary protocol's gain is in the frames that carry samples (P95 about 5× lower) and in subscribing instead of polling.

## Physical Hantek 1008C (USB/IP into WSL2)

Same tool with `--device usb`, the scope attached to the WSL2 distribution with `usbipd attach` (busid 1-18), no signal on the inputs (auto trigger). The JSON row uses commit `aa1d1ea8` with the same `--device`/`--mode` options added to its benchmark client. Linux, GCC 13.3, Release. Daemon CPU is dominated by the USB acquisition itself.

| Scenario | Protocol | Fresh frames/s | Fresh frame bytes | Round trip P50 / P95 / P99 (ms) | Client decode P95 (ms) | Daemon CPU | Client CPU |
|---|---|---:|---:|---:|---:|---:|---:|
| Triggered, 8 ch, 800 kSa/s, 50 ms requests | JSON | 3.9 | ≈124,300 | 0.65 / 4.19 / 4.75 | 1.07 | 19.3 % | 2.2 % |
| | binary | 3.8 | ≈48,600 | 0.58 / 0.78 / 1.01 | 0.02 | 19.5 % | 1.7 % |
| Same, recording | JSON | 3.6 | ≈128,000 | 0.63 / 4.31 / 4.76 | 1.01 | 19.0 % | 2.2 % |
| | binary | 3.6 | ≈48,600 | 0.59 / 0.80 / 1.00 | 0.02 | 19.3 % | 1.7 % |
| Same, back-to-back polling | JSON | 3.7 | — | 0.37 / 0.59 / 0.77 (2,453 req/s) | 0.03 | 49.1 % | 80.4 % |
| | binary | 3.7 | — | 0.35 / 0.53 / 0.66 (2,666 req/s) | 0.01 | 42.3 % | 90.1 % |
| Roll, 8 ch, rate 8, 50 ms requests | JSON | 9.7 | small | 0.68 / 0.89 / 1.02 | 0.09 | 22.7 % | 1.7 % |
| | binary | 9.7 | small | 0.59 / 0.79 / 0.85 | 0.02 | 20.9 % | 1.7 % |

With a subscription (binary only), the age of each frame from the block's host arrival in the daemon to its decoding in the client:

| Scenario | Age P50 / P95 (ms) | Daemon CPU | Client CPU |
|---|---:|---:|---:|
| Triggered, 8 ch, 800 kSa/s | 0.91 / 1.29 | 17.8 % | 1.0 % |
| Same, recording | 1.07 / 3.38 | 18.3 % | 1.1 % |
| Roll, 8 ch, rate 8 | 0.77 / 1.00 | 20.6 % | 1.2 % |

The P99 of about 32–39 ms is the subscription's rate limit: at `max_rate_hz = 20` a frame published less than 50 ms after the previous one waits for the next slot. `service.status` on the second connection during streaming: P50 0.58–0.60 ms in both protocols.
