# Procedência de materiais do repositório

Revisado em 28/11/2026 no checkout `7c7c2805`. Este registro cobre arquivos versionados que não são código-fonte comum: fixtures, capturas, padrões, imagens, dados de benchmark e arquivos de configuração de dispositivo. Bibliotecas de terceiros estão em [`license-inventory.md`](license-inventory.md).

As informações vêm dos commits que adicionaram cada arquivo, dos documentos citados e dos metadados dos próprios arquivos. Quando algo não pôde ser verificado, a linha diz isso.

## 1. Materiais produzidos pelo projeto

| Material | Como foi produzido | Fonte da informação | Licença |
|---|---|---|---|
| `tests/fixtures/triangle.amr` | Onda triangular sintética de 16 amostras gravada no formato AMR para testes de replay e presets | Comentário no `CMakeLists.txt`; commit `b58391f5` | MIT do projeto |
| `docs/reverse-engineering/evidence/generator/patterns/synthetic-63-positions.squ` e `synthetic-1440-positions.squ` | Padrões sintéticos criados para ensaiar as fronteiras de blocos B8 do gerador | [`evidence/generator/README.md`](../reverse-engineering/evidence/generator/README.md) | MIT do projeto |
| `docs/screenshots/*.png` (22 arquivos) | Capturas da interface `hantek_quick` do próprio projeto, renderizadas offscreen | Commits `43dbf237`, `dc79ba2c`, `a65938bc`, `0446d96f`, `94e28d91` | MIT do projeto |
| `docs/benchmarks/baseline_report.json`, `consolidation_benchmark_report.json` | Saídas dos benchmarks do projeto | [`performance-benchmarks.md`](../architecture/performance-benchmarks.md) | MIT do projeto |
| `udev/99-hantek1008c.rules`, `udev/install_udev.sh` | Regra e script escritos para o projeto | Conteúdo dos arquivos | MIT do projeto |
| `installer/windows/hantek1008c_winusb.inf`, `install_driver_win.ps1` | INF que inclui o `winusb.inf` do Windows e script de instalação, escritos para o projeto | Conteúdo dos arquivos | MIT do projeto. O INF referencia `hantek1008c.cat`, que não está no repositório; não há catálogo assinado |
| `tools/reverse_engineering/ghidra/*.java`, `*.ps1` | Scripts de automação do Ghidra escritos para o projeto | [`ghidra/README.md`](../../tools/reverse_engineering/ghidra/README.md) | MIT do projeto |
| Catálogo automotivo (`src/automotive/catalog.cpp`) | Textos em português escritos para o projeto. Os títulos em inglês (`name_en`) correspondem aos nomes de menu do software original, segundo [`automotive-catalog-guide.md`](../architecture/automotive-catalog-guide.md) | Código e guia | MIT do projeto. Os valores típicos em `physical_quantities` não têm fonte registrada; tratá-los como orientação não verificada |

## 2. Materiais derivados do software ou do equipamento do fabricante

Estes arquivos foram gerados pelo autor ao operar o software original (`Scope.exe`) ou ao chamar suas DLLs com o equipamento do projeto. Eles registram formatos de arquivo, tráfego USB e resultados numéricos usados como evidência de interoperabilidade. Não contêm binários, textos de ajuda ou formas de onda distribuídos pela Hantek.

| Material | Procedência | Fonte da informação | Observação |
|---|---|---|---|
| `docs/reverse-engineering/evidence/generator/captures/*.pcapng.gz` (3 arquivos) | Capturas USB do `Scope.exe` com o Hantek 1008C. Os metadados PCAPNG indicam Dumpcap (Wireshark) 4.6.10, interface `\\.\USBPcap1`, Windows 10 22H2 build 19045 | Metadados dos arquivos; [`evidence/generator/README.md`](../reverse-engineering/evidence/generator/README.md); commit `81be00aa` | Contêm descritores USB do aparelho usado, incluindo firmware e possivelmente número de série |
| `docs/reverse-engineering/evidence/generator/patterns/scope-default-40-positions.squ`, `scope-edited-100-positions.squ`, `scope-edited-300-positions.squ` | Padrões salvos pelo `Scope.exe` durante os ensaios do gerador | `evidence/generator/README.md` e [`generator.md`](../reverse-engineering/generator.md) | Conteúdo criado pelo usuário no editor do software original. São usados por `TestLegacyFormats` |
| `hantek_save_generator_screen.squ`, `teste3.squ`, `teste4.squ` (raiz) | Os mesmos três padrões acima, com os nomes originais. Os SHA-256 coincidem com as cópias em `evidence/generator/patterns/` | `sha256sum`; commit `1d5288c5` | Duplicatas. Os testes usam as cópias em `docs/`; ver pendência M1 |
| `docs/reverse-engineering/fixtures/vendor-meas-20261125.jsonl` | Saída de `tools/vendor_meas_probe.cpp` chamando a `MeasDll.dll` instalada (SHA-256 `b082bf76…1365`) com sete entradas sintéticas | [`behavior-corpus.md`](../reverse-engineering/behavior-corpus.md) | Contém apenas entradas sintéticas e os números retornados pela DLL. Usado por `TestBehaviorCorpus` |
| Hashes, tamanhos e endereços em `docs/reverse-engineering/` | Medidos sobre a instalação local do software original | [`binary-inventory.md`](../reverse-engineering/binary-inventory.md) | Descrevem os binários sem incluí-los |

O projeto não registra uma licença do fabricante que trate da publicação dessas capturas e saídas. Elas foram mantidas porque documentam o protocolo e o comportamento usados na implementação. A decisão sobre publicá-las fora do repositório cabe ao responsável pelo projeto.

## 3. Referências consultadas (não incluídas)

| Referência | Uso | Onde está registrado |
|---|---|---|
| Software Hantek 1008C (`Scope.exe` v1.0.14, DLLs, INF, manual, `Lan_English.lug`) | Engenharia reversa do protocolo, formatos e algoritmos | [`binary-inventory.md`](../reverse-engineering/binary-inventory.md), [`environment.md`](../reverse-engineering/environment.md) |
| vk4tmz/hantek-1008c (GPL-3.0) | Validação cruzada do protocolo | [`upstream-sources.md`](../reverse-engineering/upstream-sources.md) |
| vk4tmz/libsigrok-forked, PR sigrokproject/libsigrok#301 (GPL-3.0-or-later) | Validação cruzada do protocolo e da calibração | `upstream-sources.md` |
| mfg92/hantek1008py (Apache-2.0) | Validação cruzada da aquisição | `upstream-sources.md` |
| vk4tmz/pulseview_forked, PR sigrokproject/pulseview#132 (GPL-3.0-or-later) | Referência de interface para modos e faixas | `upstream-sources.md` |

As referências foram mantidas fora do versionamento, em `.work/references/`, segundo `upstream-sources.md`. Este registro não verifica se trechos de código dessas fontes influenciaram a implementação além do que está documentado ali.

## 4. Materiais do fabricante não versionados

`.gitignore` exclui `Hantek1008C/`. Esse diretório é a cópia local da instalação do software original e contém, entre outros, os arquivos `Auto/wfm/*.amr` usados como formas de onda de referência.

O manual do fabricante, `docs/Hantek1008_Manual_EN.pdf` (SHA-256 `66a921dd…a577`, citado em [`generator.md`](../reverse-engineering/generator.md)), também existe só como cópia local: `*.pdf` está no `.gitignore`. O mesmo vale para o instalador e o driver do fabricante em `.work/`.

- `TestSimulatedVendorReplay` só é registrado quando `Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr` existe localmente.
- O catálogo automotivo e o carregador de presets apontam para esses arquivos por caminho. Sem eles, os procedimentos funcionam sem a forma de onda de referência.
- `tools/package_linux.sh` e `tools/deploy_windows.ps1` copiam esses `.amr` para o pacote. Não há registro de autorização para redistribuí-los (pendência P4 do [inventário](license-inventory.md#5-lacunas-e-pendências)). As regras de instalação do CMake não os copiam.

## 5. Pendências de procedência

| ID | Pendência |
|---|---|
| M1 | Remover ou justificar as cópias de `.squ` na raiz, que duplicam `docs/reverse-engineering/evidence/generator/patterns/` |
| M2 | Registrar a fonte dos valores típicos do catálogo automotivo ou marcá-los como estimativas no próprio texto |
| M3 | Decidir se as capturas PCAPNG e o JSONL da `MeasDll.dll` podem ser publicados e registrar a decisão |
| M4 | Confirmar a procedência do PID `0x1008`, aceito pela regra udev, pelo INF e pelo `librescope_doctor`. O inventário do software original registra apenas `0x5725` ([`binary-inventory.md`](../reverse-engineering/binary-inventory.md)) |
