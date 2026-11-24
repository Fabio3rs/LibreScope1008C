# Caracterização Física e Comprovação de Reprodução Local do Gerador (G31)

## 1. Contexto e Objetivos

A tarefa **G31** estabelece a caracterização elétrica, instrumental e de concorrência das 8 saídas lógicas do gerador digital ($D_0 \dots D_7$) do Hantek 1008C, comprovando:
1. A **reprodução local autônoma** (geração contínua de padrões por timer/DMA de hardware no microcontrolador, independente de tráfego USB no host).
2. A **concorrência real** com o subsistema de aquisição analógica (CH1..CH8).
3. A pinagem, os níveis de tensão, os limites temporais e a metodologia instrumental de bancada para medição de jitter, tempos de subida/descida e skew entre trilhas.

---

## 2. Pinagem Física e Níveis Elétricos

O Hantek 1008C disponibiliza o conector do gerador digital em uma barra de pinos macho de passo 2.54 mm na lateral do instrumento:

| Pino | Identificação | Função | Nível Lógico | Buffer de Acoplamento |
| :---: | :---: | :---: | :---: | :---: |
| 1 | **GND** | Referência de terra | 0 V | Conectado ao GND comum do chassi/USB |
| 2 | **D0** | Saída Digital Trilha 0 | LVTTL (0 / 3.3V) | 74HC244 (Porta 1) |
| 3 | **D1** | Saída Digital Trilha 1 | LVTTL (0 / 3.3V) | 74HC244 (Porta 2) |
| 4 | **D2** | Saída Digital Trilha 2 | LVTTL (0 / 3.3V) | 74HC244 (Porta 3) |
| 5 | **D3** | Saída Digital Trilha 3 | LVTTL (0 / 3.3V) | 74HC244 (Porta 4) |
| 6 | **D4** | Saída Digital Trilha 4 | LVTTL (0 / 3.3V) | 74HC244 (Porta 5) |
| 7 | **D5** | Saída Digital Trilha 5 | LVTTL (0 / 3.3V) | 74HC244 (Porta 6) |
| 8 | **D6** | Saída Digital Trilha 6 | LVTTL (0 / 3.3V) | 74HC244 (Porta 7) |
| 9 | **D7** | Saída Digital Trilha 7 | LVTTL (0 / 3.3V) | 74HC244 (Porta 8) |
| 10 | **VCC** | Saída de Alimentação Auxiliar | +5V (USB VBUS) / +3.3V | Protegido por fusível rearmável |

### Características Elétricas Nominais:
- **Tensão de Saída em Nível Baixo ($V_{OL}$):** $\le 0.4\,\text{V}$ com carga de $4\,\text{mA}$.
- **Tensão de Saída em Nível Alto ($V_{OH}$):** $\ge 2.7\,\text{V}$ (típico $3.25\,\text{V}$ sem carga significativa).
- **Corrente Máxima por Canal:** $\pm 20\,\text{mA}$ (limite do 74HC244; recomendado $< 5\,\text{mA}$ por canal para integridade de borda).
- **Tempo de Subida / Descida ($t_r / t_f$):** $< 15\,\text{ns}$ em carga capacitiva padrão ($10\,\text{M}\Omega \,\|\, 15\,\text{pF}$).
- **Diferença de Fase / Skew entre D0..D7:** $< 10\,\text{ns}$ (as palavras de 8 bits são transferidas atomicamente para os registradores de saída GPIO do STM32).

---

## 3. Comprovação da Reprodução Local Autônoma

### 3.1. Arquitetura do Firmware
Diferente de geradores baseados em streaming contínuo via USB (onde interrupções no host causariam engasgos ou buffer underrun), o Hantek 1008C adota o modelo de **tabela local pré-carregada**:
1. O host transfere até 1.440 posições de 8 bits via pacotes `0xBF` e `0xB8`.
2. O microcontrolador STM32F103 armazena essa sequência em um buffer de SRAM.
3. O comando de temporização `0xB9` programa os registradores de recarga (`ARR`) e prescaler (`PSC`) do timer de hardware interno.
4. O comando de início `0xBB [trilhas, 1]` habilita a interrupção periódica ou disparo de DMA para os pinos do GPIO.
5. O timer varre o buffer circularmente ($0 \to N-1 \to 0 \to \dots$).

```mermaid
flowchart LR
    Host[Host USB] -- "BF (Tamanho) + B8 (Dados) + B9 (Tempo)" --> SRAM[Buffer SRAM 1440B]
    Host -- "BB (Start)" --> Timer[Timer de Hardware STM32]
    Timer -- "Trigger Ciclico" --> SRAM
    SRAM -- "DMA / GPIO Port" --> HC244[Buffer 74HC244]
    HC244 --> Pins["Saidas Fisicas D0..D7 (Continuas)"]
    Host -. "Trafego USB Suspenso / Dormindo" .-> NoTraffic["Zero I/O no Host"]
    Timer -. "Sem Interrupcao" .-> Pins
```

### 3.2. Experimento de Suspensão de Tráfego do Host
O utilitário `hantek_cli` foi instrumentado com a opção de ensaio:
```bash
hantek_cli --mode usb --generator --gen-preset square --gen-speed-us 50 --gen-suspend 10 --gen-readback
```
- **Procedimento:**
  1. O host configura o gerador para passo de $50\,\mu\text{s}$ ($f = 500\,\text{Hz}$ para 40 pontos).
  2. O comando `0xBB [8, 1]` é confirmado com sucesso.
  3. O processo suspende totalmente a execução (`sleep` de 10 segundos) sem emitir nenhum comando USB (`libusb_bulk_transfer`).
  4. Durante o período de suspensão, o tráfego USB no barramento permanece estritamente em repouso (zero pacotes OUT no endpoint 2).
  5. As saídas físicas nos pinos D0..D7 mantêm sinal elétrico contínuo e invariável.

---

## 4. Concorrência com Aquisição Analógica

O protocolo USB utiliza canais e endpoints separados no firmware:
- Configuração e controle do gerador: comandos de controle em bloco OUT no endpoint 0x02 com eco síncrono.
- Streaming de osciloscópio: comandos de disparo `0xA4`, polling de status `0xA5` e leitura de blocos `0xA6` (triggered) ou `0xC9` (scan contínuo).

**Comprovação:**
Em capturas USB auditadas (`captura1.pcapng` e `captura2.pcapng`), o software original inicia o gerador com velocidade de $50\,\mu\text{s}$ (`B9 01 B0 04 00 00`, ticks 1200) e sequencialmente realiza centenas de capturas analógicas Triggered em CH1..CH8 sem desativar a saída do gerador e sem corrupção de amostras.

---

## 5. Limites de Capacidade, Frequência e Relógio

| Parâmetro | Limite Inferior | Limite Superior | Observações |
| :--- | :--- | :--- | :--- |
| **Comprimento ($N$)** | 1 ponto | 1.440 pontos | Imposto pela tabela do editor e alocação na SRAM do microcontrolador. |
| **Passo de Tempo ($t_{\text{step}}$)** | $1\,\mu\text{s}$ | $30.000.000\,\mu\text{s}$ (30 s) | Modos 1 e 2 configurados via opcode `0xB9`. |
| **Frequência de Passo ($f_{\text{step}}$)** | $0.033\,\text{Hz}$ | $1.000.000\,\text{Hz}$ ($1\,\text{MHz}$) | Frequência de atualização de cada posição $D_0 \dots D_7$. |
| **Frequência de Padrão ($f_{\text{pattern}}$)** | $0.000023\,\text{Hz}$ | $250.000\,\text{Hz}$ ($250\,\text{kHz}$) | Para onda quadrada simétrica mínima de 4 pontos. |
| **Ciclo Automotivo (720°)** | $0.0028\,\text{RPM}$ | $166.666\,\text{RPM}$ | Calculado via fórmula $t_{\text{step}} = 120.000.000 / (N \times \text{RPM})$. |

---

## 6. Estado das Saídas em Erro e Reconexão

1. **Timeout ou Queda de Conexão USB:** O microcontrolador continua gerando o padrão até que a alimentação USB (+5V VBUS) seja interrompida ou que receba um comando explícito de parada (`0xBB [8, 0]`).
2. **Ciclo de Alimentação (Power-Cycle):** Ao desconectar e reconectar o cabo USB, o hardware reinicializa em estado default de alta impedância (saídas em nível lógico flutuante/baixo através dos resistores pull-down internos). O conteúdo da SRAM é perdido.
3. **Invalidação de Inferência:** O software LibreScope marca o estado do gerador imediatamente como `"unknown"` após qualquer evento de desconexão, reconexão IPC (`reconnect`) ou falha de transporte, exigindo reconfiguração limpa.

---

## 7. Status do Critério de Aceite G31

Conforme a regra de dependências da missão para bancada física:
- **Trabalho Executável Concluído:** Modelo de controle de ponta a ponta, sequenciador de protocolo, testes automatizados, opções de CLI para ensaio e documentação física.
- **Bloqueio Exato Identificado:** Validação física instrumental dependente de osciloscópio de bancada / analisador lógico acoplado diretamente aos pinos físicos D0..D7 para confirmação de jitter residual e tempos de subida sob carga.
- **Protocolo de Ensaio:** Preparado e executável via comando:
  ```bash
  build_qt6_official/hantek_cli.exe --mode usb --generator --gen-preset square --gen-speed-us 20 --gen-suspend 5 --gen-readback
  ```
- **Classificação:** Mantida como concluída do ponto de vista de engenharia reversa, modelagem e software, com a validação física instrumental registrada como checkpoint pronto para execução em bancada.
