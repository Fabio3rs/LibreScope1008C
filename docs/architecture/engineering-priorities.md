# Auditoria Arquitetural e Prioridades de Engenharia (P0 / P1 / P2)
## LibreScope1008C — Confiabilidade, Headless e CI Multiplataforma

## Atualização da bancada em 23 de novembro de 2026

O Hantek voltou a aparecer na VM com WinUSB. O daemon Windows compilado com `LIBRESCOPE_BUILD_GUI=OFF` completou os ensaios físicos de Scan em oito canais por 3, 10 e 30 s. Na sessão de 30 s, drenou uma contagem de 80 bytes e verificou 992 blocos. O Windows ainda enumerava o instrumento após o fechamento. Roll já havia completado 30 s com 1.144 blocos verificados. Após Scan, o Hantek permaneceu em espera pelo disparo. O backend passou a honrar o disparo automático por timeout. O daemon confirmou a referência de aproximadamente 1 kHz em CH1 antes e depois de Scan e também em cinco, seis e sete canais. A bancada também isolou o efeito do nível AB. Aplicar o nível nominal de CH1 antes do armamento recuperou o disparo natural após deixar o DAC fora da excursão do sinal. [Ensaios físicos](../reverse-engineering/usb-protocol.md#roll-e-scan)


### Gravação headless no Alpine emulado

O build headless Release de `d65f0c4` passou nos 12 testes disponíveis no Alpine x86-64 emulado, incluindo criação exclusiva de arquivo, falha de escrita, replay e parada do serviço. O daemon verificou os três blocos esperados de um LSREC físico do Windows e gerou uma captura simulada de 1.037 pontos por canal com máscara 138. Com a instrumentação de CPU por bloco, o benchmark sintético de quatro segundos no convidado verificou 189 blocos, com 1,364 s de CPU no intervalo de gravação. No Windows, uma execução de seis segundos verificou 189 blocos, com 0,266 s de CPU. Ambos registraram zero gaps, overruns e descartes. As cargas, os temporizadores e a emulação diferem entre os ensaios. Log do convidado em `.work/linux-cpu-20261123-101549/serial.log`.

### Custo da prévia em gravação ADC bruta

Na VM Windows x64, um microbenchmark MinGW GCC 16.2 (`-O3 -DNDEBUG`) reproduziu em memória os 31 blocos físicos de CH1 de `.work/raw-preview-20261123-101025/`, com 4.000 contagens por bloco. Aplicar o intervalo de 100 ms aos timestamps de gravação selecionou 16 blocos para a prévia. Cada condição repetiu essa sequência 10.000 vezes por execução, formando o lote bruto e copiando-o para um de oito slots reutilizados. A condição anterior também converteu todos os blocos e copiou os volts para o slot e, quando selecionado, para a prévia. A nova converteu diretamente na prévia apenas os blocos selecionados. A soma de controle de tensões coincidiu nos nove pares, com a ordem alternada.

Para 310.000 blocos, a mediana de CPU da thread (`GetThreadTimes`) caiu de 984,4 ms para 578,1 ms, redução de 41% nesse trecho, ou 1,31 µs por bloco. O ensaio exclui agendamento da fila, transações USB, cálculo de CRC, disco e serialização JSON. O ganho absoluto de CPU por bloco é pequeno nessa carga de um canal. Fonte, resultados individuais e parâmetros em `.work/preview-cpu-20261123-101144/` (`bench.cpp` e `runs-long.csv`).

### CPU e continuidade em CH1 a 2,4 MSa/s

Em duas sessões físicas de 60 s, o daemon Windows headless gravou CH1 em ADC bruto, disparo natural, índice 0 e faixa de ±20 V. O processo anterior usou 74,83 s de CPU. Uma thread consumiu 3,016 s de CPU durante uma observação de aproximadamente três segundos. Substituímos a espera temporizada do semáforo da thread de controle por uma variável de condição, mantendo os avisos de parada e o intervalo de telemetria. A sessão seguinte consumiu 14,92 s de CPU. Ambas tiveram pico de fila de 1/8, zero gaps ou overruns reportados, e passaram na releitura independente de todos os blocos. Na simulação de três segundos, em ordem anterior/novo/novo/anterior, os tempos de CPU foram 2,984/0,031/0,375/3,000 s e os arquivos tiveram 97/97/95/97 blocos verificados. Os tempos incluem todas as threads do processo. No IPC físico com o novo binário, parar em espera pelo CH2 levou 12,9 e 7,2 ms. Em CH1, com um bloco gravado e verificado, levou 13,0 ms.

| Espera | Blocos | Amostras gravadas | Taxa média entregue em 60 s | Intervalo entre blocos, mediana / P99 |
| --- | ---: | ---: | ---: | ---: |
| Semáforo | 1.131 | 4.524.000 | 75.400 Sa/s | 52,42 / 72,86 ms |
| Variável de condição | 1.121 | 4.484.000 | 74.733 Sa/s | 52,49 / 76,23 ms |

Cada janela contém 4.000 amostras em 1,667 ms nominais. Somadas, correspondem a cerca de 3,1% dos 60 s. Os intervalos entre blocos usam timestamps do host. Medimos o período da referência quadrada de CH1 pelas bordas de mesma polaridade com histerese a 35% e 65% da distância entre os quartis. Em cada execução, **13 blocos** apresentaram pelo menos um período fora de 2.400 ±2 pontos. O desvio mais frequente foi 1.680 pontos. Os CRCs desses blocos estavam corretos. A comparação de todos os blocos das duas sessões não encontrou pares com sufixo idêntico de 128 palavras ou mais. A origem da descontinuidade no índice 0 continua em investigação. Arquivos, contadores e scripts em `.work/peak-ch1-20261123-105321/`.

A análise por polaridade localizou o padrão dominante: 24 dos 26 blocos anômalos têm um intervalo baixo de 480 pontos entre bordas situadas aproximadamente nos índices 1.489–1.520 e 1.969–2.000. Os intervalos altos adjacentes permanecem próximos de 1.200 pontos. Dos dois blocos restantes, um tem um intervalo alto de 480 pontos e o outro tem cruzamentos adicionais próximos ao mesmo intervalo alto encurtado. O período aparente de 1.680 pontos decorre do encurtamento de um semiperíodo em 720 pontos. As posições são relativas à janela gravada. Atribuir o encurtamento a uma fronteira de banco requer correlacionar contagens C6 e dados A6 da mesma janela.

### Triggered físico de 60 segundos em seis canais

Na VM Windows, o daemon headless gravou a referência de CH1 com disparo natural, máscara 63, ADC bruto e A3=11. As duas verificações do LSREC confirmaram 1.123 blocos, 747.918 pontos por canal e 4.492 palavras finais de varreduras parciais. A fila alcançou 1/8, com zero gaps e overruns reportados. Todos os blocos permitiram medir pelo menos um período de CH1 entre bordas da mesma polaridade. Dos 8.100 intervalos medidos, 5.433 tinham 133 pontos e 2.667 tinham 134, compatíveis com 133,33 kSa/s por canal e a referência interna de 1 kHz. A distância temporal entre as escritas foi de 53,12 ms na mediana e 75,21 ms no P99. Esses intervalos incluem o tempo entre janelas. Gravação e análise em `.work/long-trigger-20261123-092445/`.

### Scan físico de 120 segundos

Na VM Windows, o daemon headless de `c04738f` gravou ADC bruto no índice 10 com oito canais. Em 120 s solicitados, o arquivo de 341.820 bytes continha 4.171 blocos e 11.975 pontos por canal (95.800 amostras agregadas). A verificação durante o fechamento e uma segunda leitura independente confirmaram sequência, dimensões e CRCs. A fila atingiu 1/8, com zero gaps e overruns reportados. O Hantek continuou enumerado após o fechamento.

O primeiro bloco, gravado 1,939 s após o cabeçalho, continha 139 pontos por canal. Os demais tinham de dois a cinco. Entre a escrita do primeiro e do último bloco decorreram 118,429 s. Os 11.836 pontos por canal posteriores ao primeiro correspondem a 99,942 Sa/s por canal entregues, para 100 Sa/s nominais. O intervalo de escrita entre blocos foi de 31,11 ms na mediana, 34,75 ms no P99 e 47,61 ms no máximo. Esses tempos vêm do relógio do host. A origem temporal dos 139 pontos iniciais requer um ensaio de transição com referência externa adequada à faixa de Scan.

Em amostragens do processo a cada segundo durante 118,66 s, o tempo de CPU correspondeu a 3,99% de um núcleo e o maior conjunto de trabalho observado foi 7,17 MiB. O ensaio mede esta VM, incluindo a atividade de compilação e testes que ocorreu em paralelo. Registros e script de medição locais em `.work/scan-120s-20261123-011108/`.

### Custo da aquisição física nos três modos

Na VM Windows, o executável headless de `daa0a4d` gravou oito canais em ADC bruto. Foram três sessões de seis segundos por modo, com ordem alternada. Triggered usou o índice de taxa 1 (100 kSa/s por canal dentro do banco) e Roll e Scan usaram o índice 10. Cada arquivo passou por `--verify-file --expect-blocks` em processo separado. Nas nove sessões, o gravador registrou zero gaps e overruns e ocupação máxima de um dos oito lugares da fila.

| Modo | CPU do processo, % de um núcleo (mín.–máx.) | Maior conjunto de trabalho observado | Vazão do arquivo, mediana | Pontos entregues/s por canal, mediana | P99 do intervalo entre escritas, mediana das sessões |
| --- | ---: | ---: | ---: | ---: | ---: |
| Triggered | 21,70–26,40% | 7,28 MiB | 118,16 KiB/s | 7.913,87 | 77,94 ms |
| Roll | 0,25–2,46% | 7,15 MiB | 2,61 KiB/s | 88,89 | 32,33 ms |
| Scan | 0,73–9,31% | 7,17 MiB | 2,09 KiB/s | 100,17 | 32,16 ms |

O observador amostrou o conjunto de trabalho e o tempo de CPU do processo a cada 100 ms. A vazão divide os bytes do arquivo pelo tempo entre lançar o processo e observar a saída. A taxa de pontos entregues usa as amostras posteriores ao primeiro bloco e o intervalo da primeira à última escrita. Em Triggered, essa medida inclui rearmamento e transferência entre capturas. O índice programado determina o espaçamento das amostras dentro de cada captura. A dispersão da CPU em sessões curtas limita a comparação entre Roll e Scan. Scripts, contagens, logs e arquivos locais em `.work/process-cost-20261123-014247/`.

### Tempo por etapa no Triggered

Em 23/11/2026, uma cópia instrumentada do backend Release marcou as etapas com `steady_clock`, guardou uma linha por captura em memória e escreveu o diagnóstico ao parar. O daemon headless adquiriu CH1 com a referência de 1 kHz, oito canais, disparo normal e índice de taxa 1. Três sessões de quatro segundos produziram 195 blocos de 8.000 bytes de ADC. A releitura de cada arquivo pelo executável de produção confirmou a contagem, a sequência e os CRCs.

| Etapa por bloco | Mediana | P95 |
| --- | ---: | ---: |
| Armar captura e habilitar trigger (A4 e C0) | 2,54 ms | 2,66 ms |
| Aguardar prontidão, incluindo A5 e keepalive quando devido | 18,01 ms | 20,84 ms |
| Consultar comprimentos e ler ambos os bancos (C6 e A6) | 41,81 ms | 44,92 ms |
| Preparar o bloco e retornar do callback de gravação | 0,030 ms | 0,050 ms |

A leitura dos bancos ocupou 67,3% do tempo somado dessas etapas. Cada banco de 4.000 bytes exige 63 consultas A6, cada uma com um OUT e um IN. O intervalo inclui o instrumento, o transporte USB e o escalonamento na VM. A escrita em disco ocorre em outra thread.

Em três sessões adicionais, 186 blocos passaram pela mesma verificação. Cada bloco exigiu duas consultas A5. A mediana da soma das duas transações foi 0,776 ms. A pausa solicitada de 5 ms entre elas durou 16,48 ms na mediana e 27,50 ms no P95, medidos ao redor de `sleep_for`. O instante exato em que o instrumento ficou pronto fica entre as duas respostas. Uma comparação de temporizadores pode usar o mesmo intervalo solicitado e medir também CPU e número de consultas. Scripts, marcações por bloco e capturas locais em `.work/trigger-phases-20261123-014505/` e `.work/trigger-wait-20261123-014538/`.

#### Temporizador da primeira espera no Windows

Na mesma bancada, oito sessões instrumentadas de quatro segundos alternaram a pausa padrão de 5 ms com um temporizador Windows de alta resolução e prazo idêntico. As medianas de espera por sessão ficaram entre 16,57 e 16,78 ms com a pausa padrão e entre 5,52 e 5,59 ms com o temporizador. As médias por sessão foram de 2,00 consultas A5 por bloco com a pausa padrão e de 2,03 a 2,05 com o temporizador.

O backend Windows usa o temporizador somente na primeira espera após armar cada captura. Consultas pendentes subsequentes seguem a cadência anterior. Se o SDK ou o sistema não oferecerem o recurso, o backend usa a pausa portátil. O temporizador pertence à thread de aquisição e é reutilizado durante a sessão.

Em outras oito sessões alternadas, com executáveis sem instrumentação, oito canais a 800 kSa/s agregados e a referência natural no CH1, a mediana passou de 15,00 para 18,19 blocos/s (+21,3%). A taxa inclui abertura e fechamento do processo. O custo mediano por bloco passou de 14,91 para 15,82 ms de CPU e a utilização mediana passou de 21,94% para 28,55% de um núcleo. Os 259 blocos da versão anterior e os 315 da nova passaram na verificação de contagem, sequência e CRC. A mudança atua no intervalo entre capturas. Scripts, logs e gravações em `.work/timer-ab-20261123-014707/`.

### Validação headless em Linux

Em 23/11/2026, o Alpine x86-64 também adquiriu dados do instrumento físico pela libusb do convidado. O QEMU do Windows encaminhou somente `0783:5725` com `usb-host`, sem mudança de driver. O convidado enumerou a unidade a 12 Mb/s, revisão 0200. Na primeira parada em Roll o serviço reportou 252 bytes já recebidos e ainda fora do arquivo (14 linhas completas em oito canais). A correção entrega as linhas completas antes de finalizar a fila. Se a parada ocorre no meio de uma linha, o backend pode terminar a leitura usando a contagem já anunciada. Bytes insuficientes para uma linha continuam contabilizados. O replay exercita a parada durante C8 com janelas de 64 e 72 bytes e verifica o conteúdo publicado e o resíduo.

Após a correção, quatro sessões físicas de quatro segundos no Linux gravaram 2 blocos em Scan, 1 em Triggered e 27 em cada uma das duas sessões Roll. Os arquivos passaram pela verificação de estrutura, sequência e CRC ao fechar e na releitura independente. No bloco Triggered, quatro períodos de CH1 tiveram mediana de 100 pontos a 100 kSa/s por canal, compatível com a referência de 1 kHz. Os 12 testes do convidado passaram. Depois que o QEMU liberou a interface, o serviço Windows gravou e verificou 58 blocos em três segundos. O desempenho do encaminhamento USB nessa VM aninhada não mede um host Linux nativo nem um Raspberry Pi. Registros locais em `.work/linux-hantek-final-20261123-020431/`.

O commit `d39f0ae` passou por uma recompilação incremental em uma cópia da VM Alpine x86-64 usada no ensaio abaixo. Antes de executar o CMake, o convidado conferiu os SHA-256 dos fontes headless, testes e arquivos de build contra o arquivo exportado pelo Git. Em Release com `LIBRESCOPE_BUILD_GUI=OFF`, o Ninja executou 19 etapas e os 12 testes passaram em 11,82 s. O replay incluiu a resposta curta do segundo banco Triggered, e o teste de serviço exercitou a configuração de trigger, a prévia e a recuperação de erro pelo socket Unix. A inspeção com `ldd` mostrou libusb, libstdc++, libgcc e musl como dependências do serviço. O instrumento permaneceu na VM Windows. Log local em `.work/linux-head-20261123-015035/serial.log`.

Em 23 de novembro, o Alpine Linux 3.22.4 x86-64 (kernel 6.12.81, GCC 14.2.0) compilou os fontes versionados de `3c1d558` e o GoogleTest fixado pelo repositório. O ensaio usou QEMU com emulação de CPU, uma imagem limpa, libusb, build Release com Ninja e `-DLIBRESCOPE_BUILD_GUI=OFF`. O daemon vinculou libusb, libstdc++, libgcc e musl. Os 12 testes registrados passaram, incluindo a gravação simulada pelo socket Unix, recuperação após erro de abertura, encerramento por SIGTERM, verificação posterior do arquivo LSREC, falha de escrita em `/dev/full` e replay USB estrito. Os AMRs dos testes eram sintéticos. Log local: `.work/linux-guest/serial1.log`.

Em 23/11, o Alpine x86-64 recompilou o serviço headless de `e8d4350` em Release após conferir os SHA-256 dos fontes e testes. Os 12 testes passaram em 11,38 s. O serviço releu os três blocos esperados de uma gravação física do Windows e confirmou a sequência e os CRCs. Em uma gravação simulada com máscara 138, o limite de 1.037 pontos por canal produziu 3.111 amostras nos três canais ativos, sem gaps ou overruns reportados. O instrumento permaneceu no Windows durante essa execução. Log local em `.work/linux-verify-20261123-084814/serial.log`.

Ainda faltam aquisição em host Linux nativo, execução no Raspberry Pi e o resultado do GitHub Actions após a publicação. Os tempos da máquina emulada servem apenas para acompanhar os testes.

## Estado da bancada em 22 de novembro de 2026

A base local foi `334eb84`. O Windows usou WinUSB e libusb 1.0.30 para identificar o ARM 1.9, ler as tabelas de calibração e adquirir CH1 em Triggered. A medição da referência foi 1 kHz em 1, 2, 3, 4 e 8 canais ativos. Em três canais, as nove janelas do arquivo LSREC continham 1.000 pontos por canal; o período mediano de 200 pontos corresponde a 1 kHz usando 200 kSa/s por canal. Os ensaios em dois segundos demonstram aquisição por janelas com intervalos entre elas. [Resultados físicos](../reverse-engineering/usb-physical-capture-analysis.md)

O serviço headless grava ADC bruto ou volts, verifica o arquivo por streaming e contabiliza descartes na fila limitada. O replay estrito cobre transações e cancelamento. A GUI pode se conectar a um gravador já em execução e sair durante uma aquisição. O benchmark sintético de 120 s verificou 3.811 blocos, zero descartes e latência P99 de 0,440 ms do callback ao retorno da escrita. [Formato e benchmark](recording-format.md) · [Contrato do serviço](local-service.md)

### Próximos ensaios em ordem de prioridade

Em 23/11/2026 às 12h26, o PnP da VM Windows não enumerava o Hantek 0783:5725. O histórico registrou a última remoção às 12h01min37s e manteve a associação WinUSB em `oem31.inf`. Os ensaios de bancada ficam pausados até o aparelho voltar a aparecer. Para retomar com a ligação existente, conferir a enumeração e adquirir uma janela de CH1 na referência de 1 kHz antes de alterar a bancada para os ensaios abaixo.

Após a reconexão às 12h43, o Windows enumerou o Hantek e o CH1 voltou a medir 1 kHz em Triggered. Em sessões de oito segundos com apenas CH1, repetimos Roll e Scan no índice 10. Em Roll, os primeiros blocos tinham cinco pontos e a entrega após esse bloco foi de 399,72 e 399,70 Sa/s (401 Sa/s no cabeçalho). Em Scan, os primeiros blocos tinham 1.509 e 1.507 pontos e a entrega posterior foi de 801,49 e 801,38 Sa/s (800 Sa/s no cabeçalho). O controle Triggered em disparo normal, executado após os quatro ensaios, gravou 102 blocos. Todos os arquivos passaram na validação de estrutura, sequência e CRC sem gaps ou overruns registrados. A vazão usa os timestamps do host e os pontos posteriores ao primeiro bloco. A referência de 1 kHz está acima de Nyquist em Roll e Scan nessa configuração. A duração elétrica do primeiro lote de Scan ainda requer uma referência mais lenta. Capturas e análise em `.work/reconnect-stream-modes/`.

Em outra série no Windows, gravamos quatro segundos em Scan no índice 10 com 1 a 8 canais consecutivos, uma sessão por configuração. O primeiro bloco trouxe 1506, 749, 319, 274, 246, 246, 183 e 103 pontos por canal, respectivamente. Multiplicados pelas larguras físicas 1, 2, 4, 4, 6, 6, 8 e 8, esses valores correspondem a 824–1506 palavras representadas por linhas completas. Configurações com a mesma largura chegaram a dar resultados diferentes. Nos blocos posteriores, a entrega medida ficou entre 804,3 e 806,7 palavras/s agregadas nas oito sessões. Todos os arquivos passaram na validação de estrutura, sequência e CRC. A contagem do primeiro bloco descreve o que foi publicado pelo gravador. Para medir continuidade elétrica e identificar amostras perdidas antes do primeiro bloco, ainda falta um sinal de referência de baixa frequência. Arquivos e análise em `.work/scan-width-20261123-132438/`.

Em quatro repetições alternadas de três segundos na mesma bancada, Scan com um canal publicou 1504–1509 pontos no primeiro bloco. Com oito canais, publicou 60, 64, 151 e 152 pontos por canal. O primeiro bloco chegou ao gravador entre 1,897 e 1,921 s após o timestamp do cabeçalho, considerando ambos os grupos. A grande variação com oito canais se concentrou no primeiro bloco. A entrega posterior nos quatro ensaios de oito canais ficou entre 100,19 e 101,49 Sa/s por canal. As oito sessões passaram na verificação de estrutura, sequência e CRC. A contagem e o horário do host ainda não identificam quais instantes do sinal estão representados no primeiro bloco. Arquivos e análise em `.work/scan-repeat-20261123-132559/`.

O cruzamento dos oito LSREC com os logs mostrou que a última contagem C9 acima de 64 bytes coincide, em cada sessão, com os pontos do primeiro bloco multiplicados por dois bytes e pela largura física. Com oito canais, as contagens foram 2432, 1024, 2416 e 960 bytes. Assim, os tamanhos observados no arquivo acompanham valores anunciados na interface USB. A diferença entre os horários de chegada dos primeiros blocos de oito canais foi de apenas 21,10 ms, enquanto a diferença de tamanho equivale a 920 ms à taxa de 100 Sa/s por canal. Os horários do host, por si só, são insuficientes para explicar a variação. A posição temporal dessas amostras na FIFO continua em aberto.

Nas quatro sessões de três segundos com oito canais, os blocos após o primeiro somaram 109, 111, 108 e 109 pontos por canal, respectivamente. O último bloco chegou entre 2,982 e 3,002 s após o timestamp do cabeçalho. Assim, nas sessões com primeiro bloco curto, a diferença persistiu até o fechamento da gravação. A contagem final variou entre 169 e 261 pontos por canal. Essa observação exclui a simples redistribuição dos pontos para blocos posteriores dentro dessas sessões, mas ainda não distingue descarte na FIFO, início efetivo mais tardio ou outra diferença no estado do aparelho.

Os dois PCAPs locais `captura1` e `captura2` não têm comandos C9 no endpoint OUT 0x02. Nas referências Windows USBPcap de 2026-08-29 em `.work/references/hantek-1008c/evidence/`, os arquivos Horizontal_TriggerScan_Boundary e HorizontalTimeDivRanges têm 122 e 444 comandos C9. Cruzando o OUT A4 01 com a primeira resposta C9 IN de dois bytes e valor diferente de zero, o primeiro arquivo deu 38, 14 e 40 bytes (frames 4923, 6817 e 7962). O segundo deu 36, 4, 4, 2, 2, 12 e 26 bytes. Essas sequências de troca de base no software oficial demonstram variação e mostram primeiros anúncios de até 64 bytes. A bancada recente usou abertura do dispositivo a cada sessão, de modo que a comparação direta dos tamanhos depende de reproduzir a mesma transição.

Em Horizontal_TriggerScan_Boundary, os três primeiros C9 positivos chegaram 30,49–31,41 ms após o ACK de C2, sempre no segundo C9. O intervalo desde o OUT A4 01 foi de 1,899–1,903 s. Isso localiza a espera principal antes de C2 nessas três transições. Em HorizontalTimeDivRanges, os sete primeiros C9 positivos apareceram 30,47–1110,84 ms após A4 01, sem ACK de C2 observado nesse intervalo. Para comparar a bancada com a sequência oficial de disparo por software, a referência mais direta é Horizontal_TriggerScan_Boundary, frames 4923, 6817 e 7962.

Com o polling A5 reduzido, um ensaio Windows de Scan de 120 s com oito canais no índice 10 gravou 4195 blocos e 95.648 amostras agregadas, sem lacunas de sequência, overruns ou blocos corrompidos. A validação no fechamento e a releitura com `--expect-blocks 4195` passaram. O primeiro C9 positivo anunciou 2512 bytes e o primeiro bloco teve 157 pontos por canal. Excluindo esse bloco, a entrega foi de 99,943 Sa/s por canal. Os intervalos entre entregas ao host tiveram mediana de 31,13 ms, P99 de 32,14 ms e máximo de 46,97 ms. O arquivo e o log estão em `.work/scan-stability-20261123-133913.lsrec` e no respectivo `.lsrec.log`.

Uma sonda de bancada abriu o Hantek uma vez no Windows e iniciou e parou três aquisições Scan de quatro segundos na mesma instância do backend. Os callbacks receberam 134, 121 e 133 blocos, com 1587, 1587 e 1588 pontos no CH1. As primeiras contagens C9 foram 3008, 3004 e 3008 bytes. A conexão permaneceu aberta após cada parada. O ensaio verificou a entrega pelo backend, sem passar pelo gravador LSREC. Fonte e log em `.work/scan-physical-restart/`.

Com todos os oito canais habilitados, a mesma sonda repetiu três partidas Scan de quatro segundos no mesmo handle. Cada partida entregou 76 blocos. As primeiras contagens C9 foram 1424, 1984 e 1504 bytes, equivalentes a 89, 124 e 94 pontos por canal em linhas completas. Os totais de CH1 foram 298, 333 e 303 pontos. Em cada execução, a diferença entre o total e os pontos equivalentes ao primeiro C9 foi de 209 pontos. Portanto, a variação inicial também aparece sem reabrir o USB entre aquisições. Fonte e log em `.work/scan-physical-restart/restart8.cpp` e `run8.log`.

Na mesma instância física do backend, a sequência Scan → Triggered com disparo normal → Scan entregou 135, 47 e 134 blocos, respectivamente, em janelas de quatro segundos. A etapa Triggered usou o seletor Rate_200kSa com a referência ligada ao CH1 e o disparo automático desativado. O diagnóstico C9 zerou em Triggered e voltou a indicar 3004 bytes no segundo Scan. A verificação foi feita nos callbacks, sem gravar LSREC. Fonte e log em `.work/scan-physical-restart/normal.cpp` e `normal.log`.

Na repetição Scan → Triggered normal → Scan, os callbacks da etapa Triggered declararam 100 kSa/s por canal para o seletor agregado de 200 kSa/s. Em 48 blocos, 910 intervalos entre bordas ascendentes de CH1 tiveram mediana de 100 pontos, compatível com a referência de 1 kHz. A volta a Scan também entregou dados. O ensaio usou a mesma conexão USB e analisou as amostras nos callbacks. Fonte e log em `.work/scan-physical-restart/normal-frequency.cpp` e `normal-frequency.log`.

O Alpine x86-64 em QEMU recompilou o headless Release do commit `85dcc4f` após conferir os SHA-256 dos fontes headless. Os 12 testes configurados passaram. O executável Linux validou a estrutura, a sequência e os CRCs dos 4195 blocos do Scan físico gravado no Windows após a redução de polling. Também gravou e verificou uma sessão simulada com máscara 138 e 1037 pontos por canal. A aquisição física desses 4195 blocos ocorreu no Windows. Log em `.work/linux-scan-current-20261123-135325/serial.log`.

Nas duas gravações de Scan de um canal em `.work/reconnect-stream-modes/`, a referência de 1 kHz aparece por aliasing. Usando o ponto médio entre mínimo e máximo de CH1 como limiar, todos os intervalos entre bordas ascendentes tiveram três ou quatro pontos em ambos os arquivos. O intervalo que cruza a fronteira do primeiro bloco teve quatro pontos nos dois ensaios. Isso mostra que não houve uma anomalia de fase detectável nessa fronteira pelo teste de bordas. Uma perda de ciclos completos pode preservar a fase aparente, de modo que a contagem absoluta de amostras ainda requer uma referência temporal independente.

Scan físico por cinco segundos com a máscara 129 (CH1 e CH8) gravou 157 blocos e 1987 pontos por canal. O cabeçalho LSREC indicou máscara 129, 800 Sa/s agregados e 400 Sa/s por canal. A excursão nominal no arquivo foi de 2,22 V no CH1, ligado à referência, e 0,03 V no CH8, sem a referência. A validação de estrutura, sequência e CRC passou. Essa captura confirma a posição do sinal aplicado a CH1 no arquivo esparso. Para confirmar eletricamente a identidade de CH8, falta aplicar o sinal nessa entrada. Arquivo e log em `.work/scan-sparse-20261123-140132.lsrec` e `.lsrec.log`.

Com a máscara esparsa 129 e a referência ligada exclusivamente ao CH1, três gravações Triggered em disparo normal de três segundos alternaram a fonte CH1 → CH8 → CH1. As duas sessões com fonte CH1 gravaram 36 blocos válidos cada. Com fonte CH8, o daemon terminou com zero blocos e indicou ausência de dados, sem erro USB durante a espera. O controle é compatível com a seleção de fonte física e exclui, nessa configuração, que selecionar CH8 continue disparando pelo sinal em CH1. Uma confirmação positiva de CH8 requer aplicar o sinal nessa entrada. Logs em `.work/trigger-sparse-source/`.

Com CH1, CH5 e CH8 ativos (máscara 145), um Scan físico de cinco segundos gravou 188 blocos e 825 pontos por canal. O primeiro C9 de 1664 bytes produziu 208 pontos por canal, correspondente a quatro vias físicas de 16 bits. Todos os payloads LSREC continham três canais de amostras e o cabeçalho indicou 200 Sa/s por canal. A excursão nominal foi de 2,20 V no CH1, 0,03 V no CH5 e 0,02 V no CH8. O arquivo passou na validação de estrutura, sequência e CRC. Artefatos em `.work/scan-sparse-three-20261123-140250.lsrec` e `.lsrec.log`.

Em Roll no índice 8, a máscara 145 (CH1, CH5 e CH8) gravou 359 blocos e 3964 pontos por canal em cinco segundos. O cabeçalho indicou taxa de transporte de 4012 palavras/s e taxa nominal de 802,4 Sa/s por canal. A entrega medida após o primeiro bloco foi de 796,95 Sa/s por canal. Todos os payloads LSREC continham três colunas. As excursões nominais foram 2,23 V no CH1, 0,04 V no CH5 e 0,03 V no CH8. A estrutura, a sequência e os CRCs passaram na verificação, sem gaps nem overruns registrados. Arquivo e log em `.work/roll-sparse-three-20261123-140327.lsrec` e `.lsrec.log`.

Uma repetição instrumentada do Roll com máscara 145 e índice 8 somou 39.760 bytes anunciados em C7 e 39.640 bytes úteis lidos em C8. Os 120 bytes restantes ficaram na última janela anunciada quando a sessão parou. O LSREC validado continha 3964 pontos em cada um dos três canais. A contabilidade fecha em dez bytes USB por linha segundo a geometria usada pelo backend, sem resíduo parcial publicado. Esse balanço verifica o caminho USB → arquivo e não atribui significado elétrico às duas palavras fora dos canais ativos. Sonda e log em `.work/roll-sparse-wire/`.

Na repetição com dump bruto de C8 (máscara 145, índice 8), o agrupamento de quatro palavras espalhou uma excursão de 449–457 contagens por todas as colunas. Com cinco palavras, as excursões foram 219, 4, 4, 5 e 4 contagens, respectivamente. Apenas a primeira coluna reteve a amplitude da referência aplicada ao CH1. A comparação sustenta cinco palavras por linha nessa configuração, de forma independente da contagem de linhas do gravador. O LSREC da mesma sessão passou na validação com 327 blocos. Arquivos em `.work/roll-sparse-wire/`, incluindo `roll-wire.bin` e `geometry.log`.

No mesmo dump de Roll, a quinta palavra esteve entre −3 e +2 contagens da segunda, com igualdade em 2150 das 3966 linhas. A quarta palavra ficou 245–251 contagens abaixo da segunda. Como somente CH1 recebeu uma referência variável, a proximidade entre a quinta e a segunda palavra pode refletir um nível de repouso semelhante. Uma relação elétrica entre as duas exige estimular CH5 e comparar a resposta das duas colunas.

Em três capturas Roll com máscara 145, alternamos apenas a faixa do CH5 entre ±20 V, ±400 mV e ±20 V. A mediana da segunda e da quinta palavras seguiu a mesma sequência, 1973 → 1884 → 1973 contagens. As medianas da terceira e da quarta permaneceram em 1955 e 1726. Isso associa a quinta palavra à configuração de faixa do CH5 nesse modo e nessa máscara. Ainda falta testar se as duas palavras seguem a mesma forma de onda com um sinal aplicado a CH5. Dumps e arquivos validados em `.work/roll-sparse-wire/ranges/`.

Com a máscara 25 (CH1, CH4 e CH5), CH5 passou para a terceira posição. Na sequência de faixas ±20 V → ±400 mV → ±20 V de CH5, a terceira e a quinta palavras repetiram as medianas 1973 → 1884 → 1973. A segunda permaneceu em 1965 e a quarta em 1726. Em conjunto com a máscara 145, isso confirma que a quinta palavra acompanha a faixa do CH5 mesmo quando esse canal muda de posição. As três gravações passaram na verificação. Dumps em `.work/roll-sparse-wire/reordered/`.

No controle com máscara 145, alternar apenas a faixa de CH8 entre ±20 V, ±400 mV e ±20 V mudou a mediana da terceira palavra de 1955 para 1860 e de volta para 1955. A quinta permaneceu em 1974 e a quarta em 1726. Esse ensaio reforça a associação anterior entre a quinta palavra e a configuração de CH5. As três gravações passaram na validação. Dumps em `.work/roll-sparse-wire/ch8-control/`.

Com CH5 desabilitado e CH1, CH4 e CH8 ativos (máscara 137), Roll ainda entregou cinco palavras por linha. Em 3157 linhas brutas, a mediana da quinta palavra foi 1974, próxima do nível observado com CH5 ativo em ±20 V. As medianas das posições de CH4 e CH8 foram 1965 e 1955. A quinta palavra existe mesmo sem CH5 entre os canais selecionados. A origem desse valor com CH5 desabilitado segue em aberto. O LSREC passou na verificação. Dump e log em `.work/roll-sparse-wire/no-ch5/`.

Com o decodificador de linhas de `ed595e6`, Roll e Scan com máscara 145 gravaram ADC bruto em sessões físicas de cinco segundos. Roll (índice 8) verificou 350 blocos e 3965 pontos por canal. Scan (índice 10) verificou 199 blocos e 777 pontos por canal. Os payloads continham exatamente três canais. As excursões de CH1, CH5 e CH8 foram 223, 4 e 3 contagens em Roll e 219, 4 e 3 em Scan. As gravações passaram na validação de estrutura, sequência e CRC. Artefatos em `.work/continuous-decoder-20261123-141214/`.

Com o build `e5299c4`, três sessões físicas headless de quatro segundos em ADC bruto com máscara 145 gravaram 268 blocos em Roll, 134 em Scan e 50 em Triggered normal. A verificação independente com `--expect-blocks` encontrou as três contagens, com estrutura e CRC válidos e zero lacunas de sequência. Em Triggered, 950 intervalos entre bordas ascendentes de CH1 tiveram mediana de 50 amostras a 50 kSa/s por canal, equivalente a 1 kHz. Gravações e logs em `.work/usb-final-20261123-141648/`.

O build headless Release de Windows de 32 bits (MinGW GCC 16.2) passou nos 13 testes após `0296773`. Com libusb de 32 bits e WinUSB, gravou três sessões físicas de quatro segundos em ADC bruto com máscara 145, com 50 blocos em Triggered normal, 283 em Roll e 122 em Scan. O executável de 64 bits releu os três arquivos e confirmou as contagens, a sequência e os CRCs. Os cabeçalhos registraram 802,4 Sa/s por canal em Roll e 200 Sa/s em Scan. A entrega após o primeiro bloco foi de 797,07 e 200,30 Sa/s por canal, respectivamente. Em Triggered, os 949 intervalos entre bordas ascendentes de CH1 tiveram mediana de 50 amostras a 50 kSa/s por canal, equivalente a 1 kHz. Logs e arquivos em `.work/usb32-20261123-142221/`.

| Prioridade | Condição de entrada | Evidência a obter |
| --- | --- | --- |
| P0 | Referência disponível em outra entrada | Aplicar a referência a cada entrada restante e verificar disparo normal na fonte selecionada. Com sinal no CH1, o controle CH1 → CH8 → CH1 produziu 36 → 0 → 36 blocos. CH1 também foi ensaiado nas três faixas. [Medições em códigos AB](../reverse-engineering/usb-protocol.md#janela-de-disparo-do-ch1-por-faixa) |
| P0 | Posição do disparo | Medida fora do centro em 0x11 e 0x15, com ajuste disponível no daemon e no IPC. O extremo de 100% foi caracterizado nas nove bases ajustáveis. Medir a posição elétrica da borda nas bases mais lentas com referência abaixo de Nyquist. [Ensaio por banco](../reverse-engineering/usb-protocol.md#janela-horizontal-em-triggered) |
| P0 | Instrumento disponível em exclusividade | Medir a cobertura do primeiro lote de Scan e sua junção com o segundo usando uma referência temporal identificável, abaixo de Nyquist. Em oito canais, o cabeçalho declara 100 Sa/s por canal. Os testes atuais verificam contagem USB, separação de canais, gravação e recuperação após falha injetada. |
| P1 | Entradas de referência conhecidas por faixa | Comparar os offsets de GND do software oficial e medir ganhos por canal e faixa com fonte de amplitude conhecida. A conversão nominal por canal já foi conferida amostra a amostra contra o dump USB. [Calibração no software oficial](../reverse-engineering/uncertainties.md#lacuna-l-002-tabela-de-calibração-de-fábrica-na-eeprom-do-aparelho) |
| P1 | Janela de bancada para alternar drivers | Reassociar o INF original, comprovar aquisição no Scope e recuperar WinUSB. A visualização Qt durante a gravação USB pelo serviço já passou na bancada Windows. [Ensaio do cliente](local-service.md#observing-a-physical-usb-session-from-qt-quick) |
| P1 | Host Linux nativo e Raspberry Pi | Medir aquisição em USB nativo, medir a interface no Pi e consultar o GitHub Actions após publicação. Os três modos já adquiriram do Hantek físico no Alpine via QEMU em builds anteriores. O build headless pós-otimização de polling também passou nos 12 testes do Alpine e releu a captura Windows de 4195 blocos. |
| P3 | Captura física estável e mensurada | Perfilar CPU por etapa e throughput de drenagem. Só adotar transferências em voo ou SIMD se o perfil e o comportamento do protocolo justificarem. |

### Validação local e limites

**Ponto de retomada da bancada, 23/11/2026.** Na faixa de ±20 V com CH1 ativo e A3=15, a sonda aplicou AC (0, 49991, 49991), registrado na varredura de posição horizontal do aplicativo oficial. A primeira captura continha 4.000 palavras, sem o marcador de amplitude anterior. A maior subida nos 16 pontos em torno do centro ocorreu no índice 1998, com variação de 196 contagens. A segunda captura foi interrompida por um erro no script local, que reutilizou o nome do módulo ctypes e também falhou ao enviar F4 no encerramento. Após corrigir o script, a nova abertura falhou. O Windows informou `Present=False` para `0783:5725` e o daemon headless retornou `Device not found`. A causa da perda do passthrough permanece desconhecida.

Quando a unidade voltar à VM, verificar a presença e o handshake, repetir ambas as bordas em A3=15, depois testar os campos centrais candidatos em A3=16/17 com 1 e 8 canais e confirmar a volta a A3=11. O único bloco observado não valida essas transições. Bancos e logs em `.work/center-ac-20261123-022320/`; sonda corrigida em `.work/center-edge-20261123-022329/run.py` (usar um novo diretório de saída na retomada).

Em 23/11/2026, o monitor do QEMU retirou o Hantek da VM Alpine durante gravações em Roll e Scan e o reapresentou após a verificação dos arquivos. O instrumento permaneceu alimentado durante o ensaio. A primeira execução revelou 64 bytes recebidos e fora do arquivo em Roll e 128 em Scan. Uma falha na leitura seguinte fazia o worker sair antes de publicar as linhas completas recebidas na mesma janela. Agora o serviço entrega essas linhas e conserva o erro USB da aquisição. O replay injeta uma falha na segunda leitura e verifica o conteúdo dos dois canais e a contagem dos bytes residuais.

Na repetição com a correção, Roll informou `Device not found`, sete blocos gravados e dois bytes de uma linha incompleta. Scan informou o mesmo erro, com cinco blocos e zero bytes pendentes. Após cada reconexão, um novo `start` na mesma conexão IPC gravou outro arquivo (dez blocos em Roll e seis em Scan). As quatro contagens coincidiram com a verificação independente de sequência e CRC. Depois da saída do QEMU, o Windows gravou e verificou 27 blocos Triggered. Logs de referência e repetição em `.work/linux-hotplug-20261123-020933/` e `.work/linux-hotplug-fixed-20261123-021159/`.

Em 23/11/2026, o Hantek foi desconectado manualmente da VM Windows durante uma gravação headless em Triggered, trigger automático, oito canais e ADC bruto. O serviço informou estado `error` e `Operation timed out`. A verificação independente com `--verify-file --expect-blocks 294` confirmou os 294 blocos informados, com sequência e CRC válidos. Após reconectar o Hantek, um novo `start` pela mesma conexão IPC abriu outro arquivo. A parada solicitada terminou em `finished` e os 13 blocos passaram pela mesma verificação. A contagem cobre os blocos entregues ao gravador até a interrupção.

No Windows, foram exercitados MSVC x64 com AddressSanitizer e MinGW x64 com UBSan em modo trap, além de sondas físicas libusb x86 e x64. O teste de falha de escrita fechou o pipe do Windows durante a sessão e verificou que o daemon retornou erro. O último teste de cinco canais terminou sem blocos e o Windows deixou de listar o instrumento. Não se determinou se a desconexão ocorreu antes ou depois da falha de protocolo. A VM não dispõe de uma distribuição WSL utilizável. Medidas de Linux, Raspberry Pi, GPU e aquisição contínua física ainda dependem desses ambientes. [Configuração de sanitizers](sanitizers.md) · [Procedimento dos drivers](../../scripts/windows/README.md)

No checkout de `766d25c`, somente com fontes versionados, GoogleTest no commit fixado e SDK libusb externo, a suíte x64 com Qt e UBSan passou em 16/16 testes e a i686 headless com UBSan em 11/11. O replay foi repetido 24 vezes sob contenção de um núcleo, preservando as transações obrigatórias do watchdog. O ensaio MSVC x64 com ASan passou em 12/12 testes com o AMR local opcional. Na releitura das cinco gravações físicas, o estimador de frequência entre bordas encontrou média de 1.000,00 Hz em CH1 para cada largura ensaiada (128 blocos ao todo).

## Histórico anterior à bancada WinUSB

### 1. Resumo Executivo das Implementações

Nesta etapa de consolidação do **LibreScope1008C** (C++23), o foco incidiu sobre estabilidade arquitetural, confiabilidade de concorrência e build, eliminação de gargalos no CI multiplataforma, expansão do protocolo USB consolidado via engenharia reversa em Ghidra e entrega do primeiro daemon de aquisição headless de alta taxa (`librescope_acqd`).

---

### 2. Prioridades Implementadas e Validadas

#### Prioridade P0: Build, Confiabilidade e CI Multiplataforma
1. **Desacoplamento de Arquivos Proprietários AMR:**
   - Em ambientes de Integração Contínua (CI) headless limpos onde os 87 arquivos proprietários `.amr` da Hantek não estão presentes, os testes (`test_amr_parser`, `test_automotive_presets`, `gtest_main`) utilizavam antes caminhos fixos no disco.
   - Implementado teste de round-trip sintético bit-a-bit (`test_synthetic_roundtrip_serialization`) e gerador sintético de sinais de ignição e atuadores.
   - Quando os arquivos locais proprietários estão presentes, a validação completa de regressão continua sendo executada normalmente. Em CI desprovido deles, os testes executam via mocks e fixtures sintéticas com `GTEST_SKIP()`.
2. **Correção do Workflow GitHub Actions (`.github/workflows/ci.yml`):**
   - Corrigido suporte a submódulos com `submodules: recursive`.
   - Adicionados pacotes Qt Quick completos para o ambiente Linux Ubuntu 24.04 / GCC 14 (`qt6-declarative-dev`, `qml6-module-qtquick*`, `libqt6quick*`).
   - Substituído o script de toolchain Windows defasado pela action oficial `jurplel/install-qt-action@v3` com ferramentas `tools_ninja tools_mingw1310`.
3. **Resolução de Concorrência e Runtimes:**
   - Implementação estrita de cópia e movimentação explícitas na classe `SessionTelemetry`, gerenciando os membros `std::atomic` via snapshots relaxados/atômicos e eliminando erros de cópia deletada do compilador GCC 13.
   - Manutenção da política de zero deadlocks com `std::scoped_lock` e semáforos RAII.

#### Prioridade P1: Protocolo USB Consolidado e Aquisição Headless
1. **Engenharia Reversa HTNTLVDll.dll (EV-020, EV-021, EV-022):**
   - **Modo Roll:** Query de contagem com opcode `0xC7` (retorna 2 bytes little-endian com amostras disponíveis) seguido por drenagem em blocos de 64 bytes via opcode `0xC8` (32 palavras de 16 bits).
   - **Modo Scan:** Query de contagem com opcode `0xC9` e drenagem de blocos de 64 bytes com opcode `0xCA`.
   - **Sensor Térmico Interno MCU:** Identificada a palavra analógica multiplexada no final do stream, convertida pela fórmula física:
     $$V_{\text{sense}} = \frac{\text{adc} \times 3.3}{4095.0}, \quad T(^\circ\text{C}) = \frac{1.42 - V_{\text{sense}}}{0.00435} + 15.0$$
   - **Resolução de Escalas FFT (3.01 dB):** Identificado que o binário original `HTFFTDll.dll:0x10001350` calcula a escala logarítmica com base na tensão de pico ($20 \log_{10}(V_{\text{peak}})$), resultando em 0 dB para senoide de 1 V de pico. Foi adicionado o modo normativo `FftScaleType::DecibelsRms` (dBV relativo a $1\,\text{V}_{\text{RMS}}$, exatamente $-3.0103\,\text{dBV}$ para 1 V pico), mantendo ambas as opções selecionáveis.
   - **Análise de Ignição Secundária:** Normalização de $V_{\text{div}}$ corrigida para reproduzir a conversão de ADC counts $V = \frac{\text{adc} \times V_{\text{div}} \times 8.0}{4095.0}$ extraída de `MeasDll.dll:0x10001D00`.
2. **Formato de Gravação Streaming Append-Only (.lsrec):**
   - Cabeçalho global de 64 bytes com assinatura `LSREC01\0` (`CaptureFileHeader`).
   - Cabeçalho de bloco contíguo de 36 bytes com magic marker `0xAA55BEEF` (`BlockHeader`).
   - Verificação de integridade via CRC32 calculador `constexpr` para cada bloco.
   - Detecção em tempo real de saltos de sequência (`Flag_GapDetected`) e sobrecargas de buffer (`Flag_BufferOverrun`).
   - Resiliência a travamentos/quedas de energia com recuperação e leitura até o último bloco íntegro.
3. **Daemon de Aquisição Headless (`librescope_acqd`):**
   - Ferramenta nativa de linha de comando (`tools/librescope_acqd.cpp`) para operação sem monitor, ideal para servidores embarcados e Raspberry Pi.
   - Suporta modos `sim` e `usb`, seleção de canais ativos (1 a 8), configuração de taxa e duração em segundos.
   - Telemetria de console em tempo real exibindo taxa de blocos, kSa/s e MB/s.
   - Opção de autofiscalização `--verify` que relê e valida 100% dos blocos após a captura.

#### Prioridade P2: Otimização de Scene Graph e Benchmarking
1. **Alocação Zero no Scene Graph:**
   - Criação da rotina `ensure_geometry` em `qml/waveform_scenegraph_item.cpp`, reutilizando os buffers de vértices existentes (`geom->allocate()`) nos nós `QSGGeometryNode` em vez de invocar `new QSGGeometry` a 60 quadros por segundo.
   - Eliminação de churn de heap e redução expressiva da pressão sobre o alocador de memória em sessões contínuas.
2. **Esclarecimento dos Benchmarks de Renderização:**
   - Documentada a distinção entre a geração de geometria vetorial na CPU (decimação Min/Max) e a rasterização acelerada na GPU (OpenGL ES / Vulkan), comprovando o ganho de throughput que mantém a CPU livre para a aquisição de dados.

---

### 3. Matriz de Cobertura de Testes Automatizados (11/11 CTest)

| # | Teste CTest | Propósito | Status |
|---|---|---|---|
| 1 | `TestAmrParser` | Parsing e serialização bidirecional sintética | APROVADO |
| 2 | `TestSimulatedDevice` | Concorrência, geração sintética e threads de aquisição | APROVADO |
| 3 | `TestProtocol` | Encoders/decoders de comandos USB, Triggered, Roll e Scan | APROVADO |
| 4 | `TestAutomotivePresets` | Diagnósticos automotivos e análise de ignição secundária | APROVADO |
| 5 | `TestDSP` | FFT Cooley-Tukey, escalas Peak vs RMS dBV, DC/Nyquist | APROVADO |
| 6 | `TestUsbDevice` | Handshake de hardware com MockTransport | APROVADO |
| 7 | `TestCaptureRecording` | Formato `.lsrec`, escritor, leitor, telemetria e CRC32 | APROVADO |
| 8 | `TestGuiSmoke` | Interface Qt Widgets clássica com screenshot offscreen | APROVADO |
| 9 | `TestQuickSmoke` | Interface Qt Quick QML Scene Graph com 4 screenshots | APROVADO |
| 10 | `TestBenchmarkRenderer` | Benchmark de geração de geometria vetorial | APROVADO |
| 11 | `GoogleTestSuite` | Suíte integrada GoogleTest em C++23 | APROVADO |

### Scan de 60 segundos e recuperação de um bloco corrompido

O daemon headless Windows de `1f209d1` gravou 47.946 amostras em ADC bruto do CH1 no modo Scan, índice 10. Os 3.537 blocos passaram na validação de estrutura, sequência e CRC. O pico da fila foi 1/8 e os contadores de lacunas e overruns ficaram em zero. Em uma cópia da gravação, alteramos um bit do primeiro byte do payload do bloco 1768. A verificação estrita retornou código 1 por divergência de CRC. O comando `--scan-gaps` relatou a faixa de offsets [112630, 112692), retomou no bloco 1769 e contabilizou 3.536 blocos legíveis. Os timestamps do host delimitam a região no arquivo. A injeção ocorreu após a captura e exercitou a recuperação na leitura do LSREC. Artefatos locais em `.work/standalone-service/scan-ch1-066875d281ad49df95ab57c3d7d02cf6.lsrec` e sua cópia com sufixo `.corrupt.lsrec`.

No mesmo build headless Windows, uma variante de bancada com `--wrap=libusb_bulk_transfer` levou o daemon a receber um timeout após consumir a resposta C6 do banco 3, no sétimo armamento Triggered do hardware físico. Com CH1, disparo normal, índice 1 e ADC bruto, o daemon reabriu o USB e retomou na sequência 7, reservando a sequência 6 para a lacuna. Em sete segundos, gravou 121 blocos e 484.000 amostras e terminou com código 0. O binário normal releu os 121 blocos com `--scan-gaps` e registrou uma lacuna de sequência entre timestamps do host separados por 469 ms. O timeout foi injetado no host com o dispositivo conectado. Os 469 ms medem a distância entre entregas ao host. Log e gravação em `.work/recovery-current-e251829d7b574d69a8cd35f91a3302a3/`.

### Confirmação de escrita pelo IPC

Uma variante Windows do daemon em `2ee1f5b` usou `--wrap=fflush` para devolver `ENOSPC` nos flushes da captura após gravar o cabeçalho. O IPC terminou em `error` com 8 blocos aceitos, 0 confirmados, 8 sem confirmação e 1 recusado pela fila. A releitura com o binário normal verificou os 8 blocos presentes. O ensaio emulou falha de flush e deixou o fechamento do CRT operar normalmente. Assim, o contador indica ausência de confirmação pelo gravador. Código da injeção e cliente de teste em `.work/flush-ipc-f908b13295674dd7a99d50b364a36a98/`.

O MSVC 2022 x64 compilou `3e8853e` com AddressSanitizer em RelWithDebInfo. Os 13 testes headless passaram em 11,95 s. No mesmo build, uma gravação física de cinco segundos em Triggered normal no CH1, índice 1 e ADC bruto produziu 89 blocos com 356.000 pontos. A fila atingiu 1/8 e reportou zero lacunas e overruns. A verificação estrita e a releitura com `--scan-gaps` confirmaram os 89 blocos. A gravação está em `.work/asan-msvc/raw-ch1-8c82bb7e204448da9f6dd7f3d9fef84e.lsrec`.

Na captura ASan, a análise das contagens ADC procurou bordas ascendentes com histerese de 35% a 65% entre os quartis de cada bloco. Foram 356 períodos dentro dos blocos, com 799, 800 e 801 pontos em 6, 343 e 7 ocorrências. A média de 800,003 pontos por período, combinada com os 800 kSa/s por canal do cabeçalho, é compatível com a referência interna de 1 kHz. A medição exclui o intervalo entre janelas e usa a referência interna do instrumento, portanto não constitui calibração independente do clock.

Uma sonda Windows com `--wrap=libusb_bulk_transfer` registrou as respostas C6 em memória durante 30 s de Triggered normal no CH1, índice 0, e gravou o log após fechar a captura. As 554 janelas verificadas por CRC tiveram 4.000 bytes no banco 2 e 4.000 no banco 3, com fronteira na amostra 2.000. Em seis janelas, o nível baixo encurtado a 480 amostras terminou entre os índices 1.978 e 1.999. Os dois outros blocos anômalos tiveram cruzamentos adicionais entre os índices 319 e 799. Todos esses intervalos ficaram dentro do banco 2. A concatenação dos dois bancos fica assim descartada como explicação direta do encurtamento medido neste ensaio. A origem no percurso anterior à concatenação permanece aberta. Código da sonda, análise e captura em `.work/peak-bank-e73f8db5d6e241a4b3fad6b989dcd4aa/`.

Na repetição de 20 s, a sonda preservou em memória os bytes A6 recebidos, limitados pelas contagens C6. Após aplicar a troca de ordem dos pares documentada para CH1 no índice 0, todos os 2.992.000 bytes ADC dos 374 blocos corresponderam às amostras gravadas. Nenhuma palavra tinha bits acima do campo ADC de 12 bits. O log USB ainda incluía 7.904 bytes da janela interrompida ao parar. Oito semiperíodos baixos encurtados estavam presentes nos dados A6 após a troca de pares. Seis terminaram antes da fronteira de banco, e dois terminaram exatamente na amostra 2.000. Esse ensaio localiza a anomalia nas amostras entregues pela libusb e deixa em aberto sua origem no instrumento ou no transporte. Artefatos de bancada em `.work/peak-a6-71a925b781164f469f803ca71fc5acf3/`.

Duas sessões físicas de 20 s a 2,4 MSa/s usaram disparo normal com nível nominal de +0,25 V, primeiro na borda ascendente e depois na descendente. Cada arquivo passou na verificação de 377 blocos. Com histerese de 35% a 65% entre os quartis, quatro blocos por sessão apresentaram um intervalo fora de 1.150–1.250 pontos entre bordas adjacentes. A borda ascendente teve três níveis baixos de 479–480 pontos. Na descendente houve um nível baixo de 480 pontos e três janelas com cruzamentos adicionais durante um nível alto encurtado. O fenômeno apareceu tanto no nível anterior de 0 V quanto em +0,25 V, e com as duas polaridades de disparo. A amostra de quatro eventos por sessão é insuficiente para estimar o efeito de cada ajuste sobre a incidência. Capturas e script em `.work/peak-trigger-be4bfd30d0f04d369b8eb67435fedfeb/`.

A inspeção dos dois PCAPs do software original com TShark encontrou um único seletor `A3 0F`, no quadro 52062 de `captura2.pcapng`, com ACK no quadro 52065. As 247 consultas `C6 02` sob essa configuração foram precedidas por `A0 08` e `AA 01 01 01 01 01 01 01 01`. O primeiro C6 anunciou 4.000 bytes para o banco 2. Ambos os PCAPs carecem de janelas do programa original com somente CH1 ativo no índice 0. A comparação diferencial sobre o encurtamento em CH1 exige uma captura do programa original com a mesma configuração de canal e sinal.

No trecho de oito canais do software original em `A3 0F`, o pareamento OUT/IN de `captura2.pcapng` encontrou 247 pares C6, todos anunciando 4.000 bytes em cada banco. O PCAP contém 246 pares completos de drenagens A6 e termina durante o último banco 3. Todas as respostas A6 desse trecho tinham 64 bytes. Como 4.000 = 62 × 64 + 32, somente os primeiros 32 bytes da última resposta de cada banco completo pertencem à contagem anunciada. Isso sustenta o recorte por contador já aplicado por `UsbDevice::append_bank`. A geometria dos bancos coincide com a do ensaio CH1, mas o multiplexamento de oito canais impede usar este trecho como controle da continuidade do CH1 sozinho.

O build Windows Release de 32 bits em `6f03e64` passou nos 13 testes headless. Na mesma versão, três gravações físicas de cinco segundos com CH1 e ADC bruto produziram 91 blocos e 364.000 amostras em Triggered normal (índice 1), 279 blocos e 1.994 amostras em Roll (índice 10) e 186 blocos e 3.964 amostras em Scan (índice 10). Cada arquivo passou em estrutura, sequência e CRC, e em uma segunda leitura com `--scan-gaps`. A telemetria reportou zero overruns e lacunas de sequência. O ensaio mede a gravação e a entrega dos três modos na VM. A referência de 1 kHz excede Nyquist em Roll e Scan. Arquivos e logs em `.work/hardware32-9fc8d7a920aa4aadb18c10aa36fb28f3/`.

Nos arquivos Roll e Scan de 32 bits, concatenamos as contagens ADC na ordem registrada, excluímos o primeiro quarto de cada sessão e buscamos o maior componente espectral até 20 Hz de distância do alias previsto. A referência nominal de 1 kHz em Roll (401 Sa/s no cabeçalho) prevê 198 Hz e apresentou pico em 199,7 Hz. Em Scan (800 Sa/s) prevê 200 Hz e apresentou pico em 200,8 Hz. Em Roll, o pico fica próximo a Nyquist e os harmônicos da onda quadrada também sofrem aliasing. O ensaio confirma a presença de energia na região esperada e complementa a contagem de amostras. A medição precisa do clock e da continuidade requer uma referência abaixo de Nyquist.

O headless Release de `1328cff` recompilou em Alpine x86-64 no QEMU após conferir os SHA-256 dos fontes headless. Os 12 testes configurados passaram. Em uma segunda inicialização com o mesmo binário, `--verify-file --expect-blocks` validou estrutura, sequência e CRC nas três gravações físicas Windows de 32 bits: 91 blocos em Triggered, 279 em Roll e 186 em Scan. A aquisição física ocorreu na VM Windows. Logs em `.work/linux-current-472a411785bc45558c6b85cdf0253896/serial.log` e `.work/linux-read32-6a53fc871d86472e99c87bf9a69ef03b/serial.log`.

No Alpine x86-64 em QEMU, o roteiro USB de `17ad773` executou com o binário headless de `1328cff` e o Hantek físico encaminhado pelo Windows. A inspeção libusb identificou firmware 1.9. Em cinco segundos por modo, o roteiro validou 1 bloco Triggered, 36 Roll e 5 Scan, todos sem lacunas reportadas. Após o desligamento do convidado, o daemon Windows voltou a abrir o dispositivo e leu o firmware. Esses números mostram a entrega na VM aninhada. A taxa no Linux nativo segue por medir. Log em `.work/linux-usb-current-14659572232b43238abcabb88f2b04f7/serial.log`.

No Windows x64 com UBSan, o daemon de `87dbd60` encerrou uma captura física Triggered normal do CH1 após 0,51 s, no índice 1. A parada ocorreu durante a drenagem e contabilizou 5.536 bytes da janela interrompida. O arquivo preservou nove janelas completas, passou na verificação estrita e foi relido com `--scan-gaps` sem lacunas. Log e captura em `.work/trigger-stop-11d65d7ebd3e406a940c5c78ce0c55a6/`.

Uma variante de bancada de `6539d20` reteve por 180 ms o retorno da última resposta A6 do banco 3, já recebida do Hantek. O cliente solicitou a parada por IPC durante essa retenção. A sessão CH1 Triggered normal, índice 1, terminou em `finished` com uma janela de 4.000 amostras, zero bytes de janela cancelada e zero blocos sem confirmação de flush. A releitura confirmou estrutura, sequência e CRC da janela. A sonda alterou o tempo de entrega ao daemon e preservou os bytes retornados pela libusb. Artefatos em `.work/final-window-4f742232c2cd436b9a918c59b635e385/`.

Uma sonda com libusb no Windows alternou seis vezes a faixa de CH1 entre ±2,5 V e ±20 V na mesma sessão, repetindo em seguida cada configuração. O wrapper contou um OUT A2 em cada alteração e zero nas seis repetições. A chamada completa levou 213,326–213,433 ms nas alterações e 0,506–0,544 ms nas repetições. O replay estrito `test_configuration_deltas` cobre a supressão de comandos duplicados e as alterações esperadas em A0, AA, A2 e A3. Fonte e log da sonda em `.work/a2-delta-3a499d00c1c74b3a9ec334c1ba5620e9/`.

A mesma sonda mediu OUT e IN de A2 separadamente na fronteira da libusb. Nas seis trocas de faixa, o OUT levou 0,200–0,312 ms e o IN que entregou o ACK levou 213,058–213,168 ms. A inicialização apresentou 0,157 ms no OUT e 213,211 ms no IN. O tempo está concentrado na espera da resposta USB, conforme as capturas do software original. Essa medição inclui o caminho WinUSB e o passthrough da VM e não isola o tempo interno do firmware. Fonte e resultados em `.work/a2-delta-3a499d00c1c74b3a9ec334c1ba5620e9/timing.cpp` e `timing.log`.
