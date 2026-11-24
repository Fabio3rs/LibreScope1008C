# Arquitetura dos Canais Matemáticos com Unidades Físicas e Tempo Coerentes (G22)

## 1. Visão Geral e Requisitos

A tarefa **G22** entrega o subsistema completo de **Canais Matemáticos** do LibreScope1008C, provendo rigor físico, coerência temporal e equivalência funcional em relação às ferramentas presentes no menu MATH do software proprietário da Hantek (`Scope.exe`).

Os requisitos centrais atendidos compreendem:
1. **Operadores Fundamentais:**
   - Adição ($A + B$)
   - Subtração ($A - B$)
   - Multiplicação ($A \times B$)
   - Divisão ($A / B$)
   - Inversão de Polaridade ($-A$)
   - Operações com escalar constante ($A \pm K$, $A \times K$, $A / K$).
2. **Alinhamento Temporal e Reamostragem:**
   - Se os sinais de entrada compartilham a mesma taxa de amostragem e início temporal, a combinação é executada diretamente amostra a amostra em alta velocidade ($O(N)$).
   - Se os sinais possuem taxas de amostragem distintas ou defasagem temporal relativa (`time_offset_b`), o sinal B é reamostrado sobre o grid temporal contínuo do sinal A via interpolação linear, evitando emparelhamento ingênuo por índice que distorceria a coerência de fase e tempo.
3. **Compatibilidade e Propagação de Unidades Físicas:**
   - **Adição / Subtração:** Exige compatibilidade dimensional. Permite combinação entre grandezas equivalentes com escalonamento de prefixos SI (ex.: $\text{V} + \text{mV} \to \text{V}$, $\text{A} - \text{mA} \to \text{A}$). Operações fisicamente incompatíveis (ex.: $\text{V} + \text{A}$ ou $\text{V} - \text{bar}$) são semanticamente rejeitadas, assinalando `MathStatus::IncompatibleUnits` e gerando mensagem de erro clara.
   - **Multiplicação:** Propaga grandezas derivadas coerentes:
     - $\text{V} \times \text{A} \to \text{W}$ (Potência instantânea em Watts)
     - $\text{V} \times \text{V} \to \text{V}^2$
     - $\text{Grandeza} \times \text{Adimensional} \to \text{Grandeza}$.
   - **Divisão:**
     - $\text{V} / \text{A} \to \Omega$ (Resistência / Impedância em Ohms)
     - $\text{Grandeza} / \text{Grandeza idêntica} \to \text{Adimensional}$ (Razão de ganho/atenuação)
     - $\text{Grandeza} / \text{Adimensional} \to \text{Grandeza}$.
4. **Tratamento Robusto de Exceções Numéricas:**
   - Divisão por zero ou denominador próximo de zero ($|B| < 1\times 10^{-7}$): gera amostra `NaN` e assinala o status `ZeroDivisionWarning` (`division_by_zero_occurred = true`), sem interrupção de fluxo, congelamento de interface ou estouro de ponto flutuante.
5. **Integração com as Vinte Medidas Automáticas (G20):**
   - A série resultante do canal matemático alimenta automaticamente o motor de medições paramétricas (`SignalProcessor::calculate_all_measurements()`), permitindo extrair True RMS, Vpp, Potência Média, Frequência, Período, Duty Cycle e demais parâmetros em unidades físicas reais diretamente sobre a forma de onda derivada.
6. **Integração com a Interface Qt Quick (`OscilloscopeController`):**
   - Propriedades reativas QML (`mathEnabled`, `mathOperator`, `mathChannelA`, `mathChannelB`, `mathScalarB`, `mathUseScalarB`, `mathUnit`, `mathStatus`, `mathValid`).
   - Métodos invocáveis `getMathSamples()` e `getMathMeasurement(param)`.

---

## 2. Álgebra de Unidades Físicas e Escalonamento SI

O método `MathProcessor::derive_unit` avalia as unidades dos operandos $A$ e $B$ e retorna a unidade dimensional resultante acompanhada dos fatores de escala multiplicativos:

$$\begin{aligned}
\text{scale}_a, \text{scale}_b &\gets \text{fatores de conversão para unidade base SI} \\
\text{Exemplo: } \text{V} + 500\,\text{mV} &\implies \text{scale}_a = 1.0, \text{scale}_b = 10^{-3} \implies 1.0\,\text{V} + 0.5\,\text{V} = 1.5\,\text{V}
\end{aligned}$$

| Operador | Operando A | Operando B | Unidade Resultante | Regra Semântica / Física |
|---|---|---|---|---|
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Volts}$ (V) | $\text{Volts}$ (V) | Mesma dimensão |
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Millivolts}$ (mV) | $\text{Volts}$ (V) | Fator $10^{-3}$ aplicado a B |
| $+$ / $-$ | $\text{Amperes}$ (A) | $\text{Amperes}$ (A) | $\text{Amperes}$ (A) | Mesma dimensão |
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Amperes}$ (A) | **Incompatível** | Rejeição semântica imediata |
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Bar}$ | **Incompatível** | Rejeição semântica imediata |
| $\times$ | $\text{Volts}$ (V) | $\text{Amperes}$ (A) | $\text{Watts}$ (W) | $P(t) = v(t) \cdot i(t)$ |
| $\times$ | $\text{Volts}$ (V) | $\text{Volts}$ (V) | $\text{V}^2$ | Quadrado de tensão |
| $\times$ | $\text{Grandeza}$ | $\text{Unitless}$ | $\text{Grandeza}$ | Escala proporcional |
| $/$ | $\text{Volts}$ (V) | $\text{Amperes}$ (A) | $\Omega$ (Ohms) | Lei de Ohm: $R(t) = v(t) / i(t)$ |
| $/$ | $\text{Volts}$ (V) | $\text{Volts}$ (V) | $\text{Unitless}$ | Razão / Ganho |
| $/$ | $\text{Amperes}$ (A) | $\text{Amperes}$ (A) | $\text{Unitless}$ | Razão / Ganho |
| Inv | $\text{Grandeza}$ | $-$ | $\text{Grandeza}$ | Polaridade invertida ($-A$) |

---

## 3. Alinhamento Temporal e Reamostragem por Interpolação

Quando as taxas de amostragem de A e B são distintas ($f_{s,A} \neq f_{s,B}$) ou quando há defasagem temporal $t_{\text{offset},B}$:
1. A linha do tempo de referência é fixada no grid do canal A:
   $$t_k = \frac{k}{f_{s,A}}, \quad k \in [0, N_A - 1]$$
2. O instante correspondente no canal B é calculado:
   $$t_{B,k} = t_k - t_{\text{offset},B}$$
   $$\text{pos}_B = t_{B,k} \cdot f_{s,B}$$
3. Se $\text{pos}_B < 0$ ou $\text{pos}_B > N_B - 1$, o instante está fora da cobertura temporal do canal B; a amostra resultante é marcada como `NaN`.
4. Caso contrário, interpolação linear entre as amostras adjacentes:
   $$j = \lfloor \text{pos}_B \rfloor, \quad \alpha = \text{pos}_B - j$$
   $$v_B(t_k) = (1 - \alpha) \cdot B[j] + \alpha \cdot B[j+1]$$

---

## 4. Suíte de Testes Automatizados (`test_math_channels.cpp`)

A suíte abrange 10 testes determinísticos:
1. `test_math_addition_subtraction_same_units`: Verificação de soma e subtração com mesma unidade (V), conferindo exatidão de $V_{\text{pp}}$, $V_{\text{max}}$ e $V_{\text{min}}$.
2. `test_math_prefix_scaling`: Conversão automática de prefixo SI (Volts + Millivolts).
3. `test_math_incompatible_units`: Rejeição estrita de operações fisicamente absurdas (V + A, V - bar).
4. `test_math_multiplication_power_watts`: Multiplicação de tensão por corrente produzindo potência instantânea e média em Watts ($\text{W}$).
5. `test_math_division_resistance_ohms`: Divisão de tensão por corrente produzindo resistência em Ohms ($\Omega$).
6. `test_math_division_by_zero_handling`: Divisão por denominador nulo e próximo de zero gerando NaNs sem travamento e assinalando `ZeroDivisionWarning`.
7. `test_math_invert_operator`: Inversão de polaridade ($-A$) preservando parâmetros de sinal.
8. `test_math_temporal_resampling_and_alignment`: Reamostragem temporal entre sinais de 20 kSa/s e 10 kSa/s demonstrando anulação $A - B = 0$.
9. `test_math_twenty_measurements_on_derived_series`: Cálculo completo das 20 medidas automáticas do osciloscópio (G20) sobre a série derivada em Watts.
10. `test_oscilloscope_controller_math_integration`: Integração ponta a ponta com `OscilloscopeController` e QML bindings.
