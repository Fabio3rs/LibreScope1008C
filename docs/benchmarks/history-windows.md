# C19 — Daemon History with the Windows Simulator

Source base `2c5e2d4`, Windows x64 in VM AMD EPYC-Milan, MinGW GCC 13.1 Release. SHA-256 of the measured executable `CBA8BC1D118BA15C12B6AD7E2469DFFFF7C6969694CF0F98E6344A12352AA250`.

Each scenario had three five-second executions with eight channels, Triggered, requested rate of 200 kSa/s per channel and recording LSREC float32. Each execution created its own process and directory. The client consulted the daemon by named pipe approximately every 50 ms. In the region variant, the client requested four blocks of CH2 per query after initial completion. The requested rate expresses the simulated signal scale. The recorded count measures effective delivery during the test.

| Scene | Execution-checked blocks | Observed resident peak | P95 of the queries |
| --- | ---: | ---: | ---: |
| History off, status query | 155–158 | 8,27–8.28 MiB | 0,120–0.153 ms |
| 16 MiB history, status query | 159–160 | 24,96–24.98 MiB | 0,133–0.159 ms |
| History of 16 MiB, region reading | 152–160 | 25,74–26.07 MiB | 0,992–1,039 ms per region |

The largest active budget reached 16,764,800 bytes retained and expired between 22 and 30 blocks per run. The region variant made between 94 and 95 readings per run. The nine recordings passed through `--verify-file --expect-blocks`, without being informed by the queue or loss of history publication. The percentiles are P95 intervals of each execution measured on the client's side. The resident peak is the maximum sample of the process during capture.

The test measures short simulation, without rendering, USB, I/O or DSP concurrent pressure. The variation of blocks between rounds does not show change in flow caused by retention. Disconnecting the retention still performs the publication path until budget verification. The results give a reference to memory cost and latency for this environment. Larger profiles, long duration, slow disk and physical hardware remain pending.

```powershell
python scripts/windows/benchmark-history.py .work/c01-win64-gui/librescope_acqd.exe
python scripts/windows/benchmark-history.py .work/c01-win64-gui/librescope_acqd.exe --regions
```

Local records in `.work/c19-history-summary-probe.jsonl` and `.work/c19-history-region-probe.jsonl`.
