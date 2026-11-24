# Fluxo de Engenharia Reversa Reproduzível no Ghidra (G04)

Este diretório contém os scripts oficiais para automação do Ghidra Headless Analyzer para os binários do Hantek 1008C.

## 1. Pré-requisitos
- **Ghidra:** v12.2_PUBLIC (instalado em `C:\ghidra_12.2_PUBLIC`)
- **Java Runtime:** OpenJDK 25.0.3+ LTS 64-bit
- **Binários Alvo:** Localizados em `Hantek1008C/` (`Scope.exe`, `HTNTLVDll.dll`, `MeasDll.dll`, `HTFFTDll.dll`, `HTDisplayDll.dll`).

## 2. Scripts Disponíveis
- `ExportFunctionsAndXrefs.java`: Script Ghidra para extração determinística de funções, chamadores, chamados, pontos de entrada, tamanhos e hash SHA-256 do binário em formato JSON.
- `run_headless_analysis.ps1`: Wrapper PowerShell que orquestra a criação do projeto Ghidra headless temporário, importação do binário, execução do script e exportação de relatórios.

## 3. Instruções de Execução

Para analisar `MeasDll.dll`:
```powershell
powershell -ExecutionPolicy Bypass -File tools/reverse_engineering/ghidra/run_headless_analysis.ps1 -TargetBinary Hantek1008C\MeasDll.dll
```

Para analisar `HTNTLVDll.dll`:
```powershell
powershell -ExecutionPolicy Bypass -File tools/reverse_engineering/ghidra/run_headless_analysis.ps1 -TargetBinary Hantek1008C\HTNTLVDll.dll
```

Para analisar `Scope.exe`:
```powershell
powershell -ExecutionPolicy Bypass -File tools/reverse_engineering/ghidra/run_headless_analysis.ps1 -TargetBinary Hantek1008C\Scope.exe
```

## 4. Rastreabilidade das Funções Investigadas

| Módulo | Símbolo / RVA | Endereço VA | Função no Hantek 1008C |
|---|---|---|---|
| `MeasDll.dll` | `0x1240` | `0x10001240` | `PreMeas`: Algoritmo de 5 maiores picos e 5 menores vales |
| `MeasDll.dll` | `0x13C0` | `0x100013C0` | `CalRiseTime`: Medição de tempo de subida (10% a 90%) |
| `MeasDll.dll` | `0x1830` | `0x10001830` | `CalVpp`: Tensão pico a pico calibrada por V/div |
| `MeasDll.dll` | `0x1D00` | `0x10001D00` | `AMCalSecondaryIgnitionPlugLead`: Diagnóstico de ignição secundária |
| `HTNTLVDll.dll` | `0x6AD0` | `0x10006AD0` | `dsoSetGeneratorOutput`: Acionamento do gerador (B7 + BB) |
| `HTNTLVDll.dll` | `0x6B90` | `0x10006B90` | `dsoSetGeneratorTimeUS`: Ajuste de temporização em microssegundos (B9) |
| `HTNTLVDll.dll` | `0x4630` | `0x10004630` | `dsoHTMiniFlash`: Upload de tabela digital do gerador (BF + B8) |
| `HTNTLVDll.dll` | `0x5AF0` | `0x10005AF0` | `dsoSaveToDevice`: Salvar velocidade no hardware (EA) |
| `Scope.exe` | `0x00402FA0` | `0x00402FA0` | Leitor e validador de formas de onda AMR (`HTK-DSO-AM`) |
| `Scope.exe` | `0x00439F60` | `0x00439F60` | Wrapper de acionamento do MiniFlash para envio ao gerador |
| `Scope.exe` | `0x0043B2A0` | `0x0043B2A0` | Dispatcher de eventos da interface do gerador |
| `Scope.exe` | `0x00434170` | `0x00434170` | Construtor de `CHard`: alocação de buffer de 1440 pontos (2880 bytes) |
