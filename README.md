# LibreScope1008C

Software livre em C++23 para o osciloscópio USB **Hantek 1008C** (8 canais, VID `0783`, PID `5725`), com foco em aquisição e gravação headless.

## Por que este projeto existe

O LibreScope1008C é um projeto pessoal. O autor precisava usar o Hantek 1008C em um **Raspberry Pi 3B+** e em um **Raspberry Pi 4**, adquirir e gravar sinais sem interface gráfica e analisar as gravações depois. O software do fabricante (`Scope.exe`) roda apenas no Windows e não atende a esse uso.

Essa necessidade define as prioridades:

1. **Aquisição e gravação headless** com `librescope_acqd`: gravações longas, rotação de arquivos, CRC por bloco, auditoria e recuperação após interrupção.
2. **Análise posterior** das gravações: verificação, localização de lacunas, replay e exportação para CSV/TSV.
3. **Interface gráfica opcional** (`hantek_quick`, Qt Quick) para visualizar ao vivo ou em replay, com medições, FFT, MATH, X–Y, cursores, presets automotivos e editor do gerador digital.

O Raspberry Pi é o alvo prioritário. O **Pi 4** já foi ensaiado fisicamente com o Hantek e a tela de toque (seção 1); o Pi 3B+ ainda não. Windows e Linux x86-64 também são suportados, porque o desenvolvimento e boa parte dos ensaios com o aparelho aconteceram neles.

O projeto não tem vínculo com a Hantek. Ele foi escrito a partir de capturas USB, da análise do software original e de ensaios com um exemplar do aparelho. O software é fornecido sem garantia, nos termos da [licença MIT](LICENSE).

## 1. Estado atual

Resumo em 28/11/2026 (revisão `7c7c2805`), com a linha do Raspberry Pi 4 atualizada em 02/12/2026. O detalhamento por funcionalidade está na [matriz de funcionalidades](docs/parity/feature-matrix.md) e os ensaios em [`consolidation-evidence.md`](docs/goal/consolidation-evidence.md). Esses ensaios foram registrados durante o desenvolvimento; suas revisões de trabalho e seus artefatos não estão disponíveis no repositório, então servem como registro e não podem ser reproduzidos a partir do checkout.

| Ambiente | Compilação | Testes automatizados | Com o Hantek físico |
|---|---|---|---|
| Windows x64 / x86 (MinGW, Qt 6.7) | Sim | Suíte completa, offscreen | Aquisição, gravação e retomada após falha USB injetada, com WinUSB |
| Linux x86-64 via WSL2 (Ubuntu 24.04, Qt 6.4.2) | Sim | Suíte completa, inclusive ASan/UBSan | Aquisição e gravação com o aparelho encaminhado por USB/IP, incluindo uma captura Roll de cerca de 5 h 25 min |
| Linux x86-64 nativo | Sim (CI e esta revisão) | Suíte completa | Ensaio curto nesta revisão: Triggered, Roll e Scan de 5 s em CH1 com `scripts/linux/check-hantek-usb.sh` (seção 8). Sem gravação longa |
| Raspberry Pi 4 (ARM64, Bookworm) | Nativa, Clang 22 | Suítes headless, de compressão e com GUI no próprio Pi; ASan/UBSan (GCC 12) | Matriz Triggered/Roll/Scan/Single, captura Roll de oito canais por 1 h, GUI na tela de 1024×600 conectada ao serviço ([rodada 1](docs/goal/raspberry-pi4-validation.md), [rodada 2](docs/goal/raspberry-pi4-production-validation-round2.md), 02/12/2026). Toque real e soak de 8 h pendentes |
| Raspberry Pi 3B+ (ARM32) | Cruzada, GCC 13.3 | Suítes headless e com GUI sob QEMU | **Nenhum ensaio** |

Limitações principais:

- **Calibração:** a conversão para volts usa ganho e offset nominais. As tabelas de fábrica são lidas, mas não aplicadas. Nenhuma medida foi aferida com instrumento independente ([calibração](docs/architecture/traceable-calibration-and-probes.md)).
- **Gerador D0–D7:** upload, leitura de volta e comandos de saída foram confirmados no protocolo; a saída elétrica não foi medida.
- **Toque e desempenho gráfico:** exercitados com entrada sintetizada e renderização offscreen/Xvfb, sem tela física.
- **Funções automotivas:** testadas com sinais sintéticos e o sinal de referência interno do aparelho, sem veículo ou sensor real.
- **Ensaio de oito horas:** mantido como [procedimento manual](docs/goal/manual-usb-soak.md), fora dos critérios de aceite atuais.

## 2. Uso headless

### 2.1. Dependências

- Compilador com C++23: builds completos registrados com GCC 13.1 (MinGW), 13.3 e 14.2 e Clang 23.1.2. GCC 12 ou anterior não foi testado.
- CMake ≥ 3.20 (mínimo declarado no `CMakeLists.txt`) e Ninja.
- libusb-1.0: 1.0.27 (Ubuntu 24.04) e 1.0.30 (Windows) foram usadas.
- Python 3: opcional; exigido apenas quando `-DLIBRESCOPE_TEST_PYTHON_TOOLS=ON` (auditor de manifestos e soak manual).

No Debian, Ubuntu ou Raspberry Pi OS:

```bash
sudo apt install -y build-essential cmake ninja-build pkg-config libusb-1.0-0-dev git python3
```

Observações específicas do Raspberry Pi OS (versão do GCC, glibc dos pacotes cruzados) estão no [guia do Raspberry Pi](docs/architecture/raspberry-pi-compatibility.md).

### 2.2. Compilar sem Qt

```bash
git clone --recurse-submodules https://github.com/Fabio3rs/LibreScope1008C.git
cd LibreScope1008C
cmake --preset headless-release
cmake --build --preset headless-release
ctest --preset headless-release
```

Ou manualmente:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLIBRESCOPE_BUILD_GUI=OFF
cmake --build build
ctest --test-dir build --parallel 4 --output-on-failure
```

`LIBRESCOPE_BUILD_GUI=OFF` impede o CMake de procurar o Qt, mesmo que ele esteja instalado. Sem a opção, a GUI é compilada quando o Qt é encontrado. O build gera `librescope_acqd`, `librescope_recovery`, `librescope_export`, `librescope_doctor`, `hantek_cli` e `amr_validator`. Com `BUILD_TESTING=ON` (padrão), o submódulo `vendor/googletest` é usado automaticamente (ou uma instalação externa com `-DLIBRESCOPE_USE_EXTERNAL_GTEST=ON`); para compilar apenas o produto sem testes nem Google Test, use `-DBUILD_TESTING=OFF`.

Os testes usam diretórios temporários e endpoints IPC próprios, então podem rodar em paralelo e com `--schedule-random`. `LIBRESCOPE_TEST_KEEP_ARTIFACTS=1` preserva os diretórios dos testes (o caminho é impresso). Para compilar e medir os benchmarks sem contenção, habilite `-DLIBRESCOPE_BUILD_BENCHMARKS=ON` e execute `ctest -L benchmark --parallel 1`.

### 2.3. Primeira gravação com o simulador

Não precisa do aparelho. O simulador gera senoides a 200 kSa/s por canal e grava em volts (Float32).

```bash
mkdir -p ~/gravacoes
./build/librescope_acqd --device sim --channels 2 --duration 3 --rotate-seconds 1 \
    --output ~/gravacoes/teste.lsrec --verify
```

Com rotação, o daemon cria `teste_part0001.lsrec`, `teste_part0002.lsrec`, … e o manifesto `teste.lsrec.manifest.json`. Sem `--rotate-*`, grava um único arquivo no caminho de `--output`. O arquivo é criado com exclusividade; use `--overwrite` para substituir um existente.

### 2.4. Gravar com o Hantek

Condições: aparelho conectado, permissão USB e nenhum outro programa usando o osciloscópio.

1. **Permissão no Linux.** Execute `sudo bash udev/install_udev.sh`, inicie uma nova sessão e reconecte o aparelho. No Windows, associe o WinUSB ([guia de instalação](docs/setup/portable-installation-and-usb-guide.md)).
2. **Diagnóstico.** `./build/librescope_doctor` enumera o aparelho sem abri-lo. `./build/librescope_doctor --protocol` também abre a interface e consulta o firmware.
3. **Gravação contínua** em Roll, oito canais, contagens ADC brutas, segmentos de cinco minutos e reserva de 1 GiB de disco:

```bash
./build/librescope_acqd --device usb --mode roll --channel-mask 255 --storage raw \
    --duration 0 --rotate-seconds 300 --disk-reserve-bytes 1073741824 --sync-on-close \
    --output ~/gravacoes/sessao.lsrec
```

`--duration 0` grava até **Ctrl+C** (ou `SIGTERM`), que drena a fila, fecha o segmento com trailer e publica o manifesto final. Outras opções úteis: `--range CH=400mV|2.5V|20V`, `--probe CH=10X`, `--invert CH`, `--mode triggered|scan`, `--single`, `--trigger-level`, `--queue-blocks`, `--queue-policy stop|drop|block`. `--describe-rate` mostra a taxa efetiva sem gravar. Em Roll com oito canais, o índice de taxa padrão (10) entrega cerca de 89 Sa/s por canal (`--describe-rate`). A lista completa está em `librescope_acqd --help`.

Com `--sync-on-close`, o `fsync` de cada segmento rotacionado roda numa thread própria, para que um pendrive lento não trave a gravação. A garantia vale só para segmentos já sincronizados: o manifesto só sai `final: true` se todas as sincronizações deram certo, e uma queda de energia ainda pode levar o que estava no cache do kernel. A fila padrão tem 4.096 blocos com teto de RAM automático ([fila e memória](docs/architecture/queue-and-memory-budget.md)).

`--storage raw` exige `--device usb` e preserva as contagens de 0 a 4095 junto com a faixa de cada canal, permitindo reconverter depois. Se a USB falhar durante a gravação, o daemon tenta reabrir o aparelho e retoma no mesmo arquivo, marcando uma lacuna auditável. Isso foi exercitado com desconexão e reconexão USB/IP no WSL2; retirar o cabo ou cortar a alimentação ainda não foi testado.

Para conferir o caminho completo com o aparelho em Triggered, Roll e Scan, use `scripts/linux/check-hantek-usb.sh ./build/librescope_acqd /tmp` ([serviço local](docs/architecture/local-service.md)).

### 2.5. Verificar uma gravação

```bash
# Um segmento: estrutura, CRC, trailer e lacunas
./build/librescope_recovery --audit ~/gravacoes/sessao_part0001.lsrec
./build/librescope_acqd --verify-file ~/gravacoes/sessao_part0001.lsrec
./build/librescope_acqd --inspect-file ~/gravacoes/sessao_part0001.lsrec   # cabeçalho em JSON
./build/librescope_acqd --scan-gaps ~/gravacoes/sessao_part0001.lsrec      # lacunas em JSONL

# A sessão inteira, pelo manifesto
python3 tools/audit_soak_manifest.py --min-span-seconds 0 \
    ./build/librescope_acqd ~/gravacoes/sessao.lsrec.manifest.json
```

O auditor sai com código diferente de zero se houver CRC inválido, sequência incoerente, lacunas não esperadas (`--expected-gaps N`) ou manifesto não final. `--expected-storage raw|volts` e `--expected-channel-mask` conferem a configuração. Para uma sessão ainda em andamento, use `--checkpoint`.

### 2.6. Recuperar e exportar

```bash
# Recupera os blocos válidos de um segmento interrompido, sem alterar o original
./build/librescope_recovery ~/gravacoes/sessao_part0003.lsrec ~/gravacoes/recuperado.lsrec

# Reconstrói o manifesto de uma sessão sem manifesto final
./build/librescope_recovery --rebuild-manifest ~/gravacoes/sessao.lsrec --skip-damaged \
    > ~/gravacoes/sessao.recuperado.manifest.json
# Audita o que sobrou; aceita um último segmento rompido no meio de um bloco
python3 tools/audit_soak_manifest.py --checkpoint --allow-interrupted-tail --min-span-seconds 0 \
    ./build/librescope_acqd ~/gravacoes/sessao.recuperado.manifest.json

# Exporta pelo manifesto ou por um segmento
./build/librescope_export ~/gravacoes/sessao.lsrec.manifest.json -o sessao.csv --channels 1,2
./build/librescope_export ~/gravacoes/sessao.lsrec.manifest.json -o trecho.csv \
    --start 100000 --count 5000 --time-ref absolute
```

Formatos de exportação: `csv` (padrão), `tsv`, `amr` e `scope-csv` (compatível com o `Scope.exe` 1.0.30; exige `--scope-template` com um CSV do próprio `Scope.exe`, de onde copia CLOCK, PROBE e VOLTDIV). O CSV traz cabeçalho de metadados, coluna de tempo e a coluna `Gap`, que vale 1 na primeira amostra após cada lacuna. O TSV atual contém só os valores dos canais, sem tempo nem `Gap`. `--time-ref absolute` usa o relógio do host gravado no arquivo, sem garantia de UTC. Também é possível exportar sessões DRC/DFR do software original com `--drc-csv` e `--drc-session-csv`. Detalhes: [formato de gravação](docs/architecture/recording-format.md), [durabilidade e recuperação](docs/architecture/capture-durability-and-recovery.md), [exportação](docs/architecture/streaming-export.md).

### 2.7. Serviço local para clientes

```bash
./build/librescope_acqd --serve librescope ~/gravacoes
```

O serviço inicia ocioso e grava no diretório informado, que precisa existir. A GUI ou outro cliente configura e inicia a aquisição pelo RPC binário local (socket Unix no Linux, named pipe no Windows). A gravação continua se o cliente desconectar. Ctrl+C drena e verifica a gravação ativa antes de sair. Vários serviços podem coexistir com nomes diferentes. Protocolo, endpoints e múltiplas instâncias: [serviço local](docs/architecture/local-service.md).

## 3. Interface gráfica opcional

### 3.1. Compilar

Requer Qt 6 com os módulos Core, Gui, Network, Concurrent, Qml, Quick e QuickControls2. Foram usados Qt 6.4.2, 6.7.0 e 6.11.1. O Qt 5 não compila; se o CMake informar `Found Qt 5`, aponte o Qt 6 com `-DCMAKE_PREFIX_PATH=/caminho/do/qt6`.

Linux (lista do CI Ubuntu 24.04):

```bash
sudo apt install -y qt6-base-dev qt6-base-dev-tools qt6-declarative-dev \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-templates \
    qml6-module-qtquick-layouts qml6-module-qtquick-window qml6-module-qtquick-dialogs \
    qml6-module-qt-labs-folderlistmodel qml6-module-qtqml-workerscript libgl1-mesa-dev \
    qt6-wayland fonts-symbola
cmake -S . -B build-gui -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-gui
./build-gui/hantek_quick
```

Windows (MinGW, como no CI): instale Qt 6.7 MinGW, extraia o [SDK libusb 1.0.30](https://github.com/libusb/libusb/releases/tag/v1.0.30) e informe-o com `LIBUSB_ROOT`.

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLIBUSB_ROOT=C:\caminho\libusb-1.0.30
cmake --build build
```

Os smokes da GUI rodam sem tela com `QT_QPA_PLATFORM=offscreen ctest --test-dir build-gui` (o CI Linux usa `xvfb-run`).

### 3.2. Usar

- **Simulador:** sinal gerado no próprio processo, para conhecer a interface.
- **Serviço local:** conecta ao `librescope_acqd --serve`; a fonte (simulador ou USB) é escolhida no painel **Aquisição**. É o único caminho da GUI até o aparelho.
- **Replay:** abre LSREC, manifestos de sessão, AMR, DRC/DFR e CSV gravados.

Opções de `hantek_quick`: `--kiosk`, `--no-cursor`, `--software` (Scene Graph por software), `--endpoint NOME` (ou `LIBRESCOPE_ENDPOINT`) e `--settings ARQUIVO.ini`. O backend gráfico do Qt pode ser escolhido com `QSG_RHI_BACKEND=opengl|vulkan|d3d11`. Atalhos e telas: [interface consolidada](docs/architecture/consolidated-instrument-ui.md); toque e kiosk: [guia do Pi](docs/architecture/raspberry-pi-touch-kiosk.md).

## 4. Executáveis

| Executável | Função |
|---|---|
| `librescope_acqd` | Aquisição e gravação headless, serviço local (`--serve`), inspeção, verificação e varredura de lacunas |
| `librescope_recovery` | Auditoria, recuperação não destrutiva e reconstrução de manifesto |
| `librescope_export` | Exportação de LSREC, manifestos e DRC/DFR para CSV, TSV, AMR e CSV do Scope.exe |
| `librescope_doctor` | Diagnóstico de sistema, libusb, enumeração, permissão e protocolo |
| `hantek_cli` | Ensaios rápidos com simulador, replay AMR ou USB, e ensaio do gerador digital |
| `hantek_quick` | GUI Qt Quick (opcional) |
| `librescope_driver` | Troca de driver no Windows |

## 5. Formatos

- **LSREC:** formato de gravação do projeto. Os segmentos de sessões com rotação são gravados em v5; um arquivo único sem rotação sai em v4 (com a transformação por canal) ou v3. Os leitores aceitam as versões 1 a 5. Cada bloco tem CRC32, o arquivo termina com trailer verificável e a rotação gera um manifesto JSON ([formato](docs/architecture/recording-format.md), [integridade](docs/architecture/lsrec-v2-integrity.md), [rotação e manifesto](docs/architecture/capture-rotation-and-manifest.md)).
- **Do software original:** leitura de AMR, SQU, RFC, DRC/DFR e CSV do Scope.exe; importação parcial de SET (ajustes verticais) ([formatos legados](docs/reverse-engineering/legacy-formats.md)).
- **JSON:** usado nos manifestos, documentos de sessão, perfis de sonda e saídas de CLI. O RPC entre daemon e GUI é binário.

## 6. Documentação

| Assunto | Documento |
|---|---|
| Matriz de funcionalidades e evidências | [`docs/parity/feature-matrix.md`](docs/parity/feature-matrix.md) |
| Registro de ensaios (atual) | [`docs/goal/consolidation-evidence.md`](docs/goal/consolidation-evidence.md) |
| Raspberry Pi | [`raspberry-pi-compatibility.md`](docs/architecture/raspberry-pi-compatibility.md), [`raspberry-pi-touch-kiosk.md`](docs/architecture/raspberry-pi-touch-kiosk.md) |
| Instalação, udev, WinUSB e doctor | [`docs/setup/portable-installation-and-usb-guide.md`](docs/setup/portable-installation-and-usb-guide.md) |
| Serviço e RPC | [`local-service.md`](docs/architecture/local-service.md), [`rpc-refactoring.md`](docs/architecture/rpc-refactoring.md) |
| Ensaio manual de oito horas | [`docs/goal/manual-usb-soak.md`](docs/goal/manual-usb-soak.md) |
| Protocolo USB e engenharia reversa | [`docs/reverse-engineering/`](docs/reverse-engineering/) |
| Licenças e procedência | [`license-inventory.md`](docs/licenses/license-inventory.md), [`provenance.md`](docs/licenses/provenance.md) |
| Registros históricos (rodada anterior de G40) | [`progress.md`](docs/goal/progress.md), [`final-parity-audit-report.md`](docs/parity/final-parity-audit-report.md) |

Os registros históricos mantêm os vereditos e números da rodada de 24/11/2026. Eles foram reabertos e não descrevem o estado atual.

## 7. Licença

Código do projeto sob a [licença MIT](LICENSE). Componentes de terceiros (json11, código RPC adaptado de cpp-webview-gui, libusb, Qt, GoogleTest e runtimes MinGW) e o que cada pacote inclui estão no [inventário de licenças](docs/licenses/license-inventory.md).

## 8. Verificações desta revisão

Executadas em 28/11/2026, em Linux Mint 22.1 (base Ubuntu 24.04) x86-64 nativo, Clang 23.1.2, sobre `7c7c2805` (somente documentação alterada depois):

- Build headless `-DLIBRESCOPE_BUILD_GUI=OFF` Release: 48/48 testes CTest passaram.
- Build com GUI e Qt 6.11.1 Release: 69/69 testes passaram com `QT_QPA_PLATFORM=offscreen`.
- Com Qt 5.15.13 do sistema, o CMake configurou a GUI e a compilação falhou (`QPromise`, `QFileInfo::filesystemFilePath`).
- Os comandos das seções 2.3, 2.5 e 2.6 foram executados com o simulador, incluindo gravação contínua encerrada por `SIGINT`, auditoria do manifesto, recuperação de um segmento truncado e exportação.
- Antes da regra udev, o comando USB da seção 2.4 passou pelo parser e parou em `Access denied`. Depois de `udev/install_udev.sh`, com o usuário no grupo `plugdev`, `librescope_doctor --protocol` abriu o aparelho sem `sudo` e leu o firmware ARM 1.9 (libusb 1.0.27, kernel 6.14).
- `scripts/linux/check-hantek-usb.sh` com o Hantek físico em USB nativo: Triggered Normal a 800 kSa/s (165 blocos, 660.000 amostras), Roll a 401 Sa/s nominais (474 blocos, 1.990 amostras) e Scan a 800 Sa/s (301 blocos, 3.984 amostras), CH1 em ±20 V e Raw16. Todos passaram em `--verify-file`, sem lacunas, overruns ou perdas de fila. CH1 estava ligado à saída de calibração (onda quadrada) do próprio osciloscópio, segundo o autor. O CSV mostrou 1.000 Hz (período de 800 amostras em Triggered) e níveis nominais de cerca de 1,68 e −0,28 V. Roll e Scan amostram esse sinal abaixo da taxa de Nyquist. Ensaio de 5 s por modo, sem gravação longa, sem rotação e sem instrumento independente.
- Com o mesmo sinal, a conferência amostra a amostra de Triggered (um canal), Scan e Roll de oito canais com rotação não encontrou amostras perdidas ou duplicadas. Em Triggered a 400 e 200 kSa/s com quatro ou mais vias, as últimas palavras de cada janela podem vir da volta anterior do buffer do aparelho ou com código 0. A captura do software do fabricante mostra o mesmo. O LibreScope descarta as varreduras afetadas: uma com quatro vias e duas com seis ou oito ([registro](docs/goal/consolidation-evidence.md#palavras-da-volta-anterior-no-fim-da-janela-triggered-28112026)).

Afirmações sobre Windows, WSL2, ARM e o aparelho vêm dos registros citados, não de execução nesta revisão.
