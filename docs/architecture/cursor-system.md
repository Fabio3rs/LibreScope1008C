# Arquitetura e Implementação do Sistema de Cursores do Osciloscópio (G24)

## 1. Visão Geral e Requisitos

A tarefa **G24** entrega o subsistema completo de **Cursores de Medição** do LibreScope1008C, provendo paridade estrita em relação ao software original da Hantek (`Scope.exe`) com precisão temporal subamostral e operação estável em telas sensíveis ao toque e ambientes desktop.

Os requisitos centrais atendidos compreendem:
1. **Quatro Modos de Cursor Confirmados no Original:**
   - **Vertical (Tempo):** Dois cursores no eixo temporal ($T_1, T_2$). Leituras de $t_1$, $t_2$, $\Delta t = t_2 - t_1$ e frequência equivalente $1/\Delta t = \frac{1}{|\Delta t|}$.
   - **Horizontal (Amplitude):** Dois cursores no eixo de nível ($V_1, V_2$). Leituras de $V_1$, $V_2$ e diferença $\Delta V = V_2 - V_1$ na unidade física da fonte.
   - **Cruzado (Crosshair):** Combinação bidimensional com posicionamento independente de tempo e amplitude para cada cursor ($C_1 = (t_1, V_1)$, $C_2 = (t_2, V_2)$), fornecendo leituras simultâneas de tempo e tensão.
   - **Acompanhamento (Tracking / Rastreio):** O usuário posiciona $T_1$ e $T_2$ no tempo; os níveis verticais $V_1$ e $V_2$ acompanham automaticamente a forma de onda do canal selecionado em tempo real através de interpolação linear subamostral.
2. **Fontes de Sinal Suportadas:**
   - Qualquer um dos 8 canais analógicos ($CH_1 \dots CH_8$).
   - Séries derivadas do Canal Matemático (G22, com grandezas como Watts, Ohms, etc.).
   - Traços de referência independentes (REF).
3. **Cálculo no Domínio Físico dos Dados:**
   - As coordenadas dos cursores são armazenadas e calculadas estritamente em **segundos** e **grandezas físicas** (Volts, Amperes, Watts, etc.), nunca em coordenadas arbitrárias de pixels da tela.
   - Modificações na viewport visual (zoom horizontal/vertical, pan temporal, redimensionamento da janela entre 800×480 e 4K) preservam rigorosamente os valores numéricos lidos e as diferenças $\Delta t$ e $\Delta V$.
4. **Proteção Numérica e Tratamento de Gaps:**
   - Em $\Delta t = 0$, a frequência equivalente $1/\Delta t$ é protegida contra divisão por zero, retornando `"---"` com indicador de invalidade sem causar travamento ou exceção de ponto flutuante.
   - Quando um cursor de rastreio incide em um gap de gravação (`NaN`) ou fora da extensão do buffer, a leitura correspondente é assinalada como `"---"`.
5. **Integração com Apresentação e Interação Touch/Desktop:**
   - Propriedades reativas QML em `OscilloscopeController`.
   - Suporte a posicionamento absoluto (`setCursor1Position`, `setCursor2Position`) e deslocamento incremental relativo (`moveCursorDelta(cursor, dt, dv)`), viabilizando drag-and-drop por mouse e gestos de toque.

---

## 2. Modelagem dos Modos de Cursor e Formatação de Leituras

O método `CursorSystem::update` computa o estado completo das leituras com base no modo selecionado:

| Modo | Entradas Ativas | Leituras Válidas | Formatação Automática |
|---|---|---|---|
| **Off** | Nenhuma | Nenhuma | `"---"` em todos os campos |
| **Vertical** | $t_1, t_2$ | $t_1, t_2, \Delta t, 1/\Delta t$ | Prefixos SI de tempo ($\text{s}, \text{ms}, \mu\text{s}, \text{ns}$) e frequência ($\text{Hz}, \text{kHz}, \text{MHz}$) |
| **Horizontal** | $V_1, V_2$ | $V_1, V_2, \Delta V$ | Grandezas físicas com unidade da fonte ($\text{V}, \text{mV}, \text{kV}, \text{A}, \text{mA}, \text{W}, \Omega$) |
| **Crosshair** | $t_1, t_2, V_1, V_2$ | Todos os 7 campos | Leituras temporais e de amplitude completas |
| **Tracking** | $t_1, t_2$ (tempo) | Todos os 7 campos ($V_1, V_2$ rastreados) | $V_1 = y(t_1)$, $V_2 = y(t_2)$ com interpolação contínua |

---

## 3. Interpolação Subamostral Contínua no Modo Tracking

No modo de acompanhamento, o instante $t$ raramente coincide com uma amostra discreta inteira. O método `CursorSystem::sample_at_time` executa interpolação linear com checagem de integridade:

$$\text{pos} = (t - t_{\text{start}}) \cdot f_s$$
$$j = \lfloor \text{pos} \rfloor, \quad \alpha = \text{pos} - j$$

$$\begin{cases}
\text{se } \alpha \le 10^{-6} \text{ e } s_j \text{ não é NaN/inf}: & y(t) = s_j \\
\text{se } \alpha > 10^{-6} \text{ e } s_j, s_{j+1} \text{ são finitos}: & y(t) = (1 - \alpha) s_j + \alpha s_{j+1} \\
\text{se fora do intervalo ou em amostra NaN}: & \text{inválido} \implies \text{"---"}
\end{cases}$$

---

## 4. Suíte de Testes Automatizados (`test_cursor_system.cpp`)

A suíte abrange 7 cenários determinísticos:
1. `test_cursor_vertical_mode`: Validação de $t_1$, $t_2$, $\Delta t$ e $1/\Delta t$ com formatação em ms e Hz; conferência de que leituras verticais retornam `"---"`.
2. `test_cursor_horizontal_mode`: Validação de $V_1$, $V_2$, $\Delta V$ em Volts; conferência de que leituras temporais retornam `"---"`.
3. `test_cursor_crosshair_mode`: Posicionamento simultâneo de coordenadas cruzadas e verificação de todos os deltas.
4. `test_cursor_tracking_mode_subsample_interpolation`: Acompanhamento de senoide analítica de 10 Vpk a 100 Hz nos picos ($\pm 10\,\text{V}$) e em ponto subamostral fracionário ($45^\circ \implies 7.071\,\text{V}$).
5. `test_cursor_delta_time_zero_protection`: Proteção contra divisão por zero em $\Delta t = 0$, validando que $1/\Delta t$ retorna `"---"`.
6. `test_cursor_tracking_gap_and_out_of_bounds`: Comportamento seguro para cursores antes do início, além do fim ou em amostras corrompidas/gaps (`NaN`).
7. `test_oscilloscope_controller_cursor_integration`: Integração com `OscilloscopeController`, movimentação incremental (`moveCursorDelta`), atualização de sinais e desativação segura.
