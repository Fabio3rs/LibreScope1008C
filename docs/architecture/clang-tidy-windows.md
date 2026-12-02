# Primeira rodada de clang-tidy no Windows

O inventário inicial cobriu 135 arquivos C/C++ próprios em um build Ninja de
64 bits. A análise usou a biblioteca padrão e os headers MinGW do build Qt.
Os logs e inventários detalhados ficam em `.work/tidy/`, ignorado pelo Git.

## Ambiente e configuração

| Componente | Versão ou origem |
| --- | --- |
| clang-tidy, clang-format e clang-apply-replacements | LLVM 23.1.3, `C:/winlibsmingw64/bin` |
| Runner | `run-clang-tidy` oficial distribuído no mesmo diretório |
| Python | 3.14.4 via `py -3`, PyYAML 6.0.3 |
| PowerShell, CMake, Ninja e pkgconf | 7.7.0, 4.4.4, 1.13.2 e 3.0.8 |
| Google Test | 1.18.0 de `vendor/googletest` |
| Qt e compilador do build gráfico | Qt 6.7.0 e GCC 13.1.0 de `C:/Qt6/Tools/mingw1310_64` |
| Compilador headless | GCC 16.2.0 de `C:/mingw64_msvcrt_posix/bin` |
| Compressão experimental | Zstd 1.5.7 e LZ4 1.10.0, bibliotecas estáticas locais |

O [`.clang-tidy`](../../.clang-tidy) habilita as famílias `clang-diagnostic`,
`clang-analyzer`, `bugprone`, `cppcoreguidelines`, `modernize`, `performance` e
`readability`. As exclusões seguem a proposta inicial, preservando o estilo
de retorno, nomes curtos usados em DSP e geometria, inicialização explícita
de agregados e contratos de métodos. O filtro de headers limita o relatório
a código do projeto. O filtro do runner seleciona as unidades principais
usando o caminho absoluto do checkout. A confiança `reasonable` na conversão
de loops e o limite de 800 instruções já são padrões nesta versão e foram
removidos da configuração explícita. `--verify-config` aceitou o arquivo,
`--list-checks` listou 409 checks registrados e `clang-format --dump-config`
carregou o `.clang-format` existente.

A base final contém 146 entradas e 144 arquivos distintos. Dos arquivos
distintos, 135 passaram pelo filtro do runner.

| Diretório | Arquivos analisados como unidades principais |
| --- | ---: |
| `src/` | 53 |
| `tests/` | 61 |
| `tools/` | 9 |
| `benchmarks/` | 6 |
| `qml/` | 3 |
| `ui/` | 3 |

O diretório `include/` entra pelos headers das unidades selecionadas. O
filtro deixa de fora código de terceiros e unidades geradas pelo Qt, incluindo
MOC e RCC. A base Windows x64 cobre os alvos de produto, os testes e os
benchmarks habilitados nessa configuração. Os módulos POSIX, probes de
fornecedor x86, alvos libFuzzer e o gerador auxiliar da suíte opcional de
ferramentas Python ficam fora dessa matriz. A bancada empregou captura
simulada e fixtures de gravação.

## Inventário inicial

O build gráfico inicial registrou 464 testes aprovados e dois pulados
porque `LIBRESCOPE_VENDOR_WFM_DIR` estava indefinida. A primeira
configuração com codecs expôs chamadas
POSIX nas suítes de benchmark e caminhos largos do Windows passados a `fopen`
no gravador experimental. O CMake agora compila o núcleo portátil e seus
testes com codecs no Windows. A CLI `benchmark_lsrec_compression` continua
no build com as suítes que dependem de APIs Linux. A abertura experimental
usa o caminho largo e a criação exclusiva do Windows com a mesma sequência
de operações do gravador LSREC.

A primeira tentativa do runner parou ao escrever um caractere fora de
CP1252. A coleta válida usou `PYTHONIOENCODING=utf-8` e registrou 128
arquivos em 319,2 s. Após a correção de portabilidade, outras sete unidades
de compressão foram inventariadas em 54,5 s, antes dos fixes de análise.
As duas passagens terminaram com código de saída zero e sem erros de
parsing. Antes da segunda passagem, os 21 testes de compressão passaram
no CTest do build Qt.

O inventário agregado tem 113.398 avisos emitidos e 20.953 diagnósticos
distintos. A deduplicação usa arquivo, linha, coluna, nível, mensagem e
lista de checks. Em headers compartilhados, 2.144 diagnósticos distintos
apareceram em múltiplas unidades, totalizando 92.445 emissões adicionais.
Os aliases de um diagnóstico contam uma vez no total e uma vez na coluna
de cada check correspondente.

| Grupo mais frequente | Ocorrências únicas iniciais |
| --- | ---: |
| Literais numéricos (`readability-magic-numbers` e seu alias) | 5.794 |
| Acesso a contêineres (`cppcoreguidelines-pro-bounds-avoid-unchecked-container-access`) | 3.518 |
| Chaves em comandos de controle (`readability-braces-around-statements`) | 3.139 |
| Sufixos de literais (`readability-uppercase-literal-suffix`) | 2.230 |
| Índices de arrays (`cppcoreguidelines-pro-bounds-constant-array-index`) | 786 |
| Conversões implícitas para booleano (`readability-implicit-bool-conversion`) | 664 |
| Aritmética de ponteiros (`cppcoreguidelines-pro-bounds-pointer-arithmetic`) | 575 |

Os headers `samples.hpp`, `capture_format.hpp` e `packets.hpp`
concentraram 21.210, 11.770 e 10.608 avisos emitidos, respectivamente.
O JSON do inventário contém os totais de todos os checks e arquivos.
O TSV registra local, mensagem e multiplicidade de cada diagnóstico.

## Comparação final

A segunda análise completa terminou em 317,3 s com código de saída zero.
O conjunto de caminhos coincide com a união das duas passagens iniciais.

| Métrica | Inicial | Final |
| --- | ---: | ---: |
| Unidades principais | 135 | 135 |
| Erros de parsing | 0 | 0 |
| Avisos emitidos | 113.398 | 112.602 |
| Diagnósticos distintos | 20.953 | 20.858 |
| Diagnósticos distintos repetidos entre unidades | 2.144 | 2.131 |
| Emissões adicionais de headers compartilhados | 92.445 | 91.744 |
| `modernize-use-scoped-lock` distintos | 249 | 218 |
| `performance-unnecessary-copy-initialization` distintos | 14 | 0 |
| `readability-redundant-string-init` distintos | 6 | 0 |
| `clang-analyzer-deadcode.DeadStores` distintos | 5 | 0 |
| `bugprone-use-after-move` distintos | 5 | 0 |
| `performance-move-const-arg` distintos | 4 | 1 |
| `clang-analyzer-optin.cplusplus.VirtualCall` distintos | 2 | 0 |

O inventário comparativo está em `clang-tidy-baseline-all.json` e
`clang-tidy-final.json`. Os arquivos `clang-tidy-compare-checks.tsv`,
`clang-tidy-compare-unique_by_check.tsv` e `clang-tidy-compare-files.tsv`
contêm o detalhamento por check e por arquivo.

## Correções

- O primeiro grupo automático trocou uma comparação de tamanho por `empty()`
  e simplificou seis inicializações de `std::string`. Nos agregados públicos,
  as chaves vazias mantêm o inicializador do membro e evitam avisos em
  inicializações designadas. O CTest do build Qt registrou 485 aprovações e
  dois testes opcionais AMR pulados.
- O segundo grupo aplicou 14 referências constantes em locais onde o objeto
  referenciado vive até o fim do uso e converteu 31 guardas de um único
  mutex para `std::scoped_lock` no editor de padrões e nos motores de
  apresentação. Cada guarda continua no escopo original. O CTest padrão
  registrou 485 aprovações e dois testes opcionais AMR pulados.
- A apresentação remota agora confirma que as duas sequências de uma lacuna
  concluída estão presentes antes de usá-las. O renderer Widgets evita
  divisão por zero com largura nula e alarga a largura antes da
  multiplicação.
- O caminho de prévia move o lote invertido que já possui, após a submissão
  de gravação, e copia o lote de entrada quando não houve inversão. A
  revisão da prévia também pode ser movida quando o estado já é conhecido.
  Foram removidos um `std::move` sem efeito, um avanço de índice descartado
  e variáveis antigas de inicialização do Qt em testes.
- Os destruidores dos backends chamam explicitamente o fechamento da própria
  classe. Cinco supressões locais documentam as asserções que exercitam o
  estado de leitores e gravadores após a transferência de propriedade.
  Um teste de compressão verifica criação exclusiva em caminho Unicode e
  confirma que uma segunda abertura preserva os bytes do arquivo existente.

## Triagem de includes e avisos remanescentes

`misc-include-cleaner` foi executado separadamente nas 135 unidades com
zero erros. Reportou 2.784 avisos em 231,4 s. As sugestões incluíram o uso
de `std::move`, `std::array` e `std::vector` por inclusão transitiva. Foram
adicionados os headers padrão para usos confirmados no simulador e na
apresentação e retirados dois headers padrão sem uso direto na aquisição.
A análise também marcou `windows.h` como supérfluo e indicou declarações
Win32 como ausentes no mesmo arquivo. O SDK Win32 expõe esses símbolos via
headers de entrada. Headers Qt, macros de teste e branches de plataforma
exigem confirmação equivalente antes da remoção.
Os quatro arquivos editados foram reavaliados em
`clang-tidy-include-cleaner-review.log`.

Os grupos mais frequentes continuam habilitados. Parte dos literais
representa constantes USB e campos LSREC, para os quais a auditoria
precisa considerar o contrato binário. Os avisos de limites, alinhamento e
conversão de sinal exigem examinar os limites de índices e buffers e as
promoções usadas em DSP, CRCs e filtros reversíveis. Foram mantidos
também os avisos que pedem mudanças mais amplas de estilo, layout de tipos
e assinaturas. Um exemplo é a proposta de reordenar campos do catálogo para
reduzir padding. A análise completa continua disponível para essas revisões.

## Validação no Windows

| Configuração final | Aprovados | Pulados | Tempo CTest |
| --- | ---: | ---: | ---: |
| Qt Quick e Widgets, GCC 13.1.0 | 486 | 2 | 50,04 s |
| Headless, GCC 16.2.0 | 345 | 0 | 29,84 s |

Cada configuração passou nos 22 testes experimentais Zstd/LZ4, incluindo
a regressão de criação exclusiva. O CTest executou os casos Google Test de
RPC, gravação, recuperação e rotação. No build gráfico, também passaram
`LocalServiceTest.RoundTripAndLimits` e `TestQuickSoftwareSmoke`. Os
casos de rotação e recuperação verificaram gravações com gaps, ordem de
manifestos, metadados e preservação de amostras.
Os logs principais são `build-qt-final.log`, `build-headless-final.log`,
`ctest-qt-final.log` e `ctest-headless-final.log`.

Os dois casos opcionais da apresentação foram executados separadamente com
`LIBRESCOPE_VENDOR_WFM_DIR` apontando para os AMR do checkout. O teste de
ignição passou. `InjectorRealAmr` falhou em `diag_real.valid`, tanto no
executável final quanto no `build_qt6_official`, compilado antes da rodada.
No traçado `AM_ACTUATORS_IP_IVC.amr`, a queda inicial e o pico global que
o detector seleciona estão separados por 152,66 ms na taxa configurada
pelo teste, acima do limite de 25 ms do detector. Os resultados estão em
`ctest-qt-final-vendor-amr.log`, `ctest-older-qt-vendor-amr.log` e
`amr-injector-summary.log`.

## Comandos

Os comandos foram executados na raiz do checkout, em PowerShell. Foram
consultados `Get-Command`, `--version` e `--help` nas ferramentas instaladas.
O `pkgconf` leu `libzstd.pc` e `liblz4.pc` locais em `.work/tidy/pkgconfig`. Os
dois arquivos apontam para os diretórios `lib` sob
`build_windows_compression/deps/{zstd-1.5.7,lz4-1.10.0}` para headers e,
respectivamente, para `build_windows_compression/release/zstd/lib`
(`-lzstd`) e `build_windows_compression/release` (`-llz4_static`) no link.

```powershell
$root = (Get-Location).Path
$llvm = 'C:/winlibsmingw64/bin'
$gcc = 'C:/Qt6/Tools/mingw1310_64'
$qt = 'C:/Qt6/6.7.0/mingw_64'
$alt = 'C:/mingw64_msvcrt_posix/bin'
$env:PATH = "$gcc/bin;$qt/bin;$llvm;$env:PATH"
$env:PKG_CONFIG_LIBDIR = "$root/.work/tidy/pkgconfig"
$env:QT_QPA_PLATFORM = 'offscreen'
$env:PYTHONIOENCODING = 'utf-8'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)

& "$llvm/clang-tidy.exe" --verify-config --config-file=.clang-tidy
& "$llvm/clang-tidy.exe" --list-checks --config-file=.clang-tidy
& "$llvm/clang-format.exe" --style=file --dump-config
py -3 "$llvm/run-clang-tidy" --help

$cmakeCommon = @(
    '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=ON',
    '-DLIBRESCOPE_BUILD_BENCHMARKS=ON', '-DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON'
)
cmake -S . -B build-tidy @cmakeCommon "-DCMAKE_MAKE_PROGRAM=$llvm/ninja.exe" `
    "-DCMAKE_C_COMPILER=$gcc/bin/gcc.exe" "-DCMAKE_CXX_COMPILER=$gcc/bin/g++.exe" `
    "-DPKG_CONFIG_EXECUTABLE=$llvm/pkgconf.exe" "-DQt6_DIR=$qt/lib/cmake/Qt6" `
    -DLIBRESCOPE_BUILD_GUI=ON
cmake --build build-tidy --parallel 8

# A primeira passagem válida usou a base configurada sem codecs.
cmake -S . -B build-tidy -DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=OFF `
    -DPKG_CONFIG_EXECUTABLE=PKG_CONFIG_EXECUTABLE-NOTFOUND
cmake --build build-tidy --parallel 8
ctest --test-dir build-tidy --parallel 4 --output-on-failure

$filter = '(?i)^' + [regex]::Escape($root) +
    '[\\/](src|include|qml|ui|tools|tests|benchmarks)[\\/].*\.(c|cc|cpp|cxx)$'
$runner = @(
    '-3', "$llvm/run-clang-tidy", '-p', 'build-tidy', '-j', '8',
    '-clang-tidy-binary', "$llvm/clang-tidy.exe",
    '-clang-apply-replacements-binary', "$llvm/clang-apply-replacements.exe",
    "-extra-arg=--sysroot=$gcc", '-use-color=false'
)
py @runner -source-filter $filter > .work/tidy/clang-tidy-baseline.log 2>&1

# O núcleo de compressão entrou no inventário após a correção de portabilidade.
cmake -S . -B build-tidy "-DPKG_CONFIG_EXECUTABLE=$llvm/pkgconf.exe" `
    -DPKG_CONFIG_ARGN= -DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON
cmake --build build-tidy --parallel 8
ctest --test-dir build-tidy --parallel 4 --output-on-failure -R '^compression\.'
$codecFilter = '(?i)^' + [regex]::Escape($root) +
    '[\\/](benchmarks[\\/]compression[\\/].*\.cpp|tests[\\/]recording[\\/]lsrec_compression_test\.cpp)$'
py @runner -source-filter $codecFilter > .work/tidy/clang-tidy-baseline-compression.log 2>&1
```

```powershell
$group1 = '[/\\](tools[/\\]hantek_cli\.cpp|tests[/\\]recording[/\\]indexed_capture_replay_test\.cpp)$'
py @runner -source-filter $filter -fix -format -style=file $group1 `
    '-checks=-*,modernize-use-nullptr,modernize-use-override,readability-container-size-empty,readability-redundant-string-init'

py -3 "$llvm/run-clang-tidy" -p build-tidy -j 4 -clang-tidy-binary "$llvm/clang-tidy.exe" `
    "-extra-arg=--sysroot=$gcc" -use-color=false '-checks=-*,misc-include-cleaner' -source-filter $filter

$copies = '[/\\](src[/\\]storage[/\\]report_generator\.cpp|tests[/\\]recording[/\\](capture_rotation_test|lsrec_integrity_test|streaming_export_test)\.cpp)$'
py @runner -source-filter $filter -fix -format -style=file $copies `
    '-checks=-*,performance-unnecessary-copy-initialization'
$guards = '[/\\]src[/\\](generator[/\\]pattern_editor|presentation[/\\](cursor_engine|math_engine|spectrum_engine|xy_engine))\.cpp$'
$guardHeaders = '(^|[/\\])hantek[/\\](generator[/\\]pattern_editor|presentation[/\\](cursor_engine|math_engine|spectrum_engine|xy_engine))\.hpp$'
py @runner -source-filter $filter -fix -format -style=file "-header-filter=$guardHeaders" $guards `
    '-checks=-*,modernize-use-scoped-lock'

cmake --build build-tidy --parallel 6
ctest --test-dir build-tidy --parallel 4 --output-on-failure
py @runner -source-filter $filter > .work/tidy/clang-tidy-final.log 2>&1

$env:PATH = "$alt;$env:PATH"
cmake -S . -B build-tidy-headless @cmakeCommon "-DCMAKE_MAKE_PROGRAM=$alt/ninja.exe" `
    "-DCMAKE_C_COMPILER=$alt/gcc.exe" "-DCMAKE_CXX_COMPILER=$alt/g++.exe" `
    "-DPKG_CONFIG_EXECUTABLE=$alt/pkgconf.exe" -DLIBRESCOPE_BUILD_GUI=OFF
cmake --build build-tidy-headless --parallel 6
ctest --test-dir build-tidy-headless --parallel 4 --output-on-failure

$env:LIBRESCOPE_VENDOR_WFM_DIR = (Resolve-Path 'Hantek1008C/Auto/wfm').Path
ctest --test-dir build-tidy --parallel 2 --output-on-failure `
    -R '^presentation\.AutomotiveAnalyzerTest\..*RealAmr$'
```

Os fixes usaram o `clang-apply-replacements` via runner com formatação das
regiões modificadas pelo `.clang-format` do checkout.
