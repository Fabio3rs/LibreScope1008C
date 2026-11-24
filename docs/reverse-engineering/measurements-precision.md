# Correções de Precisão e Cálculos de Medição (G10)
## LibreScope1008C — Comparação Diferencial e Resolução de Defeitos

Este documento relata as investigações de engenharia reversa no módulo `MeasDll.dll`, a reprodução dos defeitos de cálculo originais e as correções implementadas em C++23 para garantir medidas exatas, reprodutíveis e invariantes sob mudanças visuais de interface.

---

## 1. Defeito de Detecção de Mínimos em Séries Monótonas (`PreMeas`)

### 1.1. Evidência no Binário Original (`MeasDll.dll: 0x10001240`)
A exportação `PreMeas` da biblioteca `MeasDll.dll` (SHA-256 `567a087e...`) foi desmontada com `objdump -d`:

```assembly
10001278: 66 8b 01          mov    (%ecx),%ax       ; Amostra atual em ax
1000127b: 66 3b 07          cmp    (%edi),%ax       ; Compara com peaks[0]
1000127e: 7e 05             jle    0x10001285       ; Se <= peaks[0], vai para próximo pico
10001280: 66 89 07          mov    %ax,(%edi)       ; peaks[0] = ax
10001283: eb 68             jmp    0x100012ed       ; PULA DIRETO PARA O FIM DA AMOSTRA!
10001285: 66 3b 47 02       cmp    0x2(%edi),%ax    ; Compara com peaks[1]
...
100012ad: 7e 06             jle    0x100012b5       
100012af: 66 89 47 08       mov    %ax,0x8(%edi)    ; peaks[4] = ax
100012b3: eb 38             jmp    0x100012ed       ; PULA DIRETO PARA O FIM DA AMOSTRA!

; Código de vales/mínimos só é alcançado se ax <= peaks[4] (-32767 inicialmente):
100012b5: 66 3b 02          cmp    (%edx),%ax       ; Compara com troughs[0]
...
100012ed: 83 c1 02          add    $0x2,%ecx        ; Avança ponteiro de amostra
100012f0: 4e                dec    %esi
100012f1: 75 85             jne    0x10001278
```

### 1.2. Mecanismo da Falha Original
1. O array `peaks` é inicializado com $-32767$ (`0x8001`) e o array `troughs` com $+32767$ (`0x7FFF`).
2. Toda amostra $s > \text{peaks}[4]$ satisfaz uma das condições de pico e executa o salto incondicional `jmp 0x100012ed`.
3. Consequentemente, para qualquer sinal monotonicamente crescente (ex.: rampa de $10$ a $100$ ADC counts), **todas as amostras entram nos ramos de pico e a avaliação de vales é completamente ignorada**.
4. O valor retornado para `min_trough()` permanece congelado no valor de inicialização sentinela ($+32767$), gerando cálculos absurdos de $V_{\text{min}}$ e $V_{\text{pp}} = \text{peak} - \text{trough} < 0$.
5. Da mesma forma, em séries pequenas ($< 5$ amostras) e constantes, as posições remanescentes continham sentinelas não tratadas.

### 1.3. Correção Implementada em `SignalProcessor::pre_meas`
- A avaliação de picos e a avaliação de vales foram **completamente desacopladas**: cada amostra é avaliada tanto para o conjunto de 5 maiores picos quanto para o conjunto de 5 menores vales.
- Séries pequenas ($N < 5$) recebem preenchimento de saturação clamping a partir dos extremos reais observados, eliminando valores sentinelas espúrios.
- Testado e validado em `tests/test_measurement_corrections.cpp` com rampas crescentes, decrescentes, séries constantes, séries pequenas ($N=2$) e saturações ($\pm 4095$).

---

## 2. Desacoplamento da Análise de Ignição em Relação ao V/div da Apresentação

### 2.1. Problema Anterior
No software original e nas versões iniciais do backend:
- A análise de formas de onda de ignição secundária (`IgnitionAnalyzer::analyze_secondary`) convertia as tensões físicas de volta para "contagens de ADC equivalentes" usando a escala visual da tela (`volt_div`):
  $$\text{adc\_counts} = \frac{V \times 4095.0}{\text{volt\_div} \times 8.0}$$
- Se o operador alterasse o zoom vertical na interface (ex.: de $1\,\text{V/div}$ para $10\,\text{V/div}$ ou $0.5\,\text{V/div}$):
  - A amplitude em contagens caía artificialmente abaixo dos limiares de detecção (ex.: $50$ contagens para início da queima).
  - Ou saturava artificialmente em 4095 contagens no zoom máximo.
  - O diagnóstico automotivo mudava ou falhava dependendo exclusivamente do zoom visual do operador na tela!

### 2.2. Solução Implementada em C++23
- O método principal `IgnitionAnalyzer::analyze_secondary(std::span<const float> voltage_samples, double dt)` agora opera **exclusivamente sobre grandezas físicas reais (Volts) e tempo físico ($dt$)**:
  - Tensão de disparo (`fire_peak_voltage`) medida diretamente no pico em Volts/kV.
  - Duração de queima (`burn_time_seconds`) e tensão de queima (`burn_voltage`) medidas diretamente na linha de arco elétrico em unidades físicas.
  - Resultados **100% idênticos e invariantes** para qualquer valor de `volt_div` visual configurado na interface ($0.5$ a $5000\,\text{V/div}$).

---

## 3. Invalidação Imediata de Diagnósticos em Sinal Ausente

- **Comportamento Anterior:** Quando o sinal de ignição cessava (ex.: motor desligado ou ponta de prova desconectada), `analyze_secondary` retornava `valid = false`, mas o controlador retinha o último texto de diagnóstico válido indefinidamente na tela.
- **Comportamento Corrigido:** Em `OscilloscopeController::analyze_ignition`, se `ign_res.valid == false` ou se o sinal analógico for perdido/zerado, o texto de diagnóstico é imediatamente limpo (`diagnostic_text_.clear()`), notificando a interface via `diagnosticTextChanged("")` e impedindo a permanência de dados desatualizados.
