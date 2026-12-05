# Automotive Features and Diagnostics

## 1. Overview
The Handek 1008C is specifically designed for automotive diagnostics in auto-electric workshops and automotive engineering. The original Windows software integrates acquisition presets and reference waveforms for more than 80 automotive tests divided into categories.

## 2. Diagnostic Categories Cataloged in `.amr` Files

### 2.1. Atuadores (`AM_ACTUATORS_*.amr`)
- **CCSV:**Canister Control Valve (Canister Control Solenoid Valve).
- **D:**Diesel metering valve.
- **ESV:**Emission cutting valve /EGR.
- **FP:**Fuel Pump current/voltage fuel pump.
- **ID_CRD:** Injetor Diesel Common Rail (Common Rail Diesel injector).
- **ID_IBCC:** Corrente de bico injetor (Injector Current waveform).
- **ID_IBD_A / ID_IBD_I:**Direct injection injector (GDI / Diesel).
- **IP_IVC:**Multipoint injector drive current and voltage.

### 2.2. Sensores (`AM_SENSORS_*.amr`)
- **KNOCK:**Piezoelectric detonation sensor.
- **L_T / L_Z / L_ZPPC:**Scans Lambda (Zirconia, Titanium and Broadband / Planar).
- **M_A / M_D:**MAF sensors (analog and digital air mass flow per frequency).
- **RS_HE:**Hall effect sensor (virabrequim/fase).
- **TBD:**Accelerant butterfly position sensor (TPS) / electronic body.
- **TP_TP / TS:** Cooling liquid temperature sensor (CTS) and intake air (IAT).

### 2.3. Ignition (`AM_IGNITION_*.amr`)
- Primary ignition (volunteer and coil load current, Dwell time).
- Conventional ignition secondary with distributor.
- Individual Ignition COP (Coil-On-Plug) and lost spark (DIS).
- Specialized function in `MeasDll.dll`: `AMCalSecondaryIgnitionPlugLead` (burning time analysis and spark peak kV).

### 2.4. Networks and Communication (`CAN`, `LIN`)
- Differential signals CAN High and CAN Low (high and low speed).
- Single cable bus LIN bus.

## 3. Classification: Presets vs Specialized Algorithms
- **90% of automotive options:**Are **Hardware Configuration Presets** (define time base, channel voltage scale, recommended attenuation e.g. 20 tip:1, DC coupling mode, and overlapping reference curve drive).
- **10% of options:**Use analytical algorithms in `MeasDll.dll` (e.g. secondary ignition voltage calculation, millisecond burning time and coil saturation time).
