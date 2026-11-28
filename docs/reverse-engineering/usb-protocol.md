# Protocolo USB Completo e Matriz de Validação Cruzada (Hantek 1008C)

Este documento consolida a especificação exata e exaustiva do protocolo USB do **Hantek 1008C**, auditada e comprovada por validação cruzada entre:
1. **Descompilação do `Scope.exe` no Ghidra MCP.**
2. **Desmontagem das funções exportadas de `HTNTLVDll.dll` via LLVM `llvm-objdump`.**
3. **Driver upstream de referência `libsigrok` (PR #301 - `protocol.c` / `api.c`).**
4. **Registros de laboratório em hardware real do projeto `vk4tmz/hantek-1008c` (`protocol.md`).**

---

## 1. Parâmetros de Transporte USB

* **Vendor ID (VID):** `0x0783`
* **Product ID (PID):** `0x5725`
* **Interface:** `0` (Vendor-specific Class `0xFF`)
* **Endpoint de Envio (Comandos):** `EP 0x02 OUT` (Bulk transfer, packet max 64 bytes)
* **Endpoint de Recepção (Dados/Respostas):** `EP 0x81 IN` (Bulk transfer, packet max 64 bytes)
* **Velocidade de Barramento:** USB Full-Speed (12 Mbit/s)
* **Timeout Típico:** 1000 ms

---

## 2. Matriz Exaustiva de Comandos

| Opcode | Função Simbólica Original (`HTNTLVDll.dll`) | Formato TX (Bytes) | Resposta RX | Timeout / Cadência | Evidência Ghidra / LLVM | Evidência Upstream (`libsigrok`) | Grau de Confiança |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `0xB0` | `dsoInitDevice` | `[B0]` (1B) | `[B0]` (1B) | Startup (espera 700 ms) | `0x10004F80`: `movb $-0x50` | `b0`: inicialização de transporte | **Confirmado** (100%) |
| `0xF3` | `dsoStartWatch` | `[F3]` (1B) | `[F3]` (1B) | Periódico (medianas de 15,829 e 30,131 ms nas duas capturas) | `0x10008060`: `movb $-0xd` | `f3`: keepalive/watchdog ping | **Confirmado** (100%) |
| `0xF4` | `dsoEndWatch` | `[F4]` (1B) | `[F4]` (1B) | Encerramento de sessão | `0x10003B80`: `movb $-0xc` | Finalização de monitoramento | **Confirmado** (100%) |
| `0xF5` | `dsoSetGND` | `[F5]` (1B) | `[F5]` (1B) | Calibração de auto-zero | `0x10006A60`: `movb $-0xb` | Comuta entradas analógicas para GND | **Confirmado** (100%) |
| `0xF6` | `dsoExitGND` | `[F6]` (1B) | `[F6]` (1B) | Fim de calibração | `0x10003BF0`: `movb $-0xa` | Retorna entradas para sinal externo | **Confirmado** (100%) |
| `0xA0` | `dsoSetCHNum` | `[A0, ch_count]` (2B) | `[A0]` (1B) | Ao reconfigurar canais | `0x10005E50`: `movb $-0x60` | Configura quantidade de canais físicos | **Confirmado** (100%) |
| `0xAA` | `dsoSetCHOpen` | `[AA, en0..en7]` (9B) | `[AA]` (1B) | Ao reconfigurar canais | `0x10005F10`: `movb $-0x56` | Máscara de canais ativos (0 ou 1) | **Confirmado** (100%) |
| `0xA2` | `dsoSetCHVolt` | `[A2, v0..v7]` (9B) | `[A2]` (1B) | Ao mudar range (0..3) | `0x10006160`: `movb $-0x5e` | Ganho analógico por canal | **Confirmado** (100%) |
| `0xA3` | `dsoSetSampleRate` | `[A3, rate_code]` (2B)| `[A3]` (1B) | Ao mudar timebase | `0x10007860`: `movb $-0x5d` | Seletor de timebase / taxa base | **Confirmado** (100%) |
| `0xAC` | `dsoSetHTrigPos` | `[AC, p1..p8]` (9B) | `[AC]` (1B) | Ao mudar timebase/posição | `0x10006CC0`: `movb $-0x54` | 3 inteiros big-endian: `[16b, 24b, 24b]` | **Confirmado** (100%) |
| `0xAB` | `dsoSetTrigLevel` | `[AB, lev_h, lev_l]` (3B) | `[AB]` (1B) | Ao mudar trigger | `0x10007A60` | Nível do trigger (código ADC 12-bit) | **Confirmado** (100%) |
| `0xC1` | `dsoSetTriggerInfo`| `[C1, src, slope]` (3B) | `[C1]` (1B) | Ao mudar fonte/borda | `Scope.exe`: `dsoSetTriggerInfo` | `src`: 0..8, `slope`: 0 (subida), 1 (descida)| **Confirmado** (100%) |
| `0xA4` | `dsoStartCaptureData`| `[A4, mode]` (2B) | `[A4]` (1B) | Início de captura | `0x10007FD0`: `movb $-0x5c` | `mode`: 1 (Triggered ou Scan), 2 (Roll) | **Confirmado** (100%) |
| `0xC0` | `dsoTriggerEnable` | `[C0]` (1B) | `[C0]` (1B) | Pré-captura Trigger | `0x10008180`: `movb $-0x40` | Arma circuito de detecção de disparo | **Confirmado** (100%) |
| `0xC2` | `dsoForceTrigger` | `[C2]` (1B) | `[C2]` (1B) | Auto-trigger / forçado | `0x10003C60`: `movb $-0x3e` | Força transição de disparo | **Confirmado** (100%) |
| `0xA5` | `dsoCaptureFinish` | `[A5, 5A]` (2B) | `[A5, estado]` (2B) | Consulta após armar | `0x10003520` | Estado 2 libera a leitura normal dos bancos | PCAP e chamador em `Scope.exe` |
| `0xC6` | `dsoReadNormalData`| `[C6, bank]` (2B) | `[len_h, len_l]` (2B)| Modo Triggered | `0x10005480`: `movb $-0x3a` | Consulta tamanho dos bancos 2 e 3 | **Confirmado** (100%) |
| `0xA6` | `dsoReadNormalData`| `[A6, bank]` (2B) | 64B por pacote | Modo Triggered | `0x10005480`: `movb $-0x5a` | Descarrega pacotes de amostras de 16-bit | **Confirmado** (100%) |
| `0xC7` | `dsoHTMiniReadRollData`| `[C7]` (1B) | `[len_h, len_l]` (2B)| Modo Roll contínuo | `Scope.exe` import | Consulta bytes prontos no ring buffer | **Confirmado** (100%) |
| `0xC8` | `dsoHTMiniReadRollData`| `[C8]` (1B) | 64B por pacote | Modo Roll contínuo | `Scope.exe` import | Lê bloco contínuo de amostras | **Confirmado** (100%) |
| `0xC9` | `dsoHTMiniReadScanData`| `[C9]` (1B) | `[len_h, len_l]` (2B)| Modo Scan contínuo | `Scope.exe` import | Consulta bytes prontos de scan | **Confirmado** (100%) |
| `0xCA` | `dsoHTMiniReadScanData`| `[CA]` (1B) | 64B por pacote | Modo Scan contínuo | `Scope.exe` import | Lê bloco contínuo de scan | **Confirmado** (100%) |
| `0xB7` | `dsoSetGeneratorOutput`, `dsoHTMiniFlash` | `[B7, seletor]` (2B) | `[B7]` (1B) | Gerador | `0x10006AD0`, `0x10004630` | Seleciona slot | Binário e PCAP para slot 0 |
| `0xBB` | `dsoSetGeneratorOutput` | `[BB, trilhas, habilitar]` (3B) | `[BB]` (1B) | Gerador | `0x10006AD0` | Configura o estado de saída | Binário e PCAP para oito trilhas, ON e OFF |
| `0xB9` | `dsoSetGeneratorTimeUS` | `[B9, modo, contagem LE32]` (6B) | `[B9]` (1B) | Gerador | `0x10006B90` | Ajusta a temporização sem reenviar os estados | Binário e PCAP no modo 1; modo 2 no binário |
| `0xBF` | `dsoHTMiniFlash` | `[BF, posições LE16]` (3B) | `[BF]` (1B) | Download do gerador | `0x10004630` | Anuncia o comprimento | Binário e PCAP para 40 e 300 posições |
| `0xB8` | `dsoHTMiniFlash` | `[B8, índice, dados]` (64B) | `[B8]` (1B) | Download do gerador | `0x10004630` | Índice começa em 1, até 62 posições úteis por bloco | Binário e PCAP, inclusive preenchimento zero no último bloco |
| `0xBA` | `dsoHTMiniFlash` | `[BA]` (1B) | 64B por solicitação | Leitura do gerador | `0x10004630` | Primeira resposta começa com comprimento LE16 | Binário; pendente em PCAP |
| `0xBC` | `dsoSetIOEnableProgram` | `[BC, modo]` (2B) | `[BC]` (1B) | Gerador | Ver relatório do gerador | Envia o bit menos significativo do argumento | Binário; efeito físico pendente |
| `0xEA` | `dsoSaveToDevice` | `[EA]` (1B) | `[EA]` (1B) | Save Speed to device | `0x10005AF0` | Comando separado do Download | Binário e PCAP; persistência pendente |
| `0xA1` | `dsoDownload` | `[A1, (N−1) LE16 com bit 15 ligado]`, blocos de 64B e `[A1, (N−1) LE16 com bit 15 limpo]` | Leitura de 1B após cabeçalho e cada bloco, valor não comparado | Fluxo separado do Download do editor | `0x100035C0` | Palavras de 16 bits com 12 bits de dados e flags | Binário; função na interface pendente |
| `0xE9` | `dsoGetARMVersion` | `[E9]` (1B) | `[maj, min]` (2B) | Identificação | `0x10003CE0`: `movb $-0x17` | Versão de firmware do ARM (Major, Minor) | **Confirmado** (100%) |
| `0xB5` | `dsoReadCalData` (Banco 1) | `[B5]` (1B) | 64B pacote | Calibração de fábrica | `dsoReadCalData @ 0x10005360` | Primeiras 32 palavras de calibração | **Confirmado** (100%) |
| `0xB6` | `dsoReadCalData` (Banco 2) | `[B6]` (1B) | 64B pacote | Calibração de fábrica | `dsoReadCalData @ 0x10005360` | Últimas 32 palavras de calibração | **Confirmado** (100%) |
| `0xF7` | `dsoReadAmpCalData` (B1) | `[F7]` (1B) | 64B pacote | Calibração amplitude | `dsoReadAmpCalData @ 0x100050A0` | Primeiras 32 palavras de calibração de amplitude | **Confirmado** (100%) |
| `0xF8` | `dsoReadAmpCalData` (B2) | `[F8]` (1B) | 64B pacote | Calibração amplitude | `dsoReadAmpCalData @ 0x100050A0` | 32 palavras intermediárias | **Confirmado** (100%) |
| `0xFA` | `dsoReadAmpCalData` (B3) | `[FA]` (1B) | 56B pacote | Calibração amplitude | `dsoReadAmpCalData @ 0x100050A0` | Últimas 28 palavras de calibração de amplitude | **Confirmado** (100%) |

---

O relatório do gerador reúne as fórmulas de B9, as condições de interrupção e a validação dos pacotes BF/B8 em captura. [Gerador digital](generator.md)

## 3. Geometria de Aquisição e Divisores de Amostragem

### 3.1. Tratamento de Canais Ímpares ("Dummy Lanes")
O comando `A0` configura a quantidade de vias por varredura. Em Triggered até a base 0x17, três, cinco e sete canais ativos ocupam quatro, seis e oito vias, respectivamente. A recepção descarta a via de preenchimento. Nas bases Triggered 0x18 e 0x19, `dsoSetCHNum` (DLL, 0x10005E50) envia a quantidade literal e `dsoHTMiniReadNormalData` (0x10004A60) usa essa mesma largura para separar os canais. Roll e Scan têm geometria própria.

Na bancada, mantivemos o sinal de calibração em CH1 e comparamos as larguras literal e arredondada com três, cinco e sete canais. Foram duas capturas por configuração em cada uma das duas bases lentas. Com três canais e 50% de pré-disparo, usar quatro vias posicionou a divisão dos bancos em 5328/2672 bytes. Usar três vias posicionou-a em 3996/4004. Com cinco e sete vias, a divisão ficou em 4000/4000 e 4004/3996 bytes.

O daemon gravou dois blocos por combinação de base e quantidade de canais. Em cada bloco, a largura de três vias produziu 1333 pontos por canal e uma palavra final. Cinco vias produziram 800 pontos por canal. Sete vias produziram 571 pontos por canal e três palavras finais. A leitura independente confirmou todas as 4000 palavras por bloco, o relógio nominal dividido pela largura, a sequência e o CRC. A excursão entre os percentis 5 e 95 de CH1 ficou em 197–198 códigos ADC e chegou a dois códigos nas demais entradas. A referência de 1 kHz excede Nyquist nessas configurações e serviu para distinguir a via ativa. As gravações antigas continuam descrevendo a largura e a taxa programadas na época. Registros em `.work/slow-odd-20261123-081725/`.

#### Máscaras com canais intercalados

A DLL usa uma estratégia própria quando A0 arredonda a largura. Em `dsoSetCHOpen` (0x10005F10), AA inclui também o primeiro canal desabilitado. A rotina `dsoHTMiniReadNormalData` (0x10004A60) pula essa via ao publicar os canais posteriores. O LibreScope envia em AA apenas os canais solicitados. Com essa máscara, o aparelho entregou as vias ativas em ordem física crescente, seguidas pela via de preenchimento.

Em 0x11 com CH1 na referência de 1 kHz, comparamos as duas máscaras em cinco seleções de três, cinco ou sete canais. Para CH2/CH4/CH8 com AA literal, a excursão entre os percentis 5 e 95 ficou em até duas contagens em todas as vias. Habilitar CH1 como preenchimento introduziu uma excursão de 198 contagens na primeira via. Nas seleções que incluíam CH1, o sinal apareceu na primeira via com ambas as máscaras.

Uma segunda série identificou os canais pelo efeito de A2, alternando individualmente entre ±20 V e ±400 mV. Em CH2/CH4/CH6 com AA literal, mudar CH2 deslocou a média da primeira via em −115,4 contagens. Mudar CH4 deslocou a segunda em −100,9. Mudar CH6 deslocou a terceira e a quarta em −100,7. Mudar CH8 produziu variações de até 0,1 contagem. A última via acompanhou o último canal selecionado também em CH2/CH4/CH8. Os valores medem a resposta à mudança de faixa nesta unidade. O teste de protocolo guarda duas linhas brutas de CH2/CH4/CH8 e verifica a máscara, a atribuição dos índices e o descarte do preenchimento. Scripts e bancos em `.work/sparse-trigger-20261123-082233/`.

### 3.2. Formato e Resolução do ADC
* **Resolução:** 12 bits (`0x000` a `0x0FFF`, ou seja, 0 a 4095).
* **Estrutura da Palavra:** 16 bits em Little-Endian (`sample = byte0 | (byte1 << 8)`).
* **Mascara Efetiva:** `sample & 0x0FFF`. Os 4 bits superiores (`bits 12..15`) são descartados/reservados.

Em Triggered com A3=0F e seis vias físicas (cinco ou seis canais ativos), o backend verifica o nibble alto de cada palavra antes de aplicar a máscara, inclusive na varredura final incompleta. Ao encontrar uma palavra acima de 4095 em uma janela inteiramente drenada, descarta a janela, consome a sequência e arma a próxima na mesma sessão. O próximo bloco válido registra a descontinuidade. O teste de replay válido/inválido/válido entrega as sequências 0 e 2. A verificação é específica da configuração em que se observou conteúdo repetido com bits altos. Uma repetição de amostras que permaneça no domínio de 12 bits passa por esse critério.

Na versão anterior, no replay dos comprimentos C6 e dos pacotes A6 reais da aquisição de máscara 63, a primeira janela entregou 666 pontos por canal e quatro palavras finais. A segunda terminou em erro com 8.000 bytes recebidos e não publicados. Um teste sintético cobre o limite de 4095 e uma palavra inválida na cauda. Em uma nova aquisição física de quatro segundos, o daemon gravou e verificou 70 blocos e 280 palavras finais, com zero gaps e overruns reportados. Registro local em `.work/adc-reject-20261123-091738/`.

No ensaio anterior de encerramento após `InvalidAdcData`, os dois bancos já foram drenados e o protocolo permite finalizar a sessão com F4. O backend reserva essa transação para o fechamento. Um erro prévio de transporte continua impedindo comandos posteriores porque pode restar uma resposta pendente. O replay estrito cobre F4 e a reabertura no mesmo objeto. Para testar a recuperação física no Windows, uma sonda alterou no host um bit da resposta A6 do segundo bloco, depois que a libusb retornou. O daemon informou `InvalidAdcData` e 8.000 bytes não publicados, preservou um bloco verificado e obteve exatamente um eco F4 do aparelho. Em seguida, o executável de produção reabriu o Hantek na mesma configuração e verificou 58 blocos. Sonda, transações e registros em `.work/adc-endwatch-20261123-092023/`.

### 3.3. Tabela de Taxas de Amostragem no Modo Triggered

| Código `A3` | Taxa Agregada do Hardware | Taxa com 1 Canal Ativo | Taxa com 4 Canais Ativos | Taxa com 8 Canais Ativos | Base de Tempo Nominal da GUI |
| :---: | :---: | :---: | :---: | :---: | :---: |
| `0x0F` | **2,4 MSa/s** | 2,4 MSa/s | 600 kSa/s | 300 kSa/s | 100 $\mu$s/div |
| `0x11` | **800 kSa/s** | 800 kSa/s | 200 kSa/s | 100 kSa/s | 500 $\mu$s/div |
| `0x12` | **400 kSa/s** | 400 kSa/s | 100 kSa/s | 50 kSa/s | 1 ms/div |
| `0x13` | **200 kSa/s** | 200 kSa/s | 50 kSa/s | 25 kSa/s | 2 ms/div |
| `0x14` | **75 kSa/s** | 75 kSa/s | 18,75 kSa/s | 9,375 kSa/s | 5 ms/div |
| `0x15` | **37,037 kSa/s** | 37,037 kSa/s | 9,259 kSa/s | 4,630 kSa/s | 10 ms/div |
| `0x16` | **17,857 kSa/s** | 17,857 kSa/s | 4,464 kSa/s | 2,232 kSa/s | 20 ms/div |
| `0x17` | **7,937 kSa/s** | 7,937 kSa/s | 1,984 kSa/s | 992,063 Sa/s | 50 ms/div |
| `0x18` | **4 kSa/s** | 4 kSa/s | 1 kSa/s | 500 Sa/s | 100 ms/div |
| `0x19` | **2 kSa/s** | 2 kSa/s | 500 Sa/s | 250 Sa/s | 200 ms/div |

> [!NOTE]
> Na aplicação original, 500 ms/div (`A3 1A`) marca a entrada em Scan. A sequência de inicialização e os comandos de leitura também dependem do modo.

Em 23/11/2026, o daemon Windows gravou quatro blocos Triggered por configuração, com o disparo natural na referência quadrada do CH1. Medimos o período dentro de cada bloco entre bordas da mesma polaridade, usando histerese entre 35% e 65% da excursão. Com A3=0F, medimos 2.400, 1.200, 600 e 300 pontos por período para 1, 2, 4 e 8 canais. Isso confirma a escala de 2,4 MSa/s agregados em relação à referência interna de 1 kHz. Os códigos 11, 12 e 13 também coincidiram com a tabela para 1, 4 e 8 canais. A precisão absoluta do relógio requer uma referência externa independente.

No ajuste máximo (0x0F), o serviço Windows também mediu CH1 com máscaras 137, 181, 189 e 253. Na primeira série de quatro segundos por máscara, as medianas foram 600, 400, 400 e 300 pontos por período. Correspondem a 600, 400, 400 e 300 kSa/s por canal ativo em relação à referência interna de 1 kHz. Com cinco e seis canais, cada bloco trouxe 666 pontos por canal e quatro palavras finais de uma varredura parcial. Nas seis sessões da série, incluindo controles de um e oito canais, a taxa entregue entre a primeira e a última escrita representou 3,15–3,20% da taxa dentro da janela. Esse resultado inclui os intervalos de rearmamento e transferência nesta VM.

**Anomalia em CH1 na resposta USB.** Em 23/11/2026 a sonda Windows registrou os bytes devolvidos por `libusb_bulk_transfer` em três sessões de 15 s no índice 0 (2,4 MSa/s), seguidas de três no índice 1 (800 kSa/s). CH1 permaneceu ligado à referência quadrada interna, com disparo natural. Para cada bloco publicado, C6 informou 4.000 bytes por banco. Comparamos as 4.000 palavras retornadas por A6 com o payload LSREC, respeitando a ordem dos pares de CH1. Todos os blocos coincidiram e passaram na releitura independente com a contagem esperada. Excluímos do cálculo as leituras parciais durante a parada.

Para medir as bordas diretamente nas respostas USB, somamos os dois códigos ADC de cada par. Essa operação mantém o mesmo valor ao inverter as duas palavras e reduz a resolução temporal para dois pontos. Aplicamos histerese a 35% e 65% da distância entre os quartis da janela e comparamos bordas de mesma polaridade.

| CH1 | Blocos por sessão | Blocos com algum período a mais de dois pares do esperado |
| --- | --- | --- |
| 2,4 MSa/s | 283, 289, 282 | 4, 4, 2 |
| 800 kSa/s | 288, 219, 264 | 0, 0, 0 |

Das dez janelas anômalas no índice 0, nove já contêm um pulso curto inteiramente no banco 2. Na décima, a borda final cai no primeiro par do banco 3. Sete janelas mostram um período de 840 pares (1.680 pontos) onde se esperavam 1.200 pares. As outras três apresentam bordas adicionais no primeiro banco. No controle a 800 kSa/s, os 5.891 períodos foram de 400 pares. A discrepância observada no Windows já está presente à saída da libusb. A junção no gravador, a fila e a escrita em disco não explicam os nove pulsos contidos no primeiro banco. A origem anterior a esse ponto permanece em aberto. Capturas e análise em `.work/peak-bank-ch1-20261123-105945/` (`compare.py`, `pairs.py`, `control.py`). A sonda é o executável de `.work/bank-overlap-20261123-092133/`, com a pausa opcional desativada.

**Anomalia em seis canais.** Com a máscara 189, dois dos 77 blocos da primeira sessão continham subidas consecutivas de CH1 separadas por 280 pontos. As seis sessões adicionais alternaram as máscaras 189, 63 e 181. O intervalo de 280 reapareceu com a máscara 189. O bloco 53 da segunda repetição de 189 e o bloco 15 da segunda repetição de 63 também continham numerosas transições espúrias na segunda metade. Ao reintercalar as seis vias e as quatro palavras finais, os dois blocos de sessões distintas terminavam com 1.753 palavras ADC idênticas, incluindo 1.196 valores distintos. Os respectivos CRCs e números de sequência estavam corretos. A origem dessa repetição precisa ser localizada entre a leitura USB e o arquivo. A mediana do período caracteriza o clock nas janelas regulares e não garante continuidade de todas as janelas. Bancos gravados, scripts e comparações em `.work/peak-clock-20261123-090609/`.

Uma segunda medição localizou o sufixo repetido na resposta da libusb. O executável de bancada reutilizou os objetos do daemon de produção e interceptou a saída de `libusb_bulk_transfer` com o linker. Guardou as transferências bem-sucedidas em memória e escreveu o registro ao sair. Duas sessões de seis segundos produziram 112 blocos com máscara 189 e 113 com máscara 63. Em todos os 225 blocos, a concatenação dos dados válidos das respostas A6 dos bancos 2 e 3, com máscara de 12 bits, coincidiu palavra por palavra com o LSREC reintercalado, incluindo as quatro palavras finais. C6 informou 4.008 e 3.992 bytes, respectivamente, em cada bloco.

Na segunda sessão, sequência 1, as últimas 1.753 palavras das respostas A6, após a máscara, coincidiram com o sufixo da sessão anterior de bancada. Antes da máscara, 1.620 palavras desse bloco ultrapassavam 4095. A primeira foi a de índice 2008 (base zero), quinta palavra do banco 3. Nenhum outro bloco das duas sessões continha bits altos. O intervalo curto de 280 pontos também apareceu em duas janelas distintas com todas as palavras dentro de 12 bits. Nos três casos A5 indicou prontidão com `A5 02`. O registro situa ambos os sintomas na entrada do backend, antes da separação de canais e da gravação. Para distinguir conteúdo devolvido pelo instrumento e comportamento do transporte virtual, ainda é preciso observar o mesmo evento em outra camada. Executável instrumentado, respostas e comparação em `.work/libusb-bank-20261123-090905/`.

No acervo USBPcap da VM, a análise recompôs os bancos pelas contagens C6 e pelos bytes úteis de A6. Foram 2.008 bancos completos em `captura1.pcapng`, 675 em `captura2.pcapng`, 1.038 em `teste.pcap` e 12 no perfil USB local. Nenhum dos 3.733 bancos completos e não vazios continha uma palavra acima de 4095 ou o sufixo conhecido de 1.753 palavras após a máscara. A captura 2 continha 493 bancos em A3=0F com A0=8. Nenhum banco no acervo tinha A3=0F e A0=6 confirmados simultaneamente. Portanto, a ocorrência com seis vias continua localizada até a entrada da libusb. A comparação com USBPcap na mesma sessão requer acesso ao filtro USBPcap1. O Windows identificou o Hantek no endereço 2 e retornou acesso negado (5) ao abrir o filtro. Scripts e contagens em `.work/archive-banks-20261123-091225/`.

Nas duas janelas anteriores com período de 280 pontos e todas as palavras em 12 bits, as subidas de CH1 ocorreram nos índices 53 e 333, e 49 e 329. Os dois pares cabem inteiramente nos 4.008 bytes do banco 2 (334 varreduras de seis vias). Ao deslocar a sequência bruta em 280 varreduras, o maior trecho contíguo idêntico foi de 10 e 11 palavras, respectivamente. A distância entre bordas, por si só, não demonstra uma cópia literal de 280 varreduras.

Em seis novas sessões físicas de cinco segundos, a sonda alternou a leitura normal com uma pausa solicitada de 10 ms entre o retorno de A5 pronto e a consulta de comprimento do banco 2. Todas usaram A3=0F, máscara 63, disparo natural de CH1 e o mesmo executável instrumentado. Sem pausa adicional, duas de 293 janelas apresentaram o período curto. Com a pausa, duas de 220 apresentaram o mesmo sintoma. Nas quatro, a segunda subida também ocorreu dentro do banco 2. Todos os 513 blocos passaram nas verificações de sequência e CRC, e suas palavras USB estavam no intervalo de 12 bits. Essa pausa específica reduziu o número de janelas entregues no mesmo tempo e não eliminou a anomalia. A frequência de ocorrência ainda tem poucas observações para comparar probabilidades. Respostas USB, arquivos e análise em `.work/bank-overlap-20261123-092133/`.

A captura 2 também contém 12 pares de bancos completos para A3=10, A0=8, entre as respostas C6 dos frames 45497 e 51629. Em cada par, o banco 2 tinha 1.600 bytes e o banco 3 tinha 6.400. Esse código aparece no tráfego do software oficial e falta na tabela acima. Sua taxa e a continuidade entre bancos precisam de caracterização antes de oferecê-lo como base de tempo.

**Reprodução física de A3=10 com oito canais.** Em 23/11, a sonda libusb aplicou a posição horizontal do frame 45458 (`AC 00 C8 00 02 BD 00 02 BD`), usou o disparo natural na referência interna de CH1 e leu os dois bancos até as contagens anunciadas. Nas 36 janelas em 0x10, C6 devolveu sempre 1.600 e 6.400 bytes. Com oito vias, o primeiro banco contém apenas 100 pontos por canal. Em nenhuma dessas janelas houve duas subidas de CH1 dentro do primeiro banco para medir um período completo.

Para verificar se o segundo banco continha dados da sessão anterior, a sonda adquiriu 12 janelas em 0x11, fechou a sessão e adquiriu 12 em 0x10. Repetiu a sequência usando 0x0F como base anterior. Comparados como palavras de 16 bits na ordem USB, todos os 24 bancos 3 em 0x10 continham uma sequência contígua idêntica a uma parte da última janela da sessão anterior. Os comprimentos coincidentes foram de 1.496–1.507 palavras após 0x11 e de 1.356–1.720 após 0x0F. Em cada comparação usou-se a última janela da respectiva base anterior, adquirida em outro handle. O controle final em 0x11 mediu 100 pontos nos 35 períodos inteiros entre subidas contidas no mesmo banco.

Esses dados impedem atribuir uma taxa de amostragem a 0x10 a partir dos períodos na janela concatenada desta configuração. O seletor do daemon continua sem oferecer essa base. O ensaio estabelece a repetição entre sessões na resposta USB observada na VM. O mecanismo e a eventual relação com a anomalia em seis vias a 0x0F continuam em aberto. Bancos, sonda e cálculo da maior sequência idêntica em `.work/rate10-20261123-091421/`.

No índice 4 (rótulo histórico 80k, A3=14), a série de repetição encontrou médias de 75, 37,5, 18,75 e 9,375 pontos por período. A aquisição USB agora usa 75.000 Sa/s agregados para esse código. Na releitura de 16 novos blocos, o cabeçalho LSREC registrou a taxa agregada e a taxa por canal correspondentes. Arquivos USB anteriores que gravaram 80.000 Sa/s nessa configuração superestimam frequências derivadas em cerca de 6,67%. O simulador mantém o relógio sintético de 80.000 Sa/s.

Com a janela horizontal configurada por base, medimos quatro bancos completos por combinação de A3=15/16/17 e um, dois, quatro ou oito canais. Em dois canais, as médias entre subidas de CH1, multiplicadas pela largura, ficaram em 37,028–37,047, 17,857 e 7,936 palavras agregadas por período da referência interna de 1 kHz. Os cabeçalhos USB usam os intervalos correspondentes de 27, 56 e 126 µs. Gravações anteriores que usaram 40, 20 e 8 kSa/s superestimam frequências derivadas em aproximadamente 8%, 12% e 0,8%. As bases 18 e 19 continuam nominais.

Em um canal, trocar as palavras adjacentes de cada par durante a análise recuperou os mesmos períodos nos 12 bancos. Na ordem USB, havia subidas separadas por apenas duas amostras. Com quatro e oito canais em 0x17, a referência excede Nyquist. Essas larguras não servem para estimar diretamente o clock pela distância entre bordas. Bancos e medições em `.work/center-vendor-20261123-075540/` e `.work/clock-position-20261123-080100/`.

Em `HTNTLVDll.dll`, a rotina `dsoReadNormalData` (0x10005480) concatena os bancos 2 e 3 em ordem USB. A rotina `dsoHTMiniReadNormalData` (0x10004A60) troca as palavras vizinhas após a separação dos canais quando há um único canal ativo e a base é inferior a 0x18. A condição independe da borda e da posição de disparo. O backend aplica essa regra antes de publicar ADC bruto ou volts. Arquivos de um canal gravados pelo backend anterior nessas bases conservam a ordem USB.

Após a correção, o daemon headless gravou quatro blocos de 4000 amostras em cada uma das dez bases Triggered com CH1 na referência de 1 kHz. Nos índices 5, 6 e 7, os períodos médios entre bordas de mesma polaridade foram 37,0397, 17,8569 e 7,9364 amostras. O menor intervalo foi respectivamente 36, 16 e 6. Na base máxima, os quatro intervalos completos observados mediram 2400 pontos. Nos índices 8 e 9, os períodos aparentes foram 3,984 e 2,0043 pontos. Esse último ensaio fica próximo de Nyquist. Gravações, verificador e resultados em `.work/pair-order-20261123-080504/`.


### Temporização e integridade de uma aquisição Triggered

#### Amostras da captura anterior nos bancos lentos

Em 23/11/2026, uma sonda libusb gravou a referência de CH1 primeiro em ±400 mV (patamar superior saturado) e em seguida em ±20 V (patamar superior próximo de 2.200 contagens). Procuramos palavras ADC acima de 3.000 nos dois bancos da segunda captura. Em oito canais, apenas CH1 mudou de faixa. Cada resultado abaixo corresponde a 4.000 palavras. A sonda manteve o mesmo handle e usou disparo natural.

| Canais | Marcadores com AC anterior, A3=16 | Marcadores com AC anterior, A3=17 | Marcadores com AC da base selecionada |
| --- | ---: | ---: | ---: |
| 1 | 1.722 | 1.635 | 0 em quatro capturas |
| 4 | 340 | 378 | 0 em quatro capturas |
| 8 | 121 | 51 | 0 em quatro capturas |

A captura inicial usou `AC 01 F4 00 09 C5 00 09 C5` e A3=11. A sonda deixou esse AC aplicado no controle. Nas repetições, antes de armar a segunda captura, aplicou os três campos AC registrados na varredura oficial para A3=16 (0, 1, 199777) ou A3=17 (0, 1, 503969). Para um canal, a prontidão passou de 31 para 229–233 ms em A3=16 e de 56 para 515–517 ms em A3=17. Em um ensaio separado, retardar a leitura dos bancos em 350 ou 650 ms **após** A5 indicar prontidão ainda deixou marcadores.

Uma gravação Triggered do backend atual nesses dois códigos pode conter amostras anteriores mesmo com sequência, dimensões e CRC válidos. A ausência do marcador nos ensaios com AC específico demonstra a remoção da contaminação detectável por esse método. Ainda falta validar a posição da borda para o pré-trigger padrão e a transição de volta a uma base rápida antes de adotar esses AC no backend. A3=15 precisa de investigação separada. Os registros da varredura oficial estão em `.work/references/hantek-1008c/docs/windows-official-timebase-map.md`. Sondas e bancos deste ensaio em `.work/bank-marker-20261123-022031/`, `.work/bank-ac-20261123-022120/` e `.work/bank-ac-widths-20261123-022144/`.

#### Palavras da volta anterior no fim da janela (A3=0x12 e 0x13)

Em janelas completas de 4.000 palavras com A3=0x12 ou 0x13, as últimas palavras do banco 3 podem não pertencer à captura corrente. Elas trazem uma conversão do instante anterior à linha 0, ou o código 0. Nas medições de 28/11/2026, a região afetada cobriu as duas últimas varreduras completas com seis e oito vias, a última varredura com quatro vias e nenhuma palavra com uma ou duas vias. Com oito vias, isso dá até as 10 últimas palavras em 0x12 e até as 12 últimas em 0x13. Em 0x11, 0x14, 0x15 e 0x16 nenhuma palavra foi afetada. Os ensaios, a contagem por posição e as limitações estão no [registro de consolidação](../goal/consolidation-evidence.md#palavras-da-volta-anterior-no-fim-da-janela-triggered-28112026).

O tráfego USB não sinaliza essas palavras:

- Na captura do `Scope.exe` (`hantekOndaQuadrada.pcapng`), C6 informou 4.000 bytes nos dois bancos de todas as janelas. A5 respondeu `A5 02` na segunda consulta, e o último A6 foi lido de 50 a 74 ms depois, sem diferença entre janelas afetadas e íntegras.
- O 63º pacote A6 de cada banco tem 32 bytes válidos e 32 bytes `0x00`. Com oito vias, esses 32 bytes do banco 3 são exatamente as duas últimas linhas da janela. Todas as palavras afetadas ficaram nesse pacote.
- Os zeros são `0x0000` exatos, iguais ao preenchimento. Os quatro bits altos, que poderiam sinalizar algo, vêm zerados em todas as palavras. Um canal aberto, a cerca de −0,6 V, não produz o código 0 (−20,48 V na faixa de ±20 V). Isso indica uma posição de memória não gravada.

`HTNTLVDll.dll` não trata essa região. Em `dsoHTMiniReadNormalData` (0x10004A60), o número de palavras úteis vem da tabela em FUN_100015a0 (0x100015A0), indexada pelo A3 ajustado à quantidade de canais. Para 0x11 a 0x13 com oito canais, o valor é 0xFA0, a janela inteira. A rotina só troca o primeiro zero de cada canal, a partir da segunda amostra, pela amostra anterior. Em `Scope.exe`, o caminho normal em 0x0043E3A0 repassa a cada canal o comprimento devolvido pela DLL (`CHard+0x170F4`). Um bloco de diagnóstico calcula o mínimo e o máximo do CH1 sem os três primeiros e os quatro últimos pontos, mas só escreve em `OutputDebugStringW`.

No backend, `protocol::triggered_stale_final_scans` faz `UsbDevice::publish` descartar as varreduras completas que cobrem essa região. São duas com seis ou oito vias e uma com quatro vias, só em 0x12 e 0x13 e só em janelas de 8.000 bytes. Com seis vias, as duas varreduras descartadas ficam antes das quatro palavras da varredura parcial. Essas quatro palavras também estão na região afetada, mas continuam em `trailing_adc_words`, fora das amostras.

As listagens de comandos das capturas 1 e 2 contêm 4.643 e 871 transferências OUT de `F3`, respectivamente. As medianas dos intervalos entre envios consecutivos foram 15,829 ms e 30,131 ms. O prazo de expiração do firmware permanece desconhecido. O backend usa 30 ms como intervalo nominal de keepalive e conclui o par OUT/IN em andamento antes de enviar outro comando. Uma leitura dos dois bancos pode adiar o próximo ping.

Na captura 1, os frames 26269–26288 registram `A4 01 → A4`, `C0 → C0`, `A5 5A → A5 00`, `F3 → F3` e `A5 5A → A5 02`. Os bancos 2 e 3 vêm a seguir, sem comandos de diagnóstico entre seus pacotes. No Ghidra, `HTNTLVDll.dll` em `0x10005480` lê dois bytes após `C6` e 64 bytes por `A6`. As funções em `0x10008060` e `0x10003B80` verificam os ecos de um byte de `F3` e `F4`. A finalização `F4` do replay se baseia no binário. As duas listagens de comandos terminam sem registrar esse opcode.

O replay estrito combina a configuração do backend com o ciclo do lote 47. O relógio do replay avança 35 ms na resposta de polling pendente para exercitar o vencimento do watchdog. A integração de sessão ociosa testa o temporizador real separadamente. Os testes conferem a ordem dos comandos, o consumo das respostas, as 500 amostras por canal, os metadados de 100 kSa/s e a frequência da onda de referência do CH1. Um teste sintético distribui 4.000 palavras entre seis posições físicas e preserva as quatro palavras do último grupo incompleto em ordem de aquisição. Esta distribuição específica aguarda verificação física com cinco e seis canais ativos.


#### Leitura pendente e indicação de captura pronta

O descritor USB da unidade ensaiada expõe dois endpoints de dados na interface 0, ambos bulk de 64 bytes: OUT `0x02` e IN `0x81`. Para verificar se o firmware envia uma indicação espontânea, armamos a aquisição em modo Triggered com oito canais a 800 kSa/s agregados, enviamos o disparo por software `C2` e consumimos seu ACK. Em seguida, deixamos uma leitura de 64 bytes pendente em `0x81`, com timeout solicitado de 22 ms e sem enviar outro comando.

Nas quatro repetições com libusb/WinUSB, a leitura terminou com `LIBUSB_ERROR_TIMEOUT` e zero bytes. Os tempos observados na VM foram 30,87, 33,71, 30,95 e 36,17 ms. Em cada repetição, a primeira consulta subsequente `A5 5A` retornou `A5 02`, e a leitura dos bancos entregou 8.000 bytes.

Nesse caminho, o backend consulta `A5 5A` para detectar a conclusão, lê os bancos e entrega o bloco por callback. Uma leitura USB assíncrona permite aguardar a conclusão da transferência, mas não se observou uma notificação espontânea de captura pronta na janela ensaiada.

### Roll e Scan

A função `dsoReadScanRollData` em `HTNTLVDll.dll:0x100055E0` interpreta os dois bytes de `C7` ou `C9` como contagem big-endian e as palavras ADC como little-endian. As rotinas em `0x10004C00` e `0x10004E30` separam os canais habilitados em ordem crescente. Em Roll, o número de palavras por linha é a largura física programada por A0 mais uma. Os canais ativos ocupam as primeiras posições. Scan usa a largura física programada por A0. Nos ensaios com 3, 5 e 7 canais ativos, uma posição adicional completava cada linha.

| Modo | Inicialização | Leitura | Taxa nominal agregada utilizada pelo backend |
|---|---|---|---|
| Roll | `A3`, pausa de 10 ms, `F3`, `A4 02`, `C0`, `C2` | `F3`, contagem `C7`, pacotes `C8` de 64 bytes | 4.012, 2.006 ou 802 palavras/s para `A3=18,19,1A`, respectivamente. Divisor por canal igual à largura física de A0 mais um. |
| Scan | `A3 1A`, `AC 0/1/1`, `F3`, `A4 01`, `E4/E6`, `C0`, cerca de 1,87 s de `F3/A5`, `C2` | `F3/A5`, contagem `C9`, um `CA` por grupo de até 64 bytes anunciados | 800 palavras/s para `A3=1A`. Divisor por canal igual à largura física de A0. |

No PCAP de referência Horizontal_TriggerScan_Boundary, seis sequências A4 01 tiveram C2 após o ACK de C0, nos frames OUT 2132, 4900, 6794, 7939, 9287 e 10414. O intervalo C0 ACK → C2 OUT foi de 1865,14 a 1871,65 ms. As 709 respostas A5 observadas nesse intervalo foram A5 00, inclusive imediatamente antes de C2. A4 01 também aparece em sequências de leitura por bancos. Após C2 nos frames 4900, 6794 e 7939 (A3 1A, 1B e 1A), o software passou a consultar C9. Após C2 nos frames 2132 e 10414, consultou C6 02/03 e leu A6 03. Após C2 no frame 9287 (A3 19), a próxima mudança observada foi A3 18, sem C9 nem C6 nesse intervalo. Portanto, A4 01 e a espera antes de C2 não bastam para identificar uma janela de Scan com FIFO. O prazo de 1870 ms do backend é compatível com essa amostra. Esperar uma transição de A5 antes de C2 mudaria o comportamento observado e pode impedir o disparo.

Nas três sequências com FIFO do mesmo PCAP, o software oficial consultou A5 uma vez após o ACK de C2 e recebeu A5 01. A partir do primeiro OUT C9 e até o próximo A3, as três sequências tiveram 82, 12 e 28 consultas C9, respectivamente, sem nenhuma consulta A5 adicional. Entre consultas C9, o software manteve F3 e drenou com CA quando havia dados. Desde o commit `7e0f26b`, o LibreScope deixa de consultar A5 após publicar o primeiro lote completo. Em uma sessão de bancada de oito segundos com oito canais, um contador no ponto de envio da libusb registrou 122 comandos A5, 590 C9, 235 CA e 712 F3. Nenhum A5 foi enviado após o primeiro CA nessa sessão. Os 218 blocos passaram na verificação de estrutura, sequência e CRC. Contador, captura e log em `.work/scan-poll-counter/`.

Em quatro sessões físicas de dez segundos com oito canais (ordem anterior, atual, atual, anterior), os comandos A5 após o primeiro CA foram 810, 0, 0 e 755. Os tempos de CPU do processo no Windows, na mesma ordem, foram 78,1, 140,6, 156,3 e 421,9 ms. As quatro sessões gravaram 286–293 blocos e passaram na validação de estrutura, sequência e CRC. A dispersão de CPU entre as duas execuções anteriores impede estimar um ganho de CPU com esse ensaio curto. Executáveis, logs e LSREC em `.work/scan-poll-ab/`.

No mesmo hardware e configuração, quatro sessões de 30 s na ordem atual, anterior, anterior, atual consumiram 671,9, 843,8, 750,0 e 484,4 ms de CPU do processo. O tempo médio caiu de 796,9 para 578,1 ms (27,5% neste ensaio, duas observações por versão). Os comandos A5 após a primeira leitura CA foram 0, 2563, 2633 e 0. As quatro gravações, com 983–1001 blocos, passaram na validação de estrutura, sequência e CRC. Excluindo o primeiro bloco, a entrega ficou em 99,96–100,00 Sa/s por canal nas quatro sessões. A mediana entre entregas foi de 31,06–31,11 ms. O P99 observado foi de 32,18–32,33 ms na versão atual e de 32,72–44,22 ms na anterior. Os máximos das quatro sessões ficaram entre 46,45 e 47,67 ms. Essas medidas usam timestamps do host na entrega dos blocos. Logs e LSREC em `.work/scan-poll-ab-long/`.

Nos arquivos Linux de referência em `.work/references/hantek-1008c/evidence/linux-scan/20260829/`, a primeira contagem A3=1A de `20260829T052447Z_official-scan.json.gz` anunciou 2992 bytes, mas a sonda recebeu 64 bytes em um CA e a consulta seguinte devolveu zero. Nos outros 303 registros desse arquivo e nos 352 da série A3=1C (`20260829T054750Z_official-scan.json.gz`), `observed_bytes` coincidiu com `c9_before`. A comparação de contagens confirma o caráter excepcional da primeira indicação nessa série. Como a sonda consultou C9 novamente após um único CA, esse registro não determina o que ocorreria com CA consecutivos. Os dados usados pela análise de tom da referência são de regime estacionário e não estabelecem continuidade na partida.

Em dez partidas consecutivas no mesmo handle USB no Windows, com a configuração da sonda Scan de dois canais e 2,5 s por partida, os primeiros C9 anunciaram de 3004 a 3012 bytes. Nenhum pacote foi isolado e todas as partidas entregaram 988–990 pontos no CH1. O valor 2992 é divisível por 16 e pode representar linhas completas em larguras Scan de 1, 2, 4 e 8 vias (em seis vias sobram quatro bytes). A geometria, portanto, não permite distinguir o caso excepcional de uma contagem comum com o mesmo valor. O ensaio não reproduziu 2992. Fonte e log em `.work/scan-physical-restart/marker.cpp` e `marker.log`.

As sequências completas e os valores nominais acima vêm do projeto independente `hantek-1008c` em `23d4c23` e de seu driver libsigrok em `cc935c7`. Na bancada Linux desse projeto, uma primeira resposta `C9 = 0B B0` foi consumida por um único `CA`. O backend isola a primeira indicação de 2.992 bytes quando ainda não há amostras nem bytes pendentes. Uma repetição imediata resulta em erro de integridade. Nas demais leituras, o backend drena o número de bytes indicado, reúne linhas repartidas e sinaliza erro se a contagem ultrapassar a janela de 8.000 bytes.

No Ghidra, `dsoHTMiniReadScanData` em `0x10004E30` chama `dsoReadScanRollData` em `0x100055E0` com modo 1. Essa rotina limita a contagem de bytes de `C9` a 8.000 e envia um `CA` por grupo de até 64 bytes, incluindo o último grupo parcial. Assim, para uma resposta de 96 bytes, solicita dois pacotes de 64 bytes e devolve 48 palavras. O daemon informa a última contagem acima de 64 bytes.

Na bancada Windows com oito canais, a sonda introduziu uma pausa de 95 ms após doze contagens positivas. O Hantek respondeu `C9 = 00 B0` (176 bytes). Três comandos `CA` consecutivos retornaram 64 bytes cada. O prefixo de 176 bytes continha onze linhas completas: CH1 variou entre 2.175 e 2.176 counts, com valores distintos e estáveis nos outros canais. Os últimos 16 bytes eram zero. A sonda empregava o backend anterior, que reportou overflow depois de registrar os três pacotes. O replay da correção verifica separadamente uma contagem de 96 bytes, a ordem dos dois comandos, o conteúdo por canal e a exclusão do preenchimento. Registro local: `.work/scan-count-study-20261123-001359/reconnected-002257.txt`.

Nas duas capturas do aplicativo proprietário fornecidas não constam comandos `C7`, `C8`, `C9` ou `CA`. O replay estrito verifica a ordem das transações. A bancada Windows com WinUSB também exercitou os dois modos em oito canais com `A3 1A`, ADC bruto e gravação headless.

| Modo | Duração solicitada | Blocos verificados | Amostras somadas dos oito canais | Pico da fila |
| --- | ---: | ---: | ---: | ---: |
| Roll | 10 s | 380 | 7.224 | 1/8 |
| Roll | 30 s | 1.144 | 21.416 | 1/8 |
| Scan | 3 s | 40 | 880 | 1/8 |

Nos três arquivos, a verificação por streaming confirmou sequência, contagem, estrutura e CRC. Em uma segunda sessão Scan, solicitada por 10 s, o backend interrompeu a aquisição após 122 blocos e 2.688 amostras. O processo retornou 1, com um pacote Scan isolado, pico de fila de 1/8 e zero descartes na fila. No backend anterior, esse erro ocorria quando a contagem de `C9` ultrapassa 64 bytes durante o fluxo. O valor exato de `C9` e o conteúdo de `CA` dessa sessão não foram registrados. Os logs e arquivos locais estão em `.work/roll-duration-20261123-001117/`.

Após reconectar a VM, três processos independentes do daemon Windows sem Qt gravaram oito canais em ADC bruto, no índice de taxa 10. Cada processo releu o arquivo e confirmou a estrutura, a sequência e os CRCs. A ocupação máxima da fila foi de um dos oito blocos em cada sessão, com zero gaps e overruns reportados.

| Scan, duração solicitada | Blocos verificados | Amostras somadas dos oito canais |
| --- | ---: | ---: |
| 3 s | 41 | 880 |
| 10 s | 292 | 6.616 |
| 30 s | 992 | 22.616 |

Na sessão de 30 s, o daemon registrou 80 bytes na última contagem C9 superior a 64. O aparelho permaneceu enumerado após fechar. A seguir, Triggered a 800 kSa/s agregados terminou sem blocos em duas janelas: cinco canais por 2 s e CH1 sozinho por 6 s. O daemon retornou 1 em ambas, com fila vazia. O Windows ainda enumerava o Hantek após o teste de cinco canais. Os logs não contêm as respostas individuais de A5. Para distinguir espera pelo disparo de estado residual do modo anterior, a próxima medição deve comparar as respostas A5 antes e depois de Scan com os mesmos parâmetros de CH1. Arquivos e logs locais em `.work/scan-headless-20261123-005645/`.

### Espera pelo disparo e retorno de Scan para Triggered

Na mesma bancada, uma sonda libusb armou Triggered a 800 kSa/s agregados e registrou 80 respostas consecutivas `A5 00` em cada configuração (1, 5, 6 e 7 canais). Depois de um único `C2` com ACK, os dois polls seguintes retornaram `A5 01` e `A5 02` em todas as quatro sessões. C6 anunciou zero bytes no banco 2 e 8.000 no banco 3. A sonda drenou o banco 3 e encontrou a onda quadrada de CH1. A origem da espera natural após Scan continua indeterminada.

O backend usa o relógio monotônico para aplicar a opção existente `TriggerConfig::auto_trigger`. Cada janela espera pelo disparo natural. Se, decorridos 500 ms desde o armamento, A5 ainda indicar estado zero, o modo automático envia C2 uma vez e segue consultando A5 até a memória estar pronta. Os 500 ms são uma escolha do software. Com `auto_trigger=false`, o backend aguarda o disparo natural ou a parada pelo cliente. O replay estrito cobre ambos os caminhos e uma nova resposta pendente após C2.

O daemon headless gravou e verificou sessões físicas de 3 s na ordem CH1 Triggered, Scan em oito canais e CH1 Triggered novamente, seguidas por Triggered em cinco, seis e sete canais. Scan produziu 40 blocos. Cada sessão Triggered produziu cinco blocos. Medimos os períodos entre bordas ascendentes dentro de cada bloco usando histerese de 25% a 75% da excursão de CH1. Cada sessão forneceu vinte períodos.

| Canais ativos | Pontos por canal e bloco | Palavras da última linha parcial por bloco | Período medido de CH1 (pontos) |
| ---: | ---: | ---: | --- |
| 1 (antes e depois de Scan) | 4.000 | 0 | 800 |
| 5 | 666 | 4 | 133 ou 134 |
| 6 | 666 | 4 | 133 ou 134 |
| 7 | 500 | 0 | 100 |

Os períodos correspondem à referência de aproximadamente 1 kHz usando a largura física de 1, 6, 6 e 8 posições, respectivamente. Em cinco e seis canais o arquivo preservou as quatro palavras restantes de cada última linha. O instrumento permaneceu presente após o fechamento. Logs, bancos brutos e arquivos LSREC em `.work/trigger-poll-20261123-010001/`.

### Nível de disparo natural no CH1

No ensaio seguinte, mantivemos a referência quadrada em CH1, oito canais ativos, faixa de ±20 V e 800 kSa/s agregados. A sonda armou e consultou A5 até 80 vezes por janela, sem disparo forçado. A posição horizontal do frame 22933 de captura1 e a seleção de borda/fonte do frame 22925 ainda deixaram A5 em zero. Com o nível do frame 22937 (`AB 07 D8`, código 2008), a memória ficou pronta no segundo poll, com 4.000 bytes em cada banco e período de 100 pontos no CH1. Alternamos apenas o nível entre 2400 e 2008 duas vezes. Ambas as janelas a 2400 ficaram pendentes e ambas a 2008 dispararam.

Na varredura discreta com passo de 32 códigos entre 1952 e 2208, houve disparo de 1984 até 2176 inclusive. Nas duas extremidades (1952 e 2208), os 80 polls terminaram em espera. Esses limites pertencem à unidade, à faixa e ao sinal ensaiados. O valor anterior do DAC na sessão que originalmente ficou pendente é desconhecido.

Ao iniciar Triggered, o backend agora converte o nível em volts pelo inverso da conversão nominal das amostras do canal (faixa, atenuação e offset), valida o intervalo de 12 bits e aplica AB. A confirmação por ACK é reutilizada durante a mesma conexão enquanto o código calculado permanece igual. Na configuração padrão, 0 V corresponde ao código 2048. A calibração absoluta do limiar nas demais faixas e canais segue pendente.

Partindo do código 2400, com a espera confirmada, o daemon corrigido adquiriu 49 blocos de Triggered normal, 42 de Scan e 48 ao retornar para Triggered normal. Cada sessão durou 3 s e cada arquivo passou na verificação de sequência e CRC. Arquivos locais em `.work/natural-trigger-20261123-010602/`.

### Fonte e borda do disparo físico

#### Janela de disparo do CH1 por faixa

Em 23/11/2026, a referência permaneceu ligada ao CH1 durante a varredura das três faixas A2. Cada ensaio abriu a interface, selecionou oito canais a 800 kSa/s agregados, configurou CH1 ascendente e armou uma janela natural. A sonda consultou A5 até 80 vezes com espera de 5 ms entre consultas pendentes. Cada disparo entregou dois bancos de 4.000 bytes. Na primeira série, todos os períodos medidos nas janelas prontas foram de 100 pontos (1 kHz nominal).

| Faixa do CH1 | Códigos AB com disparo na primeira série | Códigos AB pendentes após 80 consultas |
| --- | --- | --- |
| ±400 mV | 2048, 2304, 3072, 3840, 4080 | 1536 |
| ±2,5 V | 2048, 2304, 3072 | 1536, 3840, 4080 |
| ±20 V | 2048 | 1536, 2304, 3072, 3840, 4080 |

Em ±400 mV, o ADC atingiu 4095 em todas as janelas prontas da primeira série. Na busca pela borda inferior, 1872 ficou pendente nas três tentativas e 1888 disparou nas três. Em ±2,5 V houve resultados mistos perto das duas bordas. Em três tentativas por código, 1856 e 3708 dispararam duas vezes cada e 3720 disparou uma vez. Esses ensaios delimitam a região de disparo desta unidade em códigos, com saturação na menor faixa. A calibração em volts requer uma medida independente da amplitude. Ao final, a sonda restaurou CH1 a ±20 V e confirmou um novo disparo com AB=2048. Scripts, respostas e bancos em `.work/range-trigger-20261123-014043/`.

#### Ganho relativo de CH1 entre duas faixas

Em 23/11/2026, seis capturas alternaram CH1 entre ±2,5 V e ±20 V, mantendo a mesma referência de bancada, oito canais, A3=0x11 e disparo natural ascendente com AB=2048. Cada captura entregou 500 pontos de CH1 e quatro períodos de 100 pontos. Para reduzir a influência das bordas e do ruído, medimos a diferença entre o terceiro e o primeiro quartis das contagens de cada janela.

Em ±2,5 V, as três excursões foram 1.685, 1.685 e 1.686 contagens. Em ±20 V, foram 196 nas três capturas. A razão das medianas foi 8,60, cerca de 7,5% acima da razão nominal de 8 entre as sensibilidades. Todos os códigos de CH1 ficaram entre 1.839 e 3.733. Esse ensaio mede a resposta relativa desta unidade e deixa em aberto o ganho absoluto de cada faixa. A última captura confirmou o retorno a ±20 V. Bancos e cálculo em `.work/relative-gain-20261123-085449/`.

#### Seleção de fonte e borda

Em oito canais e 800 kSa/s agregados, a sonda manteve a referência quadrada em CH1, AB=2048 e a posição horizontal do frame 22933 de captura1. Cada janela natural continha 500 pontos por canal. Nas três capturas com `C1 00 00`, a transição central de CH1 foi ascendente no índice 248 ou 249 (base zero). Nas duas com `C1 00 01`, foi descendente nos mesmos índices. Com `C1 01 00` e a referência ainda em CH1, o aparelho respondeu A5 00 em 80 consultas consecutivas. O ensaio confirma ambas as bordas em CH1. Para confirmar positivamente a correspondência de cada outra fonte física, é preciso aplicar a referência à respectiva entrada.

O backend programa a fonte e a borda de TriggerConfig antes de armar Triggered. Mantém o último C1 confirmado pela unidade separado do último nível AB. O replay estrito cobre cinco aquisições na mesma conexão, incluindo repetição idêntica, mudança de borda, mudança de fonte e mudança isolada de nível. Em bancada, após deixar `C1 01 00` aplicado e confirmar a espera, o daemon abriu uma nova sessão com CH1 e borda ascendente em modo normal. Em três segundos verificou 47 blocos e 188.000 amostras agregadas, com zero gaps e overruns reportados. Nos 47 blocos a maior transição de CH1 entre os índices 235 e 264 foi ascendente, no índice 248 (16 blocos), 249 (30) ou 250 (1). Registros locais em `.work/edge-study-20261123-010900/`.

### Roll com três, cinco e sete canais

Com a referência quadrada em CH1 e A3=18, a leitura direta de C8 mostrou linhas de 5, 7 e 9 palavras para 3, 5 e 7 canais ativos. A0 programava respectivamente 4, 6 e 8 posições físicas. Em cada caso, as primeiras posições da linha correspondiam aos canais habilitados. A interpretação anterior, com uma palavra a menos por linha, misturava a referência e os valores auxiliares nos canais. Os CRCs do LSREC verificam os bytes já gravados e não detectam essa troca. Arquivos Roll de versões anteriores com 3, 5 ou 7 canais podem ter canais misturados e taxa por canal incorreta. Parte das palavras originais foi descartada durante a separação dos canais.

O daemon passou a usar a mesma largura para montar as linhas entre pacotes USB, separar os canais e gravar a taxa por canal. Na bancada Windows, as três sessões de cinco segundos abaixo passaram na verificação. O sinal em CH1 ocupou cerca de 222 contagens ADC de pico a pico e cada um dos demais canais variou no máximo cinco contagens.

| Canais | Palavras por linha | Blocos | Nominal (Sa/s por canal) | Entrega observada (Sa/s por canal) |
| ---: | ---: | ---: | ---: | ---: |
| 3 | 5 | 370 | 802,400 | 796,802 |
| 5 | 7 | 281 | 573,143 | 569,264 |
| 7 | 9 | 265 | 445,778 | 442,800 |

A taxa de entrega divide os pontos posteriores ao primeiro bloco pelo intervalo de escrita entre o primeiro e o último bloco. Com oito canais, sessões de dez segundos entregaram 442,656 Sa/s por canal no índice 8 e 221,743 no índice 9. O desvio entre entrega e taxa nominal nestes testes curtos não constitui calibração de clock. Dados e logs em `.work/roll-rates-20261123-011437/`.

#### Palavras adicionais em máscaras esparsas

Em A3=18 com três canais ativos, o agrupamento de cinco palavras preservou a referência apenas na coluna de CH1. As palavras 4 e 5 ficam fora dos canais publicados. A quinta acompanhou a mudança de faixa do CH5 nas máscaras 145 e 25, inclusive quando a posição publicada desse canal mudou da segunda para a terceira. Em nove capturas, a diferença absoluta entre a quinta palavra e a palavra de CH5 ficou em até 3 contagens na faixa ±20 V e até 9 na faixa ±400 mV. As palavras nem sempre eram iguais. No controle, mudar a faixa do CH8 deslocou somente sua coluna. Com CH5 fora da máscara, a quinta palavra continuou presente. Essas medições mostram uma associação com a faixa de CH5 nesta unidade. A origem e o instante de amostragem das palavras adicionais ainda não foram determinados. [Ensaios de bancada](../architecture/engineering-priorities.md#próximos-ensaios-em-ordem-de-prioridade)

Na sessão Roll com máscara 145 em `.work/roll-sparse-wire/`, o dump bruto `roll-wire.bin` e o LSREC `geometry-140459.lsrec` contêm as mesmas 3966 linhas ao longo de 327 blocos gravados. Comparei cada um dos 11.898 valores publicados com as três primeiras palavras da linha convertidas pela fórmula nominal de ±20 V. A maior diferença foi 8,11 × 10⁻⁸ V, compatível com a representação float32. Esse teste verifica a conversão e a ordem no arquivo. A exatidão em volts depende da calibração do aparelho.

Nas nove capturas de mudança de faixa com máscaras 145 e 25, a mesma comparação amostra a amostra cobriu 63.801 valores gravados. Usamos 0,2 mV por contagem apenas na coluna configurada para ±400 mV e 10 mV por contagem nas demais. A diferença máxima entre o LSREC e o cálculo a partir do dump foi de 8,59 × 10⁻⁸ V. Os dumps e LSREC estão em `.work/roll-sparse-wire/ranges/`, `reordered/` e `ch8-control/`.

Um microbenchmark Windows com MinGW em `-O3` repetiu 12.000 vezes a separação do dump Roll de máscara 145 (3966 linhas por iteração), reutilizando os buffers de saída. A mediana de três execuções foi 451,44 ms antes e 149,28 ms depois de percorrer as linhas e pular as palavras adicionais. Os seis resultados tiveram o mesmo checksum. O ensaio mede a rotina isolada e não inclui transporte USB ou escrita LSREC. Fonte, executáveis e log em `.work/roll-deinterleave-ab/`.

Ao repetir o microbenchmark com os 327 tamanhos de lote do LSREC da mesma sessão, a mediana de três execuções caiu de 452,79 ms para 195,98 ms. Cada execução fez 12.000 passagens sobre esses lotes. O checksum foi igual nas seis execuções. A medição segue isolada do transporte e do disco. Fonte e resultados em `.work/roll-deinterleave-ab/batches.cpp` e `batches.log`.

Na comparação física de ponta a ponta no Windows, quatro sessões de dez segundos em Roll, índice 8, máscara 145 e ADC bruto foram executadas na ordem anterior, atual, atual, anterior. A versão atual incluiu percurso por linha, pré-alocação por canal e índices na pilha. A CPU total foi de 343,75, 609,38, 312,50 e 125,00 ms, respectivamente. Todas passaram na validação e gravaram 23.829–23.871 amostras agregadas. A dispersão do custo total e o número de repetições limitam a conclusão a respeito de CPU no daemon. Resultados em `.work/roll-end-to-end-ab/`.

Com vetores novos a cada lote, os microbenchmarks de 2500 passagens mediram medianas de 541,58 ms antes do percurso por linhas, 469,72 ms com o percurso e 128,86 ms com a reserva de espaço por canal. A redução total corresponde a cerca de 0,50 µs por lote nesse dump de 327 lotes. Extrapolada para a cadência da captura original de cinco segundos, equivale a cerca de 0,033 ms por segundo de aquisição. Essa estimativa é pequena diante da dispersão do tempo de CPU no ensaio de ponta a ponta. Logs em `.work/roll-deinterleave-ab/alloc.log` e `reserved.log`.

### Scan com três, cinco e sete canais

Na bancada com apenas CH1 ligado à referência, a sonda leu o fluxo bruto de CA com A3=1A e os primeiros 3, 5 ou 7 canais ativos. Em cada ensaio, agrupamos o primeiro lote e o restante do fluxo separadamente. As larguras de 4, 6 e 8 palavras mantiveram o sinal na primeira posição e as demais entradas estáveis. Agrupar pelo número de canais ativos misturou níveis de CH1 em todas as colunas. A interpretação anterior afetava também a taxa por canal gravada nos arquivos Scan dessas três configurações.

Com a correção, três sessões headless de seis segundos passaram na verificação de sequência e CRC. A excursão de CH1 foi de 218 a 221 contagens ADC; os demais canais variaram no máximo cinco contagens.

| Canais | Palavras por linha | Blocos | Nominal (Sa/s por canal) | Entrega observada (Sa/s por canal) |
| ---: | ---: | ---: | ---: | ---: |
| 3 | 4 | 224 | 200,000 | 200,048 |
| 5 | 6 | 221 | 133,333 | 133,585 |
| 7 | 8 | 152 | 100,000 | 100,157 |

A taxa observada usa os pontos posteriores ao primeiro bloco e o intervalo de escrita entre o primeiro e o último bloco. O primeiro bloco continha respectivamente 140, 244 e 77 pontos por canal. O ensaio comprova o alinhamento desses lotes; a origem temporal das primeiras amostras continua em investigação. Arquivos locais em `.work/scan-width-20261123-011819/`.

## Janela horizontal em Triggered

A chamada do Scope.exe em `00435135` passa base 0x11, oito canais e posição de 50% a `dsoSetHTrigPos`. Na DLL, a rotina em `10006CC0` calcula os três campos de AC. A profundidade usada nesse cálculo vale 3750, 3703 e 3571 nas bases 0x14, 0x15 e 0x16, respectivamente, e 4000 nas demais bases Triggered suportadas. O primeiro campo é o dobro da posição inteira por canal. Abaixo de 0x18, os grupos de três, cinco e sete canais ocupam quatro, seis e oito vias. A base 0x0F fixa a posição em 50%. A partir de 0x18, ambos os campos temporais valem 1. Esses parâmetros descrevem a janela de disparo. A medição do clock do ADC continua separada.

Em 23/11/2026, a sonda marcou a memória com uma captura rápida em ±400 mV, retornou a ±20 V e aplicou o AC calculado para 50%. Nas bases 0x15, 0x16 e 0x17, fez duas capturas por borda com um e oito canais. As 24 janelas continham 4000 palavras cada, sem nenhum código ADC acima do limiar do marcador (3000). A captura de controle na base rápida 0x11 também completou nas duas larguras. Com oito canais em 0x17, a referência de 1 kHz é insuficiente para validar a posição absoluta da borda por causa do aliasing.

O daemon headless gravou três blocos por combinação das mesmas três bases, um e oito canais, disparo normal e automático. Os 12 arquivos passaram pela verificação de estrutura, sequência e CRC. Bancos brutos, resultados por borda e gravações em `.work/center-vendor-20261123-075540/`. O backend reutiliza o último AC confirmado por ACK até que uma nova janela exija outros bytes ou que a conexão seja reaberta.

Com CH1 na referência de 1 kHz e limiar de análise de 2090 contagens ADC, medimos a borda da polaridade selecionada mais próxima da divisão entre bancos. A série usou posições de 50%, 13%, 37%, 61%, 87% e retorno a 50%, duas repetições por borda e um ou oito canais. Nas 96 janelas das bases 0x11 e 0x15, a distância observada ficou entre zero e dez pontos por canal antes da divisão. Em 0x11 com um canal, o banco 2 continha 520, 1480, 2440 e 3480 palavras nas quatro posições fora do centro. Em 0x15 continha 482, 1370, 2258 e 3222. O percentual se refere à profundidade útil da base. Ambos os bancos juntos continham 4000 palavras em todos os casos.

O limite superior depende da base. Com disparo normal, A3=11 e um canal a 100%, o daemon registrou zero blocos em cinco segundos. Em duas repetições diretas, A5 permaneceu em zero por 150 consultas cada. A 99% houve disparo antes e depois dessas tentativas, com 7920 e 80 bytes nos bancos. A3=15 disparou a 100% em ambas as repetições com um e oito canais. O ensaio terminou com disparo normal a 50%. Scripts, bancos e logs em `.work/trigger-position-20261123-080634/`.

### Pré-disparo no fim da janela

Na VM Windows com CH1 na referência de calibração, alternamos 99%, 100% e 99% nas nove bases ajustáveis, com um e oito canais. Com o AC do aplicativo oficial, 100% deixou A5 pendente nas bases 0x11, 0x12, 0x13 e 0x17 nas duas larguras. Cada tentativa pendente teve 650 consultas. As bases 0x14 a 0x16 reservaram parte da memória para o banco 3. Nas bases 0x18 e 0x19, os bancos retornaram 8000 e zero bytes e a captura completou. A 99%, todas as combinações entregaram dados.

Em 0x11, um ponto por canal de folga continuou deixando A5 pendente. Dois pontos deram ao banco 3 quatro bytes em um canal e 32 bytes em oito. Em seis vias físicas a posição original já deixa oito bytes nesse banco. Em 0x13, ajustar apenas o primeiro campo fez os últimos pontos de CH1 voltarem ao nível baixo imediatamente após a borda ascendente em quatro e oito canais. Distribuir os dois campos de tempo proporcionalmente ao número de palavras de cada banco recuperou o patamar alto. O teste alternou os dois ajustes cinco vezes em cada largura. Estes resultados motivam a aproximação de 100% ao fim da janela nas quatro bases afetadas.

Com a correção completa, o daemon gravou três blocos por combinação das quatro bases com um, quatro e oito canais e outros três no controle a 50%. Todos os 39 blocos passaram na verificação independente da contagem esperada, sequência e CRC. Na base 0x17 com quatro canais, uma segunda sessão entregou 12 blocos. A referência de 1 kHz sofre aliasing nessa configuração, o que limita a validação da posição elétrica da borda. Bancos brutos, tentativas pendentes, scripts e gravações em `.work/trigger-limits-20261123-081036/`.

### Prontidão dos bancos no modo Triggered

A DLL em `0x10003520` envia A5 5A e retorna o segundo byte da resposta. A decisão de ler ocorre no executável. No Ghidra, `Scope.exe` consulta o estado por `0x00438170`, chamado em `0x004608D9`. No ramo normal de `0x00460810`, o estado 1 atualiza a espera e retorna. O estado 2 chama `0x0043E3A0`, que invoca `dsoHTMiniReadNormalData` no caminho USB. O ramo que chama `0x0043EFA0` usa uma condição diferente para Scan.

Cruzei cada OUT A5 5A com a resposta IN do mesmo endereço USB e o comando seguinte com dados, descontando o keepalive F3. Na captura 1 houve 1.918 respostas A5 00, 1.349 A5 01 e 1.004 A5 02. Na captura 2 foram 424, 115 e 338, respectivamente. Em todos os 1.342 casos de A5 02, seguiu-se C6 02. Nenhum A5 00 ou A5 01 foi seguido diretamente pela consulta do banco. O estado 3 não apareceu nos dois arquivos. As referências locais em Python e libsigrok aceitam 2 ou 3. O significado físico do estado 3 permanece desconhecido. O replay sintético testa 0, 1 e 3 antes de 2 para garantir que o backend espere em disparo normal e automático.

### Onde o A2 espera pelo ACK

Nos PCAPs do software oficial, associei a submissão e a conclusão de cada transferência pelos identificadores de IRP e validei o eco A2 no endpoint IN. Foram 31 comandos de faixa na primeira captura e 6 na segunda, no barramento 1, endereço 2. Tempos em microssegundos, medidos na camada USBPcap do convidado Windows.

| Fase | Mínimo | Mediana | Máximo |
| --- | ---: | ---: | ---: |
| Submissão OUT até conclusão OUT | 109 | 139 | 234 |
| Conclusão OUT até submissão da leitura IN | 14 | 27 | 54 |
| Submissão IN até conclusão com ACK | 213106 | 213136 | 213347 |
| ACK até a próxima submissão OUT | 76 | 93 | 571 |

Após reiniciar a comparação a cada B0 ou início de arquivo, 3 A2 eram os primeiros observados, 24 repetiam o payload anterior e 10 mudavam pelo menos um byte. A espera IN mediana foi 213,130 ms nas repetições e 213,146 ms nas alterações. As 24 repetições somaram 5,115 s aguardando o ACK. Este total descreve o tráfego observado; a economia depende de a configuração anterior continuar válida na mesma sessão.

No Ghidra, `HTNTLVDll.dll!dsoSetCHVolt` em `0x10006160` chama a escrita dos nove bytes e, em seguida, a leitura de um byte. A rotina verifica o eco A2. Os timestamps mostram que o aplicativo já solicitou a leitura durante a espera longa. A captura no convidado não separa o tempo do firmware, da pilha USB e do encaminhamento pela VM.

Para reproduzir cada linha, execute `python tools/usb_trace_analysis/range_timing.py captura1.pcapng` e repita com a segunda captura. A saída CSV identifica o frame OUT e a configuração. Uma transação incompleta ou ambígua encerra a análise com erro. Se o arquivo terminar após o ACK, o intervalo até o próximo OUT fica em branco.

A reanálise de `nova_saida.pcapng` encontrou quatro A2 com espera IN de 213,101 a 213,164 ms. Em `captura_tela_gerador.pcapng`, os quatro primeiros ficaram entre 213,116 e 213,134 ms. Oito reaplicações posteriores de `A2 03 03 03 03 03 03 03 03` ficaram entre 227,321 e 227,402 ms, somando 1,819 s de espera IN. Nelas, OUT levou 129–189 µs e a próxima leitura foi submetida 18–42 µs após sua conclusão.

No primeiro caso de 227 ms (frame 326256), a última leitura A6 termina no frame 326247. Em seguida aparecem A0, AA, A2, AC, F3, E4, E6 e uma nova captura A4. O byte de ganho em todos os canais ficou igual ao A2 anterior. A associação estabelece a ordem dos comandos e a mudança na latência observada. A causa da mudança permanece indeterminada.

Os SHA-256 são `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b` para `nova_saida.pcapng` e `a9ccc9ac9540aeee82604251749473ae60f4c55bdaef0d5b15e96791bd72af35` para `captura_tela_gerador.pcapng`. O script `range_timing.py` produziu os resultados no barramento 1, endereço 2.

---

## 4. Calibração de Fábrica e Estrutura da EEPROM (G07)

A calibração do Hantek 1008C é armazenada diretamente na memória EEPROM interna do microcontrolador e dividida em duas tabelas fundamentais:
1. **Tabela de Calibração de Zero / Offset (128 bytes / 64 palavras `uint16_t` little-endian)**
2. **Tabela de Calibração de Amplitude / Ganho (184 bytes / 92 palavras `uint16_t` little-endian)**

### 4.1. Tabela de Calibração de Zero (`0xB5` e `0xB6`)
* **Comandos de Leitura:**
  * `0xB5`: Requisita o Banco 1 (palavras 0..31, 64 bytes).
  * `0xB6`: Requisita o Banco 2 (palavras 32..63, 64 bytes).
* **Comandos de Escrita na EEPROM:**
  * `0xB1 [32 bytes]`: Grava palavras 0..15 (64 bytes divididos em dois pacotes de 32B).
  * `0xB2 [32 bytes]`: Grava palavras 16..31.
  * `0xB3 [32 bytes]`: Grava palavras 32..47.
  * `0xB4 [32 bytes]`: Grava palavras 48..63.
  * Cada pacote de escrita aguarda um eco de 1 byte com o próprio opcode.

#### Disposição das 64 Palavras de Zero (Auditada em `Scope.exe:0x004396D1` e `0x004378D0`):
As 64 palavras são indexadas como 8 grupos de 8 canais (`palavra = grupo * 8 + canal`):

| Grupo | Palavras | Finalidade | Valores Observados no Hardware Real | Comportamento e Interpretação |
| :---: | :---: | :--- | :--- | :--- |
| **0** | `0..7` | Offset Range 0 (GND / 0V) | `[2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048]` | Ponto médio ideal do ADC de 12 bits ($2^{11}$). |
| **1** | `8..15` | Offset Range 1 ($\pm 400\text{ mV}$) | `[1909, 1894, 1894, 1908, 1923, 1897, 1930, 1919]` | Deslocamento de zero na escala mais sensível. |
| **2** | `16..23`| Offset Range 2 ($\pm 2.5\text{ V}$) | `[1939, 1935, 1931, 1947, 1954, 1935, 1960, 1955]` | Deslocamento de zero na escala intermediária. |
| **3** | `24..31`| Offset Range 3 ($\pm 20\text{ V}$) | `[2005, 2011, 1995, 2010, 2014, 2001, 2009, 2014]` | Deslocamento de zero na escala padrão de entrada. |
| **4** | `32..39`| Divisor Escala Range 0 | `[1028, 1028, 1028, 1028, 1028, 1028, 1028, 1028]` | Base nominal de escala ($1028.0 / 1028 = 1.000$). |
| **5** | `40..47`| Divisor Escala Range 1 | `[184, 170, 175, 174, 186, 171, 182, 178]` | Coeficientes de ganho analógico da faixa $\pm 400\text{ mV}$. |
| **6** | `48..55`| Divisor Escala Range 2 | `[139, 143, 144, 148, 144, 144, 147, 147]` | Coeficientes de ganho analógico da faixa $\pm 2.5\text{ V}$. |
| **7** | `56..63`| Divisor Escala Range 3 | `[505, 505, 505, 507, 506, 507, 504, 505]` | Divisor nominal 513; corrige erro resistivo (+1,1% a +1,8%). |

#### Fórmula de Correção de Ganho (`Scope.exe:0x004378D0`):
Dado o divisor de escala $D = \text{words}[32 + 8 \times r_{\text{idx}} + ch]$:
$$G = \begin{cases}
\frac{1028.0}{D}, & \text{se } r_{\text{idx}} = 0 \text{ (GND)} \\
\frac{205.2}{D}, & \text{se } r_{\text{idx}} = 2 \text{ (Range 2: } \pm 2.5\text{ V)} \\
\frac{513.0}{D}, & \text{se } r_{\text{idx}} \in \{1, 3\} \text{ (Range 1 ou 3)}
\end{cases}$$
Se $D = 0$ ou se o valor lido violar os limites plausíveis de calibração, o decodificador aplica a salvaguarda de fallback nominal $G = 1.0$.

### 4.2. Tabela de Calibração de Amplitude (`0xF7`, `0xF8`, `0xFA`)
* **Comandos de Leitura:**
  * `0xF7`: Requisita Banco 1 (palavras 0..31, 64 bytes).
  * `0xF8`: Requisita Banco 2 (palavras 32..63, 64 bytes).
  * `0xFA`: Requisita Banco 3 (palavras 64..91, 56 bytes).
* **Comandos de Escrita na EEPROM:**
  * `0xF1 [63 bytes]`: Grava bloco 1 (pacote de 64B OUT `[F1, 63B]`).
  * `0xF2 [63 bytes]`: Grava bloco 2 (pacote de 64B OUT `[F2, 63B]`).
  * `0xF9 [58 bytes]`: Grava bloco 3 (pacote de 59B OUT `[F9, 58B]`).
  * Cada pacote de escrita aguarda um eco de 1 byte com o próprio opcode.

#### Cálculo de Ganho Biponto (`HTNTLVDll.dll:dsoGetAmpCalData @ 0x10003D60`):
$$\Delta = \text{words}[ch + 8 \times \text{group} + 32] - \text{words}[ch + 8 \times \text{group}]$$
$$G_{\text{amp}} = \begin{cases}
\frac{1028.0}{\Delta}, & \text{se group} = 0 \\
\frac{513.0}{\Delta}, & \text{se group} \neq 0
\end{cases}$$
Se $\Delta = 0$, retorna fallback nominal $1.0\text{f}$.

No PE32 `HTNTLVDll.dll` (SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117`), a exportação recebe três argumentos de pilha e retorna com `ret 0x0c`. O primeiro é o ponteiro da tabela. A rotina usa os 16 bits inferiores do segundo como canal e os 16 bits inferiores de `terceiro + 3` para selecionar o grupo. Os intervalos desse valor são `0–1 → 0`, `2–4 → 1`, `5–7 → 2`, `8–11 → 3` e `12–65535 → 0`.

As duas leituras em VA `0x10003DA5` e `0x10003DAD` usam `movzx`. A diferença é calculada em 32 bits e convertida como inteira com sinal em `0x10003DB9`. Os numeradores Float32 ficam em `0x10045554` (1028) e `0x10045550` (513). Essa ABI estabelece a interpretação na entrada da rotina. A origem e eventual preparação dos valores passados à DLL ainda precisam ser verificadas no chamador antes de aplicar esta etapa aos bytes lidos por USB.

### 4.3. Sensor de Temperatura Interno e Versão ARM
* **Temperatura de Calibração de Fábrica (`0xE5`):**
  * Retorna 2 bytes em little-endian representando a palavra bruta do ADC obtida na calibração inicial (ex.: 1764 contagens).
* **Sensor de Temperatura em Execução (`0xE4 01` seguido de `0xE6 01`):**
  * `0xE4 01`: Inicia conversão analógica no termistor interno do microcontrolador ARM.
  * `0xE6 01`: Retorna 10 bytes (5 palavras de 16 bits little-endian).
  * Rotina de cálculo (`HTNTLVDll.dll:dsoGetNowT @ 0x10004310`):
    $$\overline{\text{ADC}} = \frac{1}{5} \sum_{i=0}^4 \text{word}_i$$
    $$V_{\text{sense}} = \frac{\overline{\text{ADC}} \times 3.3\text{ V}}{4095.0}$$
    $$T (^\circ\text{C}) = \frac{1.42\text{ V} - V_{\text{sense}}}{0.00435\text{ V/}^\circ\text{C}} + 15.0^\circ\text{C}$$
* **Versão de Firmware do Microcontrolador (`0xE9`):**
  * Retorna 2 bytes: `[major, minor]` (ex.: `[1, 9]` para versão 1.9).

### 4.4. Equação de Conversão Física Completa
A transformação de uma amostra bruta do ADC ($0 \le \text{raw} \le 4095$) em tensão física calibrada em Volts é dada por:
$$V = \left( (\text{raw} - \text{offset}_{\text{cal}}(ch, \text{range})) \times \text{volts\_per\_lsb}(\text{range}) \times G_{\text{corr}}(ch, \text{range}) \right) \times \text{atenuação\_ponta}$$

---

## 5. Mapeamento da Cadeia de Comandos e Aquisição

```mermaid
sequenceDiagram
    participant Host as Host (LibreScope)
    participant USB as Hantek 1008C Firmware

    Note over Host,USB: 1. Inicialização de Sessão
    Host->>USB: 0xB0 (dsoInitDevice)
    USB-->>Host: 0xB0 (ACK)
    Host->>USB: 0xF3 (dsoStartWatch keepalive)
    USB-->>Host: 0xF3 (ACK)

    Note over Host,USB: 2. Diagnóstico e Calibração
    Host->>USB: 0xE9 (dsoGetARMVersion)
    USB-->>Host: [0x01, 0x09] (v1.9)
    Host->>USB: 0xE5 (dsoGetCalT)
    USB-->>Host: [0xE4, 0x06] (Word 1764)
    Host->>USB: 0xB5, 0xB6 (dsoReadCalData)
    USB-->>Host: 64B + 64B (Tabela de Offset)
    Host->>USB: 0xF7, 0xF8, 0xFA (dsoReadAmpCalData)
    USB-->>Host: 64B + 64B + 56B (Tabela de Amplitude)

    Note over Host,USB: 3. Configuração de Aquisição
    Host->>USB: 0xA0 [physical_lanes] (dsoSetCHNum)
    USB-->>Host: 0xA0 (ACK)
    Host->>USB: 0xAA [en0..en7] (dsoSetCHOpen)
    USB-->>Host: 0xAA (ACK)
    Host->>USB: 0xA2 [r0..r7] (dsoSetCHVolt)
    USB-->>Host: 0xA2 (ACK ~213 ms)
    Host->>USB: 0xA3 [rate_code] (dsoSetSampleRate)
    USB-->>Host: 0xA3 (ACK)
    Host->>USB: 0xAC [p1..p8] (dsoSetHTrigPos)
    USB-->>Host: 0xAC (ACK)
    Host->>USB: 0xAB [lev_h, lev_l] (dsoSetTrigLevel)
    USB-->>Host: 0xAB (ACK)
    Host->>USB: 0xC1 [source, slope] (dsoSetTriggerInfo)
    USB-->>Host: 0xC1 (ACK)

    Note over Host,USB: 4. Armação e Captura
    Host->>USB: 0xA4 [0x01] (dsoStartCaptureData)
    USB-->>Host: 0xA4 (ACK)
    Host->>USB: 0xC0 (dsoTriggerEnable)
    USB-->>Host: 0xC0 (ACK)

    loop Polling de Prontidão (~5 ms)
        Host->>USB: 0xA5 0x5A (dsoCaptureFinish)
        USB-->>Host: [0xA5, status] (0: pendente, 2: pronto)
    end

    Note over Host,USB: 5. Drenagem de Dados
    Host->>USB: 0xC6 [0x02] (Query Bank 2)
    USB-->>Host: [len_h, len_l] (Tamanho em bytes, big-endian)
    loop Pacotes de 64B
        Host->>USB: 0xA6 [0x02]
        USB-->>Host: 64B dados little-endian
    end
    Host->>USB: 0xC6 [0x03] (Query Bank 3)
    USB-->>Host: [len_h, len_l]
    loop Pacotes de 64B
        Host->>USB: 0xA6 [0x03]
        USB-->>Host: 64B dados little-endian
    end
```

