# Inventário de Binários e Bibliotecas (Hantek 1008C v1.0.14)

Os binários originais localizam-se em `C:\Program Files (x86)\Hantek1008C\` e uma cópia local de referência está em `c:\Users\Hantek1008c\Hantek1008C\`.

## 1. Tabela de Módulos Binários

| Binário | Tamanho (bytes) | Arquitetura | Runtime / Dependências Primárias | Responsabilidade Funcional Primária |
| :--- | :--- | :--- | :--- | :--- |
| `Scope.exe` | 4.573.696 | PE32 x86 | MFC140U, VCRUNTIME140, Gdiplus | Aplicação GUI MFC principal, gerenciamento de janelas, templates de documento, orquestração de threads. |
| `HTNTLVDll.dll` | 334.336 | PE32 x86 | KERNEL32, SETUPAPI | **Camada de Hardware Hantek 1008 ("NT Low Voltage" / Mini DSO)**. Realiza enumeração SetupAPI (`VID_0783&PID_5725`), comunicação USB Win32 (`CreateFile`, `ReadFile`, `WriteFile`, overlapped I/O) e gerador de sinais. |
| `HTHardDll.dll` | 73.728 | PE32 x86 | HTSoftDll, KERNEL32 | Camada de hardware para modelos legados/FPGA (DSO-2000/5000 com SDRAM/FPGA). Apenas 14 símbolos importados pelo Scope.exe (principalmente DDS genérico). |
| `HTSoftDll.dll` | 57.344 | PE32 x86 | KERNEL32 | Algoritmos de software DSO: interpolação (sinc/linear), tabelas de senos, soft-trigger, decimação, pass/fail. |
| `HTDisplayDll.dll` | 53.248 | PE32 x86 | GDI32, USER32, KERNEL32 | Renderização gráfica GDI: grids (YT, XY, ARB, Logic Analyzer), cursores, pentágonos de canal, knobs e marcadores de nível. |
| `MeasDll.dll` | 53.248 | PE32 x86 | KERNEL32 | Algoritmos de medições automáticas (Vpp, Vmax, Vmin, Vtop, Vbase, Vrms, Freq, Period, Duty, Rise/Fall time, AMCalSecondaryIgnitionPlugLead). |
| `HTFFTDll.dll` | 53.248 | PE32 x86 | KERNEL32 | Algoritmo FFT (`dsoHTFFT`) para análise espectral de canais. |
| `HTLANDll.dll` | 69.632 | PE32 x86 | HTSoftDll, WS2_32, KERNEL32 | Comunicação com modelos com interface de rede Ethernet/LAN. |
| `HTETSDll.dll` | 45.056 | PE32 x86 | KERNEL32 | Suporte a amostragem em tempo equivalente (ETS / TDC) - não aplicável ao 1008C. |
| `CyUSB.dll` | 139.264 | .NET CLR | mscoree.dll | Biblioteca gerenciada Cypress USB (.NET wrapper - mantida no pacote para compatibilidade, não chamada pelo `Scope.exe` nativo). |
| `QRGenerator.dll` | 57.344 | PE32 x86 | KERNEL32 | Gerador de QR Code (`_DllGenneratorQR@16`). |

## 2. Drivers e Identificação USB
- **Arquivo INF:** `Driver/Win10/HANTEK1008.inf`
- **Driver Binário:** `Hantek1008AMD64.sys` / `Hantek1008X86.sys` (Cypress CyUSB reempacotado)
- **Vendor ID (VID):** `0x0783`
- **Product ID (PID):** `0x5725`
- **Device Class GUID:** `{36FC9E60-C465-11CF-8056-445566778899}` (USB Devices)
- **Interface GUID interna:** `{4b6c73b2-015b-4855-8bb1-a7a6c03afa87}` (GUID codificado estaticamente em `HTNTLVDll.dll`)

## 3. Recursos e Arquivos de Dados
- **Waveforms automotivas:** `Auto/wfm/*.amr` (87 arquivos com curvas de referência para atuadores, sensores, primário/secundário de ignição, CAN, LIN, etc.).
- **Configurações:** `Default.set` (3.074 bytes, arquivo binário de estado inicial dos 8 canais).
- **Traduções:** `language/Lan_English.lug`, `language/Lan_German.lug`, `language/Lan_Chinese.lug`.
- **Ajuda:** `DSOHelp-English.chm` (1.681.952 bytes).
