# Migration to Qt Quick, QML, and the GPU-Accelerated Scene Graph

This document describes the architecture, technical decisions and guidelines for deployment of migration of **Hantek 1008C Native** from the legacy Qt Widget-based interface to **Qt Quick / QML** with direct rendering in **Qt Quick Scene Graph**.

---

## 1. Overview and Architecture Goals

The central objective of this migration is to provide a modern, fluid and responsive graphical interface, with accelerated rendering by GPU suitable for desktop environments and embedded (notably **Raspberry Pi 3B+, 4 and 5**), maintaining the strict separation between the instrumentation logic in C++23 and the declarative presentation layer.

### Northerly Principles:
1. **Logic and DSP strictly in C++23:** Acquisition USB, package decoding, ADC calibration, screen decimation, FFT radix-2, auto-mutilative windowing and diagnostics operate in C++ native compiled without overlay of interpreters.
2. **Interface Declarativa em QML:** Fluid layouts, buttons, toolbars, function selectors, dialogues and management of visual states implemented in QML / Qt Quick Controls 2 with dark automotive theme of high readability.
3. **Zero QPainter / Zero Raster Intermediate:**The waveform component (`WaveformSceneGraphItem`) and the digital generator (`GeneratorSceneGraphItem`) inherit directly from `QQuickItem` and implement `updatePaintNode()`, generating primitive `QSGGeometry` (`DrawLines`, `DrawLineStrip`) consumed by GPU via **Qt Rendering Hardware Interface (RHI)**.
4. **Coexistence and Stability:** The legacy Qt Widgets interface (`hantek_gui`) is preserved intact, allowing continuous cross validation, while the new interface (`hantek_quick`) operates autonomously.

---

## 2. Architectural Layer Diagram

```
+-----------------------------------------------------------------------------------+
|                            Hantek 1008C Native                                    |
+-----------------------------------------------------------------------------------+
|  Camada QML (Apresentação Declarativa)                                            |
|  - MainWindow.qml (Layout de instrumento escuro, barras de ferramentas)           |
|  - FunctionSelectorDialog.qml (Osciloscópio, Diagnóstico Automotivo, Gerador)      |
|  - VehicleDiagnosisDialog.qml (Presets originais Hantek extraídos dos binários)   |
|  - GeneratorDialog.qml (Gerador digital 8 canais, réguas 0°-720°, cursores T1/T2) |
+-----------------------------------------------------------------------------------+
                                         |
                                         | Q_PROPERTY, Slots e Sinais Qt
                                         v
+-----------------------------------------------------------------------------------+
|  Camada de Apresentação C++23 (Presentation Layer)                                |
|  - OscilloscopeController (Timebase, offsets, trigger, estatísticas e diagnósticos)|
|  - GeneratorController (Padrões digitais, CKP 60-2, sincronismo de fase, cursores) |
+-----------------------------------------------------------------------------------+
        |                                                          |
        | Dados Decimados                                          | Amostras Brutas
        v                                                          v
+------------------------------------+    +-----------------------------------------+
| Qt Quick Scene Graph               |    | Core C++23                              |
| - WaveformSceneGraphItem           |    | - SimulatedDevice / UsbDevice           |
|   * Grid Reticular 10x8            |    | - AmrParser / AmrWriter                 |
|   * Traço de Trigger e Marcadores  |    | - SignalProcessor (FFT, Janelamento)    |
|   * Canais 1 a 8 (QSGGeometry)     |    | - AutomotiveDiagnostics (Ignição/Injeção|
| - GeneratorSceneGraphItem          |    | - Protocol & Packet Decoding            |
|   * 8 Trilhas Lógicas Digitais     |    +-----------------------------------------+
|   * Cursores Temporais T1 / T2     |
+------------------------------------+
        |
        | Vértices & Shaders
        v
+-----------------------------------------------------------------------------------+
| Qt RHI (Vulkan / Direct3D 11 / OpenGL ES 2.0 / 3.x)                               |
+-----------------------------------------------------------------------------------+
```

---

## 3. Qt Quick Scene Graph Implementation

The `hantek::qml::WaveformSceneGraphItem` class is derived from `QQuickItem` with the `ItemHasContents` flag activated:

```cpp
setFlag(ItemHasContents, true);
```

### Node Tree Structure (`QSGNode`):
The `updatePaintNode()` method builds and synchronizes a hierarchical subtree in the GPU:
- **0 (Grid):** `QSGGeometryNode` with `QSGGeometry::DrawLines` topology, drawing the 10x8 reticle with calibrated divisions.
- **1 (Trigger Line):**`QSGGeometryNode` with `QSGGeometry::DrawLines` topology, rendering the dashed line of adjustable trigger level.
- **2 (Earth Markers):**`QSGGeometryNode` positioning the zero level indicators of each active channel on the side edge.
- **We 3 to 10 (CH1 to CH8 channels):** Each channel has its own `QSGGeometryNode` and `QSGFlatColorMaterial` with the official oscilloscope palette (Amarelo, Ciano, Magenta, Green, Orange, Electric Blue, Violet, Silver).

### High Performance Min/Max (Peak-Detect):
To avoid transfer and drawing bottlenecks of hundreds of thousands of points in GPU, the viewing algorithm applies Min/Max decimation linked to the physical width of the viewport in pixels:
- For $N$ amostras no buffer e $W$ pixels of horizontal width, each column of pixels calculates:
  $$\text{pixel\_min} = \min_{i \in [\text{start}, \text{end}]} s[i], \quad \text{pixel\_max} = \max_{i \in [\text{start}, \text{end}]} s[i]$$
- This envelope generates exactly $2 \times W$ vertices per channel. In Full HD resolution (1920x1080), an active channel generates maximum 3.840 vertices, and all 8 channels add maximum 30.720 vertices.
- **Basic Automotive Goods:**Short sail burning peaks (during sub-microseconds, such as the transients from 15 kV to 30 kV) **never lost by sub-sample**, fully preserving the visual diagnosis of the engine.

---

## 4. Implantation Strategy in Raspberry Pi

The Raspberry Pi 3B+ and the Pi 4 are the priority targets of the project. The table indicates the Qt RHI backends predicted for each GPU; none was executed in a Pi:

| Platform | GPU / SoC | API Recommended Graphics | Driver Linux / Mesa |
|---|---|---|---|
| **Raspberry Pi 3B+** | Broadcom VideoCore IV (BCM2837) | **OpenGL ES 2.0** (`QSG_RHI_BACKEND=opengl`) | `vc4` table (DRM/KMS with `eglfs`) |
| **Raspberry Pi 4B** | Broadcom VideoCore VI (BCM2711) | **Vulkan** ou **OpenGL ES 3.1** | Mesa `v3dv` ou `v3d` (`eglfs` / Wayland) |
| **Raspberry Pi 5** | Broadcom VideoCore VII (BCM2712)| **Vulkan 1.3** (`QSG_RHI_BACKEND=vulkan`) | `v3dv` native table with Wayland support |

### Running Standalone Kiosk with `eglfs`:
In industrial or automotive environments without heavy X11/Wayland window server, the application can be started directly on the DRM/KMS buffer:
```bash
./hantek_quick -platform eglfs
```
The table above records migration planning. Memory consumption and frame rate were not measured in Raspberry Pi; the previous version of this paragraph claimed less than 45 MB and 60 FPS without corresponding measurement. Current state in [`raspberry-pi-compatibility.md`](raspberry-pi-compatibility.md).
