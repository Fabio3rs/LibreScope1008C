# Arquitetura do Renderizador Qt Quick Scene Graph

Este documento detalha o funcionamento interno, o ciclo de vida e a gestão de recursos gráficos da classe `hantek::qml::WaveformSceneGraphItem` e do renderizador digital `hantek::qml::GeneratorSceneGraphItem`.

---

## 1. Ciclo de Vida e Threading no Qt Quick Scene Graph

No Qt Quick, a árvore visual do QML reside na thread principal de GUI (`GUI Thread`), enquanto a renderização e submissão de comandos à GPU ocorrem na `Render Thread` (ou na mesma thread quando operando em modo síncrono ou offscreen).

### Fases de Execução:
1. **Sync Phase (Sincronização):**
   - Disparada quando o item solicita atualização via `QQuickItem::update()`.
   - A thread de renderização bloqueia temporariamente a thread de GUI para copiar o estado dos itens QML para a árvore de nós do Scene Graph (`QSGNode`).
   - O método virtual `QQuickItem::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)` é executado exclusivamente nesta fase.
2. **Render Phase (Renderização GPU):**
   - A thread de renderização percorre os nós `QSGGeometryNode`, associa os materiais (`QSGMaterial`) e envia os comandos de desenho via **Qt RHI** (Rendering Hardware Interface).

---

## 2. Estrutura da Subárvore de Nós (`QSGNode`)

O item `WaveformSceneGraphItem` gerencia uma hierarquia fixa e eficiente de 11 nós para evitar constantes alocações e desalocações de nós na memória:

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

Cada nó possui as flags:
- `QSGNode::OwnsGeometry`: o nó assume a posse do ponteiro `QSGGeometry*` e gerencia sua liberação automática.
- `QSGNode::OwnsMaterial`: o nó gerencia o ciclo de vida do material `QSGFlatColorMaterial*`.

---

## 3. Algoritmo de Decimação por Envelope Min/Max (Peak-Detect)

A amostragem direta de milhões de pontos satura o barramento PCIe/RAM-GPU e gera sobrecarga inútil de rasterização. A simples subamostragem por passos fixos ($1$ a cada $K$ amostras) perde picos de ignição de duração inferior a $1\,\mu\text{s}$.

### Implementação do Envelope:
Para uma viewport com largura de $W$ pixels e um buffer contendo $N$ amostras ($N > 2W$):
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

### Características Numéricas:
- **Topologia:** `QSGGeometry::DrawLineStrip` conectando $(x, y_1)$ a $(x, y_2)$ e avançando para $(x+1, y_1')$.
- **Complexidade de Vértices:** Rigorosamente delimitada a $2W$ vértices por canal ($O(W)$). Em tela 1920x1080, o consumo de memória de vídeo por canal é de apenas:
  $$3.840 \text{ vértices} \times 8 \text{ bytes (Point2D: float x, float y)} \approx 30,72 \text{ KB}$$
- **Integridade de Diagnóstico:** Picos transitórios de queima de vela (p.ex. $15\,\text{kV}$ a $30\,\text{kV}$) e oscilações do primário são integralmente capturados no valor máximo/mínimo da respectiva coluna de pixel.
