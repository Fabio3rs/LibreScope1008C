# Local acquisition service, protocol v1

Start the service in a terminal and give it an existing recording directory.

```sh
librescope_acqd --serve librescope .
```

The service starts idle. In Qt Quick select **Serviço local**, open **Aquisição**, choose the simulated or USB source and click **Iniciar**. Closing the window or switching to replay disconnects the viewer while recording continues. The **Parar gravação** button requests a flush and streaming verification. A new start creates a unique capture file. Press Ctrl+C to stop the service. It drains and verifies any active recording before exiting. Exit code 1 and a diagnostic on stderr indicate a failed last recording.

The service requires Qt 6 Core and Network. The ordinary acquisition CLI also builds on systems without Qt. The GUI defaults to the service named `librescope`. Set `LIBRESCOPE_ENDPOINT` for another name.

## Wire format

Use a local socket with one UTF-8 JSON object per line and a maximum request size of 4096 bytes including the newline. On Windows the named pipe is `\\.\pipe\librescope-v1-NAME`. On Unix the socket and lock share the user-private directory `$XDG_RUNTIME_DIR/librescope-v1/` (or Qt’s validated per-user runtime fallback). The socket filename is `NAME`. Both directories must belong to the current user with mode 0700. The server restricts access to the current user. Replies are ordered per connection and contain `v`, `ok` and the operation result. Clients should wait for a reply before sending their next request.

| Request | Reply or effect |
|---|---|
| `{"v":1,"op":"configure","device":"sim","channels":2,"rate":3,"storage":"volts","mode":"triggered"}` | Sets the entire configuration while idle. Device is sim or usb. Channels 1–8 start at CH1. Rate is a CLI index. USB Triggered accepts 0–9, USB Roll accepts 8–10, and USB Scan accepts 10. Simulation accepts Triggered or Roll with indices 0–9. Storage is volts or raw (USB only). |
| `{"v":1,"op":"start"}` | Starts one recording asynchronously and returns its path. Poll status to distinguish success from acquisition or disk errors. |
| `{"v":1,"op":"stop"}` | Requests worker shutdown, drains the writer and verifies the capture. |
| `{"v":1,"op":"status"}` | Returns state, configuration, file path, blocks written and last acquisition error. |
| `{"v":1,"op":"recording"}`, `{"v":1,"op":"error"}` | Return the same status object. |
| `{"v":1,"op":"latest"}` | Adds eight arrays of volt samples, sequence, timestamp in seconds and per-channel sample rate in Hz. Empty arrays mean no data for that channel. |
| `{"v":1,"op":"measurements"}` | Adds per-channel minimum, maximum, mean, RMS, peak-to-peak (V) and estimated frequency (Hz) on the latest preview. Inactive channels are null. |

States are `idle`, `starting`, `recording`, `stopping`, `finished` and `error`. Sequence and block counts are decimal strings to preserve 64-bit values. An unknown per-channel clock is reported as zero. An invalid request returns `ok: false` and a diagnostic.

Preview publication is limited to one batch per 100 ms and its first 512 consecutive samples per channel. The acquisition callback can skip a display update when a client is reading the previous snapshot. The recording queue handles the full acquisition independently. Preview measurements describe the displayed interval and can miss slower oscillations.
