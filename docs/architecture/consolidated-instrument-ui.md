# Arquitetura e Consolidação da Interface de Instrumento (G34)

## 1. Visão Geral e Objetivos de Paridade

A interface gráfica do **LibreScope 1008C** foi consolidada em C++23 e Qt Quick Scene Graph para unificar todos os fluxos operacionais de bancada do osciloscópio automotivo Hantek 1008C, superando as limitações de usabilidade do aplicativo original Windows (`Scope.exe` v1.0.14) e viabilizando operação contínua tanto em ambientes desktop convencionais quanto em telas sensíveis ao toque em oficina mecânica (especialmente painéis compactos de 7" e 10" em Raspberry Pi e tablets industriais).

O design prioriza a área útil do traço analógico, a legibilidade imediata das escalas físicas e o acesso sem atrito aos seguintes fluxos integrados:
1. **Aquisição e Visualização**: Formas de onda no tempo, escalas por divisão (V/div), offset vertical com marcadores de terra dinâmicos, linha de nível de trigger, modo Single, Roll e Scan.
2. **Ferramentas de Análise**: Espectro FFT com janelamento, canal matemático ($A+B, A-B, A\times B, A/B$), modo X-Y paramétrico (Lissajous com cálculo de fase $\Delta \phi$) e curvas de referência estáticas (REF).
3. **Cursores de Precisão**: Cursores manuais de tempo ($T_1, T_2, \Delta t, 1/\Delta t$) e tensão ($V_1, V_2, \Delta V$) com rastreamento tátil e ancoragem durante zoom e pan.
4. **Diagnóstico Automotivo**: Catálogo estruturado com mais de 80 procedimentos guiados (ignição primária e secundária, CKP/CMP, atuadores, sensores e barramentos automotivos).
5. **Gerador Digital Virtual e Físico**: 8 trilhas lógicas (D0..D7), rotação RPM (0° a 720°), arquivos `.squ` e integração com o daemon de hardware.
6. **Persistência de Sessão**: Salvamento e restauração atômica de configurações e preferências em formato JSON versionado (`.json`).
7. **Exportação Técnica e Laudos**: Geração de relatórios PDF A4 de 300 DPI, relatórios web HTML5 autocontidos, imagens PNG/JPG para impressão e exportação tabular de dados (CSV científico e formato legado `.txt` do `Scope.exe`).

---

## 2. Responsividade Multi-Resolução

A interface foi projetada para se adaptar fluidamente a três categorias principais de resolução de tela:

| Form Factor | Resolução Típica | Comportamento do Layout |
| :--- | :--- | :--- |
| **Compact Touch** | 800 × 480 (7" Raspberry Pi) | Painel lateral de canais com rolagem tátil suave (`Flickable`); tabela de medidas inferior recolhível (32 px); botões de zoom in/out táteis flutuantes no canto inferior direito; menu de funções global (`☰ Funções`) com cartões de toque de 130 × 120 px. |
| **Workshop Tablet** | 1024 × 600 (10" Tablet) | Painel lateral de canais com botão de recolhimento (`TouchDrawer` / colapso lateral para 42 px); exibição de botões rápidos de cursores e diagnóstico; barra de status com taxa de amostragem agregada e por canal. |
| **Desktop / Full HD** | 1280 × 720 / 1920 × 1080 / Kiosk | Barra de ferramentas superior completa com acesso direto a Análise, Diagnóstico, Gerador, Sessões, Relatórios e Kiosk; atalhos de teclado globais; grade dividida 10 × 8 divisões com renderização direta via Direct3D 11 / OpenGL / Vulkan / Software. |

### Ergonomia Tátil (Touch-First Guidelines)
- **Dimensões Mínimas de Toque**: Todos os controles interativos (`TouchButton`, `TouchIconButton`, `TouchComboBox`, `TouchSpinBox`, `CheckBox`) possuem altura mínima garantida de **44 px** a **48 px**, prevenindo toques acidentais com luvas ou dedos em bancada.
- **Gestos Naturais**:
  - *Pinch-to-Zoom*: Dois dedos para zoom temporal centrado no ponto médio do gesto.
  - *Drag-to-Pan*: Arrastar para navegar horizontalmente pelo buffer de aquisição.
  - *Double-Tap*: Reset instantâneo de zoom e pan para 1.0× e 0.0 s.
  - *Anchored Zoom*: Zoom através dos botões ou roda do mouse preserva o instante temporal sob o cursor/ponto de toque.

---

## 3. Arquitetura dos Módulos da Interface

```
+----------------------------------------------------------------------------------------------------+
|                                    MainWindow.qml (ApplicationWindow)                              |
| +------------------------------------------------------------------------------------------------+ |
| | ToolBar Superior: [☰ Funções] [Modo Combo] [▶ Iniciar/Pausar] [Single] [Taxa] [Cursores] ...   | |
| +------------------------------------------------------------------------------------------------+ |
| | +---------------------------------------------------+ +--------------------------------------+ | |
| | | WaveformSceneGraphItem (QSGNode acelerado)        | | Painel Lateral de Canais (Flickable) | | |
| | | - Grid 10x8 retículo calibrado                    | | - CH1..CH8 CheckBox + V/div + Offset | | |
| | | - Linha de Trigger ajustável                      | | - Botão expandir/recolher            | | |
| | | - Marcadores de Terra (GND) dinâmicos             | | - Painel de disparo                  | | |
| | | - Traços analógicos CH1..CH8 (Min/Max decimation) | +--------------------------------------+ | |
| | | - Curva REF (prata #D8D8D8)                       |                                          | |
| | | - Curva MATH (magenta #E040FB)                    |                                          | |
| | | - Modo X-Y Lissajous (ciano #00E5FF)              |                                          | |
| | | - WaveformCursors (T1/T2, V1/V2, delta-t, delta-V)|                                          | |
| | +---------------------------------------------------+                                          | |
| | | Banner de Diagnóstico Automotivo & Replay Position                                           | |
| | +--------------------------------------------------------------------------------------------+ | |
| | | Tabela de Medições Automáticas (20 parâmetros físicos por canal, recolhível)               | | |
| +------------------------------------------------------------------------------------------------+ |
+----------------------------------------------------------------------------------------------------+
```

### Diálogos Modais Integrados:
1. **`FunctionSelectorDialog.qml`**: Hub visual com 10 cartões táteis coloridos cobrindo todas as áreas funcionais do instrumento.
2. **`AnalysisToolsDialog.qml`**: Painel modular com 4 abas para FFT (janelamento, escala e métricas de pico), Canal Matemático ($A\pm B, A\times B, A/B$, constantes escalares), Modo X-Y (Lissajous e deskew de fase) e Curva de Referência (captura, salvar/carregar `.rfc`).
3. **`VehicleDiagnosisDialog.qml`**: Catálogo de mais de 80 testes automotivos organizados por sistemas (Ignição, Injeção, Sensores, Redes CAN/LIN).
4. **`GeneratorDialog.qml`**: Editor e visualizador gráfico das 8 trilhas digitais D0..D7 com medição em graus ($0^\circ - 720^\circ$) e RPM.
5. **`SessionDialog.qml`**: Gerenciamento de arquivos `.json` de sessão, restauração, redefinição para padrões de fábrica e avisos de migração.
6. **`ReportExportDialog.qml`**: Configuração e geração de relatórios técnicos PDF/HTML5 e imagens com modo amigável para impressão.
7. **`serviceConfig`**: Configuração de hardware USB, taxa de amostragem agregada/canal, modo de aquisição (Triggered/Roll/Scan), pré-trigger e faixa de entrada analógica.

---

## 4. Atalhos de Teclado Globais

Para operadores em bancada que utilizam teclado físico ou mini-teclados industriais, os seguintes atalhos operam globalmente:

| Tecla / Combinação | Função Associada |
| :--- | :--- |
| `Space` | Iniciar / Pausar aquisição (Run / Stop) |
| `S` | Disparo único (Single acquisition) |
| `C` | Exibir / Ocultar cursores de medição ($T_1/T_2$ e $V_1/V_2$) |
| `R` | Redefinir zoom temporal para 1.0× e pan para 0.0 s |
| `F11` | Alternar modo Kiosk (tela cheia sem moldura de janela) |
| `Esc` | Sair do modo Kiosk |
| `Ctrl + S` | Abrir diálogo de gerenciamento de sessão |
| `Ctrl + O` | Abrir diálogo de seleção de arquivo de captura (`.amr` / `.lsrec`) |
| `Ctrl + P` | Abrir diálogo de exportação de relatório técnico e impressão |
| `Ctrl + M` | Abrir diálogo de ferramentas de análise (FFT, Matemática, X-Y, REF) |
| `Ctrl + D` | Abrir diálogo de diagnóstico automotivo |
| `Ctrl + G` | Abrir gerador de sinais digitais de 8 trilhas |
| `Ctrl + F` | Abrir menu de funções do instrumento |

---

## 5. Evidências Visuais e Cobertura de Testes

A integridade da interface e a aderência aos padrões de layout e renderização do Scene Graph foram verificadas de ponta a ponta pelo executável `test_quick_smoke.exe`, gerando evidências visuais completas salvas em `docs/screenshots/`:

- `QtQuick-MainWindow-Latest.png`: Interface completa em resolução desktop (1240 × 780).
- `QtQuick-EightChannels-Latest.png`: Exibição simultânea dos 8 canais analógicos escalonados.
- `QtQuick-800x480.png`: Layout compacto para Raspberry Pi 7" com alvos táteis $\ge 44\,\text{px}$.
- `QtQuick-1024x600.png`: Layout tablet de oficina mecânica.
- `QtQuick-1024x600-Collapsed.png`: Painel lateral recolhido para maximizar área de análise de sinal.
- `QtQuick-Cursors.png`: Cursores de tempo e tensão sobrepostos com leitura de $\Delta t, 1/\Delta t, \Delta V$.
- `QtQuick-FunctionSelector-Latest.png`: Menu de funções com 10 cartões táteis.
- `QtQuick-AnalysisTools-Latest.png`: Diálogo de ferramentas de análise (FFT, Matemática, X-Y, REF).
- `QtQuick-Math-Ref-Traces.png`: Renderização concorrente das curvas MATH e REF sobre o grid.
- `QtQuick-Lissajous-Latest.png`: Curva paramétrica de Lissajous no Modo X-Y.
- `QtQuick-Session-Latest.png`: Diálogo de gerenciamento de sessão e persistência.
- `QtQuick-ReportExport-Latest.png`: Diálogo de exportação técnica e laudos.
- `QtQuick-VehicleDiagnosis-Latest.png`: Diálogo de diagnóstico automotivo.
- `QtQuick-Generator-Latest.png`: Gerador de sinais digitais de 8 trilhas.
