# Pipeline de Aquisição e Processamento de Sinal

## 1. Visão Geral do Fluxo de Execução

O fluxo rastreado no `Scope.exe` e `HTNTLVDll.dll` obedece à seguinte sequência verificável:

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

## 2. Detalhes das Etapas

### 2.1. Alocação de Memória
- Na função `FUN_0043e3a0` (e `FUN_00435020`), são instanciados 8 buffers de 8.000 bytes (`operator new(8000)`).
- Cada buffer acomoda até 4.000 amostras de 16 bits para cada um dos canais analógicos.

### 2.2. Conversão de Tensão e Calibração (`FUN_00406910`)
- A função recebe:
  - Ponteiro para os dados brutos (inteiros de 16 bits).
  - Número de amostras (típico: 4.000).
  - Offset de zero calibrado (lido da tabela de calibração em `0x118aa` de acordo com canal e faixa de tensão `dsoGetRealVoltDIV`).
  - Fator de escala / ganho em ponto flutuante.
- O valor final convertido em Volts é dado por:
  $$V = (S_{\text{raw}} - \text{Offset}_{\text{ch, range}}) \times \text{Scale}_{\text{ch, range}}$$

### 2.3. Detecção de Trigger por Software (`dsoSoftTrigger`)
- O Hantek 1008C não possui circuito comparador de trigger analógico comutável por canal em hardware dedicado para todos os 8 canais.
- A captura de 4.000 pontos é transferida e o algoritmo em software (`dsoSoftTrigger`) escaneia o canal selecionado como fonte de trigger para localizar a transição (subida, descida ou nível) antes de alinhar o display.
