# Automotive Diagnostic Catalog and Procedure Guide (G27)

## 1. Overview
The task **G27** delivers the complete and reliable mapping of the original software catalog of automotive procedures Handek 1008C (`Scope.exe` v1.0.14), reconciling the `Lan_English.lug` menu categories with the actual `.amr` captures of the `Auto/wfm/` folder.

The subsystem shall formally separate:
1. **Hardware Configuration:** Presets that configure electrical and physical parameters in the channels (G26).
2. **Example / Reference data:** Bench recordings `.amr` and static curves `.rfc` (G25).
3. **Guides and Instructions:** Step-by-step technical guides with connecting schemes, test conditions, nominal quantities and precautions.
4. **Specialized analyses:** Dedicated algorithms (such as secondary ignition analysis in G28).

## 2. Procedure Structure (`DiagnosticProcedure`)
Each procedure has a structured technical form containing:
- `id`: Stable identifier (e.g. `PROC_IGN_PRI_VI`, `PROC_BUS_CAN_LHLC`).
- `category`: Categoria principal (`Ignition`, `Actuators`, `Sensors`, `CommunicationBus`, `ChargingStarting`).
- `subcategory`: Functional grouping (e.g. "Primary", "DIS", "Injector", "CAN Bus", "Party").
- `name_pt`: Name in technical Portuguese.
- `name_en`: Corresponding title in the original English inventory.
- `objective`: Description of the error investigated or technical objective of the measurement.
- `channels_required`: Number of physical channels required (1 to 4).
- `recommended_probe`: Recommended probe or transducer (1X, 20 Attenuator:1, CC-65, CC-650, HT-25 Probe).
- `test_conditions`: Required vehicle conditions (e.g. desligado/ignição engine on, slow gear, full load).
- `physical_quantities`: Typical voltage, current and timing levels expected.
- `reference_amr_file`: Reference Waveform File provided by Hantek.
- `help_guide_text`: Test procedure with ground, safety and connection guidelines.
- `has_automated_analysis`: Signaler for automated analytical algorithm.
- `associated_preset_id`: Direct link to the preset that configures the hardware with one click.

## 3. Catalog Quantitative Summary (47 Procedures)
| Categoria | Quantidade | Exemplos Principais |
|---|---|---|
| **Ignition** | 10 | Primary Tensão/Corrente, Secondary Candle Cable, DIS (+/-), Out of Coil, CKP Synchronism |
| **Actuators & Injection (Actuators)** | 12 | Gasolina/Etanol (V/I), Common Rail Diesel (4 CH), Canister, EGR, Electric Pump, Slow March, VVT, Fan |
| **Sensores (Sensors)** | 15 | CKP Indutivo/Hall, CMP Indutivo/Hall, Lambda Probes (Zircônio/Titânio/Pré-Pós Cat), TPS, Detonation, MAP (Analógico/Digital), MAF/VAF, ABS |
| **Redes Automotivas (Bus)** | 4 | CAN Bus LH Long Capture, CAN Differential, Signal Integrity CAN, LIN Bus |
| **Carga e Partida (Charging & Starting)** | 6 | Start V/I, Ripple and Alternator Diodes, Relative Compression (Gasolina/Diesel), Voltage Fall, 24V Systems |

## 4. Integration with Presentation and QML
The `OscilloscopeController` exposes:
- `getDiagnosticCatalog(categoryFilter, searchQuery)`: Reactive and filtered real-time listing for UI desktop and touch.
- `getProcedureDetails(procedureId)`: Complete technical details including checking whether the `.amr` file is available on the local disk (`reference_available`).
- `applyProcedure(procedureId)`: Atomic application of hardware preset and transparent loading of the overlay reference without interrupting acquisition.
- `getCatalogSummary()`: Quantitative summary for the welcome panel and status.

## 5. Automatic Tests
The `test_automotive_catalog` suite (40/40 tests on CTest) validates:
- Complete 47 procedures with all required technical fields.
- Exact filter by diagnostic category.
- Textual search engine sensitive and insensitive to maiúsculas/minúsculas.
- Search and resolution of procedure details.
- Point-to-point integration with the Qt Quick controller.
