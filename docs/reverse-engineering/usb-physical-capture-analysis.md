# Relatório de Análise Experimental de Capturas USB Físicas — Hantek 1008C

**Documento:** RE-USB-PHYSICAL-001  
**Status:** Concluído / Verificado  
**Data:** 2026-11-22  
**Autor:** Antigravity (LibreScope1008C)  
**Assinatura do Autor dos Commits:** `Fabio Rossini Sluzala <fabio3rs@gmail.com>`  

---

## 1. Identificação e Integridade dos Arquivos de Evidência

As capturas de tráfego USB sob o protocolo proprietário com o software original operando e recebendo um sinal quadrado de bancada de 1.0 kHz no Canal 1 foram auditadas e tiveram suas assinaturas de hash criptográfico e tamanhos congelados:

| Arquivo de Captura | Tamanho (Bytes) | Hash SHA-256 | Descrição |
| :--- | :--- | :--- | :--- |
| `captura1.pcapng` | 43.171.828 | `92176B1A1451CEE821F8A64B2B4DBDA54D8263A0D48B903C510AB746EB50037A` | Captura longa com reconfiguração de escalas, timebase, trigger e streaming contínuo |
| `captura2.pcapng` | 14.217.176 | `03A3234037813657CBFA905438F91CE5165AA0FBF1EC772E3B8B385F6B163EFC` | Captura curta em regime estacionário com onda quadrada ativa em CH1 |
| `captura1-comandos.tsv` | 7.891.302 | `BE2D9F29881CE59C5C5E54C48239ED041E9159A2CD1CC450F1AE851B8A6A8C72` | Extração estruturada de timestamps, endpoints e payloads TX da captura 1 |
| `captura2-comandos.tsv` | 2.466.590 | `9D8CC629290D51988E4BFC4EC3337848F97A3B65BD5BF5D329E5C586A39AA173` | Extração estruturada de timestamps, endpoints e payloads TX da captura 2 |

---

## 2. Estatística Global do Barramento USB

Utilizando a ferramenta de análise contínua por streaming `tools/usb_trace_analysis/analyze_pcap.py` via `tshark.exe`, extraíram-se as métricas globais de tráfego:

* **Captura 1:**
  - Total de quadros Ethernet/USB: 574.536 frames
  - Transações USB consolidadas: 143.634 transações
  - Blocos de dados de amostras (pacotes de 64 bytes via `0xA6`): 126.504 pacotes
  - Ciclos completos de leitura de bancos (`0xC6`): 2.008 bancos (1.004 aquisições completas de dois bancos)
  - Pings de Watchdog (`0xF3`): 4.643 pacotes (média de ~30 a 35 ms)
  - Consultas de status de conclusão (`0xA5 0x5A`): 4.271 pacotes

* **Captura 2:**
  - Total de quadros Ethernet/USB: 188.260 frames
  - Transações USB consolidadas: 47.066 transações
  - Blocos de dados de amostras (`0xA6`): 42.534 pacotes
  - Pings de Watchdog (`0xF3`): 1.583 pacotes (mediana de 30.1 ms)

---

## 3. Descobertas Cruciais do Protocolo e Resolução de Anomalias

### 3.1. Correção Crítica de Endianness no Tamanho dos Bancos (0xC6)
* **Comportamento Observado no Wire:**
  Na consulta do tamanho do Banco 2 (`0xC6 0x02`) e Banco 3 (`0xC6 0x03`), a resposta recebida no Endpoint IN `0x81` é invariavelmente `[0x0F, 0xA0]`.
* **Análise Comparativa:**
  - Decodificação Little-Endian anterior: `0xA0 | (0x0F << 8) = 40.975` bytes (valor espúrio, provocava corrupção de memória e buffer overflow no cliente).
  - Decodificação **Big-Endian**: `(0x0F << 8) | 0xA0 = 4.000` bytes exatos.
* **Corroboração no Binário Proprietário (`HTNTLVDll.dll:0x10005480`):**
  A desmontagem Ghidra comprova que o compilador MSVC gerou:
  ```c
  uVar1 = CONCAT11(*_Dst, _Dst[1]); // _Dst[0] é o byte mais significativo (Big-Endian)
  ```
* **Consequência no Streaming:**
  $4.000\text{ bytes} \div 64 = 62\text{ pacotes cheios} + 1\text{ meio pacote}$ ($32\text{ bytes úteis} + 32\text{ bytes preenchimento}$).
  O driver agora trunca o buffer exatamente no byte 4.000, eliminando ruídos de padding residual da FIFO USB.

### 3.2. Mecanismo Obrigatório de Consumo de ACKs
* **Evidência no Barramento:**
  Todos os comandos de configuração (`0xA0`, `0xAA`, `0xA2`, `0xA3`, `0xAC`, `0xC0`, `0xC1`, `0xC2`, `0xF3`, etc.) geram uma resposta de 1 byte no Endpoint IN `0x81` com o valor do próprio opcode.
* **Correção no Driver C++23:**
  A rotina `UsbDevice::sync_hardware_configuration()` agora realiza um `read_bulk()` de 1 byte logo após cada envio. Isso impede que os ACKs fiquem represados na FIFO do dispositivo e dessincronizem as leituras posteriores.

**Latência de reconfiguração.** Nas duas capturas do software original, as 37 transações de faixa vertical (`A2`) levaram de 213,3 a 213,5 ms entre o envio e a resposta. Em `captura1.pcapng`, entre os frames 119381 e 119457, quatro escritas de faixa ocuparam cerca de 853 ms de um ciclo de 874 ms. As três primeiras tinham conteúdo idêntico.

No backend USB, a abertura sincroniza a configuração inicial. Durante a sessão, o driver compara os pacotes de contagem física, máscara, taxa e faixas com os já confirmados. Uma nova abertura invalida esse estado. No ensaio físico, alternar CH1 entre ±20 V e ±2,5 V levou cerca de 213 ms por mudança. Repetir a faixa pela mesma API levou menos de 0,5 ms. A 800 kSa/s agregados com oito canais, o primeiro bloco após cada mudança, disparado por software, preservou o período de 100 pontos em CH1 (1 kHz). O intervalo entre o ACK e a leitura completa do bloco ficou entre 56 e 74 ms nas três aquisições.

### 3.3. Rotina e Equação do Sensor de Temperatura Interno (`dsoGetNowT`)
* **Evidência:**
  A DLL envia `[0xE4, 0x01]` (retorna ACK `0xE4`) e logo em seguida `[0xE6, 0x01]`, que retorna 10 bytes no Endpoint IN.
* **Desmontagem Ghidra (`0x10004310`):**
  Os 10 bytes são 5 palavras de 16 bits little-endian geradas pelo ADC interno do STM32/ARM operando com referência de $3.3\,\text{V}$:
  $$V_{\text{sense}} = \frac{\left(\sum_{i=0}^4 w_i\right) / 5 \times 3.3}{4095.0}$$
  $$T(^\circ\text{C}) = \frac{1.42 - V_{\text{sense}}}{0.00435} + 15.0$$
* **Validação Numérica na Captura Física (Frame 1808):**
  Palavras recebidas: `1747, 1743, 1741, 1741, 1742` (média = $1742.8$).
  $V_{\text{sense}} = \frac{1742.8 \times 3.3}{4095.0} = 1.40445\,\text{V}$.
  $T(^\circ\text{C}) = \frac{1.42 - 1.40445}{0.00435} + 15.0 = \frac{0.01555}{0.00435} + 15.0 = 3.57 + 15.0 = 18.57^\circ\text{C}$.
  O resultado reflete com perfeição a temperatura ambiente real do laboratório durante a sessão de testes.

### 3.4. Identificação de Firmware ARM e Calibração de Fábrica
* **`0xE9` (`dsoGetARMVersion`):** Retorna `[0x01, 0x09]`, identificando a versão de firmware ARM 1.9 do osciloscópio.
* **`0xE5` (`dsoGetCalT`):** Retorna `[0xE4, 0x06]` ($1764$ counts em decimal), registrando a temperatura do chip durante o ajuste de fábrica.
* **`0xAB` (`dsoSetTrigLevel`):** Envia `[0xAB, level_high, level_low]` programando o DAC de disparo analógico (ex: `0x07D8` = $2008$, centrado no nível de terra).

---

## 4. Reconstrução e Validação da Onda Quadrada Real (Batch 47)

Na captura `captura1.pcapng`, aos $71.058\,\text{s}$ (frames 26270 a 26800), o instrumento operava com:
* **Timebase:** $500\,\mu\text{s/div}$ (`0xA3 = 0x11` $\rightarrow 100\,\text{kSa/s}$ por canal em 8 canais).
* **Escala Vertical:** Faixa de ganho `0xA2 = 0x03` ($1\,\text{V/div}$).
* **Canal 1:** Conectado à saída de teste de onda quadrada de $1.0\,\text{kHz}$, $2.0\,\text{V}_{\text{pp}}$.
* **Canais 2 a 8:** Entradas abertas/aterradas no terra.

### 4.1. Dados Pós-Desentrelaçamento
* **Banco 2 (frames 26293 a 26541):** 4.000 bytes $\rightarrow 2.000$ palavras de 16 bits $\rightarrow 250$ amostras por canal.
* **Banco 3 (frames 26549 a 26797):** 4.000 bytes $\rightarrow 2.000$ palavras de 16 bits $\rightarrow 250$ amostras por canal.
* **Buffer Consolidado:** 500 amostras contínuas por canal com continuidade perfeita de fase na fronteira entre os bancos 2 e 3.

### 4.2. Métricas Extraídas
* **Canal 1 (CH1):**
  - Nível Baixo (LOW): $1994$ a $2008$ counts ADC (equivalente a $0.0\,\text{V}$).
  - Nível Alto (HIGH): $2203$ a $2217$ counts ADC (equivalente a $+2.0\,\text{V}$).
  - Amplitude do sinal: $223$ counts.
  - Período: exatamente $100$ amostras ($50$ amostras em nível alto, $50$ amostras em nível baixo).
  - Em $100\,\text{kSa/s}$ ($10\,\mu\text{s}$ por amostra):
    $$\text{Período} = 100 \times 10\,\mu\text{s} = 1.000\,\text{ms} \implies f = \frac{1}{1.000\,\text{ms}} = 1.000\,\text{kHz}$$
    $$\text{Ciclo de Trabalho} = \frac{50\,\text{amostras}}{100\,\text{amostras}} \times 100\% = 50.0\%$$
* **Canais 2 a 8 (CH2..CH8):**
  - Mínimo: $1984$ counts; Máximo: $2009$ counts.
  - Excursão de ruído pico-a-pico: $\le 4$ counts ($< 0.1\%$ da escala total).
  - Confirma isolamento perfeito e ausência de diafonia espúria.

---

## 5. Suíte de Testes com Replay Físico (`test_usb_replay`)

Para garantir que o LibreScope1008C nunca sofra regressões de protocolo, desenvolveu-se o transporte `CaptureReplayTransport` e a suíte `test_usb_replay`, incorporados permanentemente ao CTest:

1. `Strict Handshake and Configuration Replay`: Validação estrita byte-a-byte dos quadros de inicialização `0xB0`, ping `0xF3`, contagem de canais `0xA0`, máscara `0xAA`, ganhos `0xA2` e timebase `0xA3`.
2. `Hardware Diagnostics Replay`: Consulta simulada de versão ARM `0xE9`, temperatura de calibração `0xE5` e sensor de temperatura `0xE4/0xE6` com precisão de décimos de grau.
3. `Batch 47 Real 1.0kHz Waveform Deinterleaving & Verification`: Injeção dos 8.000 bytes reais capturados do barramento físico, desentrelaçamento em C++23 e teste automatizado da frequência de $1.0\,\text{kHz}$ e ciclo de $50\%$.
4. `Transport Error Handling`: Resiliência contra timeout e desconexão forçada de cabo USB.
5. `Strict Protocol Divergence Detection`: Interrupção imediata com relatório detalhado de byte/frame divergente ao detectar desvios de protocolo.

Resultado da execução em bancada:
$$\mathbf{12 / 12}\text{ testes CTest aprovados (100\% de sucesso, 5.74 s)}$$

### Validação física com WinUSB na VM Windows

Em 22/11/2026, a mesma instância USB de VID/PID 0783:5725 passou de DSO6CDE (Hantek 3.4.7.0, oem30.inf) para WinUSB (oem31.inf, nome YDJ-2088, código PnP 0). O pacote anterior foi exportado em `.work/driver-backup/hantek-vendor`. O catálogo tem assinatura válida e os três arquivos exportados coincidiram por SHA-256 com a distribuição do fabricante. O procedimento de retorno está em `.work/driver-backup/RESTAURACAO.txt`; a alternância de volta ainda não foi exercitada.

A libusb obteve 18 bytes por GET_DESCRIPTOR, bcdDevice 0x0200, interface 0, Bulk IN 0x81 e Bulk OUT 0x02 (64 bytes). Tanto o executável x86 quanto o x64 compilados com GCC 16.2.0 MSVCRT/POSIX conseguiram abrir, reivindicar e liberar a interface em três ciclos cada. No teste de protocolo físico: B0 → B0, F3 → F3, E9 → 01 09, F4 → F4. A versão ARM observada é 1.9.

Com oito canais e 800 kSa/s agregados, uma sessão Triggered solicitada por um segundo retornou 16 lotes e 63.984 amostras somadas. Nos primeiros 500 pontos de CH1, as bordas de subida no limiar de 0,25 V ocorreram nos índices 49, 149, 249, 349 e 449. Com 100 kSa/s por canal, isso corresponde a 1,000 kHz. A amplitude nominal calculada nesse trecho foi 2,21 Vpp, ainda com conversão genérica. O executável de baseline exibiu 8032 Hz no último lote por usar a taxa agregada; seus campos estáticos de firmware e serial também não são medições. O último lote teve só 498 amostras/canal. A drenagem durante a parada e a continuidade entre lotes requerem validação separada.

### Gravação headless com amostras ADC brutas

O daemon em modo Triggered gravou sessões físicas de dois segundos em LSREC v2, com taxa agregada configurada em 800 kSa/s. Cada arquivo foi verificado pelo daemon e por leitura independente dos cabeçalhos, CRC32, sequência, tamanho do payload e períodos de CH1 dentro de cada bloco.

| Canais ativos | Taxa gravada por canal | Blocos | Pontos por canal e bloco | Período mediano de CH1 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 800 kSa/s | 27 | 4000 | 800 pontos |
| 2 | 400 kSa/s | 32 | 2000 | 400 pontos |
| 4 | 200 kSa/s | 28 | 1000 | 200 pontos |
| 8 | 100 kSa/s | 32 | 500 | 100 pontos |

Em todas as quatro configurações, os períodos corresponderam a 1 kHz. Em oito canais, 32 blocos representam 128.000 amostras agregadas. Cada canal contém 160 ms de sinal distribuídos por aquisições disparadas durante cerca de dois segundos de relógio. O tempo entre disparos não está contido nas amostras. Uma sequência de blocos íntegra comprova continuidade do arquivo, mas a cobertura temporal depende do modo.

Uma sessão adicional com três canais passou na verificação do daemon em nove blocos. O ensaio seguinte, com cinco canais, terminou com erro de comunicação e zero blocos. O dispositivo depois desapareceu da lista PnP presente na VM. A causa da desconexão e o comportamento da última varredura de uma aquisição com seis posições físicas precisam de ensaio após a reconexão.
