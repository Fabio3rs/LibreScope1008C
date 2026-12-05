# Touch and Kiosk Operation on Raspberry Pi
## LibreScope1008C — Automotive Oscilloscope Qt Quick Scene Graph

This guide describes the touch-first interface, kiosk mode and tactile input configuration designed for **Raspberry Pi 3B+ and 4**.

> **State in 28/11/2026.**No item of this guide was executed in Raspberry Pi or physical touchscreen. The gestures and layouts were exercised with input synthesized by Qt Test, offscreen and WSLg ([C14 evidence](../goal/consolidation-evidence.md)). System settings (udev, systemd, `eglfs`) are examples to validate. The general state of Pi is in [`raspberry-pi-compatibility.md`](raspberry-pi-compatibility.md).

---

## 1. Supported Hardware and Screen Target

| Screen Type | Typical Resolution | Bus / Interface | Controlador Touch | Driver / QPA |
|---|---|---|---|---|
| **Display Touch Oficial Raspberry Pi (DSI 7")** | 800×480 | DSI + I2C | FT5406 (Capacitivo) | `vc4-kms-v3d` + `libinput` |
| **Display Waveshare / HDMI Touch 7"** | **1024×600** (Priority Target) | HDMI + USB | Goodix / Silicon Labs (Capacitivo) | DRM/KMS + `libinput` |
| **Display Resistivo Industrial (USB/SPI)** | 800×480 / 1024×600 | HDMI/SPI + ADS7846 | Single-touch resistivo | `tslib` / `libinput` with virtual buttons |
| **Desktop Monitor / Workshop Panel** | 1280×720 / 1920×1080 | HDMI | Multitouch óptico/capacitivo | Wayland (`wayfire`/`labwc`) ou X11 |

---

## 2. Initialization and Run Modes

### 2.1. Dedicated Automotive Kiosk Mode (No Desktop Environment X11/Wayland)
For countertop automotive instruments or embedded in the tool panel, the application starts directly on the KMS/DRM via `eglfs` backend:

```bash
# Execução direta com aceleração OpenGL ES 2.0/3.x e cursor invisível:
./hantek_quick --kiosk --no-cursor -platform eglfs
```

Memory consumption, frame cadence and latency of touch in this mode have not yet been measured in Pi.

### 2.2. Modo Desktop / Wayland
```bash
# Execução acelerada em janela ou fullscreen:
./hantek_quick --kiosk
```

### 2.3. Supported Command Line Options

```text
Uso: hantek_quick [opções]

Opções de interface e execução:
  --kiosk          Inicia em modo tela cheia dedicado (kiosk touch-first)
  --no-cursor      Oculta o cursor do mouse (para telas exclusivamente touch)
  --software       Força o backend de renderização por software do Scene Graph
  --help, -h       Exibe a mensagem de ajuda
```

---

## 3. Tactile Gestures and Banking Controls

### 3.1. Waveform Navigation
- **Pinch-to-Zoom (2 fingers):**Approximate or remove the time base continuously and anchored at the center of the gesture.
- **Horizontal Pan (1 finger / drag):** Displace the signal in time to inspect previous or later transients.
- **Double Tap:** Instantly restores the ideal frame (Zoom 1.0 and centralized Pan).
- **Floating Buttons (Single-Touch Fallback):** For single-touch resistive screens, the `+`, `−`, `◀`, `▶`, `1:1` and `✛` buttons on the lower side ensure complete operation with minimum touch targets of **48×48px**.

### 3.2. Retractable Panels and Vertical Space Optimization
- In compact resolutions (**1024×600** and **800×480**), the channel sidebar and the measurement panel have one-touch pickup buttons:
  - `[ ◀ / ▶ ]` button: Collect channel controls by expanding the useful width of the waveform.
  - `[ ▲ / ▼ ]` Button: Collect the measurement table for only a 28px compact status bar, maximizing the ignition signal reading area.

### 3.3. Touch Precision Cursors (T1, T2, V1, V2)
- Activate by `✛` button in the floating bar or menu.
- Enlarged tactile handles with visual identification by channel and color.
- Real-time measurement of $\Delta t$, equivalent frequency ($1/\Delta t$) and $\Delta V$.

### 3.4. Integrated Numeric Virtual Keyboard (`TouchKeypad`)
- Parametrization fields (e.g. trigger level, generator frequency) have integrated numerical keyboard tactile drive (`⌨`), eliminating the need for physical keyboard or external heavy dependencies in Raspberry Pi.
- Automatic validation of limits (`minimumValue`, `maximumValue`) and normalization of empty or incomplete inputs.

### 3.5. Kiosk Mode Alternance at Runtime (Runtime Toggle)
- **Upper Toolbar Button (`TouchButton`):** Displays `⛶ Kiosk` when in normal window and `🗗 Janela` when in full screen.
- ** Function menu (`FunctionSelectorDialog`):** Dedicated card `⛶ Modo Kiosk` accessible in any resolution.
- **Convenience Keyboard Shortcuts:**
  - `F11`: Switch between full screen kiosk and window mode.
  - `Esc`: Quit fullscreen/kiosk mode by returning to the frame in window.

---

## 4. System Configuration and Tactile Input (Raspberry Pi OS)

### 4.1. Touch Calibration and Rotation via `udev` and `libinput`
For touch screens USB or I2C which have inverted axles or need rotation 180°:

Crie `/etc/udev/rules.d/99-touchscreen.rules`:
```udev
# Rotação de 180 graus para touchscreen Goodix/Waveshare:
ENV{ID_INPUT_TOUCHSCREEN}=="1", ENV{LIBINPUT_CALIBRATION_MATRIX}="-1 0 1 0 -1 1"
```

To test tactile events in text mode without X11:
```bash
sudo libinput debug-events
```

### 4.2. Autostart Configuration (Systemd Kiosk)

To configure LibreScope1008C to start automatically when connecting Raspberry Pi:

1. Create `/etc/systemd/system/librescope-kiosk.service` file:

```ini
[Unit]
Description=LibreScope1008C Automotive Oscilloscope Kiosk
After=network.target

[Service]
Type=simple
User=pi
WorkingDirectory=/home/pi/LibreScope1008C
Environment="QT_QPA_PLATFORM=eglfs"
Environment="QSG_RHI_BACKEND=opengl"
ExecStart=/home/pi/LibreScope1008C/build/hantek_quick --kiosk --no-cursor
Restart=always
RestartSec=3

[Install]
WantedBy=multi-user.target
```

2. Activate and start the service:
```bash
sudo systemctl daemon-reload
sudo systemctl enable librescope-kiosk.service
sudo systemctl start librescope-kiosk.service
```

---

## 5. Performance

No performance measurement in Raspberry Pi. The previous version of this section reproduced a table of `benchmark_renderer` obtained in PC x86-64 (MinGW GCC 13.1, Qt 6.7) and concluded that Pi would have clearance for 60 quadros/s. This conclusion had no measurement in Pi and was removed. The results of PC are in [`performance-benchmarks.md`](performance-benchmarks.md), with the environment registered. The benchmark measures geometry preparation in CPU, without time of GPU or presentation cadence.
