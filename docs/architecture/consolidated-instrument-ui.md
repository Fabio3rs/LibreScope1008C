# Instrument Interface Architecture and Consolidation (G34)

## 1. Overview and Parity Goals

The graphical interface of **LibreScope 1008C** has been consolidated into C++23 and Qt Quick Scene Graph to unify all the operating bench flows of the Handek 1008C automotive oscilloscope, overcoming the usability limitations of the original Windows application (`Scope.exe` v1.0.14) and enabling continuous operation in both conventional desktop environments and touch screens in mechanical workshop (especially compact 7" and 10" panels in Raspberry Pi and industrial tablets).

The design prioritizes the useful area of the analog trait, the immediate readability of the physical scales, and the friction-free access to the following integrated flows:
1. **Acquisition and Visualization**: Waveforms in time, split scales (V/div), vertical offset with dynamic earth markers, trigger level line, Single mode, Roll and Scan.
2. **Analysis Tools**: Spectrum FFT with windowing, mathematical channel ($A+B, A-B, A\times B, A/B$), modo X-Y paramétrico (Lissajous com cálculo de fase $\Delta \phi$) and static reference curves (REF).
3. **Precision Cursors**: Manual time cursors ($T_1, T_2, \Delta t, 1/\Delta t$) and voltage ($V_1, V_2, \Delta V$) with tactile tracking and anchoring during zoom and pan.
4. **Automotive Diagnosis**: Structured catalogue with more than 80 guided procedures (primary and secondary ignition, CKP/CMP, actuators, sensors and automotive buses).
5. **Virtual and Physical Digital Generator**: 8 logical trails (D0..D7), RPM rotation (0° to 720°), `.squ` files, and hardware daemon integration.
6. **Session Persistence**: Atomic saving and restoration of JSON format settings and preferences (`.json`).
7. **Technical Export and Laudos**:Generation of PDF A4 300 DPI reports, self-contained HTML5 web reports, PNG/JPG images for printing and exporting data tabular (CSV scientific and legacy `.txt` format `Scope.exe`).

---

## 2. Multi-Resolution Responsivity

The interface is designed to adapt smoothly to three main screen resolution categories:

| Form Factor | Typical Resolution | Layout Behavior |
| :--- | :--- | :--- |
| **Compact Touch** | 800 × 480 (7" Raspberry Pi) | Side panel of channels with smooth touch scrolling (`Flickable`); bottom table of measurements collectible (32 px); in/out tactile zoom buttons floating in the bottom right corner; global function menu (`☰ Funções`) with 130 × 120 px touch cards. |
| **Workshop Tablet** | 1024 × 600 (10" Tablet) | Side panel of channels with pickup button (`TouchDrawer` / side collapse for 42 px); display of fast buttons of cursors and diagnostics; status bar with aggregate sampling rate and per channel. |
| **Desktop / Full HD** | 1280 × 720 / 1920 × 1080 / Kiosk | Top full toolbar with direct access to Analysis, Diagnosis, Generator, Sessions, Reports and Kiosk; global keyboard shortcuts; divided grid 10 × 8 divisions with direct rendering via Direct3D 11 / OpenGL / Vulkan / Software. |

### Touch-First Guidelines
- **Minimum Touch Dimensions**: All interactive controls (`TouchButton`, `TouchIconButton`, `TouchComboBox`, `TouchSpinBox`, `CheckBox`) have minimum guaranteed height of **44 px** to **48 px**, preventing accidental touches with gloves or fingers in a countertop.
- **Gestos Naturais**:
  - *Pinch-to-Zoom*: Two fingers for time zoom centered on the midpoint of the gesture.
  - *Drag-to-Pan*: Drag to navigate horizontally through the acquisition buffer.
  - *Double-Tap*: Instant zoom reset and pan reset for 1.0× and 0.0 s.
  - *Anchored Zoom*: Zoom through the buttons or mouse wheel preserves the time frame under the cursor/ponto touch.

---

## 3. Interface Module Architecture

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

### Integrated Modal Dialogues:
1. **`FunctionSelectorDialog.qml`**: Visual hub with 10 colored tactile cards covering all functional areas of the instrument.
2. **`AnalysisToolsDialog.qml`**: Modular panel with 4 tabs for FFT (dialing, scale and peak metrics), Mathematical channel ($A\pm B, A\times B, A/B$, scalar constants), X-Y mode (Lissajous and phase sketch) and Reference Curve (capture, salvar/carregar `.rfc`).
3. **`VehicleDiagnosisDialog.qml`**: Catalogue of more than 80 automotive tests organized by systems (Ignition, Injection, Sensors, Networks CAN/LIN).
4. **`GeneratorDialog.qml`**: Editor and graphical viewer of 8 digital tracks D0..D7 with measurement in degrees ($0^\circ - 720^\circ$) and RPM.
5. **`SessionDialog.qml`**: `.json` file management, restore, reset to factory standards and migration warnings.
6. **`ReportExportDialog.qml`**: Configuration and generation of technical reports PDF/HTML5 and images with user-friendly mode for printing.
7. **`serviceConfig`**: Hardware Configuration USB, sampling rate agregada/canal, acquisition mode (Triggered/Roll/Scan), pre-trigger and analogue input range.

---

## 4. Global Keyboard Shortcut

For bench operators using physical keyboards or industrial mini-keyboards, the following shortcuts operate globally:

| Key / Combination | Associated Function |
| :--- | :--- |
| `Space` | Start / Pause acquisition (Run / Stop) |
| `S` | Single acquisition (single acquisition) |
| `C` | Show / Hide measurement cursors ($T_1/T_2$ e $V_1/V_2$) |
| `R` | Reset time zoom to 1.0× and pan to 0.0 s |
| `F11` | Toggle Kiosk mode (full screen without window frame) |
| `Esc` | Quit Kiosk mode |
| `Ctrl + S` | Open session management dialog |
| `Ctrl + O` | Open capture file selection dialog (`.amr` / `.lsrec`) |
| `Ctrl + P` | Open technical report export dialogue and print |
| `Ctrl + M` | Open analysis tool dialogue (FFT, Math, X-Y, REF) |
| `Ctrl + D` | Open automotive diagnostic dialogue |
| `Ctrl + G` | Open 8 digital signal generator tracks |
| `Ctrl + F` | Open instrument function menu |

---

## 5. Visual Evidence and Test Coverage

The integrity of the interface and the adherence to the layout and rendering patterns of Scene Graph were verified from end to end by the `test_quick_smoke.exe` executable, generating complete visual evidence saved in `docs/screenshots/`:

- `QtQuick-MainWindow-Latest.png`: Full desktop resolution interface (1240 × 780).
- `QtQuick-EightChannels-Latest.png`: Simultaneous display of 8 scaled analog channels.
- `QtQuick-800x480.png`: Compact layout for Raspberry Pi 7" with tactile targets $\ge 44\,\text{px}$.
- `QtQuick-1024x600.png`: Mechanical workshop tablet layout.
- `QtQuick-1024x600-Collapsed.png`: Side panel collected to maximize signal analysis area.
- `QtQuick-Cursors.png`: Overlayed time and voltage cursors with $\Delta t, 1/\Delta t, \Delta V$ reading.
- `QtQuick-FunctionSelector-Latest.png`: Function menu with 10 tactile cards.
- `QtQuick-AnalysisTools-Latest.png`: Analysis Tool Dialog (FFT, Mathematics, X-Y, REF).
- `QtQuick-Math-Ref-Traces.png`: Competitive rendering of MATH and REF curves on grid.
- `QtQuick-Lissajous-Latest.png`: Lyssajous parametric curve in X-Y mode.
- `QtQuick-Session-Latest.png`: Session and persistence management dialogue.
- `QtQuick-ReportExport-Latest.png`: Technical export dialogue and reports.
- `QtQuick-VehicleDiagnosis-Latest.png`: Automotive Diagnostic Dialogue.
- `QtQuick-Generator-Latest.png`: 8 digital signal generator tracks.
