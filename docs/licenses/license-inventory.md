# Inventário de licenças e componentes de terceiros

Revisado em 28/11/2026 contra o checkout `7c7c2805`, o `CMakeLists.txt`, o submódulo `vendor/googletest`, o workflow `.github/workflows/ci.yml` e os scripts `tools/package_linux.sh` e `tools/deploy_windows.ps1`. A procedência de capturas, padrões, imagens e outros materiais do repositório está em [`provenance.md`](provenance.md).

Este documento descreve o que o repositório contém e o que as regras de build e empacotamento copiam. Ele não substitui uma revisão jurídica. As lacunas conhecidas estão na seção 5.

## 1. Código do projeto

| Item | Valor |
|---|---|
| Licença | MIT (`SPDX-License-Identifier: MIT`) |
| Texto | [`LICENSE`](../../LICENSE) |
| Atribuição | `Copyright (c) 2026 LibreScope1008C Contributors` |
| Instalação | `share/librescope/licenses/LICENSE` em todos os pacotes CPack |

O código foi escrito para este projeto a partir de capturas USB, análise do software original, ensaios com o equipamento e consulta a implementações abertas listadas em [`upstream-sources.md`](../reverse-engineering/upstream-sources.md). O projeto não documenta um processo formal de *clean room* com equipes separadas. Nenhum arquivo dessas implementações de referência está versionado neste repositório.

## 2. Componentes de terceiros

### 2.1. Resumo

| Componente | Origem e revisão | Licença (SPDX) | Texto no repositório | Uso | Ligação | Distribuído nos pacotes |
|---|---|---|---|---|---|---|
| json11 | [dropbox/json11](https://github.com/dropbox/json11), commit `2df9473fb3605980db55ecddf34392a2e832ad35` (25/03/2020; repositório arquivado) | MIT | [`vendor/json11/LICENSE.txt`](../../vendor/json11/LICENSE.txt) | Manifestos, documentos de sessão, perfis de sonda, saídas JSON de CLI | Fonte compilada em `hantek_core` (estática) | Sim, em todos os executáveis; licença instalada como `json11-LICENSE.txt` |
| Núcleo RPC adaptado de cpp-webview-gui | [Fabio3rs/cpp-webview-gui](https://github.com/Fabio3rs/cpp-webview-gui), arquivos `src/app/binary_rpc.h` e `src/app/wire_codec.h` | MIT | [`docs/licenses/cpp-webview-gui-LICENSE.txt`](cpp-webview-gui-LICENSE.txt) | Codec, framing e dispatch do RPC binário (`include/hantek/rpc/`) | Header-only, compilado no daemon e no cliente Qt | Sim, como código compilado; o texto da licença ainda não é instalado (pendência P1) |
| libusb-1.0 | Linux: pacote do sistema via `pkg-config` (1.0.27 no Ubuntu 24.04 deste checkout). Windows: SDK oficial [v1.0.30](https://github.com/libusb/libusb/releases/tag/v1.0.30) | LGPL-2.1-or-later | [`vendor/libusb/COPYING`](../../vendor/libusb/COPYING) | Transporte USB (`hantek_usb`) | Dinâmica nos builds do `CMakeLists.txt` | Windows: `libusb-1.0.dll` e `libusb-COPYING.txt`. Linux: dependência de pacote, não copiada |
| Qt | Instalação do sistema ou do Qt Online Installer; versões exercitadas na seção 2.4 | LGPL-3.0-only (ou GPL-2.0/GPL-3.0, ou comercial) | [`vendor/qt/`](../../vendor/qt/) (LGPL-3.0, GPL-3.0, Qt GPL Exception 1.0) | GUI opcional e cliente RPC Qt | Dinâmica | Windows: DLLs, plugins e módulos QML copiados por `windeployqt`. Linux: dependências de pacote |
| GoogleTest | Submódulo [google/googletest](https://github.com/google/googletest), commit `a46a6012a133c7c0929fdae55b321c2fe65f3c5f` (16/11/2026, sem tag; `git describe` reporta `release-1.8.0-3755-ga46a6012`) | BSD-3-Clause | `vendor/googletest/LICENSE` | Apenas `test_gtest_all` | Fonte compilada no executável de teste | Não |
| Runtime MinGW-w64 (GCC) | `libstdc++-6.dll`, `libgcc_s_*-1.dll` do compilador usado no build Windows | GPL-3.0-or-later WITH GCC-exception-3.1 | Não versionado; copiado de `<mingw>/licenses/gcc` quando o diretório existe | Runtime C++ dos executáveis MinGW | Dinâmica | Sim, no ZIP Windows MinGW |
| winpthreads (MinGW-w64) | `libwinpthread-1.dll` do compilador usado | MIT AND BSD-3-Clause ([COPYING oficial](https://github.com/mingw-w64/mingw-w64/blob/master/mingw-w64-libraries/winpthreads/COPYING)) | Não versionado; copiado de `<mingw>/licenses/winpthreads` quando existe | Threads do runtime MinGW | Dinâmica | Sim, no ZIP Windows MinGW |

### 2.2. json11

- **Arquivos:** `vendor/json11/json11.cpp`, `json11.hpp` e `LICENSE.txt`. O cabeçalho MIT original da Dropbox é mantido em `json11.cpp`.
- **Revisão:** `2df9473f`, o último commit do repositório upstream, que está arquivado. A revisão também é citada em [`local-service.md`](../architecture/local-service.md).
- **Alterações locais**, conferidas por `diff` com a revisão upstream em 28/11/2026:
  - `json11.hpp` e `LICENSE.txt` são idênticos ao upstream.
  - `json11.cpp` inclui `<cstdint>` desde a importação (`b251149f`).
  - `8d0909f4` copia em bloco os trechos de string sem escape e passa a conferir o tamanho restante antes de detectar U+2028/U+2029.
  - `7c7c2805` troca `snprintf("%.17g")` por `std::to_chars` e `strtod` por `std::from_chars`, tornando números independentes de `LC_NUMERIC`. As linhas alteradas estão marcadas com `LibreScope:`.
- **Uso atual:** o RPC entre daemon e GUI não usa JSON desde a migração para o RPC binário ([`rpc-refactoring.md`](../architecture/rpc-refactoring.md)). O json11 continua nos manifestos `*.manifest.json`, nos documentos de sessão e perfis de sonda e nas saídas JSON de `--inspect-*`, `--audit`, `--scan-gaps`, `--rpc-schema` e `librescope_doctor --json`.

### 2.3. Núcleo RPC adaptado de cpp-webview-gui

- **Arquivos locais:** `include/hantek/rpc/wire.hpp`, `frame.hpp`, `rpc.hpp` e `schema.hpp`. O cabeçalho de `wire.hpp` identifica a origem, a licença e as extensões locais. `rpc.hpp` cita a origem do esquema de identificadores FNV-1a.
- **Origem:** `src/app/binary_rpc.h` e `src/app/wire_codec.h` do repositório público cpp-webview-gui, do mesmo autor, sob MIT (`Copyright (c) 2025 Fabio R. Sluzala`).
- **Revisão:** o commit de importação (`4d150410`, 27/11/2026) não registrou o hash usado. Em 28/11/2026, a API do GitHub indicou que a última alteração dos dois arquivos de origem antes dessa data foi `37c127ff0fea0db93c42c25ca8840a47cb466236` (24/09/2026). A cópia da licença neste diretório foi obtida dessa revisão. A identificação é inferida pelo histórico e não foi registrada no momento da adaptação.
- **Alterações locais:** inteiros de 8 a 64 bits, float32, enums validados, `std::array`, transferência em bloco de vetores numéricos, views emprestadas, cabeçalho de frame de 20 bytes, `FrameAssembler`, `Dispatcher` com detecção de colisão de identificadores e remoção da dependência de Qt (mensagem do commit `4d150410`).

### 2.4. Qt

Módulos usados pelo `CMakeLists.txt` atual:

| Módulo | Alvos |
|---|---|
| Core, Gui, Network, Concurrent | `hantek_acquisition_client`, `hantek_presentation` |
| Qml, Quick, QuickControls2 | `hantek_quick`, `test_quick_smoke` |
| Widgets | `hantek_gui` e `test_gui_smoke` (frontend legado, fora das regras de instalação) |
| Test | `test_quick_smoke`, quando disponível |

Importações QML: `QtQuick`, `QtQuick.Controls`, `QtQuick.Layouts` e `QtQuick.Dialogs`.

Versões efetivamente usadas segundo os registros:

| Ambiente | Versão | Fonte |
|---|---|---|
| CI Windows e builds Windows registrados | Qt 6.7.0 MinGW 64 bits | `ci.yml`, [`consolidation-evidence.md`](../goal/consolidation-evidence.md) |
| Ubuntu 24.04 (CI, WSL2, DEB) | Qt 6.4.2 dos pacotes Ubuntu | `consolidation-evidence.md` |
| Build local desta revisão | Qt 6.11.1 | Seção "Verificações" do [README](../../README.md#8-verificações-desta-revisão) |

Os módulos acima são oferecidos pela Qt Company sob LGPL-3.0-only, GPL-2.0-only, GPL-3.0-only ou licença comercial ([Qt licensing](https://doc.qt.io/qt-6/licensing.html)). O projeto usa a opção LGPL-3.0 com ligação dinâmica. O diretório `vendor/qt/` contém os textos LGPL-3.0, GPL-3.0 (o LGPL-3.0 é um conjunto de permissões adicionais sobre o GPL-3.0) e a Qt GPL Exception 1.0. No Windows, o CPack instala esses textos em `share/librescope/licenses/qt`.

O `windeployqt` também copia plugins e módulos QML que podem incluir componentes de terceiros embutidos no próprio Qt. Os avisos desses componentes não são coletados (pendência P3). O build com Qt 5 não é suportado: o código usa APIs do Qt 6, como `QPromise`, e falhou ao compilar com Qt 5.15.13 nesta revisão (pendência P6).

### 2.5. libusb

- **Linux:** `pkg_check_modules(libusb-1.0)` ou `find_library(usb-1.0)`, com ligação ao objeto compartilhado do sistema. O DEB declara a dependência `libusb-1.0-0` e não copia a biblioteca.
- **Windows:** `LIBUSB_ROOT` aponta para o SDK oficial extraído. MinGW usa a biblioteca de importação `MinGW*/static/libusb-1.0.dll.a` e MSVC usa `VS2022/MS*/dll/libusb-1.0.lib`. Ambos ligam dinamicamente a `libusb-1.0.dll`. O CI baixa `libusb-1.0.30.7z` do release oficial e confere o SHA-256 `7FB1DFEC805B97983763D7D0AE244320DA12ADD1003D4249C96CC4D586398C79`.
- **Texto da licença:** `vendor/libusb/COPYING` tem o mesmo SHA-256 (`5df07007…f62a`) que o `COPYING` da tag `v1.0.30` do repositório oficial.
- **Builds estáticos:** [`rpc-refactoring.md`](../architecture/rpc-refactoring.md) registra builds ARM cruzados de teste com binários estáticos e libusb 1.0.27 sem udev. Essa configuração não está no `CMakeLists.txt` e não gera pacote. A distribuição de um binário com libusb estática exigiria atender ao LGPL-2.1, seção 6, por exemplo fornecendo os objetos para religação.

### 2.6. GoogleTest

O submódulo é usado somente se `vendor/googletest/googletest` existir. Ele compila `test_gtest_all`, que não é instalado. A maioria dos testes do projeto usa executáveis próprios ou scripts Python e não depende do GoogleTest.

## 3. O que cada regra de empacotamento copia

| Regra | Conteúdo de terceiros | Avisos incluídos |
|---|---|---|
| CPack ZIP Windows (`cmake --install` / `cpack`) | `libusb-1.0.dll`; com MinGW, `libstdc++-6.dll`, `libwinpthread-1.dll` e `libgcc_s_{seh,dw2,sjlj}-1.dll` encontrados no diretório do compilador; Qt via `windeployqt --qmldir qml` | `LICENSE`, `json11-LICENSE.txt`, `libusb-COPYING.txt`, `licenses/mingw/{gcc,winpthreads}` quando existem na distribuição MinGW, `licenses/qt/` |
| CPack DEB/TGZ Linux | Somente executáveis do projeto, regra udev, roteiro de soak | `LICENSE`, `json11-LICENSE.txt`. Qt e libusb são dependências do pacote |
| `tools/deploy_windows.ps1` | Executáveis, Qt via `windeployqt`, `libusb-1.0.dll`, arquivos `.amr` de `Hantek1008C/Auto/wfm` se existirem | Apenas `LICENSE` e `README.md` (pendências P2 e P4) |
| `tools/package_linux.sh` | Executáveis e arquivos `.amr` de `Hantek1008C/Auto/wfm` (obrigatórios para o script terminar) | Nenhum (pendências P2 e P4) |

Os executáveis instalados pelo CPack são `hantek_cli`, `librescope_acqd`, `librescope_recovery`, `librescope_export`, `librescope_doctor`, `hantek_quick` (quando a GUI é compilada) e `librescope_driver` (Windows).

## 4. Ferramentas usadas sem redistribuição

CMake, Ninja, GCC/Clang/MinGW, Python 3 (scripts de teste e auditoria usam a biblioteca padrão; `tools/reverse_engineering/compare_scope_calibration.py` usa `pefile` e `unicorn`), TShark/Wireshark para análise de PCAP e Ghidra para engenharia reversa. Nenhuma delas é copiada para os pacotes. `tools/run_manual_soak.py` e `tools/audit_soak_manifest.py` são do projeto e são instalados em `share/librescope/soak`.

## 5. Lacunas e pendências

| ID | Pendência | Tipo |
|---|---|---|
| P1 | Instalar `docs/licenses/cpp-webview-gui-LICENSE.txt` junto com as demais licenças, já que o código adaptado é compilado nos executáveis | Empacotamento |
| P2 | `tools/deploy_windows.ps1` e `tools/package_linux.sh` não copiam os textos de licença de libusb, Qt, json11 e runtimes MinGW. O CPack copia; os scripts manuais precisam fazer o mesmo ou ser substituídos pelo CPack | Empacotamento |
| P3 | Coletar os avisos de terceiros dos plugins e módulos QML copiados por `windeployqt` | Empacotamento |
| P4 | Os dois scripts manuais copiam arquivos `.amr` de `Hantek1008C/Auto/wfm`, que vêm da instalação do software do fabricante e não têm licença de redistribuição registrada. Ver [`provenance.md`](provenance.md#4-materiais-do-fabricante-não-versionados) | Empacotamento / procedência |
| P5 | Registrar no próprio repositório a revisão exata de cpp-webview-gui adaptada; a atual é inferida pelo histórico | Procedência |
| P6 | `find_package(QT NAMES Qt6 Qt5 …)` aceita Qt 5, mas o código só compila com Qt 6 | Build |
| P7 | O DEB gráfico declara `qml6-module-qt-labs-folderlistmodel`, que nenhum arquivo QML atual importa | Empacotamento |
| P8 | Os pacotes de distribuição de Qt e libusb no Linux têm seus próprios avisos; o projeto não os replica porque não copia essas bibliotecas | Informativo |
