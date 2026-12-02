# Raspberry Pi 4: validação para produção, rodada 2

Validação física, estabilização e preparação para produção do LibreScope1008C no Raspberry Pi 4 com o Hantek 1008C e a tela de 1024×600. Continua o [registro da rodada 1](raspberry-pi4-validation.md) e os estudos de compressão ([rodada 3](../benchmarks/lsrec-compression-realtime-policy.md)). Logs, capturas, CSVs e gravações ficam fora do Git, em `~/librescope-pi4-evidence/round2-2026-12-02-71db6567/` no Pi; os nomes de pasta entre parênteses abaixo são relativos a esse diretório.

Classes: **físico** (Hantek real), **simulador** (`--device sim`), **automatizado** (CTest/Google Test no Pi), **operador** (exige intervenção física) e **indisponível** (exige outra plataforma ou acesso).

## 1. Resumo

A revisão atual funciona com o Hantek físico no Pi 4. Triggered, Roll, Scan e Single gravaram sem perda numa matriz de 15 casos. O soak físico de 1 h em Roll de oito canais terminou com 0 gaps e manifesto final aceito pelo auditor. A gravação continua com a GUI fechada, e a GUI reconecta à sessão, tanto com o simulador quanto com o Hantek.

Defeitos encontrados e corrigidos:

| Prioridade | Defeito | Correção |
|---|---|---|
| P0 | O manifesto publicava `final: true`/`Normal` mesmo quando a sincronização em segundo plano de um segmento falhava | Publica `final: false`/`IoError` (§5.1) |
| P0 (experimental) | O container comprimido auditava uma origem já corrompida como íntegra (`ByteExactComplete`) | Confere os CRCs guardados e classifica como `SourceCrcMismatchPreserved` (§9.2) |
| P1 (experimental) | A Arch P podia sobrescrever um destino e publicava sem comparar com a origem | Recusa destino existente e só publica após reconstrução idêntica (§9.1) |
| P1 (experimental) | O orçamento do cache do leitor subestimava o heap em até 22× em Roll | Mede o heap da entrada (§9.3) |
| P1 | O exemplo `record.conf` voltava à política `stop` e o script de soak forçava fila de 1.024 | Corrigidos (§5.3) |
| P2 | A barra de ferramentas escondia o dispositivo a 1024 px; `sim` era confundido com hardware | `ElideRight` e rótulo **simulado** (§10) |

O que continua em aberto: soak de oito horas, toque real e pinça, reconexão por retirada do cabo, calibração absoluta e o log do CI do Windows (§11). A compressão pós-rotação pode avançar para conversão isolada; a compressão ao vivo ainda não deve ser adotada (§9.6).

Respostas aos critérios do plano: hardware e modos (§4); orçamento de memória e devolução após drenagem (§5.2); sincronização em segundo plano e propagação de falhas (§5.1, §6); manifesto consistente e sessão longa auditada (§6, §7); GUI fechada e reconexão (§8.1); 1024×600 e responsividade (§10); gargalo real no Pi: travamentos de escrita do pendrive sob disputa, de 2,5 s a 11 s, absorvidos pela fila (§3.1, §6); compressão (§9); instalação, pacote DEB e percurso de uso (§8.2, §8.3); testes independentes do hardware (§3).

## 2. Ambiente

| Item | Valor |
|---|---|
| Revisão inicial | `71db6567` (`dev`) |
| Revisão final | Os commits que acompanham este relatório, sobre `71db6567` (ver `git log`) |
| Placa | Raspberry Pi 4 Model B Rev 1.5, 8 GB |
| Sistema | Raspberry Pi OS Bookworm ARM64, kernel `6.12.115+rpt-rpi-v8` |
| Armazenamento | Pendrive USB 3 em `/dev/sda2`, ext4 `noatime`, 56 GB (24 GB livres); o sistema roda no mesmo dispositivo |
| Compiladores | Clang 22.1.8 + LLD (Release), GCC 12.2 (ASan/UBSan), CMake 3.25.1, Ninja 1.11.1 |
| Bibliotecas | Qt 6.4.2, libusb 1.0.26, zstd 1.5.4, lz4 1.9.4 |
| Hantek | `0783:5725`, firmware 1.9, full-speed (12 Mb/s) atrás de um hub USB 2 |
| Bancada | CH1 e CH8 na saída de compensação (quadrada de ~1 kHz); CH2–CH7 com cabos soltos (ruído) |
| Tela | wayfire (Wayland, `wayland-1`), 1024×600; toque `1a86:e2e3` (hid-multitouch) ligado direto ao hub, sem adaptador |

Builds: headless Release em 1.120 s; bancada (`-DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON`) +38 s; GUI até 1.842 s (`build.sh`, `01-build.log`).

## 3. Testes automatizados

| Árvore | Resultado |
|---|---|
| `build-pi-headless` (Clang Release) | 320/320 no início (uma falha intermitente na primeira execução, §3.1) e 320/320 com o código final |
| `build-pi-bench` (benchmarks e compressão experimental) | 334/334 no início; 336/336 duas vezes seguidas (`-j4`) com o código final |
| `build-pi-gui` (offscreen) | 462/462 no início e com o código final |
| Quick após as mudanças de QML | 5/5 |
| `test_lsrec_compression` | 14/14 (12 no início, mais 2 casos novos) |
| GCC 12 ASan + UBSan (`build-pi-asan-gcc`, headless, `detect_leaks=1`, `halt_on_error=1`) | 316/318 no CTest, 0 relatórios de ASan, UBSan ou LSan. Os dois restantes (`AcqdArgumentsTest.DescribeRateAndInvalidArguments`, `TestDoctorPassive`) estouram o limite de tempo porque o LSan gasta ~3,8 s na saída de cada processo neste Pi (`--help`: 3,82 s com LSan, 0,03 s sem). Sem o limite, com LSan, passam em 346 s e 15 s, sem relatórios |
| Clang 22 TSan (`build-pi-tsan`) | `librescope_tests` completo: 308/308 (15 ignorados), `test_lsrec_compression` 14/14, 0 avisos, depois de corrigir uma corrida no arnês de um teste (abaixo). Três testes que usam `RLIMIT_FSIZE` ficaram de fora: com esse limite, o runtime do TSan recebe SIGBUS ao escrever na própria memória de sombra, já na inicialização do iostream (até em `--help`); eles passam no Release e no ASan. Leitura concorrente do container: §9.4 |
| libFuzzer + UBSan (`tests/fuzz/fuzz_lsrec_compression.cpp`, compilado à mão) | 300 s, 537.829 execuções, 0 falhas, 0 UB, 0 estouro de memória; sementes: seis capturas físicas desta rodada e suas versões `.lsrecx` (`32-fuzz/`) |

Os testes continuam independentes do hardware: nenhum caso da suíte exige o Hantek ligado.

O TSan achou uma corrida em `AcquisitionStateMachineTest`: o teste redireciona `std::cout` para o buffer de um `ostringstream`, e a thread de aquisição (mensagem `[LACUNA]`) e a principal escrevem nele ao mesmo tempo. O `std::cout` real, sincronizado com stdio, é seguro a cada operação, então o produto não muda; o teste passou a usar um buffer protegido por mutex.

O CI não executava os testes de compressão: o job `headless-linux` liga os benchmarks, mas não instalava zstd nem lz4, e o CMake só avisava e pulava `test_lsrec_compression`. O job agora instala `pkg-config libzstd-dev liblz4-dev` e configura com `-DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON`, que falha se as dependências faltarem.

Um teste novo desta rodada, `RepeatedBudgetSaturationAndDrainCycles`, falhou uma vez na suíte paralela. A falha estava no teste: logo após abrir a válvula, o escritor ainda retinha o backlog dentro do teto de RAM, e o envio seguinte podia ser recusado com razão. O teste passou a esperar a drenagem antes desse envio, com as mesmas asserções; depois disso, 30 repetições sob carga de CPU e duas suítes completas passaram.

### 3.1 Falha intermitente sob pressão de disco

`ServiceShutdownTest.DaemonRecoversFromFileSizeLimitIntoRotatedCapture` falhou uma vez na suíte completa. Isolado, passa em 0,64 s. Com um `dd ... conv=fsync` concorrente no mesmo pendrive, falhou 9 de 20 vezes: o estado `Stopping` passou dos 5 s do teste. Reproduzido no CLI com `--rotate-bytes 1`: a parada leva 3,0 s sem pressão e 11,2 s com pressão; criar um segmento chegou a 2,4 s e a espera na fila a 9,2 s, sem perda de bloco. É travamento do pendrive, não regressão; o limite do teste não foi relaxado (`05-fsize-under-pressure.log`, `06-rot1-*.log`).

### 3.2 Falha do CI no Windows

`QuickServiceIntegrationTest.ObserveServiceRecordingAndSingleShot` falha no Windows. No Pi passou 15/15 sem carga e 10/10 sob pressão de disco (`07-observe-*.log`), então a causa não é compartilhada com o Linux. O log do Windows não pôde ser lido daqui: `gh` não está instalado, o checkout não tem remote e a API pública do GitHub responde 404 para o repositório (não público). **Indisponível**.

## 4. USB físico

`librescope_doctor` e `--protocol`: 0 erros, interface reivindicada, firmware 1.9 (`08-doctor*.json/txt`).

Matriz reduzida (`usb-matrix.sh`, `09-usb-matrix/summary.tsv`), cada caso com `--verify`, `--scan-gaps`, `--verify-file` e `--inspect-file`:

| Caso | Blocos | Taxa gravada por canal | RSS máx. |
|---|---:|---:|---:|
| Triggered Auto 1 / 4 / 8 canais | 100 / 99 / 101 | 80,0 / 19,8 / 10,0 kSa/s | 8,6 MB |
| Triggered Normal CH1, 1 V | 100 | 80,0 kSa/s | 8,6 MB |
| Single, máscara 0x81 | 1 | 2.000 amostras | 8,6 MB |
| Roll 1 canal r10 / 8 canais r10 / 8 canais r8 | 260 / 260 / 712 | 397 / 88 / 441 Sa/s | 8,6 MB |
| Scan 1 / 8 canais | 571 / 302 | 797 / 95 Sa/s | 8,6 MB |
| Máscaras 0x81, 0x55 (Triggered) e 0xA0 (Roll) | 101 / 101 / 260 | 40,4 / 20,2 kSa/s / 265 Sa/s | 8,8 MB |
| Reconfiguração seguida: Roll 0x81 → Triggered 0x81 | 130 → 115 | 264 Sa/s → 57,4 kSa/s | 8,7 MB |

Todos os 15 casos: código 0, verificação 0, 0 gaps, 0 overruns, 0 blocos recusados, pico de fila 1/4096. Em Triggered a janela de 4.000 palavras cobre 20 ms e o host recebe ~20 janelas/s. A exportação da captura 0x81 mostrou CH1 com 2,20 Vpp e CH8 com 2,01 Vpp, 2.020 bordas de subida em 2,02 s (1 kHz). CH2–CH7 mostram ruído, como esperado com os cabos soltos.

Calibração absoluta, gerador de sinais e reconexão por retirada do cabo ficam com o **operador**: o gerador não foi ligado, e nenhum cabo foi tocado nesta rodada.

## 5. Fila de gravação e sincronização em segundo plano

### 5.1 Correção de integridade (P0)

Se a sincronização em segundo plano de um segmento falhasse e a sessão fosse encerrada em seguida, `RotatingCaptureWriter::write_manifest` publicava `final: true` e `closure_reason: "Normal"`: o manifesto afirmava um fechamento durável que não aconteceu. Agora, quando `drain_background_sync()` informa falha, o manifesto sai com `final: false` e `IoError`. O caso entrou em `CaptureRotationTest.BackgroundSegmentSyncKeepsManifestOrderAndReportsFailure` (rotação real com segmentos de 8 KiB; falhava com `"Normal"` antes da correção).

### 5.2 Testes novos da fila

| Teste | O que prova |
|---|---|
| `RepeatedBudgetSaturationAndDrainCycles` | Cinco ciclos de saturar o teto de RAM (2 MiB, política `drop`) e drenar: a memória retida não cresce entre ciclos; recusados = recusas por memória = gaps detectados; uma descontinuidade por ciclo |
| `FinishDuringBacklogDrainsAcceptedBlocks` | Encerrar com backlog grava todos os blocos já aceitos |
| `BlockProducerWaitsOnMemoryBudget` | Com `block`, o produtor espera pelo teto de RAM em vez de passar dele |

`PendingProbe` (prazo com entrada ociosa, `15-idle-deadline.*`): com o probe, os dados ociosos chegaram ao disco 1,0 s após a parada (prazo de 2 s) e 2,0 s (prazo de 5 s); sem ele, nunca antes do fechamento.

### 5.3 Observações

- O custo fixo de 4.096 slots vazios é de ~3,9 MiB (~990 B por slot).
- O relatório RPC `recording.report` não traz `memory_rejections`, `trimmed_bytes` nem `memory_budget_bytes`. O codec RPC é posicional e acrescentar campos quebraria clientes, então o protocolo não mudou; `rejected_blocks` já inclui as recusas por memória. Os campos ficam no log do daemon.
- `tools/run_manual_soak.py` forçava `--queue-blocks 1024` e escondia o padrão de 4.096 e o teto de RAM; agora só repassa a opção quando ela é dada.
- `installer/linux/systemd/record.conf.example` não incluía `--queue-policy drop` e, como a linha substitui todos os argumentos padrão da unit, quem a copiasse voltava a `stop`. Corrigido, com comentário.

## 6. Gravações prolongadas

Soak físico de 1 h (`10-soak-1h/`, `tools/run_manual_soak.py capture --seconds 3610 --rotate-seconds 300 --usb-timing`): Roll de oito canais, Raw16, índice de taxa 10, fila padrão (4.096 blocos, teto de RAM de 349 MiB), segmentos de 5 min com `--sync-on-close`. Durante a captura rodaram, ao mesmo tempo, builds, o perfil da GUI e ensaios do simulador no mesmo pendrive.

| Métrica | Valor |
|---|---|
| Blocos / amostras por canal | 117.015 / 320.644 (88,82 Sa/s por canal) |
| Gaps, overruns, recusas, abandonos | 0 / 0 / 0 / 0 |
| Pico da fila | 82/4096 blocos, 84 KB |
| Maior escrita / rotação na thread de escrita | 4,8 ms / 4,8 ms |
| Maior sync de segmento (em segundo plano) | 956 ms |
| Maior espera na fila e maior flush | 2,52 s / 2,55 s, num momento em que outro ensaio gravava 3 MB/s no mesmo pendrive; absorvido pela fila |
| Maior consulta / drenagem USB | 10,4 ms / 8,6 ms |
| Código de saída | 0 |

`run_manual_soak.py validate --min-span-seconds 3600`: aceito, `final: true`, 13 segmentos, 3.609,94 s entre o primeiro e o último bloco, maior intervalo entre blocos de 56 ms (31 ms entre segmentos), 0 regressões de carimbo de bloco. O auditor também conta 445 sobreposições da estimativa de tempo de host (até 22,9 ms), comportamento documentado do Roll USB ([`recording-format.md`](../architecture/recording-format.md)). Os 13 segmentos estão `Complete` e passam em `--verify-file`.

O soak de oito horas continua pendente; o plano o trata como ensaio manual posterior.

Etapa com o simulador (`stage-a.sh`, `31-stage-a/`): quatro canais (1,5 MB/s), rotação a cada 60 s, `--sync-on-close`, um `dd` de 64 MB com `conv=fsync` a cada 10 s no mesmo pendrive e, ao mesmo tempo, o build TSan (cenário de estresse).

| Duração | Auditoria | Segmentos / blocos | Gaps / recusas | Pico da fila | Maior espera | CPU / RSS |
|---|---|---|---|---|---|---|
| 1 min | aceita, `final: true` | 2 / 5.999 | 0 / 0 | 95/4096 | 0,93 s | 4% / 9,8 MB |
| 5 min | aceita, `final: true` | 5 / 29.998 | 0 / 0 | 230/4096 | 2,28 s | 4% / 11,9 MB |
| 15 min | aceita, `final: true` | 15 / 89.994 | 0 / 0 | 288/4096 | 2,87 s | 4% / 13,0 MB |

### 6.1 Parada por SIGINT e `TimeoutStopSec`

`stop-latency.sh` (`22-stop-latency/`): simulador com quatro canais (1,5 MB/s), rotação a cada 10 s com `--sync-on-close`, SIGINT aos 35 s.

| Condição | Tempo até o processo sair |
|---|---|
| Sem pressão (2 execuções) | 0,28 s / 0,26 s |
| Com `dd ... conv=fsync` em laço no mesmo pendrive (3 execuções) | 8,28 s / 4,46 s / 8,55 s |

Todas terminaram com `final: true`, `Normal`, 0 gaps e 0 recusas. Os maiores tempos medidos nesta rodada e na anterior foram 11,2 s de parada (§3.1) e 15 s de sync de segmento em segundo plano (estudo r4). `TimeoutStopSec=60` mantém folga de cerca de 4× e não foi alterado. Se um travamento mais longo levar o systemd a mandar SIGKILL, a sessão cai no caso de rasgo final descrito na §7, que é recuperável.

## 7. Auditoria, recuperação e exportação

Exportação do soak pelo manifesto, através dos 13 segmentos (`24-soak-export/`):

| Exportação | Resultado |
|---|---|
| CSV completo, oito canais | 320.645 linhas, 28 MB, 1,94 s, 6,5 MB de RSS |
| TSV de CH1 e CH8 | 0,93 s |
| CH1 e CH8, amostras 26.000–28.000, tempo absoluto | Cruza o fim do segmento 1 (amostra 26.642); as 2.000 linhas são idênticas à leitura direta dos dois segmentos |
| CH1 com `--time-ref sample` | Eixo monotônico |
| AMR de CH1 e CH8, mesmo trecho | Código 0 |

Interrupção abrupta (`systemd-run --user`, `18-systemd-user/`): `librescope_acqd` sob `Restart=on-failure` foi morto com SIGKILL durante a rotação. O systemd reiniciou o processo, que abriu uma sessão nova sem sobrescrever a anterior. A sessão morta ficou com o manifesto de checkpoint (`final: false`, `Interrupted`, 1 segmento), dois segmentos `Complete` e o terceiro `Corrupted` (`Incomplete final block`, 34 blocos válidos). O fluxo documentado funcionou: `--rebuild-manifest --skip-damaged` gerou um manifesto exportável (4.000.000 amostras por canal e `TerminalGapAtSampleIndex` no CSV), o auditor com `--checkpoint --allow-interrupted-tail` aceitou e listou `omitted_torn_tail` com 34 blocos, e `librescope_recovery SEGMENTO NOVO` recuperou os 34 blocos.

Problemas de UX encontrados (P4, não corrigidos):

- `librescope_recovery --audit` e `librescope_acqd --scan-gaps` recebem só segmentos. Com um manifesto, respondem `Invalid file signature`, sem sugerir o caminho certo.
- `librescope_export` com um manifesto reconstruído **sem** `--skip-damaged` (que lista o segmento rompido) falha com `Device not found` ou `I/O error`. A mensagem seguinte aponta `--skip-damaged`, mas o erro principal não diz qual segmento impede a abertura.

## 8. Serviço, RPC, GUI e systemd

### 8.1 Independência entre GUI e gravação

Na tela física, com o serviço `librescope_acqd --serve` e o simulador (`12-gui-service-flow/`):

1. Gravação iniciada por RPC; a GUI (`hantek_quick --service`) conectou e mostrou o estado.
2. GUI fechada: a gravação continuou (64 → 118 blocos).
3. GUI reaberta: reconectou à sessão em andamento.
4. Parada por RPC: a GUI mostrou `simulado · finished`.
5. Manifesto `final: true`, `Normal`, 2 segmentos, 248 blocos, ambos `Complete`, 0 gaps.

Capturas: `GuiFlow-recording-*.png`, `GuiFlow-reconnected-*.png`, `GuiFlow-finished-*.png`.

O mesmo fluxo com o **Hantek físico**, após o soak (`25-gui-service-usb/`): gravação Triggered de CH1 e CH8 (máscara 0x81) iniciada por RPC, com rotação a cada 20 s. A GUI anexou e mostrou as duas quadradas de 1 kHz (CH1 2,15 Vpp, CH8 1,98 Vpp). Com a GUI fechada, a gravação continuou (563 → 809 blocos); a GUI reaberta reconectou; após a parada por RPC mostrou `usb · …`. Manifesto `final: true`, `Normal`, 3 segmentos `Complete`, 1.001 blocos, 0 gaps, 0 recusas, pico de fila 1.

Observação: lançada de um shell sem `DESKTOP_SESSION`, a GUI não detecta o wayfire e mostra duas barras de título. Aberta pelo menu da área de trabalho, a variável existe e a decoração do Qt é desligada (`qml/main.cpp`). Um lançamento por autostart ou systemd precisa definir `DESKTOP_SESSION` ou `QT_WAYLAND_DISABLE_WINDOWDECORATION=1`.

Um assinante de prévia que se inscreve a 20 Hz e nunca lê o socket (`17-slow-client/`) fez o RSS do daemon subir de 26 para 33 MB nos primeiros 10 s e parar ali; a gravação seguiu sem gaps nem recusas, e a memória não voltou após a desconexão (33 MB). O servidor só codifica um quadro quando a conexão consegue recebê-lo, então um cliente parado não acumula quadros.

### 8.2 systemd

Instalação em estágio (`DESTDIR=/var/tmp/r2-stage.LpO6`, `11-install-stage.log`): os binários headless não dependem de Qt; `systemd-analyze verify` aceita as duas units; `systemd-analyze security` dá exposição 5,6 (MEDIUM). Nenhuma unit foi instalada nem habilitada no sistema.

Emulação com `systemd-run --user` (mesmos `KillSignal=SIGINT`, `Restart=on-failure` e `TimeoutStopSec=60` da unit): linhas de status no journald a cada 5 s; reinício após SIGKILL; parada limpa em 0,72 s sem pressão de disco.

### 8.3 Pacote e percurso de instalação

O build GUI instalado em estágio (`DESTDIR`, `34-gui-install.log`) e o DEB gerado no próprio Pi com `cpack -G DEB` (`35-cpack*.log`) contêm os seis binários, as units, a regra udev, as licenças e as ferramentas de soak. O DEB (arm64, 1,7 MB) declara os módulos QML, `qt6-qpa-plugins`, `fonts-symbola` e recomenda `qt6-wayland`; `apt-get install --simulate` o aceita no Bookworm sem dependências faltando (`35-apt-simulate.log`), e os binários exigem no máximo `GLIBC_2.34` e `GLIBCXX_3.4.30` (o sistema tem glibc 2.36). Nada foi instalado no sistema.

Faltava um atalho de menu: num Pi só com toque, abrir a GUI exigia um terminal, e lançada do shell ela mostra a barra de título dupla (§8.1). O pacote agora instala `librescope-quick.desktop` (aceito por `desktop-file-validate`) com as ações **Conectar ao serviço local** e **Tela cheia (toque)**. Os processos da sessão (`wayfire`, `wf-panel-pi`) têm `DESKTOP_SESSION=LXDE-pi-wayfire`, que os aplicativos abertos pelo menu herdam. Abrir o atalho pelo menu exige um toque do operador e não foi feito.

Os binários extraídos do DEB executaram o percurso documentado no [guia do Pi §4.1](../architecture/raspberry-pi-compatibility.md#41-percurso-completo-no-pi-4) com o simulador (`36-install-path.log`): gravação com rotação → auditoria do manifesto (`final: true`, 3 segmentos, 0 gaps) → exportação atravessando segmentos → sessão interrompida (manifesto final apagado, último segmento truncado) → manifesto reconstruído com o segmento rompido em `omitted_segments` → blocos válidos recuperados (`RecordedGaps`) → exportação do manifesto reconstruído. O `librescope_doctor` do pacote relatou 0 erros. `hantek_quick` do pacote abriu em `offscreen` sem erro de módulo QML.

## 9. Compressão experimental

O `.lsrecx` v2 continua experimental, restrito a `benchmarks/compression/`; o formato de produção não muda e `LSREC06` não foi criado. Detalhes em [`lsrec-compression-realtime-policy.md` §8.1](../benchmarks/lsrec-compression-realtime-policy.md#81-validação-no-pi-4-em-02122026).

### 9.1 Compressão pós-rotação (Arch P)

O `AsyncPostRotationCompressor` foi endurecido: recusa destino existente; prepara a saída num arquivo temporário; antes de publicar, reconstrói o `.lsrec` a partir dela e compara byte a byte com a origem; uma falha no sync do diretório conta como falha. A opção de remover o original foi retirada do código (a remoção automática continua desligada, como pede esta rodada). `segments_verified` agora significa reconstrução idêntica.

### 9.2 CRC de origem corrompida

Com `KeepInline`, uma origem já corrompida era auditada como `ByteExactComplete` com `original_crcs_verified = true`: `audit_integrity` não conferia o CRC guardado com o payload, e `reconstruct_lsrec` marcava a verificação como verdadeira sempre. Os bytes voltavam danificados, sem reparo, mas o rótulo dizia "verificado". Agora as duas funções conferem cada CRC guardado (também em blocos divididos), contam `source_crc_mismatches` e classificam como `SourceCrcMismatchPreserved`; a Arch P recusa essa origem.

### 9.3 Cache do leitor

O orçamento contava só os bytes de amostra. Num segmento real de Roll 8ch (9.767 blocos em 7 chunks), o heap retido era 14,4× o contado em `DecompressedChunk` e 21,7× em `SampleWindow`, porque cada bloco pequeno vira um `SampleBatch` de 944 B com até 16 vetores próprios. `put_cache` agora mede a entrada; a razão heap/contado ficou entre 0,8× e 1,3× em todas as unidades, em Roll e Triggered (`20-cache/units.txt`).

### 9.4 Blocos divididos, índices e concorrência

- Fragmento central corrompido: o bloco nunca volta como válido (teste novo).
- Índice: 128 B por chunk com 8 canais e envelopes, então o limite de 64 MiB do índice cabe 524.288 chunks, cerca de 36 h de Triggered 8ch num único arquivo. Acima disso o leitor ignora o rodapé e varre o arquivo, sem perder dados. A rotação resolve; não foi criado índice hierárquico.
- Leitura concorrente: um `ArchEV2Reader` por consumidor, sobre o mesmo arquivo, em 4 threads e com TSan: 0 divergências e 0 avisos (`21-reader-concurrency/`). Uma instância compartilhada continua sem suporte.

### 9.5 Medição com as capturas desta rodada

`deadline_policy` sobre capturas físicas da revisão atual (`19-deadline-policy.log`): 196/196 reconstruções idênticas byte a byte.

| Captura | Prazo 1 s | Prazo 30 s | Sem prazo |
|---|---:|---:|---:|
| Segmento do soak, Roll 8ch r10 (5 min) | 2,12× | 4,93× | 5,05× |
| Roll 8ch r8 | 3,28× | 4,45× | 4,45× |
| Scan 1ch | 3,32× | 4,13× | 4,13× |
| Triggered Auto 8ch | 2,08× | 2,08× | 2,08× |
| Triggered máscara 0x55 | 2,36× | 2,36× | 2,36× |

Razões com CRC omitido e alvo de 64 KiB. Os sinais são a quadrada de calibração e ruído de cabos soltos e não estimam sinais automotivos.

Uma captura com gap real (simulador, fila de 8 blocos com `drop` e pressão de disco: 95 recusas, 1 lacuna, auditoria `RecordedGaps`) também passou: 28/28 reconstruções idênticas (`26-gapped/`).

### 9.6 Recomendação

- **Pós-rotação (Arch P): pode seguir para o Marco B** (conversão e leitura isoladas, fora do caminho de gravação), com a remoção do original ainda desligada. A saída só é publicada depois de reconstruída e comparada byte a byte com a origem, e as origens danificadas são recusadas. Falta medir a interferência do compressor, com `nice`/`ioprio` baixos, numa gravação ao vivo no mesmo pendrive.
- **Compressão nativa ao vivo: ainda não.** Com prazo de 1 s, a razão em Roll 8ch real cai para ~2×; a visualização não enxerga o chunk aberto; o leitor só funciona como uma instância por consumidor; e o orçamento do cache só passou a refletir o heap real nesta rodada. O formato `.lsrecx` v2 não deve ser oficializado.
- Rotação de segmentos resolve o limite do índice; não há motivo para índice hierárquico agora.

## 10. Interface na tela de 1024×600

| Mudança | Motivo |
|---|---|
| Dispositivo `sim` aparece como **simulado** no diálogo de aquisição e na barra de ferramentas (os identificadores internos não mudaram) | O operador confundiu o simulador com o hardware ao ver CH2 com uma quadrada |
| O texto de estado do serviço na barra corta à direita (`ElideRight`) e o espaçador só ocupa lugar quando o texto está oculto | A 1024 px, com o selo de gravação, o corte à esquerda escondia o dispositivo (`...inished`) |

Perfil de renderização na tela física, 30 s, simulador interno, com o soak USB e um build ASan (`nice 19`) rodando ao mesmo tempo (`16-gui-profile/`):

| Backend | Quadros/s | Intervalo p50 / p95 / p99 / máx. | Render p50 / p99 / máx. | CPU | RSS / PSS |
|---|---:|---|---|---:|---|
| OpenGL (QRhi, GLES 3.1) | 31,5 | 31 / 35 / 41 / 48 ms | 7 / 15 / 21 ms | 41% de um núcleo | 176 / 130 MB |
| Vulkan | 31,5 | 31 / 36 / 41 / 54 ms | 5 / 17 / 45 ms | 39% | 170 / 128 MB |
| Software | 57,4 | 20 / 33 / 37 / 45 ms | 3 / 10 / 15 ms | 37% | 157 / 113 MB |

O backend software desenha mais quadros, mas 501 dos 1.630 chegam a menos de 10 ms do anterior: são redesenhos sem dado novo. O ritmo útil continua sendo a cadência dos dados (~31/s). A rodada 1 mediu 31,3 quadros/s e 46% de CPU sem a carga concorrente.

Toque com o dedo (incluindo pinça) fica com o **operador**: o toque sintético por `uinput` exige `sudo`, que esta sessão não tinha.

## 11. Pendências do operador

- Toque real no painel, incluindo pinça.
- Reconexão por retirada do cabo USB.
- Calibração absoluta contra referência externa e ensaio com o gerador.
- Log do CI do Windows (`ObserveServiceRecordingAndSingleShot`): exige acesso ao repositório no GitHub.
- Soak físico de oito horas (manual, fora do critério de conclusão do plano).
- Assinar e publicar os commits.

## 12. Comandos

```bash
E=~/librescope-pi4-evidence/round2-2026-12-02-71db6567
# matriz USB física
$E/usb-matrix.sh ./build-pi-headless/librescope_acqd $E/09-usb-matrix
# soak físico de 1 h
python3 -I tools/run_manual_soak.py capture ./build-pi-headless/librescope_acqd $E/10-soak-1h \
  --seconds 3610 --rotate-seconds 300 --usb-timing
python3 -I tools/run_manual_soak.py validate ./build-pi-headless/librescope_acqd $E/10-soak-1h --min-span-seconds 3600
# latência de parada (rótulo, pressão 0/1, segundos)
$E/stop-latency.sh press-1 1 35
# perfil da GUI na tela (rótulo, segundos, ambiente)
$E/gui-profile.sh vulkan 30 QSG_RHI_BACKEND=vulkan
# compressão
./build-pi-bench/test_lsrec_compression
./build-pi-bench/benchmark_lsrec_compression --suite deadline_policy --work-dir /var/tmp/w \
  --input $E/10-soak-1h/roll_part0001.lsrec --input $E/09-usb-matrix/trig-auto-8ch.lsrec
```
