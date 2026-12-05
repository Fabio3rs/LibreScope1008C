# Architecture and Dependency Map

## 1. Binary Static Dependencies Graph

```mermaid
graph TD
    Scope[Scope.exe (MFC GUI)] --> HTNTLV[HTNTLVDll.dll (Hardware Driver 1008C)]
    Scope --> HTDisplay[HTDisplayDll.dll (Desenho GDI)]
    Scope --> Meas[MeasDll.dll (Cálculos de Medições)]
    Scope --> HTSoft[HTSoftDll.dll (Processamento / Filtros)]
    Scope --> HTFFT[HTFFTDll.dll (FFT)]
    Scope --> HTHard[HTHardDll.dll (Legado DDS / FPGA)]
    Scope --> HTLAN[HTLANDll.dll (DSO via Rede)]
    
    HTNTLV --> SetupAPI[SETUPAPI.dll (Enumeração Plug-and-Play)]
    HTNTLV --> Kernel32[KERNEL32.dll (Win32 USB Handle I/O)]
    
    HTHard --> HTSoft
    HTLAN --> HTSoft
```

## 2. Camadas Funcionais

### 1 Layer: Presentation and Interaction (`Scope.exe`)
- MFC and documento/visão (`CDocument`, `CView`) events loop.
- Periodic rendering and timing thread (`FUN_00464c60`).
- Management of 8 analog input channels and function generator.

### 2 Layer: Access to USB Hardware (`HTNTLVDll.dll`)
- Central module responsible for Hantek 1008C (`D:\Project\1008Hantek\HTNTLVDll`).
- Finds devices corresponding to the string `#vid_0783&pid_5725#` and GUID `{4b6c73b2-015b-4855-8bb1-a7a6c03afa87}`.
- I/O USB is asynchronous with Bulk endpoints using `CreateFileA`, `WriteFile`, `ReadFile` and `GetOverlappedResult`.

### 3 Layer: Signal Processing and Algorithms (`MeasDll.dll`, `HTSoftDll.dll`, `HTFFTDll.dll`)
- `MeasDll.dll`: calculation of 34 automatic measurements (amplitude, peak voltages, arithmetic mean, real RMS, frequency, period, subida/descida times, duty cycle and secondary ignition).
- `HTSoftDll.dll`: decimation, data interpolation (linear / sin(x)/x), detection of trigger point in software (`dsoSoftTrigger`, `dsoSoftCopy`).
- `HTFFTDll.dll`: transformation to the frequency domain (`dsoHTFFT`).

### 4 Layer: Graphical Display (`HTDisplayDll.dll`)
- Drawing of cross-linked meshes (YT, XY, logical analyzer), voltage scales, zero channel positions and cursors.
