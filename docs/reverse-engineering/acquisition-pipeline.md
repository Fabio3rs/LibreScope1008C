# Signal Acquisition and Processing Pipeline

## 1. Execution Flow Overview

The flow tracked in `Scope.exe` and `HTNTLVDll.dll` follows the following checkable sequence:

```mermaid
sequenceDiagram
    participant GUI as Scope.exe (UI / MFC)
    participant Thread as Acquisition Worker (Scope.exe)
    participant DLL as HTNTLVDll.dll
    participant USB as Hantek 1008C (Hardware USB)

    GUI->>DLL: dsoSearch() / dsoCheck()
    DLL->>USB: SetupDi Enum + Ping [0xB0]
    USB-->>DLL: [0xB0] (OK)
    
    GUI->>DLL: dsoInitDevice(dev_id)
    DLL->>USB: Write [0xB0] -> Read [0xB0]
    
    Note over Thread,DLL: Início da Rotina de Calibração / Setup (FUN_00435020)
    Thread->>DLL: dsoSetGND()
    Thread->>DLL: dsoSetCHNum(8) -> USB [0xA0, 0x08]
    Thread->>DLL: dsoSetCHOpen(...) -> USB [0xAA, ...]
    Thread->>DLL: dsoSetSampleRate(0x11) -> USB [0xA3, 0x11]
    Thread->>DLL: dsoSetCHVolt(...) -> USB [0xA2, ...]
    
    Note over Thread,DLL: Loop Contínuo de Captura (FUN_0043e3a0 / FUN_00435b90)
    Thread->>DLL: dsoStartCaptureData(mode) -> USB [0xA4, mode]
    loop Polling de Conclusão (Timeout 1000 iterações)
        Thread->>DLL: dsoCaptureFinish()
        DLL->>USB: Write [0xA5, 0x5A]
        USB-->>DLL: Read [status_l, status_h]
    end
    Note over Thread: status_h == 2 (Pronto)
    
    Thread->>DLL: dsoHTMiniReadNormalData()
    DLL->>USB: Read Bank 2 & 3 via [0xC6] e [0xA6] em blocos de 64B
    USB-->>DLL: Amostras ADC 16-bit multiplexadas
    DLL-->>Thread: 8 buffers desentrelaçados (8000 bytes cada)
    
    Note over Thread: Processamento de Software
    Thread->>Thread: FUN_00406910 (Conversão ADC -> Tensão com Calibração)
    Thread->>DLL: dsoSoftTrigger(...) (Busca do ponto de disparo)
    Thread->>DLL: dsoSoftCopy(...)
    Thread->>GUI: FUN_0046b400 (Atualização do Framebuffer de Renderização)
```

## 2. Step Details

### 2.1. Memory Allocation
- In the `FUN_0043e3a0` function (and `FUN_00435020`), 8 buffers of 8,000 bytes (`operator new(8000)`) are instantiated.
- Each buffer accommodates up to 4,000 samples of 16 bits for each of the analog channels.

### 2.2. Voltage and Calibration Conversion (`FUN_00406910`)
- The function receives:
  - Pointer for raw data (16 bits)
  - Number of samples (typical: 4.000).
  - Zero offset calibrated (read from calibration table in `0x118aa` according to channel and voltage range `dsoGetRealVoltDIV`).
  - Scale factor / gain in floating point.
- The final value converted into Volts is given by:
  $$V = (S_{\text{raw}} - \text{Offset}_{\text{ch, range}}) \times \text{Scale}_{\text{ch, range}}$$

### 2.3. Trigger Detection by Software (`dsoSoftTrigger`)
- The Hantek 1008C has no channel-comchangeable analog trigger comparator circuit on dedicated hardware for all 8 channels.
- The capture of 4,000 points is transferred and the software algorithm (`dsoSoftTrigger`) scans the selected channel as a trigger source to locate the transition (up, down, or level) before aligning the display.
