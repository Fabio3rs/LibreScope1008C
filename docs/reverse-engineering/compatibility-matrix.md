# Matriz de Compatibilidade e Análise Comparativa de Procedência (G03)
## Hantek 1008C: Software Original vs Upstream Aberto vs LibreScope1008C

Este documento estabelece o confronto detalhado entre o software oficial da Hantek, os projetos abertos de referência da comunidade e a implementação clean-room C++23 do LibreScope1008C.

---

## 1. Fontes de Referência e Fixação de Versões (SHAs)

| Projeto | Repositório de Origem | Branch / PR | Commit SHA Fixado | Licença | Papel no Estudo |
|---|---|---|---|---|---|
| **Hantek Original v1.0.14** | `Hantek1008C/` (Instalador local) | Release v1.0.14 | `aada415a9b86...` (`Scope.exe`) | Proprietária Hantek | Referência canônica de paridade funcional |
| **vk4tmz / hantek-1008c** | `https://github.com/vk4tmz/hantek-1008c.git` | `main` | `23d4c2378622527fd3e524d1b443ff7253effb87` | GPL-3.0 | Mapeamento de timebase, A2, A3, AC e ensaios físicos |
| **vk4tmz / libsigrok PR #301** | `https://github.com/vk4tmz/libsigrok-forked.git` | `feature/hantek-1008c-upstream` | `cc935c700ec538538bd7886f04b18156296cd379` | GPL-3.0+ | Driver sigrok em C: deinterleave, dummy lanes, keepalive |
| **mfg92 / hantek1008py** | `https://github.com/mfg92/hantek1008py.git` | `master` | `302e45ad9d47dafec8a57c36aaca0b76647b221d` | Apache-2.0 | Implementação em Python/pyusb; gerador limitado a 62 bytes |
| **vk4tmz / pulseview PR #132** | `https://github.com/vk4tmz/pulseview_forked.git` | `feature/device-mode-selector` | `a0f5852235f910f9ef2685947942cff97a5b4b08` | GPL-3.0+ | UI Qt/PulseView: seletores de modo, níveis de detalhe |
| **LibreScope1008C** | `c:\Users\Hantek1008c` | `main` | `0f7873b18dc0...` (HEAD auditado) | GPL-3.0 / MIT | Implementação modular C++23 e Qt Quick |

> [!IMPORTANT]
> **Política de Procedência e Clean-Room:**
> O código do LibreScope1008C é desenvolvido de forma autônoma em C++23 moderno. Nenhuma linha de código sob licença GPL de projetos de terceiros é copiada diretamente; os repositórios abertos servem unicamente para validação cruzada de especificações de protocolo e confronto de comportamento elétrico.

---

## 2. Comparativo Detalhado de Protocolo e Comportamento

| Domínio de Protocolo | Hantek Original (`Scope.exe` / `HTNTLVDll`) | Driver `libsigrok` (PR #301) | `hantek1008py` | LibreScope1008C (Atual) | Divergências e Resolução |
|---|---|---|---|---|---|
| **Aquisição Triggered (`0xA4 0x01`)** | Drena bancos 2 e 3 via `0xC6`/`0xA6` (blocos de 64 bytes). Consulta `0xA5` com pausa de 5 ms. | Lê bancos em blocos de 64 bytes até preenchimento de `limit_samples`. | Lê `read(0x86, 4096)` em loop síncrono. | Suporte a `A4`, `C0`, `A5` (timer multimídia no Windows), drenagem assíncrona `C6`/`A6`. | LibreScope adota timer Windows de alta resolução na 1ª espera de `A5`, aumentando taxa de blocos em ~21%. |
| **Máscaras e Canais Ímpares** | Envia `A0` e `AA` arredondando canais ímpares para número par (3->4, 5->6, 7->8). | Arredonda contagem de canais ativos e descarta a dummy lane no desentrelaçamento. | Não suporta canais ímpares de forma transparente. | Implementa arredondamento de hardware com descarte rigoroso da dummy lane em `deinterleave`. | Comportamento físico idêntico ao oficial: o hardware Cypress só transfere em canais pares. |
| **Modo Roll (`0xA4 0x02` + `0xC7`/`0xC8`)** | Dreno contínuo via `C7`/`C8` com palavra auxiliar final no buffer. | Trata leitura contínua, mas tem instabilidade em timebases muito lentas. | Não suporta modo Roll dedicado. | Implementa dreno `C7`/`C8` com descarte de palavras residuais e preservação de linhas íntegras. | Correção de parada abrupta: entrega linhas completas antes de finalizar a fila de gravação. |
| **Modo Scan (`0xC9`/`0xCA`)** | Amostragem contínua para bases lentas $\ge 100\text{ ms/div}$. Drena 2 a 5 pontos por bloco. | Não implementado no PR #301. | Não suporta modo Scan. | Suporte a `C9`/`CA`, verificado em ensaios de 120s com 11.975 pontos por canal. | LibreScope suporta Scan de forma verificada; libsigrok e hantek1008py não possuem esse modo. |
| **Trigger Hardware DAC (`0xAB`)** | Ajuste do nível por comando `0xAB` (12 bits) com mapa de range e offset de calibração. | Envia comando básico `0xAB` derivado da tensão solicitada. | Suporta `set_trigger_level` simplificado. | Conversão precisa de volts para DAC considerando ganho, offset e atenuação da ponta. | Se o DAC for programado fora da excursão real do sinal, o trigger natural falha; timeout automático protege o fluxo. |
| **Watchdog / Keepalive (`0xF3`)** | Thread em segundo plano envia `0xF3` a cada ~250 ms durante espera longa. | Implementado envio periódico de `0xF3` para evitar timeout do firmware Cypress. | Não implementa keepalive (sujeito a disconnect em esperas longas). | Keepalive integrado na máquina de estados de aquisição e polling de `A5`. | Essencial para capturas com base de tempo lenta ou espera longa por trigger. |
| **Calibração de Fábrica** | Comandos `0xB5`/`0xB6` e `0xF7`..`0xFA` para leitura de tabelas de ganho/offset da EEPROM. | Não lê tabelas completas; usa calibração externa ou coeficientes padrão. | Utiliza fatores de escala nominais embutidos no script. | Lê blocos de calibração; aplica calibração nominal e perfis de usuário; calibração fina em integração. | Conclusão da decodificação exata dos coeficientes de fábrica vinculada a G07/G13. |
| **Gerador Digital (Comandos)** | Envia `B9` (tempo µs), `B7` (seletor), `BB` (enable), `BF` (tamanho) e `B8` (teto(N/62) blocos). | Não implementado no PR #301 de osciloscópio. | Envia apenas 1 bloco de 62 bytes (máx 62 posições)! | Suporta sequência `B9`, `B7`, `BB` e upload em múltiplos blocos `B8` para até 1440 pontos. | `hantek1008py` erra ao truncar em 62 posições; a DLL oficial e o LibreScope transmitem até 24 blocos `B8`. |
| **Armazenamento de Dados** | Formato proprietário AMR (`HTK-DSO-AM`), configurações `.set` e exportação básica CSV. | Formato `.sr` (ZIP com dados brutos compactados e metadados INI). | Exportação direta para `.csv`. | Formato de streaming durável `LSREC v1/v2`, leitura/escrita AMR, exportação CSV/TXT. | LSREC suporta gravação contínua de 8h+ sem estouro de RAM; formatos sigrok e AMR são orientados a frames finitos. |

---

## 3. Avaliação de Arquitetura: PulseView vs LibreScope1008C

O PulseView (GUI padrão do sigrok) é uma referência valiosa para instrumentos de bancada:
1. **Níveis de Detalhe (MIP-mapping / Overview):**
   - O PulseView organiza sinais analógicos em árvores de blocos de resolução decrescente (níveis de zoom com min/max agregados). Isso permite zoom e pan fluidos sobre gravações longas sem reler bilhões de amostras.
   - **Aplicação no LibreScope (G11/G18):** O LibreScope adota decimação com preservação de envelopes min/max (`SampleBatch` com pico positivo e negativo) no componente `Preview` e no leitor por janela de `LSREC`, evitando o erro anterior que truncava a exibição no início do bloco.
2. **Organização de Sessões:**
   - O PulseView desacopla a sessão de captura dos dispositivos (`Session`, `Device`, `SignalData`).
   - O LibreScope adota modelo ainda mais desacoplado: o daemon de serviço `librescope_acqd` gerencia o hardware e o datalogging de forma independente, permitindo fechar e reabrir a interface gráfica sem interromper a gravação física.
3. **Interface Gráfica e Toque:**
   - O PulseView é baseado em Qt Widgets tradicionais, com controles densos e alvos de clique pequenos, inadequados para telas de toque ou tablets de oficina automotiva (ex: 800x480 ou 1024x600).
   - O LibreScope1008C adota **Qt Quick (QML) e Scene Graph** nativo, com acelerador de GPU, suporte a gestos multitoque (pinça para zoom, arrasto para pan) e alvos mínimos de 44px (padrão kiosk/touch).

---

## 4. Retificação de Alegações de Conclusão

Conforme a diretriz de integridade técnica da tarefa G03:
- **Calibração de Fábrica:** A alegação de "leitura e aplicação integral da calibração de fábrica" foi retificada para **Parcial em Integração**. A leitura física dos blocos da EEPROM está implementada, mas a aplicação das tabelas no DSP opera atualmente com fatores nominais rastreáveis e perfis de usuário até o fechamento de G07/G13.
- **Gerador Digital Físico:** A alegação de "gerador digital pronto" foi retificada para **Implementação de protocolo e editor concluídos; validação elétrica em bancada pendente (G31)**.
- **Single Mode:** A alegação de suporte a Single no daemon USB foi identificada como pendente de integração de máquina de estados e vinculada à tarefa G12.
