# Matriz de funcionalidades e evidências

Revisada em 28/11/2026 no checkout `7c7c2805`. Cada linha indica o que está implementado e qual evidência existe. A coluna física usa somente os ensaios registrados em [`consolidation-evidence.md`](../goal/consolidation-evidence.md), [`rpc-refactoring.md`](../architecture/rpc-refactoring.md) e [`local-service.md`](../architecture/local-service.md). A versão anterior desta matriz, com "Passou" na validação física de quase todas as linhas, pertence à rodada histórica de G40 e pode ser consultada no histórico do git até `7c7c2805`.

Os identificadores entre crases nas evidências são as revisões de trabalho citadas no registro de ensaios. A maioria não existe no histórico atual do git, e os artefatos dos ensaios não estão versionados ([detalhes](../goal/consolidation-evidence.md)).

## Vocabulário

| Coluna | Valores |
|---|---|
| Implementação | `Integrada`, `Parcial`, `Ausente` |
| Software | `Passou`: há teste automatizado na suíte CTest atual. `Parcial`: só parte da funcionalidade tem teste |
| Física | `Passou`: exercitada com o Hantek 1008C físico nas condições da última coluna. `Parcial`: só parte foi exercitada. `Pendente`: sem ensaio físico registrado. `N/A`: não depende do aparelho |

**Ambientes físicos registrados.** Todos os ensaios físicos usaram um único Hantek 1008C (firmware ARM 1.9) em PCs x86-64: Windows com WinUSB e WSL2 Ubuntu 24.04 com o aparelho encaminhado por USB/IP. Em 28/11/2026 houve um ensaio curto em Linux x86-64 nativo (seção 8). Não há ensaio físico em Raspberry Pi. Salvo indicação, o sinal foi a saída de referência interna de cerca de 1 kHz, sem instrumento independente para aferir amplitude ou tempo.

## 1. Aquisição e canais

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-ACQ-01 | Oito canais analógicos | Integrada | Passou | Passou | Roll Raw16 com oito canais por horas no WSL2; Single com máscaras esparsas (`8c732977`) |
| PAR-ACQ-02 | Faixas 400 mV, 2,5 V e 20 V | Integrada | Passou | Parcial | Faixas aplicadas e registradas no cabeçalho em capturas físicas (`c4ef010e`, `4a07454e`). Exatidão de amplitude não aferida |
| PAR-ACQ-03 | Fatores de ponta (1X, 10X, 20:1, 100X, 1000X) | Integrada | Passou | Parcial | Ponta 10× e inversão conferidas no WSL2 (C03). Demais fatores só em software |
| PAR-ACQ-04 | Pinças de corrente CC-65 e CC-650 | Integrada | Passou | Pendente | Conversão testada em software. Nenhuma pinça foi usada nos ensaios |
| PAR-ACQ-05 | Modo Triggered | Integrada | Passou | Parcial | Janelas de 1.000 e 4.000 pontos, pré-trigger 25/50/75% (`8c732977`, `f26883be`). Com sinal conhecido em Linux nativo, um canal passou amostra a amostra; em 0x12 e 0x13 com quatro ou mais vias, as últimas palavras do buffer vêm da volta anterior ou com código 0. Isso foi visto também na captura do `Scope.exe`. O LibreScope descarta as varreduras afetadas, uma com quatro vias e duas com oito, e a confirmação no aparelho está no [registro](../goal/consolidation-evidence.md#palavras-da-volta-anterior-no-fim-da-janela-triggered-28112026). Seis vias, 0x0F, 0x18 e 0x19 não foram medidos |
| PAR-ACQ-06 | Modo Scan | Integrada | Passou | Parcial | Gravações de 5 a 9 s no WSL2 e Windows. Continuidade e taxa do ADC sem referência independente |
| PAR-ACQ-07 | Modo Roll | Integrada | Passou | Passou | Captura de cerca de 5 h 25 min e checkpoints de 1 h no WSL2. Taxa do ADC sem referência independente |
| PAR-ACQ-08 | Single | Integrada | Passou | Passou | IPC, CLI e botão da janela Qt (offscreen) no WSL2 |
| PAR-ACQ-09 | Borda de subida e descida | Integrada | Passou | Passou | `f26883be` |
| PAR-ACQ-10 | Nível de trigger | Integrada | Passou | Passou | 0,4, 0,6 e 2,4 V em CH1 (`f26883be`, `3a327b5d`) |
| PAR-ACQ-11 | Trigger Auto e Normal | Integrada | Passou | Passou | `3a327b5d` |
| PAR-ACQ-12 | Calibração de fábrica | Parcial | Passou | Parcial | As tabelas B5/B6 e F7/F8/FA são lidas (`--inspect-usb --calibration`), mas a conversão USB usa ganho e offset nominais. Ver [calibração](../architecture/traceable-calibration-and-probes.md) |
| PAR-ACQ-13 | Inversão de canal | Integrada | Passou | Passou | C03 |
| PAR-ACQ-14 | Acoplamento DC/GND (hardware só DC) | Integrada | Passou | N/A | — |
| PAR-ACQ-15 | Autoset | Ausente | — | — | Não há implementação de Autoset no código atual; a versão histórica desta matriz a dava como integrada |
| PAR-ACQ-16 | Interpolação de exibição | Parcial | Passou | N/A | A exibição usa decimação min/max (`decimation.hpp`, `TestPreviewEnvelope`). Não há seletor de interpolação Linear/Min-Max |
| PAR-ACQ-17 | Janela profunda além do preview de 512 pontos | Integrada | Passou | Parcial | 65.000 amostras via IPC com simulador; janelas de 4.000 pontos físicas em Single (C10) |

## 2. Medições automáticas

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-DSP-01, 05, 13 | Vpp, Vrms, frequência | Integrada | Passou | Parcial | Mesmos valores ao vivo e no replay, conferidos pelo CSV (`3ea4a975`). Sinal de referência interna, sem instrumento independente |
| PAR-DSP-02 a 04, 06 a 12, 14 a 20 | Demais medições (Vmax, Vmin, Vmean, Vcrms, Vtop, Vbase, Vmid, Vamp, overshoot, período, subida, descida, duty, larguras) | Integrada | Passou | Pendente | `TestTwentyMeasurements`, `TestMeasurementCorrections` e comparação parcial com a `MeasDll.dll` original ([behavior-corpus](../reverse-engineering/behavior-corpus.md)) |

## 3. FFT, MATH, X–Y, cursores e referência

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-TOOL-01 | FFT | Integrada | Passou | Parcial | Pico de 976,5625 Hz com resolução de 48,8 Hz em 4.096 pontos (`38b90b6b`) |
| PAR-TOOL-02, 03 | Janelas e escalas da FFT | Integrada | Passou | N/A | — |
| PAR-TOOL-04 | FFT na GUI Qt Quick | Integrada | Passou | N/A | Smokes offscreen |
| PAR-TOOL-05, 06 | MATH A±B, A×B, A/B | Integrada | Passou | Parcial | CH1 − CH3 físico igual ao CSV dentro de 0,3 µV (`47dd54b4`). Demais operações só em software |
| PAR-TOOL-07 | X–Y com deskew | Integrada | Passou | Parcial | Mapeamento CH1/CH3 físico (`55c8470b`). Fase e deskew sem referência nos dois canais |
| PAR-TOOL-08, 09 | Cursores manuais e de rastreio | Integrada | Passou | Parcial | Leituras iguais ao vivo e no replay (`cbaff3b3`), sem manipulação pela janela |
| PAR-TOOL-10 | Captura e sobreposição de REF | Integrada | Passou | Parcial | Fluxo ao vivo em Single físico via Qt no WSL2 (C13) |
| PAR-TOOL-11 | Arquivos RFC | Integrada | Passou | N/A | — |

## 4. Gravação e formatos

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-REC-01 | Gravação headless LSREC (escrita v5 com rotação, v3/v4 em arquivo único; leitura v1–v5) | Integrada | Passou | Passou | Capturas USB de minutos a cerca de 5 h 25 min. O ensaio de oito horas é procedimento manual ([roteiro](../goal/manual-usb-soak.md)) |
| PAR-REC-02 | CRC, trailer e auditoria | Integrada | Passou | Passou | Auditoria de manifestos físicos com centenas de milhares de blocos |
| PAR-REC-03 | Rotação e manifesto | Integrada | Passou | Passou | Até 87 segmentos físicos reconstruídos |
| PAR-REC-04 | Replay indexado | Integrada | Passou | Passou | Replay de capturas físicas na GUI e na CLI sob tetos de memória (C09) |
| PAR-REC-05 | Exportação CSV/TSV | Integrada | Passou | Passou | CSVs idênticos entre Windows, WSL2 e ARM64 sob QEMU para os mesmos segmentos físicos |
| PAR-REC-06, 07 | Leitura de AMR (`HTK-DSO-AM`, `HTK-NEW-AM`) | Integrada | Passou | N/A | Fixture sintética versionada. Os arquivos do fabricante só são testados quando presentes localmente |
| PAR-REC-08 | Sessão JSON nativa; importação SET | Parcial | Passou | N/A | Round-trip nativo. SET importa apenas ajustes verticais (C13) |
| PAR-REC-09 | Relatórios PNG, HTML e PDF | Integrada | Passou | N/A | `TestReportGenerator` |

## 5. Funções automotivas

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-AUTO-01 a 05 | Catálogo de procedimentos de ignição, sensores, atuadores, redes e carga | Integrada | Passou | Pendente | Nenhum ensaio com veículo ou sensor real. Valores típicos do catálogo sem fonte registrada ([procedência](../licenses/provenance.md)) |
| PAR-AUTO-06 | Presets configuram o hardware | Integrada | Passou | Parcial | Preset CKP indutivo aplicado ao Hantek e confirmado no cabeçalho (`db3616ec`), com sinal de referência interna |
| PAR-AUTO-07 | Análise de ignição secundária | Integrada | Passou | Pendente | Só sinais sintéticos e arquivos AMR |
| PAR-AUTO-08 | Guias de procedimento | Integrada | Passou | N/A | — |

## 6. Gerador digital D0–D7

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-GEN-01 | Editor de padrões | Integrada | Passou | N/A | — |
| PAR-GEN-02 | Arquivo SQU | Integrada | Passou | N/A | Regravação byte a byte de três arquivos salvos pelo `Scope.exe` |
| PAR-GEN-03 | Passo de tempo (B9) | Integrada | Passou | Parcial | ACK e troca de passo sem reenvio da tabela (`4a3636e4`). Período elétrico não medido |
| PAR-GEN-04 | Habilitação de saída (B7/BB) | Integrada | Passou | Parcial | ACK do protocolo. Saída elétrica não observada |
| PAR-GEN-05 | Upload BF/B8 e leitura BA | Integrada | Passou | Passou | 1.440 posições com saída desligada, leitura igual ao enviado (`d3295f04`, `624727b9`) |
| PAR-GEN-06 | Operação pelo daemon e pela GUI | Integrada | Passou | Parcial | Leitura BA pelo serviço e pelo editor Qt (`94baf863`, `f347752b`) |
| PAR-GEN-07 | Saída elétrica D0–D7 até 250 kHz | Integrada | Passou | Pendente | G31 aberto: pinagem, níveis, período e repetição sem reenvio ainda não medidos ([bancada](../architecture/generator-physical-bench-and-local-replay.md)) |

## 7. Interface

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-UI-01 | Layout em 800×480, 1024×600 e desktop | Integrada | Passou | Pendente | Smokes offscreen, XCB e Wayland (WSLg). Sem tela física pequena |
| PAR-UI-02, 03 | Alvos de toque e gesto de pinça | Integrada | Passou | Pendente | Entrada sintetizada pelo Qt Test. Sem tela tátil física |
| PAR-UI-04 | Sessões e preferências | Integrada | Passou | N/A | — |
| PAR-UI-05 | Idiomas pt-BR, en-US, es-ES | Integrada | Passou | N/A | — |
| PAR-UI-06 | Temas e cores de canal | Integrada | Passou | N/A | — |

## 8. Plataformas, desempenho e distribuição

| ID | Funcionalidade | Impl. | Software | Física | Evidência e limites |
|---|---|---|---|---|---|
| PAR-SYS-01 | Windows com WinUSB | Integrada | Passou | Passou | Captura física em Windows x64 e x86. Troca para WinUSB comprovada; retorno ao driver original pendente (C16) |
| PAR-SYS-02a | Linux x86-64 | Integrada | Passou | Parcial | Hantek via USB/IP no WSL2, incluindo binários do DEB. Linux nativo: `check-hantek-usb.sh` com Triggered, Roll e Scan de 5 s em CH1 e acesso por udev sem `sudo` ([README](../../README.md#8-verificações-desta-revisão)). Sem gravação longa nem rotação em Linux nativo |
| PAR-SYS-02b | Raspberry Pi 3B+ e 4 (alvos prioritários) | Integrada | Parcial | Pendente | Builds cruzados ARM64 e ARM32 e suítes sob QEMU. Nenhuma execução em Pi físico ([guia](../architecture/raspberry-pi-compatibility.md)) |
| PAR-SYS-03 | Cadência gráfica ≥ 30 quadros/s | Integrada | Parcial | Pendente | 38 swaps/s (OpenGL) e 52 (software) no Xvfb do WSL2 em 800×480 com simulador; 12,3–12,6 swaps/s no Windows offscreen com daemon gravando. Sem medição em tela física |
| PAR-SYS-04 | Resposta de interação P95 < 100 ms | Integrada | Parcial | Pendente | Toque sintetizado até layout: P95 de 6,7–18,9 ms no Windows offscreen (`9e187a71`) |
| PAR-SYS-05 | Memória estável em gravação longa | Integrada | Parcial | Parcial | RSS de 5.372 KiB após 1 h de Roll físico no WSL2. Sem perfil no Pi |
| PAR-SYS-06 | Pacotes por plataforma | Integrada | Passou | Parcial | DEB amd64 instalado em Ubuntu 24.04 mínimo; ZIP Windows extraído; DEB ARM64 executado sob QEMU. Instalação ARM64 na distribuição alvo pendente |
