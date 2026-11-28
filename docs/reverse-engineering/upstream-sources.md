# Mapeamento de Fontes e Repositórios de Referência (Upstream Sources)

Este documento registra as implementações abertas e projetos de pesquisa utilizados para validação cruzada do protocolo USB, calibração e arquitetura do Hantek 1008C.

---

## 1. Repositórios Consultados

### 1.1. vk4tmz / hantek-1008c
* **URL:** `https://github.com/vk4tmz/hantek-1008c.git`
* **Branch:** `main`
* **Commit SHA:** `23d4c2378622527fd3e524d1b443ff7253effb87`
* **Licença:** GNU General Public License v3.0 (GPL-3.0)
* **Componentes Relevantes:**
  - `docs/protocol.md`: Registro de comandos USB, pacotes e respostas confirmadas em hardware físico.
  - `docs/windows-official-timebase-map.md`: Mapeamento da escada de time/div (`A3=00` até `A3=28`) e estrutura do comando `AC`.
  - `docs/a2-range-analysis.md` e `docs/a2-range-calibration.md`: Análise da escala de entrada e persistência de calibração por canal.
  - `docs/acquisition-modes.md`: Modos Triggered (amostragem em bloco na RAM interna), Scan e Roll contínuos.
  - `tools/`: Scripts em Python (`probe_queries.py`, `ping.py`, `decode_reply.py`) para interação e captura JSONL.
  - `udev/60-hantek-1008c.rules`: Regras de permissão no Linux.
* **Observações em Hardware:** Desenvolvido e validado diretamente contra uma unidade de bancada Hantek 1008C (`0783:5725`).

---

### 1.2. vk4tmz / libsigrok-forked (PR #301)
* **URL:** `https://github.com/vk4tmz/libsigrok-forked.git`
* **Branch:** `feature/hantek-1008c-upstream`
* **Commit SHA:** `cc935c700ec538538bd7886f04b18156296cd379`
* **Pull Request:** [sigrokproject/libsigrok#301](https://github.com/sigrokproject/libsigrok/pull/301)
* **Licença:** GNU General Public License v3.0 or later (GPL-3.0-or-later)
* **Caminhos de Código Importantes:**
  - `src/hardware/hantek-1008c/api.c`: Implementação da API do driver libsigrok (scan, config, acquisition start/stop).
  - `src/hardware/hantek-1008c/protocol.c`: Máquina de estados do protocolo USB, montagem de comandos (`A0`, `AA`, `A2`, `A3`, `AC`, `A4`, `A5`, `A6`, `C6`, `F3`), recepção e desentrelaçamento de dados.
  - `src/hardware/hantek-1008c/protocol.h`: Definições de constantes, estruturas de contexto e opcodes.
  - `tests/hantek_1008c.c`: Suíte de testes de regressão de aquisição e calibração.
  - `contrib/sigrok-hantek-1008c-calibrate`: Utilitário de calibração individual por canal.
* **Destaques Técnicos:**
  - Tratamento de canais ímpares (3, 5, 7): o hardware transfere "dummy lanes" arredondando para números pares, que o driver descarta.
  - Remoção de palavra auxiliar final no modo Roll.
  - Keepalive periódico via opcode `0xF3` a cada ~250 ms.

---

### 1.3. mfg92 / hantek1008py
* **URL:** `https://github.com/mfg92/hantek1008py.git`
* **Branch:** `master`
* **Commit SHA:** `302e45ad9d47dafec8a57c36aaca0b76647b221d`
* **Licença:** Apache License 2.0
* **Componentes Relevantes:**
  - `hantek1008/hantek1008.py`: Implementação em Python puro utilizando `pyusb` para configuração e leitura de canais.
  - `csvexport.py`: Script de exportação simples para CSV.
* **Ressalvas:** Implementação inicial com foco primário em aquisição contínua simples de canais selecionados; não contempla calibração persistente fina ou máquina de estados do gerador.

---

### 1.4. vk4tmz / pulseview_forked (PR #132)
* **URL:** `https://github.com/vk4tmz/pulseview_forked.git`
* **Branch:** `feature/device-mode-selector`
* **Commit SHA:** `a0f5852235f910f9ef2685947942cff97a5b4b08`
* **Pull Request:** [sigrokproject/pulseview#132](https://github.com/sigrokproject/pulseview/pull/132)
* **Licença:** GNU General Public License v3.0 or later (GPL-3.0-or-later)
* **Componentes Relevantes:**
  - Modificações na interface gráfica Qt do PulseView para expor seletores de modo de aquisição (`Triggered`, `Scan`, `Roll`), faixas de tensão por canal e ajuste de nível de trigger em ponto flutuante.

---

## 2. Uso das referências e licenciamento
- O código do LibreScope1008C foi escrito para este projeto, guiado pelas capturas USB, pela análise do software original e pelos ensaios com o equipamento. As implementações acima foram consultadas para validação cruzada. O projeto não documenta um processo formal de *clean room* com equipes separadas.
- Nenhum arquivo dessas referências está versionado neste repositório. Elas foram mantidas em `.work/references/`, fora do versionamento.
- Em 28/11/2026, a API do GitHub identificou GPL-3.0 nos três repositórios de vk4tmz e Apache-2.0 em mfg92/hantek1008py, no branch padrão. A distinção entre `-only` e `-or-later` acima vem da consulta original aos arquivos e não foi reconferida. O inventário de componentes efetivamente incluídos está em [`license-inventory.md`](../licenses/license-inventory.md) e a procedência dos materiais em [`provenance.md`](../licenses/provenance.md).
