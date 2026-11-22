# Protocolo de Comunicação USB (Hantek 1008C)

## 1. Identificação de Hardware
- **Vendor ID (VID):** `0x0783`
- **Product ID (PID):** `0x5725`
- **Driver Windows:** `HANTEK1008X86.sys` / `HANTEK1008AMD64.sys` (Cypress CyUSB)
- **Linux Udev:**
  ```udev
  SUBSYSTEM=="usb", ATTR{idVendor}=="0783", ATTR{idProduct}=="5725", MODE="0666"
  ```
- **Endpoints USB:**
  - `EP 0x02 OUT` (Bulk): Canal de comandos enviados do host para o osciloscópio.
  - `EP 0x81 IN` (Bulk): Canal de dados e respostas recebidas do osciloscópio.

---

## 2. Conjunto de Comandos e Respostas (Descompilado de `HTNTLVDll.dll`)

Todas as transferências de comando seguem o padrão de escrita com timeout (1000 ms) via `WriteFile` seguida de leitura de confirmação via `ReadFile`.

### 2.1. Handshake / Inicialização (`dsoInitDevice` - RVA `0x4F80`)
- **Comando Enviado:** `[0xB0]` (1 byte)
- **Resposta Esperada:** `[0xB0]` (1 byte)
- **Semântica:** Ping / verificação de presença do microcontrolador/firmware ativo.

### 2.2. Teste de Diagnóstico (`_dsoPengLeiTest@4` - RVA `0x5000`)
- **Comando Enviado:** `[0xF0, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19]` (16 bytes)
- **Resposta Esperada:** `[0xF0]` (1 byte)
- **Semântica:** Teste de eco do barramento de comunicação interna.

### 2.3. Configuração do Número de Canais Ativos (`dsoSetCHNum` - RVA `0x5E50`)
- **Comando Enviado:** `[0xA0, ch_num]` (2 bytes)
  - `ch_num`: Quantidade de canais ativos (se 3, 5 ou 7, a DLL arredonda para o par superior: 4, 6 ou 8).
- **Resposta Esperada:** `[0xA0]` (1 byte)

### 2.4. Habilitação Individual de Canais (`dsoSetCHOpen` - RVA `0x5F10`)
- **Comando Enviado:** `[0xAA, ch0, ch1, ch2, ch3, ch4, ch5, ch6, ch7]` (9 bytes)
  - Cada `chN`: `0x01` (aberto/ativo) ou `0x00` (desativado).
- **Resposta Esperada:** `[0xAA]` (1 byte)

### 2.5. Configuração da Faixa de Tensão por Canal (`dsoSetCHVolt` - RVA `0x6160`)
- **Comando Enviado:** `[0xA2, v0, v1, v2, v3, v4, v5, v6, v7]` (9 bytes)
  - `vN`: Código da escala de tensão para o canal N (faixa 0..3 codificando atenuação / ganho do circuito analógico frontal).
- **Resposta Esperada:** `[0xA2]` (1 byte)

### 2.6. Configuração da Taxa de Amostragem (`dsoSetSampleRate` - RVA `0x7860`)
- **Comando Enviado:** `[0xA3, rate_code]` (2 bytes)
  - `rate_code`: Código do divisor / timebase do conversor ADC interno.
- **Resposta Esperada:** `[0xA3]` (1 byte)

### 2.7. Disparo de Aquisição (`dsoStartCaptureData` - RVA `0x7FD0`)
- **Comando Enviado:** `[0xA4, mode]` (2 bytes)
  - `mode`: `0x02` se modo de captura específico; caso contrário `0x01`.
- **Resposta Esperada:** `[0xA4]` (1 byte)

### 2.8. Consulta de Estado da Aquisição (`dsoCaptureFinish` - RVA `0x3520`)
- **Comando Enviado:** `[0xA5, 0x5A]` (2 bytes, constante `0x5AA5` em little-endian)
- **Resposta Esperada:** `[status_low, status_high]` (2 bytes)
  - `status_high == 0x02`: Indica que a captura foi concluída e os dados estão prontos na memória do dispositivo.

### 2.9. Leitura de Dados Amostrados (`dsoReadNormalData` - RVA `0x5480`)
A leitura é efetuada em dois bancos (índices `0x02` e `0x03`):
1. **Consulta de Tamanho do Bloco:**
   - Envia: `[0xC6, bank_id]` (2 bytes)
   - Recebe: `[len_high, len_low]` (2 bytes, tamanho total em words/amostras).
   - O número de pacotes USB é calculado como: `packet_count = (length / 64) + (length % 64 ? 1 : 0)`.
2. **Leitura dos Pacotes:**
   - Para cada pacote:
     - Envia: `[0xA6, bank_id]` (2 bytes).
     - Recebe: 64 bytes via Bulk IN.
     - Cada pacote contém 32 amostras de 16 bits (`sample = byte0 | (byte1 << 8)`).
3. **Desentrelaçamento (`dsoHTMiniReadNormalData` - RVA `0x4A60`):**
   - As amostras chegam multiplexadas na sequência dos canais ativados.
   - A função separa as amostras consecutivas em 8 buffers dedicados de até 4.000 amostras (8.000 bytes por canal).
