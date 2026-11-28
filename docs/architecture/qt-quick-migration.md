# Migração para Qt Quick / QML e Scene Graph Acelerado por GPU

Este documento descreve a arquitetura, as decisões técnicas e as diretrizes de implantação da migração do **Hantek 1008C Native** da interface legada baseada em Qt Widgets para **Qt Quick / QML** com renderização direta no **Qt Quick Scene Graph**.

---

## 1. Visão Geral e Objetivos Arquiteturais

O objetivo central desta migração é proporcionar uma interface gráfica moderna, fluida e responsiva, com renderização acelerada por GPU adequada para ambientes desktop e embarcados (notadamente **Raspberry Pi 3B+, 4 e 5**), mantendo a estrita separação entre a lógica de instrumentação em C++23 e a camada declarativa de apresentação.

### Princípios Norteadores:
1. **Lógica e DSP estritamente em C++23:** Aquisição USB, decodificação de pacotes, calibração ADC, decimação para tela, FFT radix-2, janelamentos e diagnósticos automotivos operam em C++ nativo compilado sem sobrecarga de interpretadores.
2. **Interface Declarativa em QML:** Layouts fluidos, botões, barras de ferramentas, seletores de funções, diálogos e gerenciamento de estados visuais implementados em QML / Qt Quick Controls 2 com tema automotivo escuro de alta legibilidade.
3. **Zero QPainter / Zero Raster Intermediário:** O componente de forma de onda (`WaveformSceneGraphItem`) e o gerador digital (`GeneratorSceneGraphItem`) herdam diretamente de `QQuickItem` e implementam `updatePaintNode()`, gerando primitivas `QSGGeometry` (`DrawLines`, `DrawLineStrip`) consumidas pela GPU via **Qt Rendering Hardware Interface (RHI)**.
4. **Coexistência e Estabilidade:** A interface Qt Widgets legada (`hantek_gui`) é preservada intacta, permitindo validação cruzada contínua, enquanto a nova interface (`hantek_quick`) opera de forma autônoma.

---

## 2. Diagrama Arquitetural de Camadas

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

## 3. Implementação do Qt Quick Scene Graph

A classe `hantek::qml::WaveformSceneGraphItem` é derivada de `QQuickItem` com a flag `ItemHasContents` ativada:

```cpp
setFlag(ItemHasContents, true);
```

### Estrutura da Árvore de Nós (`QSGNode`):
O método `updatePaintNode()` constrói e sincroniza uma subárvore hierárquica na GPU:
- **Nó 0 (Grid):** `QSGGeometryNode` com topologia `QSGGeometry::DrawLines`, desenhando a retícula 10x8 com divisões calibradas.
- **Nó 1 (Linha de Trigger):** `QSGGeometryNode` com topologia `QSGGeometry::DrawLines`, renderizando a linha tracejada de nível de trigger ajustável.
- **Nó 2 (Marcadores de Terra):** `QSGGeometryNode` posicionando os indicadores de nível zero de cada canal ativo na borda lateral.
- **Nós 3 a 10 (Canais CH1 a CH8):** Cada canal possui seu próprio `QSGGeometryNode` e `QSGFlatColorMaterial` com a paleta oficial do osciloscópio (Amarelo, Ciano, Magenta, Verde, Laranja, Azul Elétrico, Violeta, Prata).

### Decimação Min/Max de Alta Performance (Peak-Detect):
Para evitar gargalos de transferência e desenho de centenas de milhares de pontos na GPU, o algoritmo de visualização aplica decimação Min/Max vinculada à largura física da viewport em pixels:
- Para $N$ amostras no buffer e $W$ pixels de largura horizontal, cada coluna de pixels calcula:
  $$\text{pixel\_min} = \min_{i \in [\text{start}, \text{end}]} s[i], \quad \text{pixel\_max} = \max_{i \in [\text{start}, \text{end}]} s[i]$$
- Esse envelope gera exatamente $2 \times W$ vértices por canal. Em resolução Full HD (1920x1080), um canal ativo gera no máximo 3.840 vértices, e todos os 8 canais somam no máximo 30.720 vértices.
- **Benefício Automotivo Fundamental:** Picos estreitos de queima de vela (com duração de sub-microsegundos, como os transitórios de 15 kV a 30 kV) **nunca são perdidos por subamostragem**, preservando integralmente o diagnóstico visual do motor.

---

## 4. Estratégia de Implantação no Raspberry Pi

O Raspberry Pi 3B+ e o Pi 4 são os alvos prioritários do projeto. A tabela indica os backends do Qt RHI previstos para cada GPU; nenhum foi executado em um Pi:

| Plataforma | GPU / SoC | API Gráfica Recomendada | Driver Linux / Mesa |
|---|---|---|---|
| **Raspberry Pi 3B+** | Broadcom VideoCore IV (BCM2837) | **OpenGL ES 2.0** (`QSG_RHI_BACKEND=opengl`) | Mesa `vc4` (DRM/KMS com `eglfs`) |
| **Raspberry Pi 4B** | Broadcom VideoCore VI (BCM2711) | **Vulkan** ou **OpenGL ES 3.1** | Mesa `v3dv` ou `v3d` (`eglfs` / Wayland) |
| **Raspberry Pi 5** | Broadcom VideoCore VII (BCM2712)| **Vulkan 1.3** (`QSG_RHI_BACKEND=vulkan`) | Mesa `v3dv` nativo com suporte a Wayland |

### Execução Standalone Kiosk com `eglfs`:
Em ambientes industriais ou automotivos sem servidor de janelas X11/Wayland pesado, a aplicação pode ser iniciada diretamente sobre o buffer DRM/KMS:
```bash
./hantek_quick -platform eglfs
```
A tabela acima registra o planejamento da migração. Consumo de memória e taxa de quadros não foram medidos em Raspberry Pi; a versão anterior deste parágrafo afirmava menos de 45 MB e 60 FPS sem medição correspondente. Estado atual em [`raspberry-pi-compatibility.md`](raspberry-pi-compatibility.md).
