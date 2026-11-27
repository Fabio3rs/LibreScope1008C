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
| `.set` | Configurações da aplicação original (`Default.set`) | 3.074 bytes na amostra descrita | `HTK-DSO\0` (16B UTF-16LE) | Importação parcial de ajustes verticais para sessão JSON via CLI e no modo Sintético da GUI. |
| `.dfr`/`.drc` | Nome-base e segmentos do Data Recorder | Variável por segmento | Gravação e replay DRC verificados em Demo, incluindo o nome-base DFR | Exportação headless para CSV e inspeção de segmentos no Qt Quick. |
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

As cópias local e instalada de `Default.set` têm **3.074 bytes** e os 36 primeiros bytes coincidem. Os hashes são distintos e estão registrados no [inventário](binary-inventory.md). A primeira diferença no conteúdo está em `0x66`. Ao todo, 1.437 bytes diferem.
- **0x00..0x0F (16 bytes):** Assinatura mágica UTF-16LE `L"HTK-DSO\0"`.
- **0x10..0x23 (20 bytes):** A sequência contém `00 00 02 00`, seguida por três palavras de 32 bits em little endian compatíveis com `192.168.1.20`, `255.255.255.0` e `192.168.1.1`, e `50 C3 03 00`. A palavra de 16 bits `0xC350` é compatível com a porta 50.000. A função dos demais bytes depende da rotina de leitura.
- **0x24..0xC01 (3.038 bytes):** O conteúdo varia entre as duas amostras. No trecho a partir de `0xB4`, vários bytes alternados mudam juntos.

O Ghidra mostrou dois caminhos para o mesmo nome no PE32 `Scope.exe` do inventário, com base `0x00400000`. O literal UTF-16 de caminho está em VA `0x0048BF90` e a assinatura em `0x00491E84`.

- O leitor curto em `0x004597D0` (RVA `0x597D0`) confere sete unidades UTF-16 e lê apenas até `0x21`, inclusive. O escritor em `0x0045A0C0` usa a mesma sequência de larguras. Os campos de `0x12`, `0x14`, `0x18`, `0x1C` e `0x20` correspondem, nessa ordem, aos deslocamentos `+0x264`, `+0x268`, `+0x270`, `+0x274` e `+0x26C` no objeto desse leitor.
- O caminho de abertura em `0x0046C200` chama `0x00461BB0`, que confere a assinatura e chama `0x00462790` e, por essa função, `0x0043F5E0`. O leitor completo consome as mesmas larguras até `0x21`, lê uma palavra em `0x22` para o campo `+0x115F8`, e começa a ler registros condicionais a partir de `0x24`. A palavra de `0x22` vale 3 nas duas amostras e aparece como índice de canal de fallback no leitor. O caminho de escrita chama `0x004641A0` → `0x00464520` → `0x00442FC0`.

O encadeamento e as larguras acima foram verificados estaticamente. A correspondência dos campos de aquisição e do restante do arquivo ainda requer gravações com uma alteração por vez no original.

### Registros dos oito canais

Em `0x00442FC0`, o escritor percorre oito índices. Para cada um, grava um DWORD a partir de `this + 0x17EEC + índice * 0xA0`. Quando o DWORD vale zero, o registro termina após quatro bytes. Quando é diferente de zero, seguem 26 bytes, com a sequência de larguras abaixo. O leitor `0x0043F5E0` chama `0x004417E0` com o DWORD e o índice e só lê o restante quando o DWORD é não nulo.

| Offset no registro | Largura em bytes | Campo de origem no escritor, sem stride |
|---:|---:|---:|
| `0x00` | 4 | `+0x17EEC` |
| `0x04` | 2 | `+0x17EF0` |
| `0x06` | 2 | `+0x17EF2` |
| `0x08` | 2 | `+0x17EF4` |
| `0x0A` | 4 | `+0x17EFC` |
| `0x0E` | 4 | `+0x17F00` |
| `0x12` | 2 | `+0x17EF6` |
| `0x14` | 2 | `+0x17EF8` |
| `0x16` | 4 | `+0x17F04` |
| `0x1A` | 4 | `+0x17F08` |

As duas cópias de `Default.set` contêm o mesmo primeiro registro de 30 bytes em `0x24`, seguido de sete registros de quatro bytes com DWORD zero. Essa sequência termina em `0x5E`, onde o escritor emite uma palavra de `+0x183E0` e um DWORD de `+0x117F4`. A tabela identifica a serialização observada. Os valores apresentados na interface ainda precisam de validação diferencial.

O campo `+0x17EF0` passa pelo setter `0x00441A90`, que aceita índices 0–8 e consulta a tabela de escala vertical em `this + 0x11600 + índice * 8`. O campo `+0x17EF4` alimenta `0x00438920`, que mapeia, por exemplo, 0 para ponta 1× e 1 para ponta 10×. Esses usos sustentam a interpretação dos índices. A inspeção ainda mostra os campos brutos.

Execute `python tools/reverse_engineering/inspect_scope_set.py arquivo.set` para inspecionar essa seção em JSON. As duas cópias produziram o mesmo resultado, com referência 3, primeiro registro com flag 1, campos `[8, 0, 0, 0, 1, 2923, 2923, 65535, 65535]` e fim da seção em 94. O inspetor rejeitou todos os 94 cortes antes do fim da seção. O conteúdo posterior permanece fora da inspeção.

No Scope.exe com título de versão 1.0.30, o menu File expõe Load Setup (ID `0x8056`) e Save Setup (`0x8057`). Foram preparadas cópias que alteram isoladamente o índice de escala do primeiro canal em `0x28` (8 para 6) e o de ponta em `0x2C` (0 para 1). Em modo Demo, no desktop privado, as tentativas de inicialização e seleção pelo diálogo não atingiram os breakpoints de leitura `Scope+0x61BB0`, `Scope+0x3F5E0`, `Scope+0x3F72D` e `Scope+0x3F7DA`. Os logs locais `set-run-*.log` e `set-explicit-*.log` ficam em `.work/generator-evidence/scope-csv-index-probe`. Essa execução identifica o ponto de entrada do menu, sem confirmar que o arquivo selecionado chegou ao leitor. A validação diferencial ainda está em aberto.

O mapa de mensagens MFC começa a registrar esses dois comandos em VA `0x0048AA78` (offset PE `0x89E78`). A primeira entrada associa `WM_COMMAND (0x111)` e ID `0x8056` a VA `0x0040A600`. A entrada seguinte, 24 bytes adiante, associa `0x8057` a `0x0040A720`. A leitura só chama `0x00461BB0` se o diálogo “Load Setup File...” retornar `IDOK (1)`, testado em `0x0040A683`. A gravação obtém o caminho do diálogo e chama `0x004641A0`. Na tentativa adicional em Demo, CDB listou os pontos do manipulador e do teste de retorno como habilitados após a resolução do endereço pelo módulo carregado, mas nenhum deles registrou execução. Log local `set-menu-hw-baseline.log`.

A repetição corrigiu dois problemas da automação. Os handles passaram a ser comparados explicitamente com `IntPtr.Zero`, e os arquivos foram colocados no diretório corrente do diálogo. A inspeção em `Scope+0x61CF1` mostrou que o diálogo resolvia o nome nesse diretório. Na primeira tentativa com o arquivo em outro local, `CFile::Open` retornou zero.

Com as três fixtures no diretório correto, o diálogo retornou 1, `CFile::Open` retornou 1 e o depurador confirmou a assinatura UTF-16. Em `Scope+0x3F72D`, antes da chamada ao setter, a primeira palavra na pilha foi 8, 6 e 8. Em `Scope+0x3F7DA`, antes da escrita de CX no campo de ponta, as palavras foram 0, 0 e 1, com EBX=0 para CH1. Cada variante alterou somente um byte da fixture original.

| Fixture | Byte alterado | SHA-256 |
|---|---:|---|
| Controle | — | `0e3ddba59905f10a1a5b39a317592322120d11be94dc50180f8eb72303e7c5c7` |
| Escala | `0x28` | `a0f37638e0559bd0e03edbf31e11a44146cf564a9f3006ec7b122ed07b715555` |
| Ponta | `0x2C` | `31176afc025687ef7bfc767d01ad4821d10c003cea8e151f8359b9754ad4e4c9` |

Os logs `set-differential-{baseline,scale,probe}.log` confirmam a transferência dos índices pelo leitor em Demo. A escala renderizada e a aplicação ao hardware ainda precisam de verificação.

Em nova execução no mesmo ponto, CDB leu os nove doubles de `ECX+0x11600`, usados por `0x00441A90`: 10, 20, 50, 100, 200, 500, 1.000, 2.000 e 5.000. Log `set-tables-baseline.log`. O inspetor identifica `vertical_scale_index` e `probe_index` em cada registro com flag não nula, além de manter os valores brutos. Ele não aplica a escala de exibição nem altera a configuração do aparelho.

No round-trip em Demo, cada uma das três fixtures foi aberta por Load Setup e salva em um nome novo por Save Setup. Os três arquivos de saída tinham 3.074 bytes e foram idênticos às respectivas entradas em todos os bytes, incluindo os pares de índices `(8,0)`, `(6,0)` e `(8,1)`. A tabela de SHA-256 acima também vale para essas saídas. O diálogo moderno “Save Setups As...” expôs o campo de nome com ID 1001 e confirmou a gravação pelo botão 1. Logs locais `set-save-{baseline,scale,probe}.log`, executados pelo script local `run-set-roundtrip.ps1` no diretório do probe. O ensaio cobre os três arquivos em Demo.

Para editar uma cópia de um SET existente, execute `python tools/reverse_engineering/inspect_scope_set.py entrada.set --channel 1 --vertical-scale-index 6 --output saida.set`. É possível informar `--probe-index` junto ou separadamente. A ferramenta requer um canal que já tenha os campos no arquivo, grava em destino exclusivo e copia os demais bytes. A validação cobre a seção de canais e a presença do início da seção seguinte. Os arquivos gerados com as alterações de CH1 coincidiram byte a byte com as duas variantes verificadas no Scope.exe. Também foi verificada a rejeição de destino existente, canal sem campos, índice de ponta fora da faixa e ausência da seção seguinte. O fluxo opera sobre um SET de referência e não aplica configurações no LibreScope.

Uma fixture de dois canais foi construída substituindo os quatro bytes de CH2 em `0x42` pelos 30 bytes do registro de CH1 e preservando os bytes posteriores. O Scope.exe em Demo atingiu o setter de escala e a escrita de ponta para os dois registros. Em `Scope+0x3F7DA`, EBX foi 0 e 1, respectivamente. Load Setup seguido de Save Setup preservou os 3.100 bytes, SHA-256 `c559d6b207cde6b0f96633e1591f9e6a4973339d2b902ab4c58adf895719b6a5`. O inspetor encontrou CH3 em `0x60` e fim da seção em `0x78`. Alterar a ponta de CH2 nessa fixture pela ferramenta trocou somente o byte em `0x4A`. Log local `set-save-two-channel.log` e arquivos `set-{roundtrip,saved}-two-channel-*.set`. A duplicação serviu para validar o layout e não determina quais parâmetros de CH1 são adequados para CH2 em bancada.

No diálogo Vertical Setup do Scope.exe 1.0.30 em Demo, o seletor de canal (controle 1008) abriu em CH1 após ajustar a referência em `0x22` para zero em todas as três fixtures. Os pares de índices `(8,0)`, `(6,0)` e `(8,1)` produziram `5.00V / x1`, `1.00V / x1` e `50.0V / x10` nos controles 1076 e 1154. O inspetor divide a tabela de `+0x11600` por 1.000 para expressar a escala nominal de entrada em V/div, e multiplica pelo fator decodificado pela tabela de `0x00438920` para informar a escala exibida. O cálculo coincidiu com as três leituras da interface. Esse resultado descreve a exibição da escala, sem aferição elétrica. Probe local `run-set-vertical.ps1`.

Com o índice de escala 8 (5 V/div na entrada), o mesmo teste em Demo verificou todos os índices de ponta no SET. Os controles 1076 e 1154 retornaram:

| Índice | Ponta | Escala exibida |
| --- | --- | --- |
| 0 | x1 | 5.00V |
| 1 | x10 | 50.0V |
| 2 | x100 | 500V |
| 3 | x1000 | 5.00kV |
| 4 | x10000 | 50.0kV |
| 5 | 20:1 | 100V |
| 6 | CC65(1mV/10mA) | 50.0A |
| 7 | CC65(1mV/100mA) | 500A |
| 8 | CC650(1mV/100mA) | 500A |
| 9 | CC650(1mV/1A) | 5.00kA |
| 10 | CC1100(100A) | 500A |
| 11 | CC1100(1100A) | 5.00kA |

O JSON do inspetor mantém `input_volts_per_division` para a entrada e informa `display_amps_per_division` para os índices 6–11. Para os índices 0–5, informa `display_volts_per_division`. Os valores representam as escalas nominais observadas na interface.

O leitor headless `read_scope_set_channels()` em `hantek_core` consome o prefixo e os oito registros de canal. Ele preserva os índices brutos, retorna a escala nominal de entrada e os metadados da ponta quando o índice é conhecido e deixa o restante do arquivo no stream.

O WORD de acoplamento fica em `+0x06` no registro do canal (`+0x17EF2` no objeto Scope, `0x2A` no primeiro registro). Em Demo, mantendo os demais bytes iguais e a referência de canal em CH1, os valores 0, 1 e 2 exibiram DC, AC e GND no ComboBox 1078 do diálogo Vertical Setup. Os logs locais são `set-save-field-control.log`, `set-save-field-2a.log` e `set-save-field-2a-2.log`. O inspetor Python e o leitor C++ preservam o índice e decodificam esses três valores. A importação de escala e ponta ainda deixa o acoplamento fora da aplicação à sessão. O ensaio em Demo verifica a exibição, sem confirmar o comportamento elétrico do Hantek.

O DWORD em `+0x0A` (`+0x17EFC`, CH1 em `0x2E`) controla **BW Limit**. Em Demo, a mudança 0 → 1 marcou o botão 1030. O DWORD em `+0x0E` (`+0x17F00`, CH1 em `0x32`) controla **Invert**. A mudança 1 → 0 desmarcou o botão 1150. Nos dois casos, `BM_GETCHECK` confirmou o estado e o botão ON/OFF 1075 permaneceu marcado. Logs de carregamento `set-save-check-{control,2e,32}.log` e script local `run-set-checks.ps1`. O limite de banda fica disponível como metadado. A inversão é aplicada à configuração do canal e ao perfil de calibração da sessão.

O DWORD inicial do registro também corresponde ao estado ON/OFF do canal no diálogo Vertical Setup do Scope. Com CH1 selecionado, os marcadores 1 e 2 exibiram ON e preservaram a escala de 5 V/div. Substituir o registro completo de CH1 por um DWORD zero, como nos sete registros vazios do arquivo original, exibiu OFF e 1 V/div. O ensaio usou `BM_GETCHECK` no botão 1075 em Demo, com o restante do arquivo preservado. O inspetor informa `enabled` para esse estado e a leitura C++ o representa pela presença do registro. A importação em modo Sintético restaura a seleção de canais pelos oito marcadores e conserva os demais ajustes dos canais sem registro ativo. Logs locais `set-save-marker-{control,zero,two}.log`.

Em `ac15c446`, o probe local `.work/set-import-activation-audit.cpp` foi ligado ao `hantek_core` Release no WSL2. O JSON da sessão importada coincidiu com o inspetor Python na seleção dos oito canais e na escala e inversão dos canais ativos em 17 arquivos Scope Demo (16 hashes distintos). O conjunto inclui as 12 opções de ponta e um arquivo de dois canais ativos, SHA-256 `c559d6b207cde6b0f96633e1591f9e6a4973339d2b902ab4c58adf895719b6a5`. O diálogo informa quando o SET contém acoplamento diferente de DC ou limite de banda que ficam sem aplicação.

Para importar os ajustes verticais verificados em uma sessão existente, execute `hantek_cli --import-set-vertical entrada.set sessao.json > nova-sessao.json` em um shell com redirecionamento UTF-8, usando um destino diferente da sessão de origem. A CLI escreve a sessão em stdout e os diagnósticos em stderr. A importação aplica a escala de exibição e o perfil da ponta nos canais presentes. As pontas sem perfil de catálogo são representadas como personalizadas, com unidade e fator observados. A troca de ponta limpa a tara, o deslocamento vertical e o nível de disparo se o canal for a fonte de trigger. Os coeficientes ADC da sessão são preservados. Índices desconhecidos interrompem a importação inteira. A operação cobre somente os campos verticais verificados.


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

## 7. Gravador DRC e DFR

O executável x86 `Scope.exe` 1.0.30 (SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9`) tem dois seletores de arquivos. A rotina `0x00420B90` usa o filtro `*.dfr` e a rotina `0x0045D9C0` usa `*.drc`. O botão Record, comando `0x80EA`, aponta para `0x0040B400` na tabela MFC (offset PE `0x8AD48`). O manipulador alterna a visibilidade dos controles do gravador por `0x0045F9B0`. O comando `0x803C` (offset PE `0x89F34`) chama `0x0040D850`, que constrói o diálogo Data Recorder em `0x00420970` (recurso 214).

No diálogo Data Recorder, a entrada manual `legacy-record.dfr` no campo 1355 e o botão Start 1137 atingiram `0x00420D60`, `0x00418520`, `0x00442FC0` e `0x00442E80`. O Scope produziu apenas `legacy-record.0.drc` (1.732.956 bytes, 27 quadros, SHA-256 `5c8b5f309d15f2a033a6582ff50d25e00ca04bb4d82d3990ba0c17d93098ad69`). Ao selecionar Play Back (1359), o mesmo nome-base `legacy-record.dfr`, sem arquivo físico com essa extensão, atingiu o leitor de metadados `0x0043F5E0` e o de dados `0x0043DC00`. Logs `set-save-dfr-write.log` e `set-save-dfr-replay.log`. Essa execução demonstra o uso de DFR como nome-base dos segmentos DRC no fluxo verificado em Demo.

No modo Demo em desktop privado, o caminho foi preenchido no controle 1407 e a gravação iniciada pelo botão 1399. Após a confirmação do modo de gravação e cerca de três segundos, o Scope produziu `demo-record.0.drc`, com 2.309.532 bytes e SHA-256 `270eba7df4dcd3f847a80e5ddd630f592538ba0cfe9b7dda9b461471b4a45452`. CDB atingiu a rotina de criação de segmento em `0x00418520`, chamada em `0x0043BE7B` no despacho da operação `0x4C`. A rotina de composição do nome `0x00418880` usa a extensão `.drc`.

Ao selecionar Play Back (1401) e abrir o segmento gerado, CDB confirmou chamadas a `0x004407B0` e ao leitor `0x0043F5E0`. O Scope chegou à mensagem “Play back stop!”. Em `0x00440979`, após a primeira busca, a posição era zero. Em `0x00440992`, após ler os metadados, era `0xC9C` (3.228 bytes). Na segunda gravação, a busca para o fim imediatamente antes da primeira escrita de metadados (`0x00440E07`) também retornou zero.

O escritor de metadados `0x00442FC0` emite campos de aquisição com larguras de 2, 2, 4, 4, 4, 2 e 2 bytes. Os registros de canal vêm a partir de `0x14`, com os mesmos offsets de objeto usados por SET. As duas amostras têm os oito marcadores ativos. O limite `0xC9C` foi confirmado neste perfil e depende da configuração serializada.

A rotina `0x00440A70` chama `0x00442E80` para cada canal ativo, em ordem crescente. A segunda rotina grava `uint32_t` com a contagem, dois `uint16_t` dos campos de canal `+0x17F1A` e `+0x17F18`, e a quantidade indicada de amostras `int16_t`, em little-endian. Com a inversão ativa, o escritor nega as amostras antes de gravar. Na segunda execução, CDB registrou chamadas para os índices 0, 1 e 2, contagem 4.000 e palavras auxiliares 6 e 17. As oito amostras de CH1 lidas do buffer no ponto de entrada, `20, 32, 45, 60, 72, 85, 100, 112`, eram idênticas às do arquivo após o prefixo de oito bytes.

| Amostra DRC | Bytes | Registros por canal de 4.000 amostras (somados) | Quadros de oito canais |
| --- | ---: | ---: | ---: |
| `demo-record.0.drc` | 2.309.532 | 288 | 36 |
| Segunda gravação | 1.476.700 | 184 | 23 |

Uma varredura de ambos os arquivos percorreu todos os registros de 8.008 bytes e terminou exatamente no EOF. A segunda gravação tem SHA-256 `3d5c854f75784e8721b8404677fa2e24e5f81518eb8b159e59ad938e7370c15e`. Logs `set-save-recorder-offsets.log` e `set-save-recorder-write.log`.

As palavras após a contagem são os índices de escala vertical e base de tempo do registro. O caminho de aquisição copia o índice de escala do canal de `+0x17EF0` para `+0x17F1A` em `0x00442012`. Em `0x00441FCC`, copia o índice horizontal de `+0x17F54` para `+0x17F18`. O leitor confere os limites de 9 e 41 índices em `0x0043DC84` e `0x0043DCAC`. Ao selecionar 1,000 ms/div no ComboBox 1002 antes de gravar, CDB registrou que a segunda palavra passou de 17 para 18 e a primeira permaneceu 6. O par `(6, 18)` também aparece no arquivo da terceira gravação. Log local `set-save-recorder-time.log`. A base de tempo é um ajuste de exibição, e a cadência de aquisição ainda requer validação para converter os registros em uma linha temporal.

Uma gravação Demo após abrir um SET com CH1 ativo e escala de índice 4 confirmou o par `(4, 21)`. O cursor de reprodução retornou `0xBE6` (3.046 bytes) depois dos metadados. A diferença de 182 bytes frente às gravações de oito canais equivale aos sete registros reduzidos de 30 para 4 bytes. A varredura encontrou 125 quadros de CH1 e encerrou no fim do arquivo de 1.004.046 bytes, SHA-256 `acd9e8575775a95c7ce05809d111930780a94ec309bfc84a489712aa679c3acc`. Artefato `scale-record.0.drc` e logs `set-save-recorder-scale.log` e `set-save-recorder-scale-offsets.log`. A concordância nesses perfis ainda não determina o tamanho geral dos metadados.

Artefatos locais em `.work/generator-evidence/scope-csv-index-probe`. A amostra inicial fica em `demo-record.0.drc`, com logs `set-save-recorder.log` e `set-save-recorder-replay.log`. A comparação cobre o sinal bruto em Demo. A conversão física e a validação de continuidade seguem abertas.

Execute `python tools/reverse_engineering/inspect_scope_drc.py demo-record.0.drc` para inspecionar o segmento. Depois dos canais, o escritor `0x00442FC0` emite o modo de disparo de 2 bytes e um campo de 4 bytes. O modo é armazenado em `+0x183E0` pelo setter `0x004424E0`, e `0x0043C6E0` usa o valor ao preparar a configuração de trigger. Nos modos globais 0–2, seguem as opções (2 bytes para modo 0, 6 para 1 ou 2) e 22 bytes comuns. No modo 3, seguem 2 bytes de seleção e oito registros de disparo por canal, cada um com modo de 2 bytes, opções de 2 ou 6 bytes e 14 bytes comuns. O leitor original `0x0043F5E0` percorre as mesmas ramificações. Em seguida vêm o marcador FFT de 4 bytes, 28 bytes adicionais se FFT estiver ativa e 2.934 bytes finais.

Os offsets calculados coincidiram com CDB nos arquivos de oito canais e de CH1. Os modos 1 e 2, os registros do modo 3 e a seção FFT foram testados com dados sintéticos baseados no leitor e no escritor. O modo 3 ainda não foi observado em uma gravação do Scope. Para diagnósticos de variantes desconhecidas, informe um endereço confirmado com `--waveform-offset`.

O inspetor percorre os quadros em ordem de canal ativo, recusa registros incompletos e informa em JSON a contagem e as primeiras amostras brutas por canal, os índices de escala e base de tempo e o SHA-256 dos bytes de cada canal. A leitura usa lotes de até 64 KiB e mantém os valores no domínio `int16`. As duas primeiras gravações Demo produziram 36 e 23 quadros. Foram conferidas também a rejeição de três cortes em cada gravação e a leitura de uma fixture com CH1 e CH8 ativos e um registro maior que 64 KiB.

Para extrair os valores gravados de CH8, use `python tools/reverse_engineering/inspect_scope_drc.py demo-record.0.drc --raw-channel 8 --raw-output ch8.s16le`. A saída concatena o payload `int16` little-endian dos registros do canal, sem timestamps ou marcadores de quadro. Ela é publicada após validar os registros de todos os canais, em um destino novo num sistema de arquivos com suporte a links físicos. No arquivo Demo, os 288.000 bytes de CH8 coincidiram com uma extração independente. Foram verificadas a preservação de destino existente e a ausência de saída em caso de truncamento ou canal desativado.

Na exportação de sinal, o Scope chama `0x00442E00` com amostra assinada, índice vertical e fator de ponta. A rotina avalia `(((raw + 2048) * 3.3 / 4095 - 1.65) * 10 / fator_vertical) * fator_ponta` e arredonda o resultado para Float32. CDB capturou oito entradas e oito resultados Float32 na exportação TXT de CH1 em Demo, escala 6 e ponta 1×. As oito entradas coincidiram com o início da segunda gravação DRC. Os oito resultados passaram em comparação bit a bit com `scope_export_raw_to_physical()` em `scope_csv.hpp`. Log `set-save-voltage-probe.log`. Essa é a conversão nominal do exportador do Scope. O leitor e o exportador DRC usam essa conversão nominal. A validação elétrica segue pendente.

O leitor C++ `read_scope_drc()` em `hantek_core` entrega as amostras brutas em lotes de até 8.192 valores, com índice do quadro, canal, ponta, escala vertical e base de tempo. O visitante pode cancelar a leitura. O leitor rejeita registros incompletos e índices de escala ou base de tempo fora da tabela conhecida. Um probe independente no Windows confirmou 36 quadros e 144.000 amostras por canal no arquivo de oito canais, e 125 quadros e 500.000 amostras no arquivo de CH1.

`librescope_export --drc-csv entrada.drc -o saida.csv` exporta um segmento com quadro, canal, índice da amostra no quadro, índices de configuração, amostra bruta e valor nominal com unidade. O CSV preserva a ordem original e não atribui timestamps. O destino precisa ser novo. Em caso de cancelamento, truncamento ou unidade de ponta desconhecida, o exportador descarta o temporário. A saída Windows da gravação Demo de oito canais teve 1.152.000 linhas de amostras, todas comparadas com uma decodificação independente do DRC. SHA-256 `7d6fc4b507378ea49e8b899fc7b4bada131d056ea6ddcdd0ba5b90215262069f`.

O seletor Interval(S) (1402) entrega `CBN_SELCHANGE` ao manipulador `0x0045F1A0`, que guarda o índice em `+0x1168C`. Na repetição em Demo, o controle exibiu `0.5` antes da gravação. O segmento de 2.565.788 bytes e 40 quadros teve os mesmos 3.228 bytes de metadados do segmento com seleção Fastest. SHA-256 `94257bc4d3504cf9ac462fbd78bb184ee58db1856937df209307df8e1ab37552`. Essa comparação verifica que a mudança do seletor não apareceu nos metadados desses arquivos. O ensaio, feito com depurador e tempos de gravação diferentes, não mede se o intervalo selecionado foi respeitado.

No replay, `0x004404A0` busca a posição do quadro, chama `0x0043DC00` para cada canal habilitado e memoriza a posição de arquivo seguinte em `+0x115B0`. Ao atingir o EOF, procura o próximo segmento. O caminho verificado avança por quadros e segmentos, sem ler um carimbo temporal por quadro. O formato observado sustenta um eixo por quadro e índice de amostra. A duração das lacunas e a continuidade temporal entre quadros não podem ser estabelecidas por esses campos.

`IndexedScopeDrc` em `hantek_core` indexa os offsets de um segmento imutável. A abertura verifica os limites de cada registro e pula seus payloads, sem decodificá-los. A busca decodifica somente o quadro solicitado por meio do mesmo leitor em lotes usado na exportação. Um probe no Windows leu todos os quadros em ordem inversa e comparou as amostras com a leitura sequencial. Os 36 quadros de oito canais e os 125 de CH1 coincidiram.

`IndexedScopeDrc::read_display_frame()` entrega um `SampleBatch` com valores nominais e unidades de ponta dos canais disponíveis, sequência baseada no quadro e qualidade temporal desconhecida. O chamador passa um limite total de amostras do quadro. O teste de formatos legados verifica os valores convertidos, a leitura em mais de um lote, a ausência de taxa válida e a rejeição de um quadro que excede esse limite.

No Qt Quick, **Abrir captura** aceita segmentos DRC. Ao selecionar um arquivo `nome.N.drc`, o aplicativo reúne os segmentos com o mesmo prefixo na pasta, ordena pelo número e abre o primeiro quadro disponível. A indexação ocorre em segundo plano. O seletor usa um índice global de quadro e sinaliza uma lacuna na retomada após um segmento ausente ou danificado. A duração da lacuna permanece desconhecida. A visualização aceita até 1.048.576 amostras por quadro, somadas as dos canais.

O botão **Exportar captura** grava a sessão DRC completa em segundo plano, com o mesmo formato de `--drc-session-csv`. O CSV contém índices de quadro e de amostra, valores brutos e nominais e marcas de lacuna antes e depois do quadro. A operação pode ser cancelada e exige um destino novo.

A abertura para inspeção mantém o prefixo de quadros estruturalmente completos quando a leitura de um segmento falha e retoma no próximo segmento numerado. A interface informa quantos segmentos tiveram erro e indica uma lacuna terminal quando a falha ocorreu depois do último quadro legível. A exportação por segmento continua exigindo um arquivo integral. Os arquivos originais são abertos somente para leitura.

`librescope_export --drc-session-csv nome.N.drc -o saida.csv` exporta os quadros legíveis da sequência usando a mesma política de recuperação da GUI. As colunas `GapBeforeFrame` e `TerminalGapAfterFrame` indicam limites de lacuna em todas as linhas do quadro correspondente. `Frame` é o índice global de quadro, começando em zero. A opção `--drc-csv` mantém a validação estrita por arquivo e o layout anterior.

O comando de sessão também aceita `nome.dfr` como nome-base para procurar os arquivos `nome.N.drc`. Se houver um arquivo DFR selecionável, o diálogo **Abrir captura** também usa seu nome-base. Quando o Scope gera apenas os segmentos, selecione qualquer arquivo DRC existente na GUI.

Em `75bdaa63`, os três conjuntos gravados pelo Scope em Demo foram exportados por nome-base DFR no Windows x64 e no WSL2. Cada par de CSVs coincidiu byte a byte, inclusive configuração, amostras e valores nominais. Os CSVs estão em `.work/drc-cross-platform-audit-2620d36e54224414a6b145a74a8086e2`.

| Sessão | Quadros | SHA-256 do CSV de sessão |
|---|---:|---|
| `demo-record` | 36 | `c31bcdc4a03284072fb59cec3ec3da5d68daf2ab532d5f802bc1039b8abb38f2` |
| `legacy-record` | 27 | `ffa8308fd31188d86fc6f46aadaf58d1f94b14d218e531de9ab293c45463e78f` |
| `scale-record` | 125 | `54d56c0499fb940d928263b90b8389474d4c57a581ca5c480b6a1b4563aece50` |

O ensaio confirma a equivalência entre plataformas para os arquivos Demo disponíveis. A validação de outros layouts produzidos com o Hantek conectado segue pendente.

Na exportação da sessão `demo-record`, um buffer de saída de 64 KiB reduziu a mediana de 1,027 s para 0,987 s com entrada em DrvFs e saída em ext4. Com entrada e saída em ext4, as medianas foram 0,595 s e 0,568 s. Cada comparação usou oito pares alternados após um par de aquecimento no WSL2, GCC 13.3 Release, com `a2511280` como base. Os tempos incluem a indexação, a formatação e a escrita, sem flush durável ou limpeza do cache do sistema. Todas as saídas mantiveram o SHA-256 da tabela. A redução de 3,8–4,6% se refere a esse arquivo e ambiente. O teste funcional de formatos legados também passou no Windows.

Com o buffer de 64 KiB em ambas as variantes, a substituição da formatação de cada campo pelo `std::to_chars` reduziu a mediana para a sessão `demo-record` de 0,547 s para 0,131 s. Foram oito pares alternados, após um de aquecimento, com entrada e saída em ext4, WSL2 GCC 13.3 Release e `86616fbc` como base. A comparação de SHA-256 entre as duas variantes cobriu os três arquivos Demo, em exportação de segmento e de sessão. Os seis pares coincidiram.

O teste diferencial em `353d320c` também usou 12 DRCs sintéticos de um canal, um por perfil de ponta. Cada arquivo tinha nove quadros, um por escala, com os 4.096 códigos ADC assinados e os dois extremos de Int16. As 442.584 linhas de dados produziram o mesmo SHA-256 por arquivo nas duas variantes. `TestLegacyFormats` passou com ASan e UBSan no WSL2.

O índice DRC passa a calcular os deslocamentos a partir dos cabeçalhos e do tamanho validado de cada payload. A mediana de abertura de 100.000 quadros sintéticos com oito canais e 32 amostras por canal (57.603.228 bytes) caiu de 1,080 s para 0,829 s em ext4 no WSL2 GCC 13.3 Release. Foram oito pares alternados após um de aquecimento, com `fb09eee2` como base e sem limpar o cache do sistema. A medição cobre a indexação, sem decodificar amostras para exibição. Os três CSVs Demo mantiveram os hashes acima e `TestLegacyFormats` passou no Windows e no WSL2.

## 8. Implementação e Testes no LibreScope1008C

A importação SET cobre ativação, escala vertical, ponta e inversão por canal. No modo Sintético, o diálogo de sessão também aceita SET e aplica esses ajustes à sessão aberta, que pode então ser salva em JSON. O diálogo e a CLI avisam quando um pedido de acoplamento diferente de DC ou de limite de banda fica sem aplicação. A CLI escreve os avisos em stderr e a sessão JSON em stdout. A integração DRC cobre a inspeção por quadro, a exportação de sessões na interface e a exportação headless de sessões ou segmentos. Para configurações e referências, use o [documento de sessão JSON](../architecture/session-persistence-and-migration.md). Para gravação contínua e replay, use [LSREC](../architecture/capture-durability-and-recovery.md).

Os módulos foram implementados em C++23 com semântica estrita de tipos, `std::expected` para propagação segura de erros e tolerância zero a corrupção de memória:
- `include/hantek/storage/squ_format.hpp` (`SquFormat::read`, `SquFormat::write`)
- `include/hantek/storage/rfc_format.hpp` (`RfcFormat::read`, `RfcFormat::write`)
- `include/hantek/storage/legacy_tsv_export.hpp` (`LegacyTsvExporter`)
- Testes automatizados integrados em `tests/test_legacy_formats.cpp`.

Em Scope.exe 1.0.30 (SHA-256 aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9), a desmontagem x86 confirma a escrita de BW Limit em +0x17EFC na instrução 0x004414A4 e a escrita de acoplamento em +0x17EF2 na instrução 0x004415C0. Ambos os setters passam o código 2 ao despachante 0x0043DA60 (chamadas 0x004414D1 e 0x004415E4). O caminho de leitura do arquivo também escreve os campos diretamente em 0x0043F818 e 0x0043F776, respectivamente. As importações dsoSetGND e dsoExitGND ficam em 0x00486280 e 0x0048627C. A chamada observada em 0x0043B0CD é parte da rotina de calibração e não demonstra acoplamento GND por canal. Ainda é preciso seguir o evento 2 até o consumidor e observar o tráfego USB para distinguir metadados, processamento no host e configuração do frontend.

O consumidor em 0x004409A1 chama 0x00438850 para obter o evento e, com código diferente de zero, chama 0x0043B2A0 em 0x004409CF. O despacho do código 2 é 0x0043B349–0x0043B365 e chama 0x0043C2B0. No laço de oito canais em 0x0043C2E2–0x0043C357, a palavra de acoplamento do registro (+0x06, leitura em 0x0043C2EF) é copiada para +0x117C0 + 2 × canal. O DWORD BW Limit não é lido nesse laço. No ramo USB, o wrapper 0x00439850 chama dsoSetCHNum, dsoSetCHOpen e dsoSetCHVolt respectivamente em 0x004398A3, 0x004398B8 e 0x004398CF. A chamada de dsoSetCHVolt usa o vetor de +0x170D0 e não recebe o vetor de acoplamento como argumento. O despacho comum pode, portanto, provocar tráfego normal de reconfiguração de canais mesmo se o ajuste não mudar o frontend. Para concluir a distinção é necessário comparar os payloads e o efeito elétrico ao variar um controle por vez.

Na mesma cadeia, 0x0043C3D6–0x0043C3E7 copia 108 bytes de +0x11790 para o argumento de 0x00439850, incluindo as palavras de acoplamento à distância +0x30. O wrapper copia esse argumento para a pilha em 0x00439877. No ramo USB observado, os três calls usam os campos do objeto em +0x170E0/+0x170F8, +0x170B0 e +0x170D0, e não o argumento de acoplamento. Em HTNTLVDll.dll (SHA-256 c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117), dsoSetCHVolt em 0x10006160 lê exclusivamente o vetor de palavras informado e converte os elementos em códigos 0–3 no laço 0x100061B0–0x100061EB. A escrita de nove bytes ocorre em 0x100061F4 e a validação do ACK em 0x10006210. Não há bits explícitos de acoplamento ou largura de banda no A2 desse ramo. A conclusão é limitada ao caminho analisado e não estabelece o comportamento elétrico nem cobre outros ramos do executável.

A condição de transporte em Scope.exe 0x0043987F–0x00439901 seleciona o ramo USB quando a palavra em +0x115F4 vale zero. Quando vale 1, a chamada em 0x00439901 passa uma cópia da estrutura de 108 bytes à importação 0x00486188, dsoLANSetCHAndTrigger de HTLANDll.dll (SHA-256 06c0deb36544f7e95f1446afd925cdd0995ee20aa0e6d9b9bc706797440f18ba, RVA 0x46E0). Assim, existe um consumidor explícito dessa estrutura no ramo LAN, enquanto o ramo USB usa os vetores separados. Essa distinção é evidência de ABI e não demonstra que o firmware de um modelo ligado por LAN aplique cada campo. Para o Hantek 1008C, a comparação física continua restrita ao ramo USB.

Rechecagem pela bridge GhidrAssistMCP 3.1.0 no Scope.exe instalado, com o mesmo SHA-256 registrado acima: em 0x0043F5E0, o ramo DRC de modo 3 lê a seleção em +0x11802 e percorre oito registros. Cada submodo passa por 0x004424E0. O ramo 0 lê uma palavra usada como borda; o ramo 1 lê uma palavra e um DWORD; o ramo 2 lê três palavras. Os campos comuns incluem a palavra de nível em +0x17F4A e a base horizontal em +0x17F54, ambos relativos ao registro do canal com passo 0xA0 no objeto. A regressão C++ 2b097821 usa submodos mistos e verifica a posição do primeiro quadro com FFT ligada e desligada. O pseudocódigo confirma a estrutura do leitor original; ainda falta um arquivo real gravado nesse modo.
