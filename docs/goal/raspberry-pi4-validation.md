# Hardware Validation on Raspberry Pi 4

Incremental recording of the trials in the Raspberry Pi 4 with the Handek 1008C and the 1024×600 screen connected to the Pi itself. The summary for who you will install is in the [Raspberry Pi guide](../architecture/raspberry-pi-compatibility.md). The 2 round (file with RAM roof, second-plan sync, physical soak of 1 h, GUI ↔ service and experimental compression) is in [`raspberry-pi4-production-validation-round2.md`](raspberry-pi4-production-validation-round2.md). Captures, logs and CSVs are outside the Git, in `~/librescope-pi4-evidence/` and `~/gravacoes/` in the Pi.

Classification used in the tables: **physician** (Hantek real no Pi), **simulator** (`--device sim` no Pi), **automated** (CTest no Pi), **partial**, **operator** (depends on physical intervention) and **instrument** (depends on external reference).

## 1. Ambiente

| Item | Valor |
|---|---|
| Placa | Raspberry Pi 4 Model B Rev 1.5, 8 GB, 4 Cortex-A72 cores |
| System | Raspberry Pi OS Bookworm ARM64, kernel `6.12.47+rpt-rpi-v8`, glibc 2.36 |
| Armazenamento | Pendrive SanDisk Ultra Fit (`0781:5583`, USB 3.2) in `/dev/sda2`, ext4 `noatime`, in the USB bus 3; the system also runs on it |
| Compilador | System Clang 22.1.8, LLD 22.1.8, libstdc++ 12.2, CMake 3.25.1, Ninja 1.11.1 |
| Bibliotecas | libusb 1.0.26, Qt 6.4.2 (pacotes do Bookworm) |
| Hantek | `0783:5725`, firmware ARM 1.9, full-speed (12 Mb/s) in the USB 2 hub of VL805 |
| Signs on the bench | CH1 and CH8 at the compensation output of the device itself (quadred about 1 kHz, −0,15 to 2.05 V); CH2–CH7 without signal |
| Graphical session | Wayland, composer `wayfire`, `WAYLAND_DISPLAY=wayland-1`, output HDMI-A-1 to 1024×600 and 60.95 Hz |

Initial review: `dfc5baac`.

## 2. Native compilation and testing

Build headless Release (`-DLIBRESCOPE_BUILD_GUI=OFF`, Clang 22, LLD) from clean checkout: 7 min 51 s with four processes without error. Bookworm libstdc++ 12 has met all the code C++23 used (including `std::expected`). Warnings: 11 `-Wunqualified-std-cast-call` in `vendor/json11`, 4 `-Wdefaulted-function-deleted` and 2 `-Wunused-private-field` in `include/hantek/core/block_pool.hpp`. None points portability error.

CTest: 47 of 48 passed, with `TestJsonLocale` ignored (test location is not installed). `TestManualSoakWorkflow` failed once in parallel and passed in four repetitions. The cause was reproduced with artificial load of CPU and disk: the segment synchronization when rotating (`--sync-on-close`) blocked the recorder by 1.1 s, and the row of 64 blocks filled with the simulator 100 blocos/s. The daemon stopped with `Buffer overflow` and 1 code, as the `stop` policy requires. The same cause interrupted long physical capture (section 5.3) and was corrected in `cdad2fb7`; after that, the suite passed three times in a row with `--parallel 4`.

Build with GUI (Qt 6.4.2, whether or not compiler): 16 min 45 s with four processes. With Bookworm Qt, `TestQuickSmoke` and `TestQuickSoftwareSmoke` failed with segmentation failure when opening the export dialog. Bookworm `qml6-module-qtquick-dialogs` package does not install `Qt.labs.folderlistmodel`, which the non-native `FileDialog` depends on, and Qt 6.4.2 accesses the implementation that it did not load. The application would drop when opening any file dialogue. DEB and CI already listed `qml6-module-qt-labs-folderlistmodel`; the installation lists of the README and the Pi tab no (`1a1df75a`). With the module, the two tests pass in about 20 s each (12.8 s in x86-64), and the 25 s limit was extended to 60 s. Suite with GUI: 68 of 69 passed, with `TestJsonLocale` ignored.

## 3. USB

| Verification | Result | Classe |
|---|---|---|
| udev rule and group `plugdev` | `99-hantek1008c.rules` installed; `crw-rw---- root plugdev` node | physical |
| `librescope_doctor` e `--protocol` sem root | 0 errors; claimed 0 interface; firmware ARM 1.9; libusb 1.0.26 | physical |
| `--inspect-usb --calibration` | Tables read; see section 9 | physical |
| 25 openings and closings followed | 25/25 in 0.72 s; no messages in `dmesg` | physical |

`temperature_protocol_value` read 341,4 at first opening after boot and 13,2 after first acquisition. The origin of this difference was not investigated.

## 4. Physical Acquisition

### 4.1. Roteiro existente

`scripts/linux/check-hantek-usb.sh` passed: Triggered to 800 kSa/s with 141 windows, Roll to 401 Sa/s with 458 blocks and Scan to 800 Sa/s with 288 blocks, CH1, Raw16, 5 s by mode. Check without gaps, overruns or queue losses.

### 4.2. Matriz Triggered

0–9 indices with 1, 2, 4, 6 and 8 channels, automatic triggering, Raw16, 4 s (7 s in the 8 and 9 indexes). 50 sessions passed the check, without gaps, overruns or queue losses. Rate is that of the ADC per channel within the window; rate delivered divides the samples recorded by session duration and includes the dead time between windows.

| Contents | Channel Nominal (1 / 8 channels) | Janelas/s (1 canal) | Channel delivered with 1 channel | Covered time fraction (1 channel) |
|---|---|---|---|---|
| 0 | 2.4 MSa/s / 300 kSa/s | 28,5 | 114.0 kSa/s | 4.7% |
| 1 | 800 / 100 kSa/s | 28,3 | 113.0 kSa/s | 14% |
| 2 | 400 / 50 kSa/s | 24,5 | 97.9 kSa/s | 24% |
| 3 | 200 / 25 kSa/s | 19,8 | 79.0 kSa/s | 40% |
| 4 | 75 / 9,375 kSa/s | 11,3 | 45.0 kSa/s | 60% |
| 5 | 37,0 / 4.63 kSa/s | 7,0 | 28.0 kSa/s | 76% |
| 6 | 17,9 / 2.23 kSa/s | 3,8 | 15.0 kSa/s | 84% |
| 7 | 7,94 / 0.99 kSa/s | 1,75 | 7.0 kSa/s | 88% |
| 8 | 4,0 / 0.5 kSa/s | 0,86 | 3.43 kSa/s | 86% |
| 9 | 2,0 / 0.25 kSa/s | 0,43 | 1.71 kSa/s | 86% |

USB/IP of the WSL2 would reach about 3 windows per second; in the Pi, with native USB, until 28.

Final scans (`triggered_stale_final_scans`): with four channels, the 2 and 3 (A3=0x12 and 0x13) delivered 999 points per window; with six, 664; with eight, 498. In the other indexes the windows came in one piece (1000, 666 and 500). This confirms in ARM64 the rule already measured in x86-64. The three yet unmeasured bases (0x0F, 0x18 and 0x19) follow pending, because the verification of the old word needs of noise-free channels with the trigger (operator).

### 4.3. Roll e Scan

Roll in the 8, 9 and 10 indexes and Scan in the 10 index, with masks 1, 2, 3, 15, 63, 255 and non-continuous 129, 85 and 160; 6 s, Raw16. All 44 sessions recorded and verified. A single Scan session had a gap (section 4.4).

| Mode, index | Nominal with 1 / 8 channels | Delivered with 1 / 8 channels | Blocos/s |
|---|---|---|---|
| Roll 8 | 2.006 / 445.8 Sa/s | 1.984 / 440.9 Sa/s | 88–140 |
| Roll 9 | 1.003 / 222.9 Sa/s | 994 / 220.8 Sa/s | 90 |
| Roll 10 | 401 / 89.1 Sa/s | 398 / 88.3 Sa/s | 44–90 |
| Scan 10 | 800 / 100 Sa/s | 547–795 / 82–97 Sa/s | 34–64 |

In Roll the rate delivered is 0,5–1% below nominal because the session includes the match. In Scan the difference is greater because the first block only arrives after the 1.87 s deadline between `C0` and `C2`.

### 4.4. Scan package isolated in the match

In the Scan session with 1 mask, the first `C9` count was 2,992 bytes. The backend isolated the package, recorded the 0 sequence as discarded and recorded a gap in the sample index 0, with the message `[LACUNA] Sequencia esperada 0, retomada 1`. The verification classified the file as `GRAVACAO COM LACUNAS` and the process ended with 0 code. In more 16 Scan (8 with a channel and 8 with eight), the first counts were 8, 1.168 and 2,800–2,912 bytes, without isolation. In Pi the case appeared in about 1 of 25 Scan matches. In Windows it had not been played. The contents of these 2,992 bytes are still unexplained ([usb-protocol.md](../reverse-engineering/usb-protocol.md)).

### 4.5. Disparo

CH1 with square, index 3 (200 kSa/s), 3 s per session. The column shows the position of the border closest to the center of the 4,000 points window.

| Settings | Windows | Border position |
|---|---|---|
| Normal, ascent, 1.0 V | 56 | 1998 (38), 1996 (15) |
| Normal, descent, 1.0 V | 57 | 1998 (38), 1996 (12) |
| Pre-fire 27% / 73% | 37 / 39 | 2078 / 1918, i.e. 1080 and 2920 module the period of 200 points |
| CH8 as source, descent, 129 mask | 57 | 999–1000 of 2.000 |
| Tracks 400 mV, 2.5 V, 20 V, 0.2 V level | 59–60 | 1998 |
| Inverted CH1, level −1.0 V | 58 | ascent border in the inverted domain in the center |
| Single, normal | 1 | 1998; trailer `SingleCompleted` |
| Single, automatic, level 3.0 V (above signal) | 1 | forced window; `SingleCompleted` |
| Normal, level 3.0 V | 0 | code 1, `[SEM DADOS]` |
| Automatic, level 3.0 V | 5 | one window every ~600 ms, by forced firing |

In the range of 400 mV the CH1 saturation in 0.409 V, as expected for a square of 2 V.

Correction: before, the normal session without firing ended only with `[SEM DADOS]`, equal to a communication failure. The daemon now informs the channel, level and edge and suggests `--trigger auto` (`b066b56f`, with `TestAcquisitionStateMachine` regression).

## 5. Recording and Recovery

### 5.1. Closing by signal (simulator)

Eight channels, Float32, rotation by size (2 MB), `--sync-on-close`, 4 s.

| Signal | Code | Manifesto | Auditoria |
|---|---|---|---|
| SIGINT | 0 | final, 13 segmentos | approved, 0 gaps |
| SIGTERM | 0 | final, 13 segmentos | approved, 0 gaps |
| SIGKILL | 137 | `Interrupted`, 12 segmentos | ver abaixo |

After the SIGKILL, the last segment ended with an incomplete block (status `Corrupted`, `Incomplete final block`). `librescope_recovery` recovered the 7 valid blocks (28,000 samples per channel) in a new file. `--rebuild-manifest --skip-damaged` produced a manifesto with the 12 intact, exportable segments (768,000 samples per channel). The auditor rejects this manifesto in checkpoint mode because it omits the last segment, and refuses the manifesto without `--skip-damaged` because the last segment has no complete final block. Replace, in a copy, the segment broken by the recovered one made the entire session exportable (796,000 samples per channel), but the auditor continues to refuse the terminal gap.

The auditor now accepts this case explicitly: with `--checkpoint --allow-interrupted-tail`, a reconstructed manifesto with `--skip-damaged` can omit only the last segment, provided it has session identity, size, CRC of coherent file and sequence and a single broken end block. The segment appears in `omitted_torn_tail`, out of totals (`ce0bba6d`, with `TestSoakManifestAudit` regression). In the above session: 12 segments, 192 blocks, 768,000 samples per channel and `omitted_torn_tail` samples with 7 blocks and 28,000 samples.

### 5.2. Export (simulator)

SIGINT session of 13 segments, CH1 and CH2, 1,6 million samples per channel: CSV in 2.12 s (24.9 MB), TSV in 1.80 s, AMR in 0.44 s, all with RSS maximum below 4 MB. A clipping of 5,000 samples with `--time-ref absolute` took 0.12 s. `scope-csv` requires `--scope-template` with a CSV from `Scope.exe` itself, which the help did not say (`87fe6300`). There is no CSV from `Scope.exe` in the repository, so this format was left with only automated testing.

### 5.3. Long physical capture in Roll, eight channels

`tools/run_manual_soak.py capture` with the standards (Roll, 10 index, Raw16, 5 min rotation, `--sync-on-close`) and the 64 queue blocks from then, started at 02:18 UTC. During the capture, Pi also compiled the GUI and ran other tests on the same pendrive.

The capture stopped with code 1 after 2.514 s: full queue (64/64), six blocks refused and terminal gap registered in the segment 9. Slower rotation led 27 ms; what locked the recorder was a `fflush` periodic 1.59 s, while another process recorded with `fsync` in the same volume. With 44 blocos/s, 64 blocks covered about 1.5 s. The capture of 5 h 25 min registered in WSL2 had ended by the same saturation of the queue 64 blocks.

The nine segments passed through the audit by file, without corrupted blocks; the ninth has 5,122 blocks and the terminal gap. The 2 segments to 8 have exactly 26,649 samples per channel in 300 s each: 88.83 Sa/s delivered, against 89.11 Sa/s nominal (−0.32%). The difference is constant, without gaps, and reflects the device clock in relation to the host. The nominal table rate (802 palavras/s) should not be used as an exact time base.

Daemon resources, sampled each 10 s by 2.335 s: 4.90% of a core (36.5s user and 78.0s system, almost everything in the USB queries); RSS between 4,46 and 4.63 MB, without growth; PSS from 1,2 to 1.7 MB; 5 threads; 15.8 MB/h gravados; SoC to 47.7 °C, without throttling (`0x0`). The thread of USB made about 720 context changes per second for about 1,6 KB/s data (section 6).

Correction (`cdad2fb7`): The line ran through all the slots in the ring and grew each one to the size of the block. Thus, the retained memory reached the capacity × block even with a single block on hold. Now the queue returns to the 0 slot whenever it empties, and only the slots used by the largest accumulation grow. With the simulator (eight Float32 channels, about 33 KB per block) and rotation with each 10 s, the peak of RSS dropped from 321 MB to 30 MB with 4,096 blocks and 134 MB to 40 MB with 1.024. The pattern passed to 1,024 blocks in the daemon and the capture script; the systemd unit uses 4.096. In these same executions, the synchronization in rotation led from 2 to 10 s for segments of 6 to 30 MB on this pendrive. With 64 blocks, the simulator stopped by full queue at all attempts.

## 6. Purchase cost Roll and query cadence

In the long capture, the daemon's USB thread woke up about 720 times per second for 1,6 KB/s data: after each published block, the loop consulted the device again without pause and recorded blocks of about two lines. In `7e009249`, when the announced count fits in a package of 64 bytes, the loop waits 30 ms before the next query. Larger counts continue to drain in sequence.

Comparison in Hantek, Raw16, 20 s per session, two repetitions per combination. CPU of the process in seconds (user + system), voluntary context changes and bytes of file per sample:

| Roll | Antes | 30 break ms |
|---|---|---|
| Index 10, eight channels | 0,91–0.99 s; 16,5 mil; 4,27 B | 0,51–0.54 s; 7,8 mil; 3,67 B |
| Index 10, one channel | 1,39–1.40 s; 22,6 mil; 10,2 B | 0,51–0.54 s; 7,9 mil; 5,0 B |
| Index 8, one channel | 1,79–1.93 s; 32 mil; 4,5 B | 0.98 s; 15,6 mil; 3,1 B |
| Index 8, eight channels | 1,45–1.57 s; 25,7 mil; 2,9 B | no change (each query already drains several packages) |

The rates delivered were equal in all variants (e.g. 88,93–88.95 Sa/s in the 10 index with eight channels and 1,993.2 Sa/s in the 8 index with one channel), with no gaps. 10 and 20 ms were measured and were between the two columns. The live preview continues to receive about 32 blocos/s.

## 7. GUI on physical screen

### 7.1. Graphical session and rendering

The Wayland Pi wheel with `wayfire` (`DESKTOP_SESSION=LXDE-pi-wayfire`) on a HDMI output from 1024×600 to 60.95 Hz, with capacitive touch screen USB (`1a86:e2e3`). Screenshots were made with `grim` in the session itself, without Xvfb or forwarding SSH.

| Plataforma Qt | Backend do Scene Graph | Renderer confirmed by `QSG_INFO` | Quadros/s | Range p50 / p95 / p99 / max. | Process CPU | RSS |
|---|---|---|---|---|---|---|
| Wayland (`qt6-wayland`) | OpenGL ES 3.1, `threaded` loop | Broadcom V3D 4.2.14, Mesa 24.2.8 | 31,3 | 32 / 34 / 42 / 47 ms | 46% of a core | 165 MB |
| XCB via Xwayland | OpenGL | V3D 4.2.14 | 31,3 | 32 / 34 / 39 / 46 ms | 44% | 166 MB |
| Wayland | Vulkan (`QSG_RHI_BACKEND=vulkan`, v3dv) | V3D | 31,3 | 32 / 34 / 41 / 45 ms | 42% | 167 MB |
| Wayland | Software (`--software`) | — | not measured | — | 46% | 107 MB |

Conditions: kiosk mode, four-channel internal simulator, 20 s per line, with long capture of 5 section in progress. The renderer spends about 1 ms per frame, and the cadence of about 31 quadros/s comes from data update, not from GPU. With the acquisition paused, GUI used 0.00% of CPU in 15 s. Profile with `perf` (10 s): half in the rendering thread, especially in the Table driver (`libgallium`, 21.5%); in the main thread, the QML (15%) engine and the generation of senoids from the simulator itself (`sinf`, 9.5%). Collecting the measurement table did not change the cost (45.6% versus 47.0%).

### 7.2. Problems encountered and corrected

| 1024×600 screen problem | Correction |
|---|---|
| `TestQuickSmoke` crashed (segmentation failure) and the application would fall into any file dialogue: missing `Qt.labs.folderlistmodel` | Package in installation instructions; 25 test limit for 60 s (`1a1df75a`) |
| Without `qt6-wayland`, Qt drops to XCB via Xwayland | `qt6-wayland` in the instructions; DEB already recommends it |
| 1240×780 window partially opened off the screen without the toolbar | Opens maximized when default size does not fit (`36576fad`) |
| Double title bar on Wayland (wayfire and Qt) | Qt decoration off under wayfire, except explicit configuration (`36576fad`) |
| Icons (.. . . . emojis) appeared as empty squares | Dependency of `fonts-symbola` (`36576fad`) |
| Table of measurements occupied lines with off channels and cut the assets | Only active channels occupy line (`36576fad`) |
| White Service Dialogue; Selection Box Labels and Unreadable Report Fields | Theme palette in the three dialogues (`a17c1830`) |
| Double tap waveform did not restore zoom and displacement | Restore moved to the area receiving touch, with test (`c4ee0629`) |

### 7.3. Modo kiosk

`hantek_quick --kiosk --no-cursor` occupied the 1024×600 without decoration and without cursor. The interaction used a virtual touch screen created with `uinput` (`python3-evdev`): the ringtones pass through the kernel, libinput, wayfire and Qt, like those of the panel, but still being **synthetic events**. Touch the finger on the real panel stays for the operator.

Verified by synthetic touch on the physical screen: function menu, analysis (FFT with live spectrum, MATH, X–Y, REF), T/V cursors with readings, vehicular diagnostics, generator editor (without activating outputs), service configuration, sessions, reports (with drag scrolling to export button), capture dialog, preferences, collecting the channel panel (the waveform area passes to about 920 px), zoom by button, drag offset, double tap to restore and the switch between kiosk and window. All dialogs fit on the screen. Dialogues close with a touch off them. The file dialogue is the non-native Qt, in clear theme, and opens in the work directory.

Limitations: Numeric fields with buttons − and + do not have keyboards on the screen, so large values require many touches; the numeric keyboard exists only at the shooting level USB. The clamp gesture has not been tested (the virtual screen has a single contact point).
