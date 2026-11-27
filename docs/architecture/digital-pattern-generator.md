# Modelo de Padrão e Editor Digital D0..D7 (G29)

## 1. Visão Geral
A tarefa **G29** inaugura o **Marco M6 (Gerador digital completo)** entregando o modelo unificado de padrão digital (`DigitalPatternModel`) e o editor de 8 trilhas (D0..D7) com suporte de 1 a 1.440 posições, compatibilidade bidirecional com o formato de arquivo binário `.squ` (2.926 bytes) do software original Hantek, parametrização direta em Hertz, microsegundos e RPM de 720°/360°, biblioteca canônica de presets automotivos e validação preventiva antes de qualquer transmissão USB.

---

## 2. Modelo Comum de Padrão Digital (`DigitalPatternModel`)

### 2.1 Estrutura e Geometria
- **Canais / Trilhas Digitais:** 8 saídas lógicas LVTTL independentes (D0 a D7).
- **Extensão da Tabela:** 1 a 1.440 pontos (padrão de 40 posições do editor original, expansível até 1.440 posições).
- **Armazenamento:** Vetor de palavras de 16 bits, onde o byte menos significativo armazena os estados das trilhas D0..D7 (bit 0 = D0, ..., bit 7 = D7), espelhando a memória interna do aplicativo original (`Scope.exe`) e da DLL `HTNTLVDll.dll`.

### 2.2 Temporização e Grandezas Físicas
O modelo converte dinamicamente entre as diferentes representações temporais:
1. **Passo de Tempo ($t_{pos}$ ou `step_us`):** Duração de cada posição em microssegundos (faixa permitida: $1.0\,\mu\text{s}$ a $30.000.000.0\,\mu\text{s}$).
2. **Frequência de Repetição ($f_{pat}$):** Frequência do padrão completo em Hertz:
   $$f_{pat} = \frac{1.000.000}{t_{pos} \times N_{pontos}}$$
3. **Rotação Automotiva ($\text{RPM}$):**
   - **Ciclo de 720° (Motor 4 Tempos, 2 voltas de virabrequim):**
     $$\text{RPM}_{720} = \frac{120.000.000}{t_{pos} \times N_{pontos}} \iff t_{pos} = \frac{120.000.000}{N_{pontos} \times \text{RPM}}$$
   - **Ciclo de 360° (1 volta de virabrequim):**
     $$\text{RPM}_{360} = \frac{60.000.000}{t_{pos} \times N_{pontos}} \iff t_{pos} = \frac{60.000.000}{N_{pontos} \times \text{RPM}}$$

---

## 3. Formato Binário de Arquivo SQU (`SquFormat`)

O formato de arquivo `.squ` do Hantek Scope.exe possui estrutura estrita de **2.926 bytes**:
- **0x00–0x0F (16 bytes):** Assinatura mágica UTF-16LE `L"HTK-DSO\0"` (`48 00 54 00 4B 00 2D 00 44 00 53 00 4F 00 00 00`).
- **0x10–0x17 (8 bytes):** `double` little-endian com a velocidade do passo em microssegundos (`speed_us`).
- **0x18–0x19 (2 bytes):** `uint16_t` little-endian com a contagem de trilhas (`num_tracks`, padrão 8).
- **0x1A–0x1D (4 bytes):** `uint32_t` little-endian com a quantidade de posições ativas (`num_points`, 1 a 1.440).
- **0x1E–0x2D (16 bytes):** Bytes reservados zerados.
- **0x2E–0xB6D (2.880 bytes):** Tabela de 1.440 palavras `uint16_t` em little-endian.

A implementação em `hantek::storage::SquFormat` realiza a leitura e gravação garantindo validação de mágica, tamanho, limites de trilhas (3, 5, 8) e round-trip bit a bit com arquivos originais Hantek.

---

## 4. Biblioteca de Presets Especializados (G29)

### 4.1 Onda Quadrada (`make_square_wave`)
- Gera sinais digitais com duty cycle configurável (5% a 95%) e frequência desejada em Hertz.
- Trilha D0 recebe a onda quadrada principal; trilha D1 recebe a saída complementar em contrafase.

### 4.2 Roda Fônica CKP 60-2 e Comando CMP (`make_ckp_60_2`)
- Cobre o ciclo completo de 4 tempos (720°, 2 voltas de virabrequim).
- Cada volta possui 60 posições de dente: 58 dentes ativos (50% de duty em nível alto/baixo) seguidos por 2 dentes ausentes em nível baixo contínuo (falha de sincronismo PMS).
- **Correlação de Fase CKP x CMP:** A trilha D1 emite o sinal de comando de válvulas (CMP) com pulso de referência localizado na defasagem angular especificada (ex.: 90° após o vão de virabrequim), demonstrando a contagem de dentes e intervalos do ciclo de combustão.

### 4.3 Roda Fônica CKP 36-1 (`make_ckp_36_1`)
- Padrão comum em montadoras como Ford e motores industriais.
- 36 posições de dente por volta: 35 dentes ativos seguidos por 1 dente ausente de sincronismo.

### 4.4 Motor de Passo 4 Fases (`make_stepper_motor`)
Gera as sequências lógicas de comutação nas 4 primeiras saídas digitais D0..D3:
- **Full-Step (Passo Completo, 4 passos):** Dois enrolamentos energizados simultaneamente para máximo torque (`0011`, `0110`, `1100`, `1001`).
- **Wave-Drive (Onda, 4 passos):** Um enrolamento energizado por vez para menor consumo (`0001`, `0010`, `0100`, `1000`).
- **Half-Step (Meio-Passo, 8 passos):** Alternância entre 1 e 2 enrolamentos para dobro de resolução angular (`0001`, `0011`, `0010`, `0110`, `0010`, `0011`, `0001`, `1001`).

---

## 5. Preparação para o Protocolo USB (G08 / G30)

O modelo encapsula a geração dos pacotes binários exigidos pelo firmware STM32F103 do Hantek 1008C:
1. **Comando de Comprimento (`0xBF`):** `[0xBF, len_lo, len_hi]`.
2. **Transferência de Padrão (`0xB8`):** Fragmentação em blocos de 64 bytes (`[0xB8, chunk_idx, 62 bytes de dados]`). Para 1.440 pontos, gera exatamente 24 blocos ($23 \times 62 + 14 = 1.440$).
3. **Configuração de Temporização (`0xB9`):** `[0xB9, modo, ticks_32b_le]`.
   - Modo 1 ($t_{pos} \ge 20\,\mu\text{s}$): $\text{ticks} = 24 \times t_{pos}$.
   - Modo 2 ($t_{pos} < 20\,\mu\text{s}$): $\text{ticks} = 12 \times t_{pos} - \text{correção}$.

---

## 6. Integração com a Apresentação (`OscilloscopeController`)

O controlador expõe as propriedades e métodos `Q_INVOKABLE` para o editor visual em Qt Quick:
- Propriedades reativas: `generatorRunning`, `generatorPointCount`, `generatorTrackCount`, `generatorStepUs`, `generatorFrequencyHz`, `generatorRpm`, `generatorPresetName`.
- Operações de edição e controle:
  - `loadGeneratorSqu(path)` e `saveGeneratorSqu(path)`
  - `applyGeneratorPreset(presetName)`
  - `setGeneratorPointCount(points)`, `setGeneratorStepUs(stepUs)`, `setGeneratorFrequency(freqHz)`, `setGeneratorRpm(rpm)`
  - `setGeneratorBit(point, track, high)`, `toggleGeneratorBit(point, track)`, `invertGeneratorTrack(track)`
  - `getGeneratorPointMask(point)`, `getGeneratorTrackSamples(track)`, `getGeneratorSummary()`

O editor Qt Quick abre e salva SQU, aplica predefinições, define o nível alto ou baixo de uma trilha em um intervalo inclusivo de pontos e altera o intervalo por ponto. A seleção do intervalo aparece sobre a trilha na prévia. A posição nos controles começa em 1 e as trilhas seguem a numeração D0–D7. As operações editam o modelo local compartilhado com a sessão. O painel Controlar gerador oferece envio da tabela, leitura para o editor, ativação e parada. A ativação pede confirmação e usa a tabela já configurada no backend. A interface indica quando há uma solicitação pendente e apresenta o estado informado pelo backend. A confirmação diferencia os pontos da tabela no backend e o último intervalo enviado dos valores do editor. O intervalo exibido vem da configuração enviada pelo host.

Em modo serviço, o booleano retornado pelos métodos do gerador indica que o pedido foi aceito pelo controlador. `generatorRequestPending` permanece ativo até a resposta ou o desligamento do transporte. A confirmação e o erro chegam pelas propriedades de estado do gerador. Restaurar uma sessão carrega sua tabela no editor e o upload ao dispositivo exige uma solicitação explícita.

A prévia usa uma cópia do modelo atualizada por `generatorPatternChanged`. O Scene Graph desenha cada transição na posição correspondente da tabela, incluindo pulsos de um único ponto em tabelas de 1.440 posições. A leitura dos cursores usa o período do padrão exibido.

---

## 7. Testes Automatizados

A suíte `test_digital_pattern` (42/42 testes no CTest) valida:
1. Edição individual de bits, máscaras, pulsos e redimensionamento.
2. Cálculos de frequência e rotação em 720° e 360°.
3. Serialização e round-trip binário de arquivos SQU de 2.926 bytes.
4. Carregamento de arquivos `.squ` reais do fornecedor.
5. Padrão CKP 60-2 e correlação de fase com CMP.
6. Padrão CKP 36-1.
7. Sequências de motor de passo de 4 fases (Full, Wave, Half).
8. Formatação dos pacotes do protocolo USB (`0xBF`, `0xB8`, `0xB9`).
9. Rejeição preventiva de parâmetros ilegais.
10. Integração completa com o `OscilloscopeController`.
