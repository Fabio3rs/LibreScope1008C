# Local acquisition service, protocol v1

Start the service in a terminal and give it an existing recording directory.

```sh
librescope_acqd --serve librescope .
```

The service starts idle. In Qt Quick select **Serviço local**, open **Aquisição**, choose the simulated or USB source and click **Iniciar**. Closing the window or switching to replay disconnects the viewer while recording continues. The **Parar gravação** button requests a flush and streaming verification. A new start creates a unique capture file. Press Ctrl+C to stop the service. It drains and verifies any active recording before exiting. Exit code 1 and a diagnostic on stderr indicate a failed last recording.

The daemon and its local control protocol build with C++23 and libusb. To build only headless tools even on a system with Qt installed, configure with `cmake -S . -B build -DLIBRESCOPE_BUILD_GUI=OFF` and build `librescope_acqd`. Windows uses native named pipes and Linux uses Unix domain sockets. The JSON codec is the bundled MIT-licensed json11 library (upstream commit `2df9473fb3605980db55ecddf34392a2e832ad35`). The GUI defaults to the service named `librescope`. Set `LIBRESCOPE_ENDPOINT` for another name.

## Wire format

Use a local socket with one UTF-8 JSON object per line and a maximum request size of 4096 bytes including the newline. On Windows the named pipe is `\\.\pipe\librescope-v1-NAME`. On Unix the socket and lock share the user-private directory `$XDG_RUNTIME_DIR/librescope-v1/` (or a private per-user runtime directory under the system temporary directory). The socket filename is `NAME`. Both directories must belong to the current user with mode 0700. The server restricts access to the current user. Replies are ordered per connection and contain `v`, `ok` and the operation result. Clients should wait for a reply before sending their next request.

| Request | Reply or effect |
|---|---|
| `{"v":1,"op":"configure","device":"sim","channels":2,"rate":3,"storage":"volts","mode":"triggered"}` | Sets the entire configuration while idle. Device is sim or usb. Channels 1–8 start at CH1. Rate is a CLI index. USB Triggered accepts 0–9, USB Roll accepts 8–10, and USB Scan accepts 10. Simulation accepts Triggered or Roll with indices 0–9. Storage is volts or raw (USB only). |
| `{"v":1,"op":"start"}` | Starts one recording asynchronously and returns its path. Poll status to distinguish success from acquisition or disk errors. |
| `{"v":1,"op":"stop"}` | Requests worker shutdown, drains the writer and verifies the capture. |
| `{"v":1,"op":"status"}` | Returns state, configuration, file path, complete blocks covered by a successful stream flush, and the last acquisition error. |
| `{"v":1,"op":"recording"}`, `{"v":1,"op":"error"}` | Return the same status object. |
| `{"v":1,"op":"latest"}` | Adds eight arrays of volt samples, sequence, timestamp in seconds and per-channel sample rate in Hz. Empty arrays mean no data for that channel. |
| `{"v":1,"op":"measurements"}` | Returns the number of samples used (`points`), minimum, maximum, mean, RMS, peak-to-peak (V) and estimated frequency (Hz) per active channel. Inactive channels are null. |

The service retains up to the first 4,000 samples per channel from a batch at most once every 100 ms. The display response uses up to 512 samples. Measurements use the retained window and are calculated on request. Frequency uses the distance between rising edges. When fewer than two rising edges occur, the estimator uses falling edges with the same hysteresis thresholds. The first observed level establishes the initial state. A window with fewer than two edges of either single polarity reports zero.

Reprocessing 513 physical CH1 windows of 666 points at 400 kSa/s recovered 1,000 Hz in all 509 windows previously reported as zero. The four short-period windows kept their original estimates. Using just the first 512 points left those same 509 estimates at zero. In a live Windows IPC session all 24 distinct observed snapshots returned 1,000 Hz with 666 measurement points. The display returned 512 points, and an independent reader verified the 58 recorded blocks. A preceding run at the same setting encountered invalid ADC data and preserved 12 verified blocks. Files and scripts are in `.work/long-trigger-20261123-092445/`.

### Displaying measurements in Qt

Every full `latest` reply includes a string `preview_revision`. A client that already has the desired fields for that revision can send the string back as `if_preview_revision`. On a match, the service returns current status and the revision and skips copying samples, calculating statistics and serializing the arrays. A new batch or session reset changes the revision. Qt clears its saved revision on each connection. A client requesting additional fields for the same snapshot should omit the condition.

On Windows, 24 paired queries of the final preview from a verified eight-block USB recording used eight channels and 500 display points per channel. With measurements requested, median reply sizes were 89,124 bytes for a full reply and 363 bytes for a matching revision. Median client round trips, including Python JSON decoding, were 5.09 ms and 0.10 ms. This measures repeated reads of a stationary preview. Logs and script are in `.work/preview-revision-20261123-093354/`.

A Qt viewer requests `{"v":1,"op":"latest","include_measurements":true}` so the trace and measurement panel refer to the same sequence. This returns the ordinary `latest` arrays plus the per-channel `measurements` array from the same retained batch. Plain `latest` keeps its existing payload. When an earlier daemon omits the measurements, Qt computes them from the available display samples.

In the Qt integration test at 200 kSa/s, the controller reported 100 Hz on simulated CH2 with only 512 points in the displayed trace. On the Windows USB bench the combined IPC request returned 1,000 Hz for CH1 across 26 distinct sequences with six active channels, using 666 points for statistics and 512 for display. All 58 blocks passed independent verification. An earlier run stopped at an invalid ADC window and retained 29 verified blocks. Local records in `.work/qt-measurements-20261123-093136/`.

### Trigger edge

For USB Triggered acquisition, pass `--trigger-edge falling` on the CLI or set `"trigger_edge":"falling"` in the IPC configure request. The default is `rising`. Status reports the selected edge. Use `--trigger normal` (IPC `"trigger":"normal"`) to wait for the signal to cross the threshold. Qt preserves the edge when editing the channel mask in Triggered mode.

On Windows, three consecutive recordings on one IPC connection used eight active channels, 100 kSa/s per channel and the 1 kHz CH1 reference. The rising, falling and rising settings produced 9, 9 and 8 verified windows. Subtracting the median of CH1 points 239–244 from that of points 254–259 (zero-based) gave +195.5 to +197, −196.5 to −195.5 and +196 ADC counts, respectively. Bench files are in `.work/headless-edge-20261123-093921/`.

### Selecting physical inputs

On Windows, three USB recordings kept CH1 and CH2 active and used natural triggering. CH1 carried the 1 kHz reference. Selecting CH1, CH2 and then CH1 on the same IPC connection produced 39, zero and 37 blocks in roughly two seconds per session. Both nonempty recordings passed independent verification. Stopping the middle session returned the existing zero-block error and left a valid-size 64-byte header. This checks source selection with the reference on CH1. Positive edge detection on CH2 requires applying a known signal there. Files and script are in `.work/headless-source-20261123-094123/`.

While Qt is waiting for a service reply, a newer pending configuration replaces the preceding unsent configuration. Start and stop retain their order relative to configuration changes. If the daemon rejects a configuration, Qt discards a start queued immediately after it and displays the error. In the Windows integration test, three rapid channel-mask edits followed by Start previously left the recorder idle. The test now verifies the final selection (CH2 and CH8) in the daemon status and the LSREC header. It also checks that rejecting a simulated Scan configuration leaves the service idle.

A configure request accepts either `channels` (a count starting at CH1) or `channel_mask` (an integer from 1 through 255). Bit 0 selects CH1 and bit 7 selects CH8. For example, `{"v":1,"op":"configure","device":"usb","channel_mask":138,"rate":1,"storage":"raw","mode":"triggered"}` selects CH2, CH4 and CH8. The equivalent CLI option is `--channel-mask 138`. USB Triggered defaults to the lowest selected input. To trigger on another active input, use the one-based CLI option `--trigger-channel 1..8` or the integer IPC field `trigger_channel`. Status includes that field for an explicit selection. If a Qt mask edit disables the explicit source, the recorder uses the lowest remaining input. Status returns both the effective mask and the active count. Preview and measurement arrays retain their eight physical positions.

In Qt Quick, open **Aquisição** while the service is idle and select the individual CH1–CH8 checkboxes. The dialog opens with the service device, rate and input selection. Editing the channel mask on the same device preserves its storage format, acquisition mode and trigger options. The trace controls outside the dialog affect this viewer only. A viewer that attaches to an ongoing session uses the physical inputs reported by the service.

For USB Triggered acquisition, the **Disparo** row selects automatic or normal triggering, rising or falling edges, and an active physical input. **Primeiro ativo** follows the lowest enabled channel as the mask changes. Confirm the dialog to apply the selections together.

**Pré-disparo (%)** sets the requested position within the capture window. At the maximum rate the control is fixed at 50%. At another rate, editing the percentage preserves the selected rate and offers the maximum rate again when the percentage returns to 50%.

For USB acquisition, **Faixa de entrada** selects an enabled physical input and its nominal voltage range. Edits take effect together on OK. IPC clients can include `"channel_ranges":{"1":"2.5V","8":"400mV"}` in a configure request with CH1 and CH8 enabled. Active inputs omitted from the map use ±20 V. An invalid input or range rejects the entire configuration. Status reports only overrides, and the LSREC header records the effective range for every active input. The Qt dialog offers range editing when the service advertises the map in its replies.

On the Windows bench, an IPC client recorded 33 verified raw blocks on CH1 at ±2.5 V and 35 after restoring ±20 V. At each range the LSREC header contained the requested code and the 512 preview points matched the nominal conversion of the same file block within 10 µV. Both full-window measurements reported 1 kHz. Bench files are in `.work/ipc-range-20261123-103243/`.

For all USB modes, **Aquisição** displays the nominal rate per channel beside the aggregate rate selector. It updates locally as you edit the inputs, mode or clock. For example, at 800 words/s in Scan, selecting CH1 alone gives 800 Sa/s per channel and selecting CH1, CH4 and CH8 gives 200 Sa/s per channel. Press OK to apply the settings.

In all three USB modes, select **Gravar ADC bruto** to store each 12-bit ADC reading in a 16-bit word for later reprocessing. Clear the checkbox to store floating-point volts. The simulator records volts.

During raw USB recording the acquisition callback and recording queue carry ADC counts. Only windows accepted for preview (at most one per 100 ms) convert up to 4,000 points per channel to nominal volts, using the same channel settings as voltage recording. On the Windows bench, a CH1 session verified all 31 raw blocks. For sequence 30, all 512 displayed points and the minimum and maximum over 4,000 points matched the nominal conversion from the corresponding file payload within 10 µV. The preview reported 1 kHz. Bench files are in `.work/raw-preview-20261123-101025/`.

Two physical CH1 sessions from the Windows headless CLI each recorded 8,000 points in two naturally triggered blocks at 800 kSa/s. Raw storage used 16,136 bytes and volts used 32,136 bytes, including 136 bytes of headers in each file. Both passed sequence and CRC checks with zero reported overruns. Bench files are in `.work/storage-pair-20261123-094756/`.

The acquisition dialog selects the service mode and lists the rate indices that the recorder accepts for that device and mode. USB Triggered uses the measured aggregate clock table. Roll and Scan show aggregate words per second. The live preview shows samples per second for each active channel. A Triggered configuration with pre-trigger other than 50% omits the fixed-center 2.4 MSa/s setting.

With CH1, CH4 and CH8 active on the Windows bench, the Qt viewer displayed 802.4 Sa/s per channel in Roll at 4012 words/s and 200 Sa/s per channel in Scan at 800 words/s. Closing the viewer allowed both recordings to continue. Independent verification found 96 Roll blocks and 108 Scan blocks with matching counts, sequence and CRC. Bench files are in `.work/qt-modes-20261123-083940/`.

On Windows, two software-rendered viewer processes attached successively to the same USB recording of CH2, CH4 and CH8 with CH1 disabled. Both displayed 512 points from CH2 at 200 kSa/s per channel. Recording continued after each viewer closed. All six blocks passed independent verification. Qt's offscreen touch test exercised the CH8 selector at compact window size. Logs are in `.work/qt-sparse-20261123-083635/`.

On the Windows bench, the CLI recorded exactly 1037 points per channel across two Triggered blocks with mask 138. USB Roll and Scan also reached their requested limits with CH1 disabled. The named-pipe service recorded masks 138, 137 and 255 in succession, with three, 19 and 19 blocks verified independently. The masks in every file and block matched the physical indices reported by preview and measurements. Scripts and recordings are in `.work/headless-mask-20261123-083148/`.

States are `idle`, `starting`, `recording`, `stopping`, `finished` and `error`. Sequence and block counts are decimal strings to preserve 64-bit values. An unknown per-channel clock is reported as zero. An invalid request returns `ok: false` and a diagnostic.

For USB Triggered acquisition, an optional `trigger` string in `configure` selects `auto` (the default on every new configuration) or `normal`. Status reports the effective selection. In auto, the host can issue one software trigger per window after 500 ms if the scope is still waiting. In normal, it waits for a natural trigger until the client stops acquisition. The CLI uses the same settings, for example `librescope_acqd --device usb --mode triggered --trigger normal --channels 1 --duration 5 --output ch1.lsrec --verify`. A timed recording with zero blocks returns an error. Omit the trigger field for simulation, Roll and Scan.

USB Triggered accepts an integer `pre_trigger_percent` in the range 0–100 in a configure request. The CLI equivalent is `--pre-trigger 37`. Each configuration defaults to 50%, and status reports the selected percentage. Rate index 0 supports 50% only. At 100% on rate indices 1, 2, 3 and 7, the backend places the trigger as close to the end as the hardware permits. When the first bank would fill the entire buffer, it reserves two points per physical lane for the second bank and adjusts the acquisition times to the actual split. The percentage refers to the useful depth of the timebase. [Physical measurements](../reverse-engineering/usb-protocol.md#janela-horizontal-em-triggered)

After a failed recording, read the diagnostic with `error`. Once the cause is resolved (for example, the recording directory is available again), send `start` on the same connection. The new session gets a new path, clears the previous error and starts its block count at zero. To verify its file after recording, run `librescope_acqd --verify-file <path>`.

On 2026-11-23, a Windows named-pipe client used the physical Hantek with CH1, raw ADC and 800 kSa/s. It stopped a normal-trigger recording after three seconds with zero blocks. On the same connection it configured auto, started another three-second recording and obtained five blocks. The final state was `finished` with an empty error. A separate `--verify-file` pass confirmed all five blocks. The local bench files are in `.work/ipc-trigger-20261123-010454/`.

Preview publication is limited to one batch per 100 ms and its first 512 consecutive samples per channel. The acquisition callback can skip a display update when a client is reading the previous snapshot. The recording queue handles the full acquisition independently. Preview measurements describe the displayed interval and can miss slower oscillations.

## Observing a physical USB session from Qt Quick

Status and configure replies include `configured_channel_rate_hz`, the nominal rate at each active input for the selected mode, clock and physical scan width. This field is available before the first trigger. The separate `sample_rate_hz` in a full preview describes that snapshot, including when the service retains an earlier recording's preview. On the Windows bench, five enabled USB channels at rate index 1 gave 800,000 / 6 Sa/s per channel. The configured rate agreed with the LSREC header both while CH2 waited without a trigger and when CH1 delivered two verified blocks. The CH2 preview had no samples and a snapshot rate of zero. Bench files are in `.work/configured-rate-20261123-102441/`.

An IPC stop wakes the acquisition control thread even when the instrument is waiting for a trigger. On the Windows bench the client sent stop 100 ms after observing the recording state, then polled every 5 ms for the final state. With normal triggering on CH2 and no trigger observed, two runs took 405.5 and 414.4 ms before the change and 13.1 and 18.7 ms after it. All four files contained only the header and reported zero blocks. With CH1 connected to the reference, stop took 408.2 ms before and 12.9 ms after, with eight and one verified blocks respectively. These timings include device shutdown and finalization as observed by the client. Bench scripts and recordings are in `.work/ipc-stop-20261123-095941/` and `.work/ipc-stop-new-20261123-100030/`.

When an IPC stop completes cleanly before the first sample block, status reports `state=error`, `blocks="0"` and an error beginning with `[SEM DADOS]` that identifies the requested stop. A timed CLI acquisition that ends cleanly without a block also reports `[SEM DADOS]` and exits with code 1. Device, queue and file errors take precedence. The Windows bench reproduced both empty cases on CH2 and verified a subsequent CH1 recording in the same IPC service. Bench files are in `.work/no-samples-20261123-100254/`.

Start the headless service, configure and start a recording through IPC, and point `LIBRESCOPE_ENDPOINT` at that service. Running `test_quick_smoke --observe-service` loads the application's QML window, waits for a CH1 snapshot, checks that showing CH1 changes pixels inside the waveform, and closes the window. The observer issues no recording control commands. Use an independent IPC connection to compare the file path and growing block count after the observer exits.

On Windows with Direct3D 11, a daemon built without Qt recorded eight raw USB channels in Triggered normal mode at 800 kSa/s aggregate. Two successive Qt client processes attached to the same recording and rendered 500 CH1 points at 100 kSa/s in a 1240×780 window. After each window closed, the block count advanced from 7 to 23 and from 40 to 55 respectively. An explicit IPC stop finalized all 64 blocks; a separate verification against the final count passed. Local logs are in `.work/qt-usb-observer-20261123-012718/`. The standard visual smoke test also passed on Direct3D 11. The initial offscreen run with the Qt Quick software backend failed its ground-marker pixel check.

The software backend now paints the oscilloscope layers using the same projected vertices as Direct3D/OpenGL, including the grid, ground markers, trigger line and analog channels. It uses a single-device-pixel pen for the waveforms. With the wider GPU-style pen, replaying the dense synthetic fixture exceeded the 15-second visual test deadline. The single-pixel implementation passed the same test in 3.81 s in the Windows VM. This measures the test runtime rather than a display frame rate. The dedicated `TestQuickSoftwareSmoke` runs offscreen and checks marker position, zoom, pan and touch controls.

With software rendering and the physical Hantek, two viewer processes displayed CH1 (500 points, 100 kSa/s per channel). After each window closed the daemon continued writing. It verified all 48 recorded blocks. The bench logs are in `.work/qt-raster-20261123-013021/`. Display performance and touch input on Raspberry Pi hardware still require on-device measurement. [Qt render node API](https://doc.qt.io/qt-6/qsgrendernode.html)
