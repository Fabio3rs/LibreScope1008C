# Mapa de Arquitetura e Dependências

## 1. Grafo de Dependências Estáticas dos Binários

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

### Camada 1: Apresentação e Interação (`Scope.exe`)
- Loop de eventos MFC e classes de documento/visão (`CDocument`, `CView`).
- Thread de renderização periódica e temporização (`FUN_00464c60`).
- Gerenciamento dos 8 canais de entrada analógica e gerador de funções.

### Camada 2: Acesso ao Hardware USB (`HTNTLVDll.dll`)
- Módulo central responsável pelo Hantek 1008C (`D:\Project\1008Hantek\HTNTLVDll`).
- Localiza dispositivos correspondentes à string `#vid_0783&pid_5725#` e GUID `{4b6c73b2-015b-4855-8bb1-a7a6c03afa87}`.
- Realiza I/O USB assíncrono com endpoints Bulk usando `CreateFileA`, `WriteFile`, `ReadFile` e `GetOverlappedResult`.

### Camada 3: Processamento de Sinal e Algoritmos (`MeasDll.dll`, `HTSoftDll.dll`, `HTFFTDll.dll`)
- `MeasDll.dll`: cálculo de 34 medidas automáticas (amplitude, tensões de pico, média aritmética, RMS real, frequência, período, tempos de subida/descida, duty cycle e ignição secundária).
- `HTSoftDll.dll`: decimação, interpolação de dados (linear / sin(x)/x), detecção de ponto de trigger em software (`dsoSoftTrigger`, `dsoSoftCopy`).
- `HTFFTDll.dll`: transformação para o domínio da frequência (`dsoHTFFT`).

### Camada 4: Exibição Gráfica (`HTDisplayDll.dll`)
- Desenho de malhas reticuladas (YT, XY, analisador lógico), escalas de tensão, posições zero de canal e cursores.
