# Catálogo e Arquitetura das Vinte Medidas Automáticas do Osciloscópio (G20)

## 1. Visão Geral e Requisitos

A tarefa **G20** (primeira tarefa do marco **M4 — Ferramentas completas do osciloscópio**) entrega a implementação matemática, o catálogo formal, a validação analítica e a integração com a interface gráfica das **vinte medições automáticas paramétricas** do Hantek 1008C (originalmente computadas via `MeasDll.dll` e `Scope.exe`).

### 1.1. As 20 Medidas Automáticas Implementadas

| # | Identificador | Nome da Medida | Domínio | Método de Cálculo e Definição | Unidade Padrão |
|---|---|---|---|---|---|
| **1** | `vpp` | Tensão Pico a Pico | Tensão | $V_{\text{pp}} = V_{\text{max}} - V_{\text{min}}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **2** | `vmax` | Tensão Máxima | Tensão | $V_{\text{max}} = \max(x_i)$ | $\text{V}, \text{mV}, \text{kV}$ |
| **3** | `vmin` | Tensão Mínima | Tensão | $V_{\text{min}} = \min(x_i)$ | $\text{V}, \text{mV}, \text{kV}$ |
| **4** | `vmean` | Tensão Média | Tensão | $\mu = \frac{1}{N} \sum_{i=0}^{N-1} x_i$ | $\text{V}, \text{mV}, \text{kV}$ |
| **5** | `vamp` | Amplitude do Pulso | Tensão | $V_{\text{amp}} = V_{\text{top}} - V_{\text{base}}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **6** | `vtop` | Nível de Topo | Tensão | Moda estatística / histograma (100 bins) na metade superior | $\text{V}, \text{mV}, \text{kV}$ |
| **7** | `vbase` | Nível de Base | Tensão | Moda estatística / histograma (100 bins) na metade inferior | $\text{V}, \text{mV}, \text{kV}$ |
| **8** | `vmid` | Nível Central (50%) | Tensão | $V_{\text{mid}} = \frac{V_{\text{top}} + V_{\text{base}}}{2}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **9** | `vrms` | True RMS Global | Tensão | $V_{\text{rms}} = \sqrt{\frac{1}{N} \sum_{i=0}^{N-1} x_i^2}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **10** | `vcrms` | RMS de Ciclo (Cycle RMS) | Tensão | RMS síncrono sobre número inteiro de períodos fundamentais | $\text{V}, \text{mV}, \text{kV}$ |
| **11** | `overshoot` | Sobressinal Positivo | Tensão | $\frac{V_{\text{max}} - V_{\text{top}}}{V_{\text{amp}}} \times 100\%$ | $\%$ |
| **12** | `preshoot` | Pré-oscilação (Preshoot) | Tensão | $\frac{V_{\text{base}} - V_{\text{min}}}{V_{\text{amp}}} \times 100\%$ | $\%$ |
| **13** | `freq` | Frequência Fundamental | Temporal | $f = \frac{1}{T}$ via interpolação linear dos cruzamentos | $\text{Hz}, \text{kHz}, \text{MHz}$ |
| **14** | `period` | Período Fundamental | Temporal | $T = \text{média}(t_{\text{subida}, k+1} - t_{\text{subida}, k})$ | $\text{s}, \text{ms}, \text{µs}, \text{ns}$ |
| **15** | `rise` | Tempo de Subida (Rise Time) | Temporal | Tempo decorrido entre 10% e 90% de $V_{\text{amp}}$ | $\text{s}, \text{ms}, \text{µs}, \text{ns}$ |
| **16** | `fall` | Tempo de Descida (Fall Time) | Temporal | Tempo decorrido entre 90% e 10% de $V_{\text{amp}}$ | $\text{s}, \text{ms}, \text{µs}, \text{ns}$ |
| **17** | `pos_width` | Largura Positiva (+Width) | Temporal | Duração em que o sinal permanece acima de $V_{\text{mid}}$ | $\text{s}, \text{ms}, \text{µs}, \text{ns}$ |
| **18** | `neg_width` | Largura Negativa (-Width) | Temporal | Duração em que o sinal permanece abaixo de $V_{\text{mid}}$ | $\text{s}, \text{ms}, \text{µs}, \text{ns}$ |
| **19** | `pos_duty` | +Duty Cycle (Razão Cíclica) | Temporal | $\frac{+\text{Width}}{\text{Período}} \times 100\%$ | $\%$ |
| **20** | `neg_duty` | -Duty Cycle (Razão Cíclica) | Temporal | $\frac{-\text{Width}}{\text{Período}} \times 100\%$ | $\%$ |

---

## 2. Resolução da Divergência: Vrms vs Vcrms (Medida por Ciclo)

Na engenharia reversa do binário original `MeasDll.dll`, observou-se uma ambiguidade na nomenclatura do software original entre *Vrms* e *Cycle Mean / Cycle RMS*:
- **`Vrms` (Full Window RMS):** Integra todas as amostras disponíveis no buffer da tela sem sincronização de fase. Em buffers curtos contendo frações de ciclo (ex.: 1.5 ciclos), o RMS global apresenta variação cíclica aparente.
- **`Vcrms` (Cycle RMS):** Localiza o primeiro cruzamento de subida $t_0$ e o último cruzamento de subida $t_m$ correspondente a um ciclo completo. A integração ocorre estritamente no intervalo $[t_0, t_m]$, eliminando a distorção de borda e garantindo o valor RMS do sinal periódico em estado estacionário.
- **Caso sem ciclo completo:** Quando há menos de 1 ciclo completo identificado no buffer (ou sinal puramente DC), `cycle_rms_valid` é assinalado como `false`, retornando `"---"` na interface.

---

## 3. Algoritmo de Topo, Base, Overshoot e Preshoot (IEEE 181 / 1057)

Para formas de onda digitais e de pulsos contendo ruído ou sobressinais, a simples leitura de $V_{\text{max}}$ e $V_{\text{min}}$ distorce a verdadeira amplitude do pulso.
O LibreScope implementa o histograma modal padronizado de 100 compartimentos (bins):
1. O intervalo $[V_{\text{min}}, V_{\text{max}}]$ é discretizado em 100 bins de largura $\Delta = \frac{V_{\text{pp}}}{100}$.
2. Na metade superior (bins 50 a 99), o compartimento de maior densidade define $V_{\text{top}}$.
3. Na metade inferior (bins 0 a 49), o compartimento de maior densidade define $V_{\text{base}}$.
4. Caso a distribuição seja uniforme ou univariada (ex.: senoide pura, onda triangular ou DC), o algoritmo recorre com elegância aos extremos absolutos ($V_{\text{top}} = V_{\text{max}}$, $V_{\text{base}} = V_{\text{min}}$).
5. O sobressinal (*Overshoot*) é calculado como a porcentagem da excursão que excede o platô superior:
   $$\text{Overshoot} = \frac{V_{\text{max}} - V_{\text{top}}}{V_{\text{amp}}} \times 100\%$$
6. A pré-oscilação (*Preshoot*) é calculada como a porcentagem da excursão que cai abaixo do platô inferior:
   $$\text{Preshoot} = \frac{V_{\text{base}} - V_{\text{min}}}{V_{\text{amp}}} \times 100\%$$

---

## 4. Rejeição de Ruído e Interpolação Sub-Amostra

- **Histerese Dinâmica:** Cruzamentos de limiar utilizam histerese de $5\%$ da amplitude pico a pico ($h = 0.05 \times V_{\text{pp}}$), rejeitando ruído térmico do ADC e oscilações próximas ao limiar $V_{\text{mid}}$.
- **Interpolação Linear Sub-Amostra:** Os instantes exatos de transição $t_{10}$, $t_{50}$ e $t_{90}$ são determinados por interpolação linear entre as duas amostras adjacentes:
  $$t_{\text{cross}} = (i - 1) + \frac{V_{\text{thresh}} - x_{i-1}}{x_i - x_{i-1}}$$
  Isso confere precisão temporal sub-amostral aos cálculos de frequência, período, tempos de subida/descida e larguras de pulso.

---

## 5. Validação Automatizada

A suíte `tests/test_twenty_measurements.cpp` (`TestTwentyMeasurements`) valida:
1. `test_sine_wave_all_twenty_measurements`: Coerência analítica perfeita das 20 medidas em senoide de $1000\text{ Hz}$ e $5.0\text{ V}_{\text{pp}}$.
2. `test_square_wave_with_overshoot_and_preshoot`: Detecção exata de platôs $V_{\text{top}}/V_{\text{base}}$, $20\%$ de Overshoot e $10\%$ de Preshoot.
3. `test_dc_signal_invalidation`: Invalidação rigorosa de medidas temporais e coerência em sinal contínuo DC.
4. `test_duty_cycle_asymmetry`: Razão cíclica assimétrica de $25\%$ / $75\%$ e larguras de pulso de $1\text{ ms}$ / $3\text{ ms}$.
5. `test_rise_and_fall_time_linear_edges`: Transições lineares controladas medindo $80\text{ µs}$ entre $10\%$ e $90\%$.
6. `test_saturation_clipping_detection`: Sinalização de saturação do ADC quando amostras atingem $0$ ou $4095$ contagens.
7. `test_oscilloscope_controller_get_measurement_all_twenty`: Formatação das 20 strings para apresentação na interface gráfica Qt Quick via `controller.getMeasurement(ch, param)`.
