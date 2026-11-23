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
