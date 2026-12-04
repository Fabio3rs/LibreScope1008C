# Gravação LSREC e validação

O daemon grava blocos por canal. `--storage volts` guarda valores IEEE 754 de 32 bits e `--storage raw` guarda as contagens originais do ADC USB em palavras little-endian de 16 bits, de 0 a 4095. O valor bruto pode ser convertido novamente com outra calibração. O simulador fornece tensões em volts.

### Abertura enquanto o hardware aguarda disparo

O prazo de `--duration` começa após o início da aquisição. O daemon limita a espera entre atualizações de status ao tempo restante. O tempo total de execução inclui também abrir o dispositivo, parar a aquisição, drenar a fila e, com `--verify`, reler o arquivo. Na VM Windows, três sessões simuladas de 50 ms com verificação levaram 547–582 ms antes do ajuste e 91–123 ms depois. Uma captura USB de CH1 com duração solicitada de 250 ms gravou 16.000 amostras brutas em quatro blocos, todos verificados.

Ao atingir `--samples`, o callback sinaliza a thread de controle depois de entregar o último bloco à fila. A thread pode então parar o dispositivo e drenar a gravação. Em três sessões simuladas de uma amostra por canal, incluindo verificação, o tempo total caiu de 554–573 ms para 44–56 ms na VM Windows. No Hantek, os limites de 4.000 e 4.001 amostras brutas de CH1 produziram respectivamente um e dois blocos, com as contagens exatas e todos os CRCs válidos.

A CLI cria o arquivo de saída com exclusividade, inclusive ao usar o nome padrão `capture.lsrec`. Quando duas sessões escolhem o mesmo caminho, somente a que o cria pode gravá-lo. Para substituir uma gravação existente pela CLI, informe `--overwrite`. O serviço IPC cria um nome novo para cada sessão.

O escritor envia o cabeçalho de 64 bytes ao sistema operacional antes de informar que o arquivo está aberto. Assim, um leitor pode validar a configuração e o CRC do cabeçalho enquanto a primeira amostra ainda está pendente. A operação ocorre uma vez por arquivo. A persistência física em caso de queda de energia depende do sistema de arquivos e do dispositivo de armazenamento.

No Windows, deixamos o Hantek aguardando disparo normal no CH2 por dois segundos. Antes da alteração, o arquivo permaneceu com zero bytes nas 41 observações feitas durante a sessão. Na repetição, um leitor independente verificou os 64 bytes, a máscara do CH2 e o CRC nas 41 observações. Ambas as sessões terminaram com erro por ausência de amostras. A captura de controle em CH1 produziu três blocos válidos. Registros em `.work/start-header-20261123-084040/`.

### Dados enviados à fila na aquisição USB

Na gravação USB em volts, a fila recebe as tensões dos canais e as palavras ADC finais da varredura incompleta. As contagens das varreduras completas servem à conversão no backend. Em uma sessão física de cinco canais, a fila evitou copiar 6.660 bytes de contagens já convertidas por bloco (666 pontos × 5 canais × 2 bytes). O arquivo de 454.440 bytes passou na verificação dos 34 blocos, incluindo quatro palavras ADC finais em cada um. Na sequência 32, os 512 pontos de CH1 enviados à interface e os extremos sobre 666 pontos coincidiram com as tensões do mesmo bloco no arquivo dentro de 10 µV. Dados em `.work/volts-only-20261123-101406/`.

Na CLI do daemon, `--device usb --storage raw` entrega somente os vetores ADC à fila de gravação. Com oito canais e 500 pontos por canal, isso evita criar 16.000 bytes de floats por lote e copiá-los para a fila. O serviço IPC conserva a representação em volts usada por `latest` e `measurements`, inclusive durante gravações raw.

Em seis sessões físicas Triggered alternadas no Windows, as duas versões gravaram e verificaram 96.000 amostras em 24 blocos por sessão. Os tempos totais ficaram entre 1,79 e 1,95 s antes da alteração e entre 1,78 e 1,81 s depois. O tempo de CPU variou de 359 a 469 ms antes e de 234 a 516 ms depois. A dispersão impede atribuir uma redução de CPU a essa medição. Em uma sessão IPC separada, a prévia retornou 512 pontos de CH1 entre −0,80 e 1,41 V nominais e o arquivo bruto passou na verificação com 49 blocos. Dados locais em `.work/raw-only-20261123-012427/`.

## Compatibilidade

### Inspeção de lacunas e replay

`librescope_acqd --scan-gaps sessao.lsrec` percorre a gravação em modo de recuperação. Cada linha JSON `gap` informa o motivo, os offsets em bytes (início inclusivo e fim exclusivo), a sequência esperada e a de retomada. Os campos `previous_block_time_s` e `resumed_block_time_s` são timestamps do host nos blocos válidos vizinhos. Os campos `previous_block_time_ns` e `resumed_block_time_ns` preservam o inteiro original em uma string decimal, permitindo calcular o intervalo entre entregas sem arredondamento. Um limite desconhecido aparece como `null`. Uma sequência ausente pode ter offsets iguais, pois nenhum byte da janela perdida foi gravado. O último registro contém a contagem de regiões com perda e de blocos legíveis.

Um bloco marcado com erro de aquisição é omitido da reprodução. Após erro de layout ou CRC, o leitor procura a próxima assinatura de bloco e valida dimensões, máscara, domínio ADC e CRC antes de voltar a entregar dados. Uma cauda incompleta aparece como lacuna sem retomada. A inspeção retorna zero quando conclui o mapa, inclusive com perdas. Para exigir integridade de todo o arquivo, use `--verify-file`. Ambos os comandos abrem a captura para leitura.

Na interface Qt Quick, selecione **Replay** e abra um LSREC. A primeira janela é exibida em pausa. **Single** avança uma janela legível e **Iniciar** avança periodicamente. O visor desenha cada janela separadamente e mostra a última lacuna encontrada com as sequências e a posição no arquivo. A leitura, a procura do próximo bloco e o cálculo das medições ocorrem fora da thread da interface. Nos arquivos ADC antigos sem faixa registrada, o visor identifica a escala nominal presumida de ±20 V.

Para consultar uma captura sem abrir o aparelho, execute `librescope_acqd --inspect-file sessao.lsrec`. O comando lê os 64 bytes do cabeçalho, valida sua estrutura e CRC e exibe JSON. Funciona também enquanto o arquivo aguarda o primeiro bloco. Para verificar amostras, sequência e CRCs de todos os blocos, use `--verify-file`.

Em uma gravação USB, `sample_rate_hz` traz a taxa agregada registrada e `channel_rate_hz` traz a taxa nominal por canal quando disponível. `channel_ranges` associa os números físicos de canal às faixas registradas. `null` indica metadado ausente. O timestamp em nanossegundos e a primeira sequência usam strings decimais, preservando inteiros de 64 bits em clientes JSON. O campo `storage` informa a representação efetiva dos blocos, inclusive nos arquivos V1 que marcavam como bruto um payload em volts.

Na CLI USB, use por exemplo `--channel-mask 129 --range 1=2.5V --range 8=20V` para selecionar CH1 e CH8 com faixas diferentes. Cada canal ativo aceita `400mV`, `2.5V` ou `20V`; o padrão é ±20 V. No cabeçalho V2, o bit de valor 4 no byte 35 indica que os bytes 52 a 59 contêm os códigos A2 de CH1 a CH8. Os códigos 1, 2 e 3 correspondem, respectivamente, a ±400 mV, ±2,5 V e ±20 V. Canais inativos recebem zero. A ausência do bit indica faixa desconhecida no arquivo. O CRC do cabeçalho inclui os oito códigos.

Na VM Windows com a referência em CH1, a CLI gravou três blocos brutos por faixa mantendo CH8 em ±20 V. Os nove blocos passaram na verificação. A diferença entre os percentis 90 e 10 de CH1 foi de 2.198–2.199, 1.686–1.687 e 197 contagens, respectivamente. Esses valores verificam a resposta relativa à troca de faixa. A última sessão restaurou CH1 a ±20 V. Gravações e leitor independente em `.work/cli-range-20261123-102916/`.

| Campo | V1 | V2 |
| --- | --- | --- |
| Assinatura de oito bytes | `LSREC01\0` | `LSREC02\0` |
| Versão no offset 8 | 1 | 2 |
| Taxa no offset 24 | Taxa agregada configurada | Taxa agregada configurada |
| Taxa por canal | Ausente | `double` no offset 36 se o bit 0 do byte 35 estiver ativo |
| Payload | Floats de 32 bits produzidos pelo gravador V1, inclusive quando marcados como raw | Floats ou contagens de 16 bits de acordo com o byte 33 |
| Sequência inicial | Ausente | Inteiro de 64 bits no offset 44 se o bit 1 do byte 35 estiver ativo |

O leitor atual abre capturas V1 do projeto. O arquivo V1 não identifica o backend que produziu a captura, e seu campo de taxa agregada não permite reconstruir com segurança o intervalo entre amostras de um canal USB. Para V2, o daemon registra a taxa por canal declarada pelo simulador e a calculada para o modo USB Triggered. A temporização USB Roll ainda requer validação específica.

O cabeçalho de 64 bytes termina com o CRC32 IEEE dos primeiros 60 bytes. Cada bloco tem um cabeçalho de 36 bytes seguido pelas amostras contíguas de cada canal ativo em ordem crescente. Quando a transferência USB termina em uma varredura parcial, o byte 30 do cabeçalho do bloco V2 registra quantas palavras ADC vieram após a última linha completa. O byte 31 registra a largura física dessa varredura. As palavras são preservadas em ordem de chegada como inteiros de 16 bits, após os vetores dos canais, inclusive nos arquivos em volts. A telemetria conta essas palavras separadamente das amostras por canal. Nos blocos sem varredura parcial, os dois bytes valem zero. Em V1 e V2, o CRC32 do bloco cobre o payload inteiro. Antes de copiar as amostras, o leitor confere a máscara, as dimensões e o comprimento calculado em 64 bits. Cada bloco aceita até 50 MiB de payload. O projeto compila a serialização para hosts little-endian com `float` e `double` IEEE 754.

## LSREC V3

As novas gravações usam a assinatura `LSREC03\0` e a versão 3 no offset 8. Os layouts de arquivo, bloco e trailer mantêm as dimensões da V2. Os metadados de faixa, taxa por canal e sequência inicial continuam nas mesmas posições. O leitor escolhe a regra de CRC pelo par assinatura e versão.

No bloco V3, o CRC32 IEEE é calculado sobre os bytes 0 a 31 do cabeçalho little-endian, imediatamente seguidos pelo payload, incluindo as palavras ADC da varredura parcial quando presentes. O CRC armazenado nos bytes 32 a 35 fica fora do cálculo. O CRC do cabeçalho de arquivo e o do trailer mantêm sua cobertura. Capturas V1/V2 permanecem legíveis e conservam a cobertura original do CRC. Ao recuperar uma captura legada para um novo arquivo, o gravador produz V3. CRC32 detecta corrupção acidental.

## Integridade da sessão

Em caso de erro, o daemon informa quantos blocos completos foram cobertos pelo último flush bem-sucedido, quantos o stream aceitou e quantos a fila descartou. O campo `blocks` do status IPC usa a contagem confirmada por flush. Essa contagem é um limite inferior para os blocos enviados ao sistema operacional. A recuperação de um arquivo exige validar seu conteúdo.

Em 23/11/2026, fechar um pipe Windows após receber apenas o cabeçalho produziu zero blocos confirmados, quatro aceitos pelo stream e erro de E/S. Em três interrupções posteriores, o daemon confirmou 35, 36 e 34 blocos. Em cada caso, um leitor independente contou exatamente esse número de blocos completos com sequência e CRC válidos. O stream havia aceitado quatro blocos adicionais em cada execução. Scripts em `.work/flush-error-20261123-090244/`.

A aquisição entrega cópias dos lotes a uma fila limitada a oito posições reutilizadas pelo gravador. O consumidor escreve em disco fora do mutex da fila. Se a fila encher, a sessão conta o lote recusado, interrompe a aquisição e drena os lotes aceitos. Se o disco falhar, o número de descartes inclui o lote em escrita e os lotes aceitos que ficaram pendentes. Uma falha ao descarregar ou fechar o arquivo também resulta em erro do daemon.

`--verify` valida um bloco por vez, confere CRC, sequência, flags de perda e total de blocos contra a telemetria da sessão. `CaptureReader::read_all_batches()` recupera o prefixo válido de um arquivo truncado e disponibiliza `is_truncated()` ao chamador. A remoção exata de blocos completos no fim de um arquivo isolado só pode ser confirmada se a contagem esperada for conhecida. O timestamp de bloco representa o relógio do host durante a gravação, enquanto a taxa por canal descreve o intervalo entre as amostras.

O daemon inicia a numeração em zero e registra esse valor no cabeçalho. O verificador compara o primeiro bloco com a sequência declarada, inclusive se um bloco inteiro tiver sido removido e todos os CRCs restantes continuarem válidos. Para arquivos antigos sem esse campo, a verificação da continuidade começa no primeiro bloco disponível.

Quando há flags de aquisição, `--verify-file` informa a primeira sequência marcada e quantos blocos indicam overrun, truncamento e erro de hardware. Um bloco pode entrar em mais de uma contagem. Os totais abrangem os blocos cuja estrutura e payload passaram pela validação até a primeira falha de leitura. O flag de truncamento registra uma condição declarada no bloco. O erro de fim de arquivo incompleto é detectado durante a leitura. Descontinuidades de sequência aparecem em uma contagem própria. O verificador retorna 1 mesmo se todos os payloads tiverem CRC correto e a única falha for um flag de aquisição.

Para examinar uma gravação existente, inclusive após uma desconexão, execute `librescope_acqd --verify-file sessao.lsrec`. O comando abre o arquivo somente para leitura, valida um bloco por vez e informa quantos blocos passaram pela verificação. Erros de estrutura, CRC ou sequência resultam em código de saída 1. Se houver somente um cabeçalho válido, a CLI informa que o arquivo contém zero blocos de amostras e retorna 1. O cabeçalho sozinho pode resultar tanto de uma sessão sem disparo quanto da remoção de todos os blocos. Para exigir a contagem do log da aquisição, use `librescope_acqd --verify-file sessao.lsrec --expect-blocks N`. Uma divergência retorna 1 e informa as duas contagens. No ensaio com o Scan físico de 120 s, o arquivo original passou com os 4.171 blocos registrados no log. Uma cópia sem o último bloco inteiro passou na verificação estrutural com 4.170 blocos e retornou erro ao exigir 4.171. A contagem do log cobre os blocos gravados; perdas anteriores à escrita devem ser consultadas nos diagnósticos de aquisição. No ensaio Scan interrompido após 122 blocos, os 122 blocos presentes passaram e o SHA-256 permaneceu igual após a leitura.

Após um erro estrutural, de leitura ou de CRC em um bloco, `verify_remaining()` informa a primeira falha observada nessa abertura do arquivo. Isso vale também quando a leitura de amostras detectou o erro, e quando a aplicação moveu o leitor para outro objeto C++. Repetir a verificação preserva a contagem de blocos até a falha. Uma nova abertura inicia uma validação independente. A recuperação do prefixo válido de um arquivo interrompido continua disponível em `read_all_batches()`, com a indicação de truncamento em `is_truncated()`.

## Custo da verificação por streaming

O verificador lê no máximo 64 KiB de payload por vez e acumula o CRC até o fim do bloco. Na VM Windows x64, três execuções de `--verify-file` sobre um bloco sintético de 48 MiB tiveram mediana de 53,23 MiB de pico de memória residente antes da alteração e 5,40 MiB depois (PeakWorkingSetSize do processo). Os tempos medianos de execução foram 125 e 116 ms. O ensaio compara o mesmo arquivo local e inclui a inicialização do processo. Cortar o último byte produziu erro de bloco incompleto; alterar esse byte mantendo o comprimento produziu erro de CRC. O leitor também confirmou as contagens esperadas de duas gravações USB anteriores, 96 blocos Roll e 108 Scan. Arquivo e script de medição em `.work/stream-crc-20261123-084402/`.

O leitor verifica CRC e domínio de 12 bits diretamente no buffer reutilizado do payload. Apenas a reprodução que solicita um lote cria os vetores por canal. O verificador e o replay aplicam os mesmos testes às palavras ADC brutas e às palavras finais de uma varredura parcial em arquivos de volts.

### Agrupamento de escritas no Windows

Em 23/11/2026, o disco virtual informou setores lógicos e físicos de 512 bytes e o NTFS informou unidades de alocação de 4.096 bytes. Um microbenchmark MinGW repetiu os blocos de dois arquivos físicos até escrever aproximadamente 16 MiB por execução. Reproduziu o padrão do gravador com flush inicial do cabeçalho de arquivo, duas chamadas a `ofstream::write` por bloco (cabeçalho e payload) e fechamento final. Variou apenas o buffer solicitado à libstdc++ com `pubsetbuf` antes de abrir. A tabela mostra as medianas de cinco execuções por condição em ordem intercalada. A releitura confirmou o SHA-256 esperado em todas.

| Buffer | Operações de escrita do processo, Scan | Tempo Scan | Operações, Triggered | Tempo Triggered |
| --- | ---: | ---: | ---: | ---: |
| Padrão | 7.268 | 42,57 ms | 4.177 | 25,49 ms |
| 4 KiB | 7.268 | 45,09 ms | 4.177 | 26,47 ms |
| 64 KiB | 510 | 11,59 ms | 465 | 8,22 ms |
| 256 KiB | 128 | 9,76 ms | 128 | 5,82 ms |

`GetProcessIoCounters` conta operações do processo. O tempo inclui abertura e fechamento com cache do Windows. O teste isola o envio dos bytes ao arquivo e dispensa padding entre blocos. Na aquisição real, o intervalo entre blocos também determina quanto tempo os dados podem permanecer no buffer e quanto demora a detecção de um erro de escrita. A escolha do padrão depende de um ensaio do daemon que meça esses atrasos junto com o custo de CPU. Fonte, entradas referenciadas e resultados em `.work/write-buffer-20261123-085554/`.

No Windows x64 com MinGW Release, comparamos o executável de `42f16b4` e o leitor com essa alteração, usando os mesmos arquivos locais e a contagem esperada de blocos. Cada binário fez uma leitura de aquecimento e cinco medições por arquivo, alternando a ordem. Os números são medianas do tempo de processo observado pelo chamador e do pico de conjunto de trabalho registrado pelo Windows.

| Captura sintética em volts | Tempo anterior | Tempo atual | Pico anterior | Pico atual |
| --- | ---: | ---: | ---: | ---: |
| 244.041.260 bytes, 3.811 blocos | 509 ms | 490 ms | 5,52 MiB | 5,41 MiB |
| Um bloco com payload de 40 MiB | 105 ms | 98 ms | 85,22 MiB | 45,24 MiB |

O ganho de memória depende do maior bloco do arquivo. O ensaio mede leitura com cache aquecido na VM e inclui a inicialização do processo. Script e executável de referência em `.work/verify-study-20261123-012202/`.

## Benchmark do gravador

`recording_cpu_seconds` soma o tempo de CPU de todas as threads do processo entre o início da aquisição e o fim do fechamento do gravador. Inclui o simulador, a fila e o escritor, além da drenagem. A releitura de verificação ocorre depois da medição. Após validar a contagem de blocos e os CRCs, o benchmark publica `recording_cpu_us_per_block`, a mesma diferença dividida pelo número de blocos verificados e convertida em microssegundos. `cpu_seconds` inclui também a inicialização do processo. No Windows, a granularidade dos contadores de CPU pode afetar bastante as execuções curtas.

No Windows, `process_write_operations` e `process_write_bytes` medem a variação dos contadores do processo entre a abertura e o fechamento do arquivo, antes de imprimir o relatório ou verificar os CRCs. Em 5,014 s na VM, o simulador produziu 158 blocos e o Windows contou 159 escritas e 10.117.752 bytes, exatamente o tamanho final do arquivo. Os 158 blocos passaram na verificação, com zero gaps, overruns e descartes. Esses contadores medem operações lógicas do processo. A divisão em requisições no disco físico depende do cache, do sistema de arquivos e do armazenamento do host.

`cmake --build build --target benchmark_recording` compila o teste de carga. Para executá-lo, passe a duração em segundos e um caminho de saída novo, por exemplo `benchmark_recording 120 sessao.lsrec`. Por padrão, o benchmark usa quatro canais sintéticos com 200 kSa/s configurados por canal e blocos Triggered de 4.000 amostras por canal. Passe o número de canais (1–8) e o modo (triggered, roll ou scan) após o arquivo. Por exemplo, `benchmark_recording 120 sessao.lsrec 8 roll` usa oito canais em Roll. O relatório informa separadamente a taxa configurada e a taxa entregue por canal. Ao terminar ele relê o arquivo inteiro e confere os CRCs e a contagem de blocos.

O executável mede o tempo desde a entrada do callback de aquisição até o retorno da escrita de cada bloco, incluindo espera na fila e cópia dos dados. Os percentis P95 e P99 usam os valores observados por bloco. A escrita passa pelos buffers do sistema operacional. CPU, pico de memória residente e throughput são medidos antes da verificação final. O throughput inclui a drenagem e o fechamento da gravação.

Na VM Windows x86-64 (MinGW-w64 GCC 13.1, otimização `-O2`), uma execução sintética de 120,043 s produziu 3.811 blocos e 60.976.000 amostras em 244.041.260 bytes. A releitura validou os 3.811 blocos. A taxa observada foi 1,939 MiB/s, com zero gaps, overruns e descartes. O P95 foi 0,343 ms e o P99 foi 0,440 ms. O processo usou 1,641 s de CPU e chegou a 5.033.984 bytes residentes. A cadência observada inclui o temporizador e o escalonamento do simulador nesta VM. As medidas se aplicam ao backend sintético com a carga descrita.
### Visibilidade dos blocos em Scan lento no Windows

Um segundo ensaio reproduziu uma gravação Scan física de 144 blocos, usando os intervalos entre os timestamps do arquivo. O produtor abriu um novo arquivo, enviou o cabeçalho inicial e escreveu cada bloco em duas partes. Outro processo consultou o tamanho do arquivo a cada 5 ms e registrou o instante em que o fim de cada bloco ficou visível. Cada política foi repetida três vezes, em ordem variada. Os arquivos finais coincidiram byte a byte com a entrada. Em execuções separadas, um leitor de pipe nomeado fechou a conexão 500 ms após ler o cabeçalho, e o produtor mediu quando o fluxo C++ indicou falha.

| Buffer e política | Operações de escrita | P95 até o bloco ficar visível | Falha detectada após fechar o pipe |
| --- | ---: | ---: | ---: |
| Padrão, flush ao fechar | 8 | 1.362 ms | 271 ms |
| 64 KiB, flush ao fechar | 2 | 4.013 ms | 3.687 ms |
| 64 KiB, flush após 250 ms | 17 | 252 ms | 21 ms |
| 64 KiB, flush após 1.000 ms | 6 | 957 ms | 521 ms |

Os valores são medianas por condição. O teste verificou o prazo após cada bloco recebido. Com o fluxo parado, essa estratégia pode adiar a publicação do último bloco até o fechamento. O atraso de erro também depende do instante da desconexão dentro do intervalo de flush. A consulta do tamanho mede a visibilidade no Windows, sem medir persistência após falta de energia. O candidato para ensaio no daemon é 64 KiB com flush por prazo, incluindo o caso de um disparo que deixa de chegar. Fontes e resultados em `.work/paced-buffer-20261123-085730/`.

O gravador solicita um buffer de 64 KiB com `setvbuf`. Na VM medida, essa capacidade corresponde a 128 setores lógicos ou 16 unidades de alocação NTFS. O formato LSREC preserva o tamanho de cada bloco sem padding. O daemon solicita flush 250 ms após o primeiro bloco pendente, inclusive quando o buffer está parcialmente cheio. A thread do gravador usa o mesmo prazo se outros blocos chegarem. Ela também acorda no prazo se a aquisição parar de entregar blocos. Depois do flush volta a aguardar dados ou encerramento. Um erro de flush chega ao serviço pelo estado de erro da fila. O cabeçalho inicial continua visível antes de armar o instrumento.

Em três aquisições físicas Scan de seis segundos na VM Windows, o serviço gravou 144, 153 e 154 blocos em oito canais. A releitura independente confirmou a contagem, a sequência e os CRCs de cada arquivo. Um processo que consultava o tamanho a cada 10 ms mediu P95 de 269, 266 e 266 ms entre o timestamp do bloco e a observação de seu último byte. Os máximos foram 284, 273 e 274 ms. A CPU do daemon durante a sessão completa foi 7,10%, 0,73% e 0,98% de um núcleo. A dispersão e a ausência de um controle intercalado impedem atribuir uma variação de CPU ao novo buffer. Dados e observador em `.work/flush-live-20261123-090043/`.

### Interruption at end of acquisition

A V2 writer can append the eight bytes `4c 53 47 41 50 30 31 00` after the final sample block when USB acquisition ends during an interruption. This marker consumes no sample sequence or timestamp. Its position identifies the first missing sequence after the last verified block. The number of missing samples and the duration remain unknown. Readers recognize the exact bytes only at a block boundary and at EOF. An older reader reports extra data after the valid prefix. Strict verification reports a sequence gap. Recovering replay emits a single region with no resumed sequence.

### Replay memory with an exaggerated length

Before growing its sample buffer beyond 64 KiB, the reader checks how much data remains in the open file. A declared payload that extends past EOF triggers the usual search for the next independently valid block. Replaying blocks that fit the current buffer requires no additional seeks.

A 12,212-byte simulated V2 recording contained four blocks. The second header was edited to declare a structurally plausible 50 MiB payload. Across three Windows runs per build, peak process working set fell from 53.7 MiB to 3.7–3.9 MiB. Both builds recovered sequences 0, 2 and 3 and reported one gap. The regression test also checks all 20,000 float samples of a valid block following the damaged header. Local benchmark inputs and executables are in `.work/replay-length-20261123-115509/`.

During recovering replay, blocks marked with an overrun, truncation or hardware error are verified in 64 KiB chunks. A Windows benchmark used four single-channel float blocks, with the two middle blocks carrying 4 MiB each and marked as failed. Across three runs per build, the process peak working set decreased from 11.58 MiB to 3.68–3.88 MiB. All runs identified one missing region, retained sequence 0 and resumed at sequence 3. The fixture and binaries are in `.work/replay-flagged-blocks/`.

### Comparing waveforms across a gap

In the Qt Quick LSREC viewer, step to a gap with Single. **Antes da lacuna** shows the last valid waveform and its measurements. **Após a lacuna** returns to the resumed block. At a terminal gap the return control reads **Fim da captura** and the trace area is empty. Single from the preceding block also returns to the far side of the gap. The viewer retains one extra block while inspecting this boundary and releases it on the next read or file change.

Windows integration tests compare channel samples and RMS across an interior gap and verify the terminal display. Compact-layout Qt Quick tests send touch events to the boundary control in both directions with Direct3D 11 and software rendering.

### Host time of queued blocks

The daemon stamps a new block with Unix wall time when it accepts it into the recording queue. Disk scheduling and flush latency therefore do not move the block timestamps reported by gap inspection. These times describe delivery on the host. ADC sample spacing still comes from the per-channel rate. Wall-clock adjustments can affect comparisons between blocks.

Older daemon recordings stamped blocks during disk writing. Both use the existing nanosecond field. A reader preserves its exact integer value, including on resubmission or prefix recording. A direct writer without a supplied host timestamp uses the wall clock at write time. An automated test holds the disk worker for 30 ms after submission and checks that the recorded timestamp lies within the submission interval.

LSREC stores the nominal rate and the host block stamp separately. New writers use bits 4–6 of the CRC-protected block flags in versions 3–5 for clock provenance. Values 1–4 mean hardware clock, host monotonic, inferred, and unknown, respectively. Code zero identifies missing provenance and is interpreted as inferred for older files. The low four loss and error bits keep their original meaning, and the block layout is unchanged.

A timestamp offset derived from the rate is an estimate relative to the host stamp. A single replay block carries its original sample clock classification when present, and a multi-block read does not assert a uniform clock. Constant flags are represented as one attribute run in the replay index.

For a selection containing blocks with explicitly unknown sample timing, use CSV with `--time-ref sample` to export all values. With `--time-ref absolute`, the host stamp is available at the first sample of each such block. Other timestamps in that block are left blank. Relative CSV, legacy TSV and AMR exports require known sample timing.

Absolute CSV preserves the recorded host-time estimates, including backward steps. Each step appears as a `# HostTimeRegressionAtSampleIndex` comment before the affected row. The index identifies the sample in the capture, including when exporting a selection. The `Gap` column identifies recorded discontinuities separately. In USB Roll and Scan, timestamp estimates from successive blocks can overlap while their sample sequences remain consecutive. Use `--time-ref sample` for a monotonic axis in acquisition order.

Replay by block or overview remains available when a session contains unknown sample timing. The session's elapsed-time seek and duration are unavailable because the unknown interval also affects elapsed times after it. The GUI exports these captures with a `SampleIndex` column.

The LSREC play control advances the displayed block on a 100 ms UI timer when reading keeps up. This playback cadence is independent of the rate and timestamps in the file.

Em uma execução de 20,036 s com o código de `82ee0ae`, MinGW-w64 GCC 16.2 em Release, o benchmark sintético verificou 639 blocos e gravou 1,948 MiB/s. O P99 do callback ao retorno da escrita foi 0,322 ms, o P99 de submissão foi 22,6 µs e a fila atingiu 1/8. O processo usou 0,531 s de CPU e teve pico residente de 4.980.736 bytes. A telemetria reportou zero lacunas, overruns e descartes. A carga de floats sintéticos é distinta da captura física em ADC bruto. A execução mostra a capacidade do gravador na VM frente aos cerca de 0,144 MiB/s entregues pela aquisição física Triggered perfilada separadamente. Arquivo local em `.work/standalone-service/recording-a6cf44ff725547768d56566aae1121c3.lsrec`.

Uma sonda Windows em `bac1fa3` injetou uma falha no `fwrite` do primeiro payload e manteve o indicador de erro do stream ativo. A chamada original, uma nova tentativa de escrever o bloco e o fechamento retornaram `IoError`. A tentativa seguinte fez zero chamadas adicionais a `fwrite`, e nenhum bloco entrou na telemetria de sucesso. A releitura identificou o payload incompleto entre os offsets 64 e 100. Fonte e arquivo resultante em `.work/writer-sticky-a84022aca46b42a0964e319e7196c21f/`.


O índice e a leitura aleatória usam o mesmo decodificador da leitura sequencial. O índice rejeita erro estrutural, CRC ou trailer inválido e preserva o prefixo validado que termina no marcador USB `LSGAP01`. Nesse caso, o CSV registra a fronteira lógica em `TerminalGapAtSampleIndex`. Quando existe trailer de conclusão, o índice também compara as contagens de blocos e amostras e rejeita conteúdo depois do trailer. A ausência de trailer, por si só, é compatível com arquivos legados e gravações interrompidas. O CRC de bloco v1/v2 continua cobrindo apenas o payload.


A recuperação grava em uma área temporária irmã do destino. Ela publica o resultado após fechar a gravação e quando há blocos recuperados. A publicação exige um caminho novo, inclusive se outro processo criar o destino durante a recuperação. Falhas de leitura e escrita e recuperações sem blocos deixam o destino final ausente. O Windows usa movimentação sem substituição e as plataformas POSIX usam link físico no sistema de arquivos do destino.

Se o processo for encerrado à força durante a gravação, a área temporária pode permanecer ao lado do destino. Arquivos nessa área pertencem à tentativa interrompida. Uma nova recuperação usa outra área temporária e pode publicar no destino original se o caminho ainda estiver livre.

Quando a fila de gravação recusa os últimos blocos e não recebe um bloco posterior aceito, o gravador tenta persistir o mesmo marcador terminal de lacuna usado para perdas de aquisição. A CLI distingue perda terminal da fila no diagnóstico e informa os totais de blocos recusados e abandonados. O marcador indica a ausência de dados no fim do arquivo; ele não codifica a origem da perda. Se o próprio destino falhar, a sessão também reporta erro de escrita.

As novas gravações da CLI e do daemon incluem trailer verificável por padrão quando a sessão fecha com dados e sem falha. A CLI aceita `--no-trailer` quando é necessário produzir um fluxo sem trailer. Falhas de aquisição ou da fila deixam a captura sem trailer de conclusão, e uma lacuna terminal continua a usar o marcador de perda.

Para comparar a política de fechamento, acrescente "--sync-on-close" após o modo. O benchmark informa o tempo de drenagem da fila e o tempo de fechamento separadamente. As duas variantes gravam e verificam o trailer de conclusão.

Na gravação com rotação em Linux, `--sync-on-close` sincroniza o segmento fechado e os dados do manifesto temporário, publica o manifesto e sincroniza o diretório de destino. Se a sincronização do diretório falhar, a operação retorna erro de E/S. O manifesto pode já estar visível nesse caso.

Ao gravar um único LSREC em Linux com `--sync-on-close`, o daemon sincroniza o arquivo e depois o diretório que contém sua entrada. Uma falha na segunda sincronização retorna erro de E/S mesmo que o LSREC ainda possa ser lido.

Em um build Linux sem sanitizers, defina `LIBRESCOPE_STRACE` com o caminho do strace antes de rodar `TestRecordingIoFailure` para testar a injeção de erro no fsync do diretório. O teste cobre gravação simples e com rotação.
## LSREC v6 e curvas multiponto

O gravador seleciona `LSREC06\0` para Raw16 com uma curva multiponto ativa. O cabeçalho fixo de 64 bytes e os 196 bytes da transformação afim são seguidos pelo bloco de curvas. Esse bloco contém oito registros de 76 bytes, em ordem de canal físico. Cada registro contém nove pares `(delta_adc, volts)` em Float32 e uma contagem UInt32 de pontos em uso. Todos os campos usam little-endian. Uma contagem zero significa escala afim para o canal. Após os registros vem um CRC32 UInt32 sobre os 608 bytes. A extensão de identidade da sessão, quando presente, vem depois do CRC32.

O leitor aplica a curva à amostra centrada no zero registrado, e depois aplica ponta, offset físico e inversão. Replay, prévia indexada e exportação usam a mesma transformação dos dados ao vivo. Capturas afins continuam nos formatos anteriores. Cada segmento v6 contém todos os coeficientes necessários para leitura autônoma.
