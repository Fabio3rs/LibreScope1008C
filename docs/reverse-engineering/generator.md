# Protocolo do Gerador de Sinais (Signal Generator)

O manual do Hantek 1008 descreve um gerador programável de ondas quadradas com oito saídas digitais D0–D7, nível LVTTL e faixa nominal de 0 a 250 kHz. O conector digital e a saída de compensação da ponta de prova aparecem separados na seção 1.9, p. 9. As especificações do gerador estão no apêndice, p. 43.

A seção 3.13, pp. 31–33, descreve padrões com 3, 5 ou 8 trilhas, número de pulsos, nível inicial alto ou baixo e largura editável por pulso. O manual apresenta essas funções do aplicativo. A correspondência com argumentos USB, unidades e limites de tabela vem da análise da DLL e dos PCAPs. Neste projeto, o gerador virtual permanece disponível e o backend USB retorna `NotSupported` para configuração e início da geração.

Fonte local: `Hantek1008_Manual.pdf`, SHA-256 `66a921dd17dd17a5d06395007d63bbfd494564acf6231553ec929a48f562a577`. A numeração impressa começa duas páginas depois da abertura do PDF.

## 1. Comandos de Hardware (`HTNTLVDll.dll`)

### 1.1. Ativação de Saída do Gerador (`dsoSetGeneratorOutput` - RVA `0x6AD0`)
A ativação envia dois comandos sequenciais ao dispositivo:
1. **Comando 1:**
   - Envia: `[0xB7, arg2]` (2 bytes)
   - Recebe confirmação.
2. **Comando 2:**
   - Envia: `[0xBB, arg4, arg3]` (3 bytes)
   - Recebe 1 byte de confirmação: `0xBB`.

### 1.2. Configuração de Temporização em Microsegundos (`dsoSetGeneratorTimeUS` - RVA `0x6B90`)
- **Comando Enviado:** `[0xB9, flag, t0, t1, t2, t3]` (6 bytes)
  - `0xB9`: Código da instrução.
  - `flag`: Modo de temporização (1 ou 2).
  - `t0..t3`: Inteiro de 32 bits em little-endian representando o período em microssegundos (ou ticks de clock base calculados a partir de fórmulas de calibração em ponto flutuante).
- **Resposta Esperada:** `[0xB9]` (1 byte de confirmação).

### 1.3. Ajuste de Frequência (`dsoSetFrequency` - RVA `0x6630`)
- A DLL exporta uma rotina de ajuste de frequência. Sua presença por si só não caracteriza quais formas de onda o hardware produz.

## 2. Padrões de Diagnóstico Automotivo
Os sinais de simulação de sensores utilizam tabelas de pulsos pré-calculadas enviadas ao microcontrolador ou alternadas via temporizador em hardware, garantindo sincronismo adequado para testes de bancada de centrais de injeção eletrônica (ECU).

## 3. Referências cruzadas no Ghidra

- `HTNTLVDll.dll` (base `0x10000000`), SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117`.
- `Scope.exe` (base `0x00400000`), SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9`.

| Símbolo | VA da DLL | RVA | IAT e chamadas em Scope.exe |
| --- | --- | --- | --- |
| `dsoSetGeneratorTimeUS` | `0x10006B90` | `0x6B90` | IAT `0x00486258`, chamadas `0x0043A000`, `0x0043A0D0` |
| `dsoSetGeneratorOutput` | `0x10006AD0` | `0x6AD0` | IAT `0x0048625C`, chamadas `0x0043A026`, `0x0043A070`, `0x0043BFA4`, `0x0043BFF8`, `0x0043C05A`, `0x0043C098` |
| `dsoSetIOEnableProgram` | `0x100072B0` | `0x72B0` | IAT `0x00486260`, chamada `0x0043C0D3` |
| `dsoSetFrequency` | `0x10006630` | `0x6630` | Vínculo com o editor D0–D7 ainda em investigação |
| `dsoDownload` | `0x100035C0` | `0x35C0` | Vínculo com o editor D0–D7 ainda em investigação |

Os auxiliares USB da DLL ficam em `0x10002D80` (escrita) e `0x10002A80` (leitura). A inicialização em `0x00439F90` configura tempo antes de saída. Os campos acessados no objeto de Scope ficam em `+0x17C70` (tempo), `+0x17C78` e `+0x1712C` (argumentos de saída) e `+0x17C94` (argumento associado ao número de trilhas).

A análise estática de `B9` mostrou que o campo de 32 bits contém uma contagem calculada. Para tempo de pelo menos 20 µs, o modo 1 trunca `24 × tempo`. Abaixo de 20 µs, o modo 2 trunca `12 × tempo − correção`, com piso zero e correções de 14,68 para três trilhas, 22 para cinco e 32,98 no ramo restante. A DLL lê uma resposta após `B7` e testa explicitamente o ACK de `BB` ao decidir o sucesso de `dsoSetGeneratorOutput`. A rotina de modo de programação envia `BC` com o bit menos significativo do argumento e verifica o ACK `BC`. As fórmulas e referências são evidência do binário. O efeito elétrico e o vínculo da exportação `dsoDownload` com o comando Download do editor ainda carecem de confirmação.
