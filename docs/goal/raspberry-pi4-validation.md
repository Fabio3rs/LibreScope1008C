# Validação física no Raspberry Pi 4

Registro incremental dos ensaios no Raspberry Pi 4 com o Hantek 1008C e a tela de 1024×600 ligados ao próprio Pi. O resumo para quem vai instalar está no [guia do Raspberry Pi](../architecture/raspberry-pi-compatibility.md). A rodada 2 (fila com teto de RAM, sync em segundo plano, soak físico de 1 h, GUI ↔ serviço e compressão experimental) está em [`raspberry-pi4-production-validation-round2.md`](raspberry-pi4-production-validation-round2.md). Capturas, logs e CSVs ficam fora do Git, em `~/librescope-pi4-evidence/` e `~/gravacoes/` no Pi.

Classificação usada nas tabelas: **físico** (Hantek real no Pi), **simulador** (`--device sim` no Pi), **automatizado** (CTest no Pi), **parcial**, **operador** (depende de intervenção física) e **instrumento** (depende de referência externa).

## 1. Ambiente

| Item | Valor |
|---|---|
| Placa | Raspberry Pi 4 Model B Rev 1.5, 8 GB, 4 núcleos Cortex-A72 |
| Sistema | Raspberry Pi OS Bookworm ARM64, kernel `6.12.47+rpt-rpi-v8`, glibc 2.36 |
| Armazenamento | Pendrive SanDisk Ultra Fit (`0781:5583`, USB 3.2) em `/dev/sda2`, ext4 `noatime`, no barramento USB 3; o sistema também roda nele |
| Compilador | Clang 22.1.8, LLD 22.1.8, libstdc++ 12.2 do sistema, CMake 3.25.1, Ninja 1.11.1 |
| Bibliotecas | libusb 1.0.26, Qt 6.4.2 (pacotes do Bookworm) |
| Hantek | `0783:5725`, firmware ARM 1.9, full-speed (12 Mb/s) no hub USB 2 do VL805 |
| Sinais na bancada | CH1 e CH8 na saída de compensação do próprio aparelho (quadrada de cerca de 1 kHz, −0,15 a 2,05 V); CH2–CH7 sem sinal |
| Sessão gráfica | Wayland, compositor `wayfire`, `WAYLAND_DISPLAY=wayland-1`, saída HDMI-A-1 a 1024×600 e 60,95 Hz |

Revisão inicial: `dfc5baac`.

## 2. Compilação e testes nativos

Build headless Release (`-DLIBRESCOPE_BUILD_GUI=OFF`, Clang 22, LLD) a partir de checkout limpo: 7 min 51 s com quatro processos, sem erro. A libstdc++ 12 do Bookworm atendeu a todo o código C++23 usado (inclusive `std::expected`). Avisos: 11 `-Wunqualified-std-cast-call` em `vendor/json11`, 4 `-Wdefaulted-function-deleted` e 2 `-Wunused-private-field` em `include/hantek/core/block_pool.hpp`. Nenhum aponta erro de portabilidade.

CTest: 47 de 48 passaram, com `TestJsonLocale` ignorado (o locale de teste não está instalado). `TestManualSoakWorkflow` falhou uma vez em paralelo e passou em quatro repetições. A causa foi reproduzida com carga artificial de CPU e disco: a sincronização do segmento ao rotacionar (`--sync-on-close`) bloqueou o gravador por 1,1 s, e a fila de 64 blocos encheu com o simulador a 100 blocos/s. O daemon parou com `Buffer overflow` e código 1, como a política `stop` exige. A mesma causa interrompeu a captura física longa (seção 5.3) e foi corrigida em `cdad2fb7`; depois disso, a suíte passou três vezes seguidas com `--parallel 4`.

Build com GUI (Qt 6.4.2, mesmo compilador): 16 min 45 s com quatro processos. Com o Qt do Bookworm, `TestQuickSmoke` e `TestQuickSoftwareSmoke` falharam com falha de segmentação ao abrir o diálogo de exportação. O pacote `qml6-module-qtquick-dialogs` do Bookworm não instala `Qt.labs.folderlistmodel`, de que o `FileDialog` não nativo depende, e o Qt 6.4.2 acessa a implementação que não carregou. O aplicativo cairia ao abrir qualquer diálogo de arquivo. O DEB e o CI já listavam `qml6-module-qt-labs-folderlistmodel`; as listas de instalação do README e do guia do Pi não (`1a1df75a`). Com o módulo, os dois testes passam em cerca de 20 s cada (12,8 s no x86-64), e o limite de 25 s foi ampliado para 60 s. Suíte com GUI: 68 de 69 passaram, com `TestJsonLocale` ignorado.

## 3. USB

| Verificação | Resultado | Classe |
|---|---|---|
| Regra udev e grupo `plugdev` | `99-hantek1008c.rules` instalada; nó `crw-rw---- root plugdev` | físico |
| `librescope_doctor` e `--protocol` sem root | 0 erros; interface 0 reivindicada; firmware ARM 1.9; libusb 1.0.26 | físico |
| `--inspect-usb --calibration` | Tabelas lidas; ver seção 9 | físico |
| 25 aberturas e fechamentos seguidos | 25/25 em 0,72 s; nenhuma mensagem no `dmesg` | físico |

`temperature_protocol_value` leu 341,4 na primeira abertura após o boot e 13,2 depois da primeira aquisição. A origem dessa diferença não foi investigada.

## 4. Aquisição física

### 4.1. Roteiro existente

`scripts/linux/check-hantek-usb.sh` passou: Triggered a 800 kSa/s com 141 janelas, Roll a 401 Sa/s com 458 blocos e Scan a 800 Sa/s com 288 blocos, CH1, Raw16, 5 s por modo. Verificação sem lacunas, overruns ou perdas de fila.

### 4.2. Matriz Triggered

Índices 0–9 com 1, 2, 4, 6 e 8 canais, disparo automático, Raw16, 4 s (7 s nos índices 8 e 9). As 50 sessões passaram na verificação, sem lacunas, overruns ou perdas de fila. Taxa nominal é a do ADC por canal dentro da janela; taxa entregue divide as amostras gravadas pela duração da sessão e inclui o tempo morto entre janelas.

| Índice | Nominal por canal (1 / 8 canais) | Janelas/s (1 canal) | Entregue por canal com 1 canal | Fração do tempo coberta (1 canal) |
|---|---|---|---|---|
| 0 | 2,4 MSa/s / 300 kSa/s | 28,5 | 114,0 kSa/s | 4,7% |
| 1 | 800 / 100 kSa/s | 28,3 | 113,0 kSa/s | 14% |
| 2 | 400 / 50 kSa/s | 24,5 | 97,9 kSa/s | 24% |
| 3 | 200 / 25 kSa/s | 19,8 | 79,0 kSa/s | 40% |
| 4 | 75 / 9,375 kSa/s | 11,3 | 45,0 kSa/s | 60% |
| 5 | 37,0 / 4,63 kSa/s | 7,0 | 28,0 kSa/s | 76% |
| 6 | 17,9 / 2,23 kSa/s | 3,8 | 15,0 kSa/s | 84% |
| 7 | 7,94 / 0,99 kSa/s | 1,75 | 7,0 kSa/s | 88% |
| 8 | 4,0 / 0,5 kSa/s | 0,86 | 3,43 kSa/s | 86% |
| 9 | 2,0 / 0,25 kSa/s | 0,43 | 1,71 kSa/s | 86% |

Pelo USB/IP do WSL2 chegavam cerca de 3 janelas por segundo; no Pi, com USB nativo, até 28.

Descarte das varreduras finais (`triggered_stale_final_scans`): com quatro canais, os índices 2 e 3 (A3=0x12 e 0x13) entregaram 999 pontos por janela; com seis, 664; com oito, 498. Nos demais índices as janelas vieram inteiras (1000, 666 e 500). Isso confirma no ARM64 a regra já medida no x86-64. As três bases ainda sem medida (0x0F, 0x18 e 0x19) seguem pendentes, porque a verificação da palavra antiga precisa de canais com ruído sem relação de fase com o disparo (operador).

### 4.3. Roll e Scan

Roll nos índices 8, 9 e 10 e Scan no índice 10, com máscaras 1, 2, 3, 15, 63, 255 e as não contíguas 129, 85 e 160; 6 s, Raw16. Todas as 44 sessões gravaram e verificaram. Uma única sessão Scan teve lacuna (seção 4.4).

| Modo, índice | Nominal com 1 / 8 canais | Entregue com 1 / 8 canais | Blocos/s |
|---|---|---|---|
| Roll 8 | 2.006 / 445,8 Sa/s | 1.984 / 440,9 Sa/s | 88–140 |
| Roll 9 | 1.003 / 222,9 Sa/s | 994 / 220,8 Sa/s | 90 |
| Roll 10 | 401 / 89,1 Sa/s | 398 / 88,3 Sa/s | 44–90 |
| Scan 10 | 800 / 100 Sa/s | 547–795 / 82–97 Sa/s | 34–64 |

Em Roll a taxa entregue fica 0,5–1% abaixo da nominal porque a sessão inclui a partida. Em Scan a diferença é maior porque o primeiro bloco só chega após o prazo de 1,87 s entre `C0` e `C2`.

### 4.4. Pacote Scan isolado na partida

Na sessão Scan com máscara 1, a primeira contagem `C9` foi 2.992 bytes. O backend isolou o pacote, registrou a sequência 0 como descartada e gravou uma lacuna no índice de amostra 0, com a mensagem `[LACUNA] Sequencia esperada 0, retomada 1`. A verificação classificou o arquivo como `GRAVACAO COM LACUNAS` e o processo terminou com código 0. Em mais 16 partidas Scan (8 com um canal e 8 com oito), as primeiras contagens foram 8, 1.168 e 2.800–2.912 bytes, sem isolamento. No Pi o caso apareceu em cerca de 1 de 25 partidas Scan. No Windows ele não havia sido reproduzido. O conteúdo desses 2.992 bytes continua sem explicação ([usb-protocol.md](../reverse-engineering/usb-protocol.md)).

### 4.5. Disparo

CH1 com a quadrada, índice 3 (200 kSa/s), 3 s por sessão. A coluna mostra a posição da borda mais próxima do centro da janela de 4.000 pontos.

| Configuração | Janelas | Posição da borda |
|---|---|---|
| Normal, subida, 1,0 V | 56 | 1998 (38), 1996 (15) |
| Normal, descida, 1,0 V | 57 | 1998 (38), 1996 (12) |
| Pré-disparo 27% / 73% | 37 / 39 | 2078 / 1918, ou seja, 1080 e 2920 módulo o período de 200 pontos |
| CH8 como fonte, descida, máscara 129 | 57 | 999–1000 de 2.000 |
| Faixas 400 mV, 2,5 V, 20 V, nível 0,2 V | 59–60 | 1998 |
| CH1 invertido, nível −1,0 V | 58 | borda de subida no domínio invertido no centro |
| Single, normal | 1 | 1998; trailer `SingleCompleted` |
| Single, automático, nível 3,0 V (acima do sinal) | 1 | janela forçada; `SingleCompleted` |
| Normal, nível 3,0 V | 0 | código 1, `[SEM DADOS]` |
| Automático, nível 3,0 V | 5 | uma janela a cada ~600 ms, pelo disparo forçado |

Na faixa de 400 mV o CH1 satura em 0,409 V, como esperado para uma quadrada de 2 V.

Correção: antes, a sessão normal sem disparo terminava só com `[SEM DADOS]`, igual a uma falha de comunicação. O daemon agora informa o canal, o nível e a borda e sugere `--trigger auto` (`b066b56f`, com regressão em `TestAcquisitionStateMachine`).

## 5. Gravação e recuperação

### 5.1. Encerramento por sinal (simulador)

Oito canais, Float32, rotação por tamanho (2 MB), `--sync-on-close`, 4 s.

| Sinal | Código | Manifesto | Auditoria |
|---|---|---|---|
| SIGINT | 0 | final, 13 segmentos | aprovada, 0 lacunas |
| SIGTERM | 0 | final, 13 segmentos | aprovada, 0 lacunas |
| SIGKILL | 137 | `Interrupted`, 12 segmentos | ver abaixo |

Após o SIGKILL, o último segmento terminou com um bloco incompleto (status `Corrupted`, `Incomplete final block`). `librescope_recovery` recuperou os 7 blocos válidos (28.000 amostras por canal) em um novo arquivo. `--rebuild-manifest --skip-damaged` produziu um manifesto com os 12 segmentos íntegros, exportável (768.000 amostras por canal). O auditor recusa esse manifesto em modo checkpoint porque ele omite o último segmento, e recusa o manifesto sem `--skip-damaged` porque o último segmento não tem bloco final completo. Substituir, numa cópia, o segmento rompido pelo recuperado tornou a sessão inteira exportável (796.000 amostras por canal), mas o auditor continua recusando a lacuna terminal.

O auditor passou a aceitar esse caso de forma explícita: com `--checkpoint --allow-interrupted-tail`, um manifesto reconstruído com `--skip-damaged` pode omitir apenas o último segmento, desde que ele tenha identidade de sessão, tamanho, CRC de arquivo e sequência coerentes e um único bloco final rompido. O segmento aparece em `omitted_torn_tail`, fora dos totais (`ce0bba6d`, com regressão em `TestSoakManifestAudit`). Na sessão acima: 12 segmentos, 192 blocos, 768.000 amostras por canal e `omitted_torn_tail` com 7 blocos e 28.000 amostras.

### 5.2. Exportação (simulador)

Sessão SIGINT de 13 segmentos, CH1 e CH2, 1,6 milhão de amostras por canal: CSV em 2,12 s (24,9 MB), TSV em 1,80 s, AMR em 0,44 s, todos com RSS máximo abaixo de 4 MB. Um recorte de 5.000 amostras com `--time-ref absolute` levou 0,12 s. `scope-csv` exige `--scope-template` com um CSV do próprio `Scope.exe`, o que a ajuda não dizia (`87fe6300`). Não há CSV do `Scope.exe` no repositório, então esse formato ficou só com o teste automatizado.

### 5.3. Captura física longa em Roll, oito canais

`tools/run_manual_soak.py capture` com os padrões (Roll, índice 10, Raw16, rotação de 5 min, `--sync-on-close`) e a fila de 64 blocos de então, iniciada às 02:18 UTC. Durante a captura, o Pi também compilou a GUI e rodou outros ensaios no mesmo pendrive.

A captura parou com código 1 após 2.514 s: fila cheia (64/64), seis blocos recusados e lacuna terminal registrada no segmento 9. A rotação mais lenta levou 27 ms; o que travou o gravador foi um `fflush` periódico de 1,59 s, enquanto outro processo gravava com `fsync` no mesmo volume. Com 44 blocos/s, 64 blocos cobriam cerca de 1,5 s. A captura de 5 h 25 min registrada no WSL2 tinha terminado pela mesma saturação da fila de 64 blocos.

Até a parada, os dados estavam íntegros. Os nove segmentos passaram na auditoria por arquivo, sem blocos corrompidos; o nono tem 5.122 blocos e a lacuna terminal. Os segmentos 2 a 8 têm exatamente 26.649 amostras por canal em 300 s cada: 88,83 Sa/s entregues, contra 89,11 Sa/s nominais (−0,32%). A diferença é constante, sem lacunas, e reflete o relógio do aparelho em relação ao do host. A taxa nominal da tabela (802 palavras/s) não deve ser usada como base de tempo exata.

Recursos do daemon, amostrados a cada 10 s por 2.335 s: 4,90% de um núcleo (36,5 s de usuário e 78,0 s de sistema, quase tudo nas consultas USB); RSS entre 4,46 e 4,63 MB, sem crescimento; PSS de 1,2 a 1,7 MB; 5 threads; 15,8 MB/h gravados; SoC até 47,7 °C, sem throttling (`0x0`). A thread de USB fez cerca de 720 trocas de contexto por segundo para cerca de 1,6 KB/s de dados (seção 6).

Correção (`cdad2fb7`): a fila percorria todos os slots do anel e fazia cada um crescer até o tamanho do bloco. Assim, a memória retida chegava a capacidade × bloco mesmo com um único bloco em espera. Agora a fila volta ao slot 0 sempre que esvazia, e só crescem os slots usados pelo maior acúmulo. Com o simulador (oito canais Float32, cerca de 33 KB por bloco) e rotação a cada 10 s, o pico de RSS caiu de 321 MB para 30 MB com 4.096 blocos e de 134 MB para 40 MB com 1.024. O padrão passou a 1.024 blocos no daemon e no roteiro de captura; a unidade systemd usa 4.096. Nessas mesmas execuções, a sincronização na rotação levou de 2 a 10 s para segmentos de 6 a 30 MB neste pendrive. Com 64 blocos, o simulador parou por fila cheia em todas as tentativas.

## 6. Custo da aquisição Roll e cadência de consulta

Na captura longa, a thread USB do daemon acordava cerca de 720 vezes por segundo para 1,6 KB/s de dados: depois de cada bloco publicado, o laço consultava o aparelho de novo sem pausa e gravava blocos de cerca de duas linhas. Em `7e009249`, quando a contagem anunciada cabe em um pacote de 64 bytes, o laço espera 30 ms antes da próxima consulta. Contagens maiores continuam drenadas em sequência.

Comparação no Hantek, Raw16, 20 s por sessão, duas repetições por combinação. CPU do processo em segundos (usuário + sistema), trocas de contexto voluntárias e bytes de arquivo por amostra:

| Roll | Antes | Pausa de 30 ms |
|---|---|---|
| Índice 10, oito canais | 0,91–0,99 s; 16,5 mil; 4,27 B | 0,51–0,54 s; 7,8 mil; 3,67 B |
| Índice 10, um canal | 1,39–1,40 s; 22,6 mil; 10,2 B | 0,51–0,54 s; 7,9 mil; 5,0 B |
| Índice 8, um canal | 1,79–1,93 s; 32 mil; 4,5 B | 0,98 s; 15,6 mil; 3,1 B |
| Índice 8, oito canais | 1,45–1,57 s; 25,7 mil; 2,9 B | sem mudança (cada consulta já drena vários pacotes) |

As taxas entregues ficaram iguais em todas as variantes (por exemplo, 88,93–88,95 Sa/s no índice 10 com oito canais e 1.993,2 Sa/s no índice 8 com um canal), sem lacunas. Pausas de 10 e 20 ms foram medidas e ficaram entre as duas colunas. A prévia ao vivo continua recebendo cerca de 32 blocos/s.

## 7. GUI na tela física

### 7.1. Sessão gráfica e renderização

O Pi roda Wayland com `wayfire` (`DESKTOP_SESSION=LXDE-pi-wayfire`) em uma saída HDMI de 1024×600 a 60,95 Hz, com tela de toque capacitiva USB (`1a86:e2e3`). As capturas de tela foram feitas com `grim` na própria sessão, sem Xvfb nem encaminhamento SSH.

| Plataforma Qt | Backend do Scene Graph | Renderer confirmado por `QSG_INFO` | Quadros/s | Intervalo p50 / p95 / p99 / máx. | CPU do processo | RSS |
|---|---|---|---|---|---|---|
| Wayland (`qt6-wayland`) | OpenGL ES 3.1, laço `threaded` | Broadcom V3D 4.2.14, Mesa 24.2.8 | 31,3 | 32 / 34 / 42 / 47 ms | 46% de um núcleo | 165 MB |
| XCB via Xwayland | OpenGL | V3D 4.2.14 | 31,3 | 32 / 34 / 39 / 46 ms | 44% | 166 MB |
| Wayland | Vulkan (`QSG_RHI_BACKEND=vulkan`, v3dv) | V3D | 31,3 | 32 / 34 / 41 / 45 ms | 42% | 167 MB |
| Wayland | Software (`--software`) | — | não medido | — | 46% | 107 MB |

Condições: modo kiosk, simulador interno com quatro canais, 20 s por linha, com a captura longa da seção 5 em andamento. O renderizador gasta cerca de 1 ms por quadro, e a cadência de cerca de 31 quadros/s vem da atualização dos dados, não da GPU. Com a aquisição pausada, a GUI usou 0,00% de CPU em 15 s. Perfil com `perf` (10 s): metade na thread de renderização, sobretudo no driver Mesa (`libgallium`, 21,5%); na thread principal, o motor QML (15%) e a geração de senoides do próprio simulador (`sinf`, 9,5%). Recolher a tabela de medições não alterou o custo (45,6% contra 47,0%).

### 7.2. Problemas encontrados e corrigidos

| Problema na tela de 1024×600 | Correção |
|---|---|
| `TestQuickSmoke` caía (falha de segmentação) e o aplicativo cairia em qualquer diálogo de arquivo: faltava `Qt.labs.folderlistmodel` | Pacote nas instruções de instalação; limite do teste de 25 para 60 s (`1a1df75a`) |
| Sem `qt6-wayland`, o Qt cai para XCB via Xwayland | `qt6-wayland` nas instruções; o DEB já o recomenda |
| Janela de 1240×780 abria parcialmente fora da tela, sem a barra de ferramentas | Abre maximizada quando o tamanho padrão não cabe (`36576fad`) |
| Barra de título dupla no Wayland (wayfire e Qt) | Decoração do Qt desligada sob wayfire, salvo configuração explícita (`36576fad`) |
| Ícones (⏸, ⛶, emojis) apareciam como quadrados vazios | Dependência de `fonts-symbola` (`36576fad`) |
| Tabela de medições ocupava linhas com canais desligados e cortava os ativos | Só canais ativos ocupam linha (`36576fad`) |
| Diálogo de serviço branco; rótulos de caixas de seleção e campos de relatório ilegíveis | Paleta do tema nos três diálogos (`a17c1830`) |
| Toque duplo na forma de onda não restaurava zoom e deslocamento | Restauração movida para a área que recebe o toque, com teste (`c4ee0629`) |

### 7.3. Modo kiosk

`hantek_quick --kiosk --no-cursor` ocupou os 1024×600 sem decoração e sem cursor. A interação usou uma tela de toque virtual criada com `uinput` (`python3-evdev`): os toques passam pelo kernel, libinput, wayfire e Qt, como os do painel, mas continuam sendo **eventos sintéticos**. Toque com o dedo no painel real fica para o operador.

Verificados por toque sintético na tela física: menu de funções, análise (FFT com espectro ao vivo, MATH, X–Y, REF), cursores T/V com leituras, diagnóstico veicular, editor do gerador (sem ativar as saídas), configuração do serviço, sessões, relatórios (com rolagem por arraste até o botão de exportar), diálogo de abrir captura, preferências, recolher o painel de canais (a área da forma de onda passa a cerca de 920 px), zoom por botão, deslocamento por arraste, toque duplo para restaurar e o botão que alterna entre kiosk e janela. Todos os diálogos couberam na tela. Os diálogos fecham com um toque fora deles. O diálogo de arquivos é o não nativo do Qt, em tema claro, e abre no diretório de trabalho.

Limitações: os campos numéricos com botões − e + não têm teclado na tela, então valores grandes exigem muitos toques; o teclado numérico existe só no nível de disparo USB. O gesto de pinça não foi testado (a tela virtual tem um só ponto de contato).
