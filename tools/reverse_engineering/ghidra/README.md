# Reproducible Reverse Engineering Workflow in Ghidra (G04)

This directory contains official scripts for Headless Analyzer automation for Hantek 1008C binaries.

## 1. Prerequisites
- **Ghidra:**v12.2_PUBLIC (installed in `C:\ghidra_12.2_PUBLIC`)
- **Java Runtime:** OpenJDK 25.0.3+ LTS 64-bit
- **Target binaries:** Located in `Hantek1008C/` (`Scope.exe`, `HTNTLVDll.dll`, `MeasDll.dll`, `HTFFTDll.dll`, `HTDisplayDll.dll`).

## 2. Available Scripts
- `ExportFunctionsAndXrefs.java`: Ghidra script for deterministic extraction of functions, callers, callers, input points, sizes and hash SHA-256 from binary in JSON format.
- `run_headless_analysis.ps1`: Wrapper PowerShell orchestrating the creation of the temporary headless Ghira project, binary import, script execution and report export.

## 3. Execution Instructions

To parse `MeasDll.dll`:
```powershell
powershell -ExecutionPolicy Bypass -File tools/reverse_engineering/ghidra/run_headless_analysis.ps1 -TargetBinary Hantek1008C\MeasDll.dll
```

To parse `HTNTLVDll.dll`:
```powershell
powershell -ExecutionPolicy Bypass -File tools/reverse_engineering/ghidra/run_headless_analysis.ps1 -TargetBinary Hantek1008C\HTNTLVDll.dll
```

To parse `Scope.exe`:
```powershell
powershell -ExecutionPolicy Bypass -File tools/reverse_engineering/ghidra/run_headless_analysis.ps1 -TargetBinary Hantek1008C\Scope.exe
```

## 4. Traceability of the Researched Functions

| Module | Symbol / RVA | Address VA | Function in Hantek 1008C |
|---|---|---|---|
| `MeasDll.dll` | `0x1240` | `0x10001240` | `PreMeas`: Larger 5 algorithm and smaller 5 valleys |
| `MeasDll.dll` | `0x13C0` | `0x100013C0` | `CalRiseTime`: Ascent time measurement (10% to 90%) |
| `MeasDll.dll` | `0x1830` | `0x10001830` | `CalVpp`: Peak to peak voltage calibrated by V/div |
| `MeasDll.dll` | `0x1D00` | `0x10001D00` | `AMCalSecondaryIgnitionPlugLead`: Secondary ignition diagnosis |
| `HTNTLVDll.dll` | `0x6AD0` | `0x10006AD0` | `dsoSetGeneratorOutput`: Generator drive (B7 + BB) |
| `HTNTLVDll.dll` | `0x6B90` | `0x10006B90` | `dsoSetGeneratorTimeUS`: Time adjustment in microseconds (B9) |
| `HTNTLVDll.dll` | `0x4630` | `0x10004630` | `dsoHTMiniFlash`: Generator digital table upload (BF + B8) |
| `HTNTLVDll.dll` | `0x5AF0` | `0x10005AF0` | `dsoSaveToDevice`: Save hardware speed (EA) |
| `Scope.exe` | `0x00402FA0` | `0x00402FA0` | AMR (`HTK-DSO-AM`) waveform reader and validator |
| `Scope.exe` | `0x00439F60` | `0x00439F60` | MiniFlash drive wrapper for sending to generator |
| `Scope.exe` | `0x0043B2A0` | `0x0043B2A0` | Generator Interface Event Dispatcher |
| `Scope.exe` | `0x00434170` | `0x00434170` | `CHard` Builder: 1440 points buffer allocation (2880 bytes) |
