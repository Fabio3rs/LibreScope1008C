# Estudo de desempenho do LibreScope1008C

## Revisão de referência e ambiente

O estudo parte do checkout `6510aeb7`, cuja árvore Git
`d99b47d214185b6ba2ccb339831e69916f426b35` é idêntica à do
`main` assinado `e4f79bac`. O checkout estava limpo.
A revisão final de código é `eb63f4a7` no `dev`. A rodada completa
da suíte foi feita em `67ff4265` antes dos ajustes de diagnósticos e das
mudanças de instrumentação no benchmark.

| Ambiente | Configuração observada |
|---|---|
| Windows nativo da VM | Windows 10 Pro 22H2, build 19045, QEMU Q35/ICH9, 12 processadores lógicos expostos, AMD Ryzen 9 5900X apresentado à VM, 32 GiB, disco virtual QEMU SATA de 380 GiB |
| Toolchain Windows | MinGW GCC 13.1.0 x86-64, Qt 6.7.0, CMake 4.4.4 e Ninja 1.13.2 usados. GCC 16.2.0 x86-64 disponível. LLVM e clang-tidy 23.1.3 disponíveis em x64, com um Clang i686 também no PATH |
| WSL2 | Ubuntu 24.04.3 x86-64, kernel 6.18.58.1, 12 processadores lógicos, 15 GiB visíveis, disco virtual Linux com 910 GiB livres na configuração inicial |
| Toolchain WSL2 | GCC 14.2.0, Clang 18.1.3, CMake 3.28.3, Ninja 1.11.1, Qt 6.4.2, libusb 1.0.27, Zstd 1.5.5 e LZ4 1.9.4 |
| WSL1 | Distribuições `librescope-dev` e `llvmup-test` instaladas. Em `librescope-dev`, o kernel é 4.4.0-19041-Microsoft e `perf` não está no PATH |
| Hantek | VID:PID `0783:5725` enumerado no Windows, compartilhado pelo USB/IP. O `usbipd` registrou um filtro USBPcap presente |

O Pi 4 ARM64 é a plataforma prioritária. As latências e vazões da VM e do
WSL2 caracterizam somente esses ambientes. A
[segunda rodada física no Pi 4](../goal/raspberry-pi4-production-validation-round2.md)
registra o teste anterior de uma hora, o dispositivo de armazenamento, a
tela de 1024×600 e as condições simultâneas de carga.

## Procedimento

No WSL2, coloque o diretório de build no sistema de arquivos Linux. Use
`RelWithDebInfo` e frame pointers para o perfil. Compile e rode a suíte
antes da coleta. Execute os benchmarks com a compilação encerrada.

```bash
cmake -S . -B ~/ls-perf-6510 -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_CXX_FLAGS=-fno-omit-frame-pointer \
  -DLIBRESCOPE_BUILD_BENCHMARKS=ON -DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON \
  -DLIBRESCOPE_TEST_PYTHON_TOOLS=ON
cmake --build ~/ls-perf-6510 -j 6
xvfb-run -a ctest --test-dir ~/ls-perf-6510 -j 4 --output-on-failure
```

O wrapper `/usr/bin/perf` do Ubuntu pede uma versão com a identificação
do kernel WSL. O binário em `/usr/lib/linux-tools/6.8.0-151-generic/perf`
executou `stat -e cpu-clock -- true`. A cobertura de amostras, pilhas e
eventos de cada captura deve ser registrada antes de interpretar o perfil.
O kernel expôs trocas de contexto e page faults no teste `perf stat`.
Os eventos de PMU `cycles` e `instructions` retornaram `not supported`.

Para cada comparação de código, mantenha o volume de trabalho e as opções de
sincronização fixos. Faça uma execução de aquecimento e cinco ou mais repetições
quando viável. Alterne a ordem das versões quando houver risco de influência do
cache ou da temperatura. Registre a população de cada percentil e mantenha as
capturas, símbolos e logs em diretórios locais ignorados pelo Git.

## Evidência USB histórica no Windows

O MCP etl2md abriu os ETLs com os índices verificados. As capturas abaixo
servem de contexto para o baseline atual. Os ETLs USB observam a espera entre
despacho e conclusão no UCX, com cobertura de CPU e escalonamento ausente.

| Cenário | Janela ETL | Operações pareadas | P99 | Revisão da captura |
|---|---:|---:|---:|---|
| Preview físico | 8,046 s | 3.568 | 355,6 µs | `948611c39ff3d1cf` |
| Preview com gravação física | 8,270 s | 3.543 | 409,1 µs | `d968d614aed37c93` |

Comparação com `compare`, métrica `usb.transfer.ns`, P99 de cada janela.
Houve zero eventos e buffers perdidos em ambos os ETLs. O primeiro teve
zero despachos sem par e o segundo teve um. A diferença observada vem de uma
janela por cenário e não estima o efeito causal da gravação. Evidências
`E1834/E1835` e `E4488/E4489`, respectivamente. Os 23.834 bytes
transferidos no primeiro ETL incluem tráfego do protocolo.

Na captura histórica `375296a092873395`, `usb.io` ordenado por duração
localizou uma leitura inicial de 213,0695 ms, com 64 bytes solicitados
e 1 recebido (`E36/E37`). O próximo máximo foi 9,8089 ms. A evidência
do caso anterior associa a espera à aplicação das faixas por meio de
marcadores ao redor de `read_bulk`. Preserve a sequência USB e frequências de
consulta até uma nova medição identificar uma alteração verificável.
[Estudo do caso no etl2md](https://github.com/Fabio3rs/etl2md-mcp/blob/main/docs/case-studies/hantek-usb-latency.md)

O diagnóstico passivo desta rodada enumerou a interface WinUSB. O teste
de protocolo retornou `LIBUSB_ERROR_ACCESS` na abertura. Os ensaios
atuais usam o simulador, replay e capturas históricas para caracterizar
os caminhos. A nova coleta WPR falhou com `0xc5585011` ao tentar
habilitar o perfil de CPU no contexto desta sessão.

No ETL de sistema histórico `7a55fa85bd1caa61`, o PID 11680 foi
identificado como `librescope_acqd.exe`. O `diagnose` calculou um P99 de
281,2 µs entre 3.188 pares de espera por CPU. O ranking por endereço
selecionou 1.849 amostras, com as pilhas indisponíveis após exceder o
orçamento de StackWalk. O arquivo de contadores do mesmo ensaio registrou
0,1875 s de CPU em 25,83 s de parede, com pico residente observado de
11,63 MiB e pico de memória privada de 5,75 MiB.

| ETL histórico, PID 11680 | Operações pareadas | Bytes transferidos | P50 | P95 | P99 | Máximo |
|---|---:|---:|---:|---:|---:|---:|
| Escrita lógica no LSREC | 101 | 63.188 | 36,5 µs | 128,4 µs | 247,1 µs | 726,1 µs |
| Escrita lógica em stdout | 149 | 144.777 | 658,8 µs | 2.101,3 µs | 3.367,3 µs | 3.589,4 µs |
| Escrita no disco, todos os caminhos atribuídos ao PID | 112 | 835.584 | 469,3 µs | 699,1 µs | 1.005,4 µs | 1.610,4 µs |

A vista `file.io` agrupa por caminho e a `disk.io` por dispositivo.
O total de escrita de disco inclui operações sem atribuição ao caminho
do LSREC. A seleção por PID teve 37 identidades não resolvidas em File I/O
e 285 em Disk I/O. Evidências `E1679945` para LSREC, `E1701701` para stdout
e `E716886` para disco. O trace não reteve pares de sincronização de
arquivo para o PID. Os tempos de escrita não provam persistência.

## Linha de base funcional

O build WSL2 com Qt Quick, Widgets, headless e compressão experimental levou
4 min 24 s em tempo de parede com seis jobs. A suíte registrou 501 testes.
Passaram 494, foram ignorados três por ausência de locale ou de fixtures AMR
opcionais e falharam quatro da compressão Arch E v2. Os leitores experimentais
usavam o tamanho da estrutura em memória para determinar o layout afim de
LSREC04/05. A estrutura ganhou 608 bytes com os dados multiponto, mas a
extensão afim em disco continuou com 196 bytes.

O commit `abeac828` usa o tamanho serializado e valida tamanho, versão,
assinatura, CRC da extensão e identidade. Os leitores experimentais de
janelas conservam a curva multiponto. Após a mudança, os 23 testes de
compressão passaram. A regressão gera quatro layouts com o escritor do
produto, LSREC04 afim, LSREC05 afim rotacionado e LSREC06 multiponto com
e sem identidade. Confere CRCs, amostras, tensão convertida e identidade.
A reconstrução no Arch E original e no v2 é comparada byte a byte.
O arquivo de gravação padrão mantém o formato desta revisão.

O mesmo commit restaura o encaminhamento de `--benchmark-frames` e
`--benchmark-replay` no executável de testes Qt Quick. Antes da mudança,
`--benchmark-frames --gtest_filter=Unused` era consumido pelo Google Test e
executava zero testes.

Dois arquivos adicionais foram produzidos pelo escritor de `a55bc233`,
anterior à calibração multiponto. O LSREC04 afim e o LSREC05 afim com identidade
contêm 128 blocos e máscara 0x81, com transformações diferentes no CH1 e CH8.
O leitor atual aprovou estrutura, sequência e CRCs em `--verify-file`.
A exportação seletiva para CSV e o ensaio experimental `--suite single
--arch E` terminaram com sucesso para ambos.

| Build e suíte | Aprovados | Falhas | Pulados | Parede do CTest |
|---|---:|---:|---:|---:|
| WSL2, referência com codecs e Qt | 494 | 4 | 3 | 41,57 s |
| WSL2, Qt Quick, Widgets, headless e codecs, antes do ajuste de replay | 499 | 0 | 3 | 39,73 s |
| Windows x86-64, MinGW 13.1, Qt 6.7 e codecs, antes do ajuste de replay | 495 | 0 | 2 | 47,50 s |
| WSL2, compressão e integração Qt Quick após refinamento dos benchmarks | 27 | 0 | 0 | 11,06 s |
| Windows, compressão e integração Qt Quick após a correção de leitura da extensão | 27 | 0 | 0 | 12,29 s |
| WSL2 em `67ff4265`, matriz completa | 500 | 0 | 3 | 40,70 s |
| Windows em `67ff4265`, matriz completa | 496 | 0 | 2 | 50,06 s |
| WSL2 em `67ff4265`, headless ASan/UBSan, compressão e subconjunto focado | 175 | 0 | 0 | 10,52 s |
| WSL2 após revisão de diagnósticos, replay, compressão e Qt Quick | 48 | 0 | 0 | 11,54 s |
| Windows após revisão de diagnósticos, replay, compressão e Qt Quick | 48 | 0 | 0 | 14,32 s |
| WSL2 em `eb63f4a7`, compressão | 23 | 0 | 0 | 0,84 s |
| Windows em `eb63f4a7`, compressão | 23 | 0 | 0 | 1,19 s |

A matriz Linux inclui o teste da instalação headless e os testes das
ferramentas Python. Os dois pulos em ambos os sistemas são as fixtures
opcionais de ignição e injetor, ausentes no caminho configurado. O WSL2
também pulou o locale com vírgula decimal.
Os sanitizers rodaram em Debug separado, com detecção de leaks e executáveis
sem PIE na bancada WSL2. O filtro cobriu replay, USB por fixtures, calibração,
gravação, rotação, integridade, DSP, compressão e exportação.

## Pipeline e RPC no WSL2

Usamos um aquecimento e cinco execuções por configuração no filesystem Linux.
A tabela mostra a mediana entre as cinco execuções do percentil interno de
cada uma. O primeiro passo do replay inicia com o cache interno vazio. A
segunda passagem repete o padrão de seeks. O cache de páginas continuou ativo.

Execute os comandos abaixo no diretório do build.

```bash
./benchmark_pipeline --channels 8 --raw16 --sync-on-close --json pipeline-raw.json
./benchmark_pipeline --channels 8 --no-replay-cache --json pipeline-sem-cache.json
./benchmark_pipeline --channels 8 --replay-cache-mib 32 --json pipeline-cache32.json
./librescope_ipc_bench ./librescope_acqd --channels 8 --seconds 4
./librescope_ipc_bench ./librescope_acqd --channels 8 --seconds 4 --push
```

| Operação | População por execução | P50 | P95 | P99 | Máximo típico |
|---|---:|---:|---:|---:|---:|
| Escrita de bloco Raw16, 8 × 500 amostras | 1.000 | 13,3 µs | 57,8 µs | 104,6 µs | 272,9 µs |
| Fechamento Raw16 com sync | 1 | 34,10 ms | | | |
| Abertura e índice Raw16 | 1 | 16,54 ms | | | |
| Busca Float32 sem cache, passagem repetida | 500 | 50,35 µs | 114,1 µs | 134,9 µs | 225,4 µs |
| Busca Float32 com 32 MiB de orçamento, passagem repetida | 500 | 23,50 µs | 40,3 µs | 98,6 µs | 212,0 µs |
| FFT Hann, 16.384 pontos | 50 | 529,3 µs | 686,2 µs | 1.011,8 µs | 1.011,8 µs |
| MATH A − B, 50 mil amostras | 100 | 69,4 µs | 138,7 µs | 189,9 µs | 200,8 µs |
| X–Y com deskew, 50 mil pontos | 100 | 450,15 µs | 546,9 µs | 624,3 µs | 673,3 µs |
| Envelope min/max CPU, 8 × 100 mil em 1.920 colunas | 100 | 263,65 µs | 336,9 µs | 398,0 µs | 413,7 µs |
| Ingestão e evicção de histórico de 32 MiB | 3.000 | 7,9 µs | 15,5 µs | 55,9 µs | 155,6 µs |

A execução completa Raw16 durou 1,7985 s, usou 1,4663 s de CPU e apresentou
pico de RSS de 39,06 MiB, medianas entre cinco execuções. As medições de
escrita por bloco são de escrita lógica. O fechamento sincronizado tem sua
própria linha. A vazão aparente de 425,1 MiB/s durante as chamadas de escrita
é influenciada pelo cache. A amostra Float32 com cache contabilizou 2.026
acertos e 972 misses, com 16,30 MiB retidos. Sem cache, houve 2.998 misses.

| RPC simulado, 8 canais | Quadros novos/s | MiB/s | CPU daemon / cliente | Pico de RSS daemon / cliente | P99 do status |
|---|---:|---:|---:|---:|---:|
| Poll a cada 50 ms | 9,0 | 1,396 | 3,8% / 2,0% | 28,3 / 19,2 MiB | 0,979 ms |
| Subscription, teto 20 Hz | 9,4 | 1,457 | 4,0% / 1,2% | 28,3 / 19,2 MiB | 0,986 ms |

Cada modo de RPC teve cinco janelas úteis de quatro segundos depois de um
aquecimento e ordem alternada. CPU é porcentagem de um núcleo em tempo de
parede. O polling tem P50/P95/P99 de ida e volta de 0,707/0,943/1,127 ms,
com 80 chamadas por execução. Durante a medição de status há um segundo
cliente com intervalo de 100 ms. A instrumentação distingue ausência
de timestamp (`n=0 unavailable`) e mede a cadência de chegada dos pushes
à parte. O simulador não fornece o timestamp de chegada do dispositivo USB.

Com o mesmo simulador e cinco execuções de três segundos, a matriz seguinte
varia a configuração do cliente e do histórico. O pedido de 16.384 pontos é
o caminho RPC usado para análise e mede a entrega dos dados. Os cálculos da
FFT são medidos pelo benchmark DSP e pela execução GUI.

| Perfil de RPC | Quadros novos/s | MiB/s | CPU daemon / cliente | Pico RSS do daemon | P99 entre pushes |
|---|---:|---:|---:|---:|---:|
| Preview somente, 8 canais | 9,6 | 0,307 | 3,9% / 1,3% | 28,1 MiB | 148,28 ms |
| Análise, 1 canal | 9,3 | 0,188 | 2,3% / 1,3% | 14,6 MiB | 120,36 ms |
| Análise, 8 canais, pedido de 16.384 pontos | 9,3 | 1,438 | 4,3% / 1,3% | 28,3 MiB | 120,19 ms |
| Análise e gravação, 8 canais | 9,3 | 1,439 | 6,3% / 1,3% | 28,8 MiB | 120,97 ms |
| Análise, 8 canais, histórico desligado | 9,5 | 1,466 | 3,0% / 1,6% | 12,3 MiB | 120,24 ms |
| Análise, 8 canais, histórico de 4 MiB | 9,5 | 1,470 | 3,6% / 1,3% | 16,3 MiB | 120,14 ms |
| Polling lento, intervalo de 250 ms | 4,0 | 0,617 | 3,3% / 0,7% | 28,3 MiB | N/A |

Para repetir, use `librescope_ipc_bench ./librescope_acqd --seconds 3`
com `--channels 1|8`, `--push`, `--no-analysis`, `--record`,
`--fft-points 16384`, `--history-mib 0|4` ou `--interval-ms 250`.
O teste automatizado de churn exercitou 40 rodadas de 12 clientes, incluindo
mudança de subscription e desconexão sem unsubscribe.
O polling lento mede a cadência do consumidor. O comportamento de um
assinante que deixa o pipe saturar precisa de um ensaio próprio.

## Gravação e durabilidade

```bash
./benchmark_recording 2 gravacao-f32.lsrec 8 triggered --sync-on-close
./librescope_acqd --device sim --channels 8 --duration 3 --rotate-seconds 1 \
  --sync-on-close --output sessao.lsrec --verify
python3 /caminho/LibreScope1008C/tools/audit_soak_manifest.py --min-span-seconds 0 \
  ./librescope_acqd sessao.lsrec.manifest.json
```

Nas cinco execuções Float32 em WSL2, o benchmark gravou e verificou 101
blocos por execução, sem lacunas ou recusas. As medianas entre execuções
foram 5,99 MiB/s de vazão ponta a ponta do simulador, 0,120 s de CPU e
10,96 MiB de pico de RSS. O fechamento sincronizado levou 42,66 ms. O
intervalo do callback até a escrita teve P50/P95/P99 de 0,429/0,793/0,889 ms.
O maior flush de fila típico foi 0,362 ms. Nas cinco execuções rotacionadas,
cada manifesto final descreveu três segmentos e 151 blocos, sem lacunas,
com CRCs e identidade conferidos. A política de sync permanece a mesma.

Para isolar formato e rotação, o mesmo escritor recebeu 1.000 blocos de
oito canais com 500 valores idênticos por canal em cada configuração.
As quatro configurações usaram sync e manifesto. As rotacionadas mantiveram
a sincronização de segmentos em segundo plano. Foram cinco repetições e um
aquecimento, alternando a ordem. Todos os manifestos finais passaram na
auditoria sem lacunas, com 1.000 blocos por sessão.

| Formato | Segmentos | P50 / P95 / P99 da escrita | Fechamento | CPU | Parede |
|---|---:|---:|---:|---:|---:|
| Raw16 | 1 | 24,9 / 101,4 / 361,9 µs | 86,97 ms | 63,77 ms | 135,67 ms |
| Raw16 | 4 | 15,6 / 59,9 / 322,8 µs | 94,14 ms | 45,64 ms | 126,69 ms |
| Float32 | 1 | 20,2 / 271,7 / 402,3 µs | 73,54 ms | 53,64 ms | 123,06 ms |
| Float32 | 4 | 21,4 / 307,8 / 575,0 µs | 177,02 ms | 74,26 ms | 236,19 ms |

A soma dos segmentos foi de cerca de 7,66 MiB em Raw16 e 15,29 MiB em
Float32. No ensaio rotacionado sem pacing, o fechamento também drena o
backlog de sync. No ensaio separado de captura em tempo real, a telemetria
periódica registrou, por exemplo, 43,82 ms para o maior sync de segmento em
uma execução, com fila de pico de um bloco. O P50 por bloco isolado não
substitui a medição de tempo total e durabilidade.

No Windows com MinGW 13.1, o mesmo benchmark isolado Raw16 usado no WSL2
teve P50 de escrita lógica de 12,7 µs, P99 de 140,6 µs e mediana de 27,08 ms
no fechamento com sync. O working set na leitura final foi de 8,97 MiB.
O benchmark usa buffers, arquivo, temporização e duração próprios.

A gravação simulada também rodou junto da compressão experimental
Arch E/Zstd de um LSREC06 de 256 MiB. Nos cinco pares, a mediana de
vazão permaneceu em torno de 6,0 MiB/s e todas as gravações foram
verificadas sem gaps, overruns ou recusas. O P99 do callback até a escrita
subiu de 1,48 para 1,89 ms, e o maior tempo típico no gravador subiu
de 1,29 para 2,14 ms. O ensaio incluiu o I/O e a CPU do processo
experimental. A política de sincronização dos dois caminhos permaneceu
independente.

## Qt Quick e apresentação

Os ensaios executam a interface sob Xvfb na VM e contam tanto
`frameSwapped` quanto sinais de atualização de dados. As janelas úteis têm
dois segundos após o aquecimento, cinco execuções por configuração.

| Backend observado | Área | FPS | Swaps / atualizações | P50 | P95 | P99 / máximo típico |
|---|---|---:|---:|---:|---:|---:|
| Software | 800×480 | 31,25 | 63 / 63 | 33,84 ms | 34,70 ms | 36,70 ms |
| Software | 1024×600 | 31,30 | 63 / 62 | 34,18 ms | 35,12 ms | 37,28 ms |
| Software | 1280×720 | 31,72 | 64 / 63 | 34,40 ms | 35,39 ms | 37,51 ms |
| OpenGL, Mesa llvmpipe | 1024×600 | 38,71 | 77 / 63 | 32,14 ms | 34,89 ms | 35,76 ms |

```bash
QT_QUICK_BACKEND=software xvfb-run -a ./librescope_quick_tests \
  --benchmark-frames 8 --benchmark-seconds 2 --benchmark-size 1024x600
QSG_INFO=1 QSG_RHI_BACKEND=opengl xvfb-run -a ./librescope_quick_tests \
  --benchmark-frames 8 --benchmark-seconds 2 --benchmark-size 1024x600
```

O OpenGL observado usa rasterização por software. No teste Windows offscreen,
pedir D3D11 resultou em backend Software. O WSL2 não trouxe um ICD Vulkan
configurado. Os resultados mostram cadência do Qt, sem confirmação de
apresentação em painel físico. O toque sintetizado no Qt Quick usou 12
toques em 1024×600 e levou 2,27 ms no P50 e 5,68 ms no P95 do release até a
mudança de layout da forma de onda. A validação física no Pi 4 tem seu
próprio registro.

Com aquisição Roll simulada pelo daemon e gravação simultânea, a interface
de 1024×600 em Software produziu 9,51 swaps/s com análise desativada e
9,46 swaps/s com FFT e MATH. O P95 do intervalo entre swaps foi 118,19 ms e
121,26 ms, respectivamente, em cinco pares alternados. As duas configurações
tiveram 19 atualizações típicas em dois segundos. O teste com análise aguardou
uma FFT válida de 16.384 amostras e um resultado MATH de 17.000 amostras.
Roll permite concatenar blocos contíguos do histórico. Triggered usa janelas
independentes por aquisição, e o simulador entrega 4.000 amostras por bloco
nesse modo. A gravação simultânea foi encerrada e verificada pelo daemon.

O serviço iniciado sem aquisição usou cerca de 4,56 MiB de RSS e apresentou
20 trocas de contexto voluntárias a cada dois segundos, com cerca de um
tick de CPU. A resolução dos contadores de `/proc` nesse ensaio é 10 ms.

A interface copia as formas de onda na sincronização do Scene Graph. O
benchmark isolado de geometria mede apenas a varredura e a preparação de
vértices. A medição de frames inclui o restante do pipeline do Qt, sem
atribuição individual a upload, GPU e apresentação. A rodada corrigiu o
alinhamento da tabela de medições e o contraste dos rótulos de replay.
As três imagens do README foram capturadas no Qt Quick, com dados sintéticos
e estilos reais. A imagem compacta foi tirada com um manifesto LSREC gerado
pelo simulador. A captura se reproduz com
`librescope_quick_tests --exercise-readme-screenshots DIRETORIO MANIFESTO`,
em uma sessão com viewport de pelo menos 1600×900 e fonte com suporte aos
símbolos da barra de ferramentas.

## Custo por lote e calibração

No x86-64, `ChannelTransform` ocupa 116 B e `SampleBatch` ocupa 1.552 B
antes das alocações das amostras. Os oito canais usam 8.000 B de Raw16 e
16.000 B de Float32 para blocos com 500 amostras por canal, além de metadata
e capacidade retida. A fila recebe o bloco integral antes do preview. Na
sessão com preview há uma cópia do lote para normalizar ou completar a
representação, seguida de cópia para histórico e cópia limitada de valores
físicos para o snapshot de preview. O histórico RPC pode retornar os códigos
Raw16 e os volts da mesma janela. O perfil desta carga não mede alocações
individuais, portanto esses tamanhos descrevem capacidade e pontos de cópia,
com custo de CPU registrado no cenário de ingestão da tabela anterior.

`benchmark_calibration` compara a função do produto, conversão com seleção
de estratégia por lote e busca linear curta, e uma LUT de 4.096 floats.
As entradas são determinísticas, com rampas e sequências pseudoaleatórias,
em blocos de 500 e 16.384 amostras. Cada execução tem 16 conversões de
aquecimento e 250 medições para cada combinação. A conferência compara
os bits do Float32 nos 4.096 códigos para cada perfil, incluindo extrapolação,
ganho, offset, ponta e inversão. A função de conversão inversa permanece a
mesma e é coberta pela suíte de calibração.

A LUT tem 16 KiB por canal e custou aproximadamente 22 µs para preparar no
perfil de nove pontos. Para o bloco aleatório longo, entregou 0,647 ns/amostra,
com mediana de 15,95 ns/amostra na conversão do produto na primeira rodada.
A decisão de manter a LUT como experimento considera a taxa observada no
hardware, a invalidação por transformação, os oito canais simultâneos e o
cache no Pi 4. Uma LUT cheia de oito canais teria 128 KiB. Uma implementação
persistente teria de trocar a tabela junto com perfil, faixa, zero, ponta,
offset ou inversão efetivos. A busca linear curta tem sua própria coluna
no CSV. Os ensaios preservam os coeficientes e as opções normais de
ponto flutuante.
No Windows, a coluna de CPU do microbenchmark usa `GetProcessTimes`.
Nos dois sistemas, os tempos por bloco usam `steady_clock`. A comparação
bit a bit também passou no executável nativo Windows.

## Perfil de CPU e comparação

```bash
perf record -e cpu-clock:u -F 499 --sample-cpu --call-graph fp -o pipeline.perf.data -- \
  ./benchmark_pipeline --channels 8 --raw16 --sync-on-close
perf report --stdio --no-children --sort srcline,symbol -i pipeline.perf.data
./benchmark_calibration > calibration.csv
```

O etl2md abriu `f5acf7c543a64ddd` e `91ad80d74524929d` com 721 e 626
amostras de CPU em usuário, respectivamente. Em ambos, todas as amostras
foram decodificadas e vinculadas a uma pilha. Não houve perdas reportadas.
O relatório `diagnose` encontrou cinco registros parciais, sete registros
sem tempo no primeiro perfil e nenhuma cobertura de espera ou I/O
nesse conjunto de eventos. `cpu.hotspots` e `inspect S35` localizaram a
instrução e pilha do exemplo `E61`. O servidor não tem raiz de símbolos
locais configurada. Com os ELF originais no WSL2, o `perf report` atribuiu
63,94% das amostras da referência à função de medições e localizou as linhas
do histograma e da integração de RMS por ciclo. O `compare` confirmou a
queda de contagem de amostras por execução completa. O ganho de tempo abaixo
vem de cinco execuções alternadas por versão, medidas fora de `perf record`.

O commit `5d39e290` evita testar a estratégia de calibração por amostra,
mantém a ordem das operações da escala e reutiliza a conversão de lote.
No DSP, a passagem do histograma para lotes finitos evita verificar cada
valor novamente. O RMS de ciclo divide a soma dos intervalos inteiros uma
vez e conserva separadamente as duas pontas fracionárias. A comparação
diferencial com o código inicial imprimiu em hexadecimal os 20 resultados
e os indicadores para 2.400 sinais determinísticos, com níveis diversos,
ondas periódicas, constantes, NaN e lacunas. Todos coincidiram bit a bit
no build GCC 14 do ensaio.
Os mesmos 2.400 casos também coincidiram em ARM64, compilados com GCC 13.3
e executados em QEMU. Esse ensaio atesta os resultados numéricos da build
cruzada. A vazão do Pi 4 precisa ser medida no equipamento.
Uma verificação adicional comparou byte a byte a conversão de lote e a
conversão inversa da referência e do candidato em 160 perfis válidos
determinísticos, conferindo os 4.096 códigos em cada perfil. Os arquivos
coincidiram em x86-64 e no ensaio ARM64 sob QEMU.

| Subsistema | Workload | Baseline | Otimizado | Ganho | Validação |
|---|---|---:|---:|---:|---|
| Pipeline | CPU, Raw16 de oito canais, fechamento sincronizado | 1,492 s | 1,378 s | −7,6% | Cinco pares alternados |
| Pipeline | Parede, mesma carga | 1,815 s | 1,708 s | −5,9% | Cinco pares alternados |
| DSP | Medições em 8 × 4 mil, mediana | 160,80 µs | 144,35 µs | −10,2% | P95 subiu de 239,0 para 253,6 µs |
| DSP | Medições em 8 × 100 mil, mediana | 4.245,55 µs | 3.814,40 µs | −10,2% | P95 caiu de 4.683,1 para 4.576,5 µs |
| DSP | Medições em 8 × 250 mil, mediana | 11.059,7 µs | 9.582,4 µs | −13,4% | P95 caiu de 12.327,2 para 10.648,2 µs |
| Calibração | Afim, contagens aleatórias, 16.384 amostras | 1,251 ns/amostra | 1,038 ns/amostra | −17,0% | Bits Float32 iguais |
| Calibração | Três pontos, mesmas contagens | 7,007 ns/amostra | 6,195 ns/amostra | −11,6% | Bits Float32 iguais |
| Calibração | Nove pontos, ponta, offset e inversão, mesmas contagens | 15,234 ns/amostra | 15,173 ns/amostra | −0,4% | Dentro da dispersão observada |

## Replay seletivo de LSREC06

A fixture sintética de 268.510.120 bytes contém 2.048 blocos Raw16 de
8.192 amostras por canal, oito canais e uma curva multiponto no CH1.
O leitor a auditou com zero corrupção e zero lacunas e o exportador produziu
512 amostras de CH1 e CH8, conferidas numericamente na precisão do CSV.
O replay foi executado sob limite de endereço
virtual de 128 MiB e comparou a saída Float32 do CH1 com a curva esperada
em cada janela. O limite é do processo. O cache de páginas do sistema
continua sujeito à memória do WSL2.
O mesmo LSREC06 também passou pela conversão experimental Arch E com Zstd
em uma execução de integridade. O padrão de dados deliberadamente repetitivo
serve para conferir a remontagem do formato.

O primeiro ensaio comparou cache interno de zero e 32 MiB com a mesma
sequência de 500 seeks aleatórios repetida e 500 janelas sequenciais de
512 amostras. O cache completo acelerou o acesso sequencial, mas cada miss
seletivo decodificava todos os canais e todas as amostras do bloco. O
produto agora usa a leitura da fatia em seeks seletivos a blocos Raw16
maiores que um trecho de verificação. Acesso ao mesmo bloco ou avanço
contíguo reaproveita o cache integral. O caminho da fatia lê e verifica o
CRC do payload completo. O ganho vem de menos conversão e retenção de
buffers.

| Subsistema | Workload | Baseline | Otimizado | Ganho | Validação |
|---|---|---:|---:|---:|---|
| Replay | Busca aleatória, mediana | 184,60 µs | 93,40 µs | −49,4% | 500 janelas por execução, seleção CH1/CH8 |
| Replay | Busca aleatória, P95 / P99 | 427,50 / 680,70 µs | 183,30 / 242,90 µs | −57,1% / −64,3% | Cinco pares com ordem alternada |
| Replay | Busca aleatória, máximo típico | 922,20 µs | 351,50 µs | −61,9% | Cinco pares |
| Replay | Seek sequencial após a rodada aleatória, mediana | 7,2 µs | 7,1 µs | −1,4% | Cache aquecido pelas fases anteriores |
| Replay | Seek sequencial após a rodada aleatória, P95 / P99 | 173,40 / 236,80 µs | 303,40 / 420,10 µs | +75,0% / +77,4% | A retenção de blocos é menor após a rodada aleatória |
| Replay | Pico de RSS sob limite de endereço de 128 MiB | 36,32 MiB | 16,29 MiB | −55,1% | Mesma fixture, seleção e orçamento de cache |

A abertura com índice e envelope completo teve medianas de 539,66 ms e
618,10 ms. O trecho que constrói o índice não recebeu a seleção de cache,
e as cinco aberturas da referência variaram de 534,60 a 738,32 ms. A
condição inicial foi aproximada com `POSIX_FADV_DONTNEED` sobre o arquivo
antes de cada execução. O overview de 512 bins saiu do índice em cerca de
19 µs. O leitor guardou 31,63 MiB no cache antigo e 12,05 MiB com a política
seletiva no mesmo traço completo. O tipo `BlockIndexEntry` materializado
ocupa 120 B. Os vetores e runs internos do índice têm outro layout.

Os testes de replay cobrem limites de cache, arquivo corrompido após a
indexação, lacunas, decimação, segmentos e rotação. A nova regressão confere
que a primeira janela seletiva de um bloco grande preserva a curva sem
preencher o LRU, e que leituras repetidas recuperam os mesmos valores e
se tornam hits. A leitura integral de um bloco mantém a política normal
de cache. A política de durabilidade do escritor permanece independente.

## Compilação e vetorização

O build limpo do WSL2 levou 264,47 s de parede, com 955,37 s em usuário e
170,68 s de sistema somados entre os processos. Com alterações no header
compartilhado de amostras, a recompilação atingiu 133 passos e levou 217,38 s
de parede na mesma configuração com seis jobs. A suíte de 502 testes dessa
build levou 39,73 s, medida à parte.

As unidades mais longas no log do Ninja incluem o smoke Qt Quick (51,83 s
no build inicial), os testes do serviço local (30,63 s) e o teste de
compressão (24,41 s). Elas são pontos para estudar divisão de testes e
dependências de headers. Na primeira compilação, o replay indexado levou
19,05 s no teste e 8,13 s no leitor. Arch E v2, as duas suítes de compressão,
os containers experimentais e o backend USB variaram de 6,38 a 12,33 s por
arquivo. A linkedição inicial levou 1,60 s no daemon, 1,93 s na aplicação Qt
Quick e 2,61 s no smoke Qt Quick. São durações de tarefas concorrentes,
sem equivalência direta a tempo de CPU.

O ensaio abaixo compila apenas o benchmark de calibração, sem símbolos de
depuração, e mede cinco execuções após aquecimento. A maior memória
residente observada por um filho ao compilar a primeira variante GCC foi
229 MiB. Clang 18 gerou `-ftime-trace` e o relatório de vetorização.
O GCC gerou `-fopt-info-vec-optimized`. Os relatórios identificam
loops vetorizados de largura quatro e loops escalares na busca dos
segmentos da curva.

| Compilador e nível | Binário | Afim, ensaio aleatório longo | Nove pontos, ensaio aleatório longo |
|---|---:|---:|---:|
| GCC 14, `-O2` | 35.944 B | 1,044 ns/amostra | 15,442 ns/amostra |
| GCC 14, `-O3` | 43.504 B | 0,488 ns/amostra | 15,070 ns/amostra |
| GCC 14, `-Os` | 24.200 B | 3,565 ns/amostra | 16,095 ns/amostra |
| Clang 18, `-O2` | 30.704 B | 0,513 ns/amostra | 18,079 ns/amostra |

O tamanho e o tempo dessas quatro variantes descrevem um executável
pequeno. Os defaults de distribuição continuam iguais. PCH, LLD, IPO
e PGO ficam como alternativas de toolchain. Um resultado representativo
para elas precisa incluir link da aplicação inteira, dependências dos
headers Qt, perfis de gravação e replay no Pi 4. Os estudos anteriores
de codecs e filtros já compararam SIMD com código autovetorizado. Nesta
rodada, mantivemos a implementação portátil sem exigir AVX2 ou uma
extensão específica de ARM.

A comparação no clang-tidy 23.1.3 abrangeu oito unidades na referência
e nove na revisão com o microbenchmark. A coleta, com a extração da
árvore de referência, levou cerca de dez minutos na bancada. Nenhuma
unidade deu erro de parsing nem surgiu diagnóstico adicional
`clang-analyzer` na comparação. As contagens incluem avisos antigos de
headers e avisos de estilo em bancos de teste. A revisão tratou em código
o acesso ao opcional do cabeçalho experimental, conversões de tamanho
na leitura, comparação de timestamps e constantes de dimensões e escala.
O seed fixo do microbenchmark garante a repetição dos mesmos códigos.
Os logs e diferenças por diagnóstico estão em `.work/performance/`.

## Validação física restante

Na próxima rodada nativa do Pi 4, registre temperatura e throttling com
`vcgencmd measure_temp` e `vcgencmd get_throttled`, além de frequência,
governor, armazenamento, kernel, backend gráfico e revisão. Repita a matriz
cursor/FFT em 1024×600, compare o LRU com 0 e 32 MiB no mesmo LSREC06 e
meça a latência de segmento com sync em background durante uma captura
Roll. Mantenha a máscara e a taxa constantes em cada par.

Para USB, rode Triggered, Roll e Scan com uma máscara contínua e 0x81.
Em cada caso registre pontos entregues por segundo ao host, duração de
requisições, CPU, fila, gaps e identidade dos segmentos. Separe inicialização,
regime e rotação. Inclua uma captura de pipe/arquivo sob carga de gravação
e um teste com toque real. Use uma fonte aferida para qualquer ensaio de
amplitude. O ensaio de precisão no Pi 3B+ e uma nova coleta ETW com
permissão de profiling precisam do ambiente correspondente.

Os scripts auxiliares e logs resumidos da bancada ficam em
`.work/performance/`. Os dados no filesystem Linux estão sob
`/root/ls-perf-6510/evidence` e o build ASan/UBSan em `/root/ls-perf-asan`.
Os ETLs e os `perf.data` exportados para o MCP ficam sob
`C:\Traces\input`. Esses artefatos e os símbolos correspondentes ficam fora
do Git.
