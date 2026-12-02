# Raspberry Pi: guia e estado da validação

O Raspberry Pi 3B+ e o Raspberry Pi 4 são os alvos prioritários do projeto. O uso pretendido é adquirir e gravar com o Hantek 1008C em modo headless e analisar as gravações depois, no próprio Pi ou em outra máquina. A GUI é opcional.

**Estado em 28/11/2026:** nenhuma execução em Raspberry Pi físico foi registrada. O que existe são builds cruzados para ARM64 e ARM32 executados sob QEMU em um PC x86-64, e ensaios com o Hantek físico em PCs x86-64. As instruções abaixo combinam o que foi verificado nesses ambientes com o que ainda precisa ser confirmado no Pi.

## 1. Evidência disponível

| Afirmação | Tipo de evidência | Condições e limites | Fonte |
|---|---|---|---|
| O build headless compila para ARM64 e ARM32 | Compilação cruzada | GCC 13.3, binários estáticos, libusb 1.0.27 sem udev | [`rpc-refactoring.md`](rpc-refactoring.md#testes) |
| A suíte headless passa em ARM64 e ARM32 | Teste automatizado sob QEMU user mode | 39/39 em cada arquitetura, no WSL2 | `rpc-refactoring.md` |
| O build com GUI Qt Quick passa em ARM64 e ARM32 | Teste automatizado sob QEMU, Qt offscreen | Qt 6.4.2 multiarch do Ubuntu, 60/60 em cada arquitetura | `rpc-refactoring.md` |
| O DEB headless ARM64 grava, verifica, recupera e exporta | Execução emulada do pacote extraído | Ubuntu 24.04 como sysroot; binários exigem glibc 2.38 e `GLIBCXX_3.4.32`; dispositivo simulado | [`consolidation-evidence.md`](../goal/consolidation-evidence.md) (C20) |
| O exportador e o auditor ARM64 leem capturas físicas | Execução emulada sobre arquivos gravados no x86-64 | CSVs e JSONs idênticos aos do x86-64 | `consolidation-evidence.md` (C04/C09/C20) |
| Aquisição USB com o Hantek | Ensaio físico apenas em x86-64 | Windows com WinUSB, WSL2 com USB/IP e um ensaio curto em Linux nativo (28/11/2026) | `consolidation-evidence.md` |
| Build nativo, testes, USB, gravação, recuperação e GUI no **Pi 4** | Ensaio físico no Pi 4 (8 GB, Bookworm ARM64, Hantek 1008C, tela de 1024×600) | Build nativo com Clang 22; CTest 320/336/462; matriz USB de 15 casos sem perda; soak físico de 1 h em Roll de oito canais com 13 segmentos, 0 gaps, pico de fila 82/4096; GUI ↔ serviço com o Hantek físico; ~31 quadros/s na tela | [`raspberry-pi4-validation.md`](../goal/raspberry-pi4-validation.md), [`raspberry-pi4-production-validation-round2.md`](../goal/raspberry-pi4-production-validation-round2.md) |
| Desempenho no Pi 3B+ | Nenhuma | Os tempos sob QEMU incluem a tradução do emulador e não estimam o Pi | Seção 6 |

No Pi 4, compilar, acessar o Hantek pela libusb nativa, gravar com rotação, verificar, recuperar e exportar foram ensaiados fisicamente (ver os dois relatórios acima). O Pi 3B+ continua sem ensaio.

## 2. Sistema operacional e compilador

O código exige C++23. Builds completos foram registrados com GCC 13.1 (MinGW), 13.3 e 14.2 e, nesta revisão, Clang 23.1.2. O GCC 16.2 e o Clang 23 também compilaram o núcleo RPC no Windows. Nenhum GCC anterior ao 13 foi testado.

- **Raspberry Pi OS baseado em Debian 12 (Bookworm):** o GCC padrão é o 12, abaixo do que foi exercitado. Os binários do DEB cruzado registrado exigem glibc 2.38, e o Bookworm fornece a 2.36. Não use esses pacotes nele.
- **Distribuições com GCC ≥ 13** (por exemplo, Raspberry Pi OS baseado em Debian 13 ou Ubuntu 24.04 para Pi): compatíveis com os compiladores exercitados, mas sem execução registrada no Pi.
- **Pi 3B+:** aceita sistema de 32 bits (ARM32) ou 64 bits (ARM64). As duas arquiteturas têm build e testes sob QEMU. A RAM de 1 GB não foi perfilada com o projeto.

## 3. Percurso headless no Pi

Dependências de build (nomes Debian/Ubuntu):

```bash
sudo apt install -y build-essential cmake ninja-build pkg-config libusb-1.0-0-dev git python3
```

Compile sem Qt, mesmo que ele esteja instalado:

```bash
git clone --recurse-submodules https://github.com/Fabio3rs/LibreScope1008C.git
cd LibreScope1008C
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLIBRESCOPE_BUILD_GUI=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

O submódulo `vendor/googletest` é opcional; sem ele, apenas `GoogleTestSuite` deixa de ser registrado. Em uma placa com pouca RAM, `cmake --build build -j 2` reduz o uso de memória da compilação.

Permissão USB:

```bash
sudo bash udev/install_udev.sh
```

O script instala `udev/99-hantek1008c.rules` (VID `0783`, PID `5725`; a regra também aceita `1008`, cuja procedência não foi confirmada), cria o grupo `plugdev` se necessário e inclui nele o usuário que chamou o `sudo`. Inicie uma nova sessão e reconecte o aparelho. Depois confira com `./build/librescope_doctor`. A regra foi verificada no WSL2 com `udevadm test` e com uma conta sem e com `plugdev` (C15), e em Linux x86-64 nativo em 28/11/2026. Ainda não foi verificada em um Pi.

O fluxo de gravação, verificação e exportação é o mesmo do [README](../../README.md#2-uso-headless). Grave em um cartão SD ou SSD com espaço suficiente e use `--disk-reserve-bytes` para encerrar a gravação antes de esgotar o volume.

## 4. GUI opcional no Pi

Dependências de build da GUI (as mesmas do CI Ubuntu 24.04):

```bash
sudo apt install -y qt6-base-dev qt6-base-dev-tools qt6-declarative-dev \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-templates \
    qml6-module-qtquick-layouts qml6-module-qtquick-window qml6-module-qtquick-dialogs \
    qml6-module-qt-labs-folderlistmodel qml6-module-qtqml-workerscript libgl1-mesa-dev \
    qt6-wayland fonts-symbola
```

```bash
cmake -S . -B build-gui -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-gui
./build-gui/hantek_quick
```

Opções relevantes para o Pi, conferidas em `qml/main.cpp`: `--kiosk` (tela cheia), `--no-cursor`, `--software` (Scene Graph por software), `--endpoint NOME` (serviço local) e `--settings ARQUIVO` (preferências em INI). As plataformas e backends gráficos possíveis são os do Qt: `-platform eglfs` ou `xcb`/`wayland`, e `QSG_RHI_BACKEND=opengl` ou `vulkan`. Nenhuma dessas combinações foi executada em um Pi. A escolha deve ser medida no aparelho:

| Modelo | GPU | Ponto de partida a testar |
|---|---|---|
| Pi 3B+ | VideoCore IV (Mesa `vc4`, OpenGL ES 2.0) | `QSG_RHI_BACKEND=opengl`; `--software` se o driver não atender |
| Pi 4 | VideoCore VI (Mesa `v3d`, OpenGL ES 3.1; Vulkan via `v3dv`) | `QSG_RHI_BACKEND=opengl` ou `vulkan` |

Para gravar no Pi e visualizar na GUI, inicie o daemon com `librescope_acqd --serve librescope DIRETORIO` e selecione **Serviço local** na GUI ([serviço local](local-service.md)). A gravação continua se a GUI for fechada.

## 5. Outros modelos

O Raspberry Pi 5 aparecia na versão anterior deste guia. Ele não é alvo prioritário e não tem nenhuma evidência própria além da arquitetura ARM64 comum.

## 6. Números emulados

Sob QEMU user mode no WSL2 (GCC 13.3 Release, ARM64), o benchmark sintético registrou P95 de 432,6 ms para 20 medidas em oito canais × 250 mil amostras, 49,5 ms para FFT Hann de 65.536 pontos e 8,5 ms para decimação de oito canais × 100 mil amostras. Esses tempos incluem a tradução do QEMU, servem apenas para comparar versões nesse mesmo ambiente e não indicam o desempenho de um Pi. [Registro dos ensaios ARM64](../goal/consolidation-evidence.md#c20--pacote-headless-arm64-emulado)

## 7. Pendências

- Primeiro ensaio no Pi 3B+: build nativo ou instalação de pacote, `librescope_doctor`, gravação USB com rotação, verificação e exportação.
- Pi 4: soak físico de oito horas (o de 1 h passou), toque real no painel (inclusive pinça) e reconexão por retirada do cabo.
- Gerar pacotes ARM com o sysroot da distribuição alvo, em vez do Ubuntu 24.04.
- As units `librescope-record@` e `librescope-serve` passaram em `systemd-analyze verify` no Pi 4, e a de gravação também numa emulação com `systemd-run --user` (reinício após SIGKILL e parada por SIGINT), mas ainda não foram instaladas e habilitadas no boot de um sistema real.
