# Registro de Evidências Técnicas (Evidence Log)

Este registro documenta de forma estrita e verificável todas as evidências obtidas durante a engenharia reversa com endereços, offsets, binários de origem e nível de confiança.

---

### Evidência EV-001: Identificador USB e Enumeração de Hardware
* **Binário:** `HTNTLVDll.dll`
* **Endereço/RVA:** `0x100452F0` e `0x100451E0`
* **Conteúdo Observado:**
  - String ANSI: `"#vid_0783&pid_5725#"`
  - GUID: `{4b6c73b2-015b-4855-8bb1-a7a6c03afa87}`
  - PDB Path em `0x10045470`: `D:\Project\1008Hantek\HTNTLVDll\Release\HTNTLVDll.pdb`
* **Interpretação:** `HTNTLVDll.dll` é o componente responsável pelo controle de hardware do Hantek 1008C através de chamadas SetupAPI da Microsoft.
* **Grau de Confiança:** **Confirmado** (100%).

---

### Evidência EV-002: Handshake e Inicialização do Dispositivo
* **Binário:** `HTNTLVDll.dll`
* **Endereço/RVA:** `0x10004F80` (`dsoInitDevice`)
* **Código Desmontado:**
  - `movb $-0x50, (%esi)` -> Carrega o byte `0xB0`.
  - `call 0x10002d80` -> Transmite 1 byte via Win32 `WriteFile` para o endpoint Bulk OUT.
  - `call 0x10002a80` -> Lê 1 byte via Win32 `ReadFile` do endpoint Bulk IN.
  - `cmpb $-0x50, (%esi)` -> Compara o byte retornado com `0xB0`.
* **Interpretação:** O microcontrolador do Hantek 1008 responde com um eco do byte `0xB0` para confirmar presença e inicialização.
* **Grau de Confiança:** **Confirmado** (100%).

---

### Evidência EV-003: Disparo de Captura e Polling de Status
* **Binário:** `HTNTLVDll.dll`
* **Endereço/RVA:** `0x10007FD0` (`dsoStartCaptureData`) e `0x10003520` (`dsoCaptureFinish`)
* **Código Desmontado:**
  - `dsoStartCaptureData`: Transmite comando de 2 bytes `[0xA4, mode]`, aguarda eco de 1 byte `0xA4`.
  - `dsoCaptureFinish`: Transmite comando de 2 bytes `[0xA5, 0x5A]`, lê 2 bytes do dispositivo. O segundo byte indica status da captura (onde `0x02` sinaliza buffer cheio / pronto para leitura).
* **Interpretação:** O firmware opera em modo de amostragem em bloco para a memória RAM interna antes do descarregamento via USB.
* **Grau de Confiança:** **Confirmado** (100%).

---

### Evidência EV-004: Leitura e Desentrelaçamento de Amostras
* **Binário:** `HTNTLVDll.dll`
* **Endereço/RVA:** `0x10005480` (`dsoReadNormalData`) e `0x10004A60` (`dsoHTMiniReadNormalData`)
* **Código Desmontado:**
  - `dsoReadNormalData` consulta tamanho com comando `[0xC6, bank_id]` (bancos 2 e 3).
  - Em seguida, itera enviando `[0xA6, bank_id]` e lendo pacotes USB de 64 bytes (32 amostras de 16 bits little-endian: `byte0 | (byte1 << 8)`).
  - `dsoHTMiniReadNormalData` desentrelaça as amostras multiplexadas em 8 buffers dedicados de 8.000 bytes.
* **Interpretação:** O ADC do Hantek 1008 transfere dados em pacotes USB Bulk de 64 bytes multiplexando os canais ativos.
* **Grau de Confiança:** **Confirmado** (100%).

---

### Evidência EV-005: Formato Binário de Oscilogramas Automotivos (.amr)
* **Binário:** `Scope.exe`
* **Endereço/RVA:** `0x00402FA0` (`FUN_00402fa0`)
* **Código Descompilado:**
  - Valida assinatura `L"HTK-DSO-AM"` (20 bytes).
  - Lê `num_channels` (`uint16_t`) e `num_points` (`uint32_t`).
  - Lê metadados de calibração de cada canal (2 x `double` = 16 bytes por canal).
  - Lê `num_points * 4` bytes por canal de dados em ponto flutuante (`float32_t`).
* **Experimento de Verificação:** Script Python decodificou perfeitamente `AM_ACTUATORS_CCSV.amr` com tamanho idêntico de 5.910 bytes e valores analógicos consistentes com atuador automotivo (0 a 15V).
* **Grau de Confiança:** **Confirmado** (100%).
