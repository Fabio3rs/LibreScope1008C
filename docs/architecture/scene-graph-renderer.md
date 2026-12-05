# Qt Quick Scene Graph Renderer Architecture

This document details the internal functioning, life cycle and graphical resource management of the `hantek::qml::WaveformSceneGraphItem` class and the digital renderer `hantek::qml::GeneratorSceneGraphItem`.

---

## 1. Lifecycle and Threading in Qt Quick Scene Graph

In Qt Quick, the visual tree of QML lies in the main thread of GUI (`GUI Thread`), while the rendering and submission of commands to GPU occurs in `Render Thread` (or in the same thread when operating in synchronous or offscreen mode).

### Implementation Phases:
1. **Sync Phase:**
   - Fired when the item requests update via `QQuickItem::update()`.
   - The rendering thread temporarily blocks the GUI thread to copy the status of the QML items to the Scene Graph (`QSGNode`) node tree.
   - The virtual method `QQuickItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)` runs exclusively at this stage.
2. **Render Phase (Rendering) GPU):**
   - The rendering thread runs through the `QSGGeometryNode` nodes, associates the materials (`QSGMaterial`) and sends the drawing commands via **Qt RHI** (Rendering Hardware Interface).

---

## 2. Structure of the Nodes Subtree (`QSGNode`)

The `WaveformSceneGraphItem` item manages a fixed and efficient hierarchy of 11 nodes to avoid constant allocations and detachments from nodes in memory:

```
QSGNode (Root Container)
 ├── [0] QSGGeometryNode (Grid Reticular 10x8 - DrawLines)
 ├── [1] QSGGeometryNode (Linha Tracejada de Trigger - DrawLines)
 ├── [2] QSGGeometryNode (Marcadores Pentagonais de Nível Zero - DrawLines)
 ├── [3] QSGGeometryNode (Canal 1 - DrawLineStrip - Amarelo #FFE600)
 ├── [4] QSGGeometryNode (Canal 2 - DrawLineStrip - Ciano #00E5FF)
 ├── [5] QSGGeometryNode (Canal 3 - DrawLineStrip - Magenta #FF007F)
 ├── [6] QSGGeometryNode (Canal 4 - DrawLineStrip - Verde #00E676)
 ├── [7] QSGGeometryNode (Canal 5 - DrawLineStrip - Laranja #FF9100)
 ├── [8] QSGGeometryNode (Canal 6 - DrawLineStrip - Azul #2979FF)
 ├── [9] QSGGeometryNode (Canal 7 - DrawLineStrip - Violeta #D500F9)
 └── [10] QSGGeometryNode (Canal 8 - DrawLineStrip - Prata #ECEFF1)
```

Each node has flags:
- `QSGNode::OwnsGeometry`: The node takes possession of the `QSGGeometry*` pointer and manages its automatic release.
- `QSGNode::OwnsMaterial`: The node manages the life cycle of the material `QSGFlatColorMaterial*`.

---

## 3. Envelope Decimation Algorithm Min/Max (Peak-Detect)

Direct sampling of millions of points saturates the bus PCIe/RAM-GPU and generates useless overload of rasterization. The simple fixed step subsample ($1$ each $K$ amostras) perde picos de ignição de duração inferior a $1\,\mu\text{s}$.

### Envelope Implementation:
For a viewport with width of $W$ pixels e um buffer contendo $N$ amostras ($N > 2W$):
```cpp
double samples_per_pixel = static_cast<double>(n_samples) / static_cast<double>(target_pixels);

for (size_t px = 0; px < target_pixels; ++px) {
    size_t start_idx = static_cast<size_t>(px * samples_per_pixel);
    size_t end_idx = std::min(n_samples, static_cast<size_t>((px + 1) * samples_per_pixel));

    float min_val = samples[start_idx];
    float max_val = samples[start_idx];
    for (size_t i = start_idx + 1; i < end_idx; ++i) {
        if (samples[i] < min_val) min_val = samples[i];
        if (samples[i] > max_val) max_val = samples[i];
    }

    float x = static_cast<float>(px);
    float y1 = y_mid - (min_val - offset_volts) * pixels_per_volt;
    float y2 = y_mid - (max_val - offset_volts) * pixels_per_volt;

    v[px * 2].set(x, y1);
    v[px * 2 + 1].set(x, y2);
}
```

### Numerical Features:
- **Topology:**`QSGGeometry::DrawLineStrip` connecting $(x, y_1)$ to $(x, y_2)$ and advancing to $(x+1, y_1')$.
- **Complexity of Vertices:** Strictly bounded to $2W$ vertices per channel ($O(W)$). On screen 1920x1080, the video memory consumption per channel is only:
  $$3.840 \text{ vértices} \times 8 \text{ bytes (Point2D: float x, float y)} \approx 30,72 \text{ KB}$$
- **Diagnostic integrity:** Transient candle burning peaks (e.g. $15\,\text{kV}$ to $30\,\text{kV}$) and primary oscillations are fully captured at the máximo/mínimo value of the respective pixel column.
