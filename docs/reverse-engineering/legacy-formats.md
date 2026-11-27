# Especificação dos Formatos de Arquivos Legados e Configurações

**Status:** Evidência parcial de interoperabilidade (G06 e C13)

**Alvos Engenheirados:** `Hantek1008C/Scope.exe` v1.0.14, `Hantek1008C/MeasDll.dll`, arquivos de dados originais (`Default.set`, `Auto/wfm/*.amr`, `*.squ`)  
**Módulos de Paridade:** `hantek::storage::SquFormat`, `hantek::storage::RfcFormat`, `hantek::core::AmrParser`, `hantek::core::AmrWriter`, `hantek::storage::LegacyTsvExporter`.

---

## 1. Visão Geral dos Formatos Proprietários

O ecossistema original do Hantek 1008C utiliza cinco extensões binárias proprietárias e um conjunto de exportações textuais disfarçadas:

| Extensão | Função Principal | Tamanho Típico | Assinatura Mágica | Módulo LibreScope |
| :--- | :--- | :--- | :--- | :--- |
| `.amr` | Formas de onda de referência automotiva (87 presets em `Auto/wfm/`) | Variável ($26 + 16C + 4CP$) | `HTK-DSO-AM` / `HTK-NEW-AM` | `hantek::core::AmrParser` |
| `.squ` | Padrões do gerador programável de sinais lógicos (8 trilhas D0..D7) | Exatos 2.926 bytes | `HTK-DSO\0` (16B UTF-16LE) | `hantek::storage::SquFormat` |
| `.rfc` | Formas de onda de referência para sobreposição no osciloscópio | $8 + 2P$ bytes | Sem string mágica (cabeçalho 8B) | `hantek::storage::RfcFormat` |
| `.set` | Configurações da aplicação original (`Default.set`) | 3.074 bytes na amostra descrita | `HTK-DSO\0` (16B UTF-16LE) | Sem importação ou exportação SET. Alternativa disponível em sessão JSON nativa. |
| `.dfr`/`.drc` | Gravação contínua do Data Recorder | Variável por segmento | Layout pendente de validação | Sem importação ou exportação DFR/DRC. Alternativa disponível em captura e replay LSREC. |
| `.csv`/`.txt`| Exportação de dados tabulares e metadados de amostragem | Texto ASCII/UTF-8 | Tags `#CHANNEL:`, `#CLOCK=` | `hantek::storage::LegacyTsvExporter` |
| `.xls`/`.doc`| Exportação direta para Excel/Word (texto tabulado puro TSV) | Texto ASCII/UTF-8 | Tags `#CHANNEL:`, `#CLOCK=` | `hantek::storage::LegacyTsvExporter` |

---

## 2. Formato SQU (Sequenciador do Gerador de Sinais)

Identificado nas rotinas `FUN_004589d0` e `FUN_00458bf0` de `Scope.exe`. O arquivo possui **sempre exatamente 2.926 bytes**, divididos em 46 bytes de cabeçalho e 2.880 bytes de tabela de pontos.

### 2.1 Layout do Cabeçalho (46 bytes)

| Offset (Hex) | Offset (Dec) | Tamanho | Tipo (Little-Endian) | Campo / Descrição |
| :--- | :--- | :--- | :--- | :--- |
| `0x0000` | 0 | 16 bytes | `wchar_t[8]` (UTF-16LE) | Mágica: `48 00 54 00 4B 00 2D 00 44 00 53 00 4F 00 00 00` (`L"HTK-DSO\0"`) |
| `0x0010` | 16 | 8 bytes | `double` (IEEE-754 float64)| `speed_us`: Período/duração de cada passo em microssegundos (ex: 50.0, 100.0) |
| `0x0018` | 24 | 2 bytes | `uint16_t` | `num_tracks`: Número de trilhas digitais ativas (sempre 8 para D0..D7) |
| `0x001A` | 26 | 4 bytes | `uint32_t` | `num_points`: Número de pontos ativos na sequência ($1 \le N \le 1440$) |
| `0x001E` | 30 | 16 bytes | `uint8_t[16]` | `reserved`: Bytes zerados reservados para alinhamento |

### 2.2 Layout do Bloco de Amostras (2.880 bytes)

Iniciando no offset `0x002E` (46 bytes), existem exatamente 1.440 palavras de 16 bits (`uint16_t` little-endian), totalizando $1440 \times 2 = 2880$ bytes:
- Cada palavra corresponde a um passo no tempo.
- O bit $k$ ($0 \le k \le 7$) no byte menos significativo representa o nível lógico da trilha $D_k$ ($0 = \text{Baixo/0V}$, $1 = \text{Alto/5V}$):
  $$\text{Bit } 0 = D_0, \quad \text{Bit } 1 = D_1, \quad \dots, \quad \text{Bit } 7 = D_7$$
- O byte mais significativo da palavra permanece zero.

---

## 3. Formato RFC (Curvas de Referência do Osciloscópio)

Descompilado em `Scope.exe` em `0x004619c0` (abertura), `0x004626d0` (leitura dos dados) e `0x00442e80` (gravação dos dados).

### 3.1 Layout do Cabeçalho (8 bytes)

| Offset | Tamanho | Tipo (Little-Endian) | Campo / Descrição |
| :--- | :--- | :--- | :--- |
| `0x00` | 4 bytes | `uint32_t` | `num_points`: Quantidade de amostras gravadas (típico: 512, 4000) |
| `0x04` | 2 bytes | `uint16_t` | `volt_div`: Código da base de tensão ($V/\text{div}$) no instante da captura |
| `0x06` | 2 bytes | `uint16_t` | `zero_pos`: Posição do zero da linha de base ADC (offset de zero) |

### 3.2 Layout dos Dados ($N \times 2$ bytes)

Imediatamente após o offset `0x08`:
- Array de `num_points` inteiros sinalizados de 16 bits (`int16_t` little-endian).
- Cada valor representa a contagem ADC da amostra capturada.
- No caso de canal invertido, os valores são armazenados negados (`-sample`), conforme rotina `0x00442f58`.
- Fórmula do tamanho total do arquivo:
  $$\text{Tamanho}_{\text{RFC}} = 8 + (2 \times \text{num\_points}) \text{ bytes}$$

---

## 4. Formato AMR (Formas de Onda Automotivas)

Documentado em `docs/reverse-engineering/waveform-formats.md` e verificado contra os 87 arquivos de `Auto/wfm/*.amr`:
1. **Cabeçalho (26 bytes):**
   - Mágica: 20 bytes UTF-16LE `L"HTK-DSO-AM"` (formato de precisão simples) ou `L"HTK-NEW-AM"` (formato de contagens cruas).
   - `num_channels`: 2 bytes (`uint16_t`).
   - `num_points`: 4 bytes (`uint32_t`).
2. **Escalas ($16 \times C$ bytes):**
   - Par `double` ($V_{\max}, V_{\min}$) para cada canal.
3. **Amostras:**
   - Float32 em Volts (`HTK-DSO-AM`) ou int16 ADC (`HTK-NEW-AM`) por canal contíguo.

---

## 5. Formato SET (`Default.set`)

Localizado em `Hantek1008C/Default.set`, possui **exatamente 3.074 bytes**.
- **0x00..0x0F (16 bytes):** Assinatura mágica UTF-16LE `L"HTK-DSO\0"`.
- **0x10..0x23 (20 bytes):** Bloco de rede herdado da base comum de osciloscópios de rede Hantek (IP padrão `192.168.1.20`, máscara `255.255.255.0`, gateway `192.168.1.1`, porta `50000`).
- **0x24..0xC01 (3.038 bytes):** Serialização binária da estrutura MFC de parâmetros de canais:
  - Habilitação dos 8 canais analógicos.
  - Divisão de tensão ($V/\text{div}$) e acoplamento (DC/AC/GND).
  - Base de tempo ($t/\text{div}$) e posição do gatilho horizontal.
  - Gatilho: canal selecionado, borda de subida/descida, nível analógico de disparo.
  - Parâmetros dos cursores (Horizontal, Vertical, Trace, Cross) e ativação de canal matemático.

---

## 6. Formatos de Exportação (TXT, CSV, XLS, DOC)

A rotina descompilada em `0x004630f0` e `0x00462b90` prova que **XLS e DOC são arquivos texto ASCII/UTF-8 com separação por tabulação (TSV)**, sem qualquer estrutura binária OLE ou XML:

### 6.1 Formato de Metadados e Amostras por Canal

```text
#CHANNEL:CH1
#CLOCK=0.000001000
#SIZE=4000
#PROBE=1
#VOLTDIV=1.0000
#UNITS:V

0.0000
0.0520
0.1040
...
```

### 6.2 Formato Multicanal Tabular (CSV / TSV)

- Para **CSV**: separador vírgula `,`.
- Para **TXT / XLS / DOC**: separador tabulação `\t\t`.
- Linha de cabeçalho: `CH1\tCH2\tCH3\tCH4\tCH5\tCH6\tCH7\tCH8`.
- Amostras formatadas com 4 casas decimais: `%.4f`.

---

## 7. Implementação e Testes no LibreScope1008C

A importação de configurações SET e de gravações DFR/DRC segue indisponível. Para configurações e referências, use o [documento de sessão JSON](../architecture/session-persistence-and-migration.md). Para gravação contínua e replay, use [LSREC](../architecture/capture-durability-and-recovery.md). A conversão de arquivos existentes depende de amostras e da validação dos campos no aplicativo original.

Os módulos foram implementados em C++23 com semântica estrita de tipos, `std::expected` para propagação segura de erros e tolerância zero a corrupção de memória:
- `include/hantek/storage/squ_format.hpp` (`SquFormat::read`, `SquFormat::write`)
- `include/hantek/storage/rfc_format.hpp` (`RfcFormat::read`, `RfcFormat::write`)
- `include/hantek/storage/legacy_tsv_export.hpp` (`LegacyTsvExporter`)
- Testes automatizados integrados em `tests/test_legacy_formats.cpp`.
