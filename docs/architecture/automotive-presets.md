# Automotive Preset Architecture and Hardware Configuration (G26)

## 1. Overview
The task **G26** refactors and deepens the model of **Automotive Presets** on LibreScope1008C, ensuring that the selection of any of the 15 presets audited on the official basis immediately applies the corresponding physical and electrical configuration on the USB hardware or on the simulated backend.

In addition, G26 strictly separates the application of the electrical acquisition configuration from the overlap of reference curves (G25) and the execution of analytical diagnostic algorithms (G28).

## 2. Preset Comprehensive Model (`AutomotivePreset`)
Each automotive preset is defined with strict typing in `include/hantek/automotive/preset_database.hpp` contemplating:
1. **Identification and Diagnosis:**
   - `id`: Canon identifier (e.g. `IGN_PRI_VOLT_CURR`, `BUS_CAN_HIGH_LOW`).
   - `name`: Legible name in English (en-BR).
   - `category`: Diagnostic category (`Ignition`, `Actuators`, `Sensors`, `CommunicationBus`, `ChargingStarting`).
   - `description`: Technical explanation and test objective.
   - `help_procedure`: Step-by-step procedure for physical connection of tips, grounding and execution.
2. **Global Acquisition Configuration:**
   - `sample_rate`: Sampling rate code (`Rate_2_4MSa`, `Rate_400kSa`, `Rate_200kSa`, etc.).
   - `acquisition_mode`: Purchasing mode (`Triggered`, `Roll`, `Scan`).
   - `trigger`: Trigger channel, tilt (Slope: Rising/Falling) and threshold in Volts.
3. **Detailed Channel Configuration (`channel_configs`):**
   - Individual Enabled (`enabled`).
   - Input voltage range in BNC (`range`: 400 mV, 2.5 V, 20 V).
   - Display scale (`volt_div`).
   - Level offset (`offset_volts`).
   - Recommended Transducer or Test Tip (`probe_type`):
     - `Voltage1X`: 1:1 direta.
     - `Voltage20X`: Automotive attenuator HT-201 20:1 (required for nozzles and primary).
     - `CurrentClamp_CC65_10mA`: Claw CC-65 in 10 mA/mV (10 A/V).
     - `CurrentClamp_CC650_1A`: Claw CC-650 in 1 A/mV (1000 A/V for starter).
     - `SecondaryIgnition_HT25`: Capacitive probe HT-25 (10.000:1) calibrated in kV.
4. **Automatic Measurements and Recommended Analysis:**
   - `recommended_measurements`: Vector with 20 identifiers priority analytical measures (e.g. `vmax`, `vpp`, `pos_width`, `freq`).
   - `requires_ignition_analysis`: Flag indicative of secondary ignition module drive.

## 3. Resource Configurable Resolution
The search for reference files (.amr / .rfc) replaces local hard paths by the `PresetDatabase::resolve_reference_path()` method that inspects:
1. Absolute or relative path direct if existing.
2. Directory pointed out by the environment variable `LIBRESCOPE_RESOURCE_DIR`.
3. Local trees and bundled directories (`Hantek1008C/Auto/wfm/`, `replay-tests/`).
4. If the file is not found on the client's disk, the static reference is not simulated with false success; instead, the previous curve is cleaned and the help message guides the operator.

## 4. Transactionality and Rollback in the Application
The `OscilloscopeController::applyPreset()` method executes with transactional warranty:
- Stores a snapshot of the previous state of the 8 channels, time base, trigger parameters and diagnostic texts.
- If the preset is invalid or occurs exception during dispatch to the device, the previous state is restored in full via catch block (rollback).

## 5. Auto Validation
The `test_preset_application` suite (39/39 in CTest) validates:
- Complete catalog with the audited 15 presets.
- Dynamic resolution of reference file paths.
- Correct application of all parameters on all channels and time base on the controller.
- Correct association of attenuating tips and chain claws per channel.
- Deterministic rollback when trying to apply non-existent identifier.
- Integration of API categories for the Qt Quick interface.
