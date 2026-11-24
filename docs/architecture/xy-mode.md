# Arquitetura e Implementação do Modo X–Y e Figuras de Lissajous (G23)

## 1. Visão Geral e Requisitos

A tarefa **G23** entrega o subsistema completo do **Modo X–Y** no LibreScope1008C, provendo paridade estrita em relação ao modo X–Y do software original da Hantek (`Scope.exe`) e introduzindo recursos avançados de análise de fase e compensação temporal de multiplexação.

Os requisitos centrais atendidos compreendem:
1. **Seleção Flexível de Fontes:** Permite mapear qualquer canal físico ou de replay ($CH_1 \dots CH_8$) para o eixo horizontal X e qualquer canal para o eixo vertical Y.
2. **Preservação Dimensional:** Os eixos X e Y conservam integralmente suas unidades físicas originais (ex.: V vs V para análise clássica de fase; V vs A para curvas características tensão-corrente de componentes e transdutores).
3. **Identificação e Geometria de Lissajous:**
   - **Reta a $+45^\circ$:** Sinais idênticos em fase ($\Delta\phi = 0^\circ$).
   - **Reta a $-45^\circ$:** Sinais em oposição de fase ($\Delta\phi = 180^\circ$ ou $\pi$).
   - **Círculo:** Sinais em quadratura ($\Delta\phi = 90^\circ$ ou $\pi/2$) com amplitudes iguais ($x^2 + y^2 = R^2$).
   - **Elipse:** Sinais com defasagem arbitrária ou amplitudes desiguais.
4. **Estimativa Analítica de Defasagem ($\Delta\phi$):** Algoritmo baseado no coeficiente de correlação de Pearson despolarizado ($\rho_{XY} = \cos\Delta\phi$), fornecendo estimativa estável e contínua do ângulo de fase ($0^\circ$ a $180^\circ$) imune a ruídos de transição por zero.
5. **Tratamento de Gaps e Descontinuidades:** Quando amostras inválidas (`NaN`) ou lacunas de gravação ocorrem em X ou Y, o ponto gerado é assinalado como descontinuado (`valid = false`), impedindo que o renderizador trace segmentos espúrios cruzando a tela.
6. **Compensação de Multiplexação ADC (Deskew):** Ajuste temporal fino (`xyDeskewSeconds`) para cancelar o atraso sequencial inerente ao conversor A/D multiplexado do hardware do Hantek 1008C.
7. **Integração Reativa ao QML:** Propriedades observáveis em `OscilloscopeController` (`xyModeEnabled`, `xyChannelX`, `xyChannelY`, `xyDeskewSeconds`, `xyEstimatedPhaseDeg`, `xyPhaseValid`, `xyUnitX`, `xyUnitY`, `xyValid`), método `getXyPoints()` e slot `resetXyPlot()`.

---

## 2. Geometria de Lissajous e Estimativa Paramétrica de Fase

Para sinais senoidais harmônicos:
$$x(t) = X_{\text{max}} \sin(\omega t), \quad y(t) = Y_{\text{max}} \sin(\omega t + \Delta\phi)$$

Removendo componentes contínuas (DC offsets) $\tilde{x}_i = x_i - \mu_X$ e $\tilde{y}_i = y_i - \mu_Y$, a covariância normalizada corresponde analiticamente ao cosseno da defasagem:
$$\rho_{XY} = \frac{\sum_{i=0}^{N-1} \tilde{x}_i \tilde{y}_i}{\sqrt{\sum_{i=0}^{N-1} \tilde{x}_i^2 \sum_{i=0}^{N-1} \tilde{y}_i^2}} = \cos(\Delta\phi)$$

A defasagem em graus é extraída de forma fechada:
$$\Delta\phi = \arccos(\text{clamp}(\rho_{XY}, -1.0, 1.0)) \times \frac{180^\circ}{\pi}$$

Esse método supera a simples busca de cruzamentos por zero ($Y_0 / Y_{\text{max}}$), pois integra todas as amostras do buffer e rejeita ruído térmico de alta frequência por média quadrática.

---

## 3. Compensação de Atraso de Multiplexação ADC (Deskew)

No conversor A/D do microcontrolador do Hantek 1008C, as entradas analógicas são comutadas sequencialmente. Entre canais adjacentes, existe um atraso de hardware:
$$\Delta t_{\text{skew}} = \frac{1}{f_{\text{agregada}}}$$

No modo X-Y, esse pequeno atraso introduz uma defasagem aparente espúria em frequências elevadas.
O processador `XyProcessor::compute` oferece interpolação temporal contínua:
$$t_Y = t_X - \text{deskew\_seconds}$$
$$y_{\text{interpolado}}(t_X) = (1 - \alpha) \cdot y[j] + \alpha \cdot y[j+1]$$

Quando `deskew_seconds` é ajustado para o atraso intercanal nominal, a defasagem espúria de multiplexação é matematicamente anulada.

---

## 4. Suíte de Testes Automatizados (`test_xy_plot.cpp`)

A suíte abrange 9 cenários determinísticos:
1. `test_xy_in_phase_line`: Reta a $+45^\circ$ para sinais em fase ($\Delta\phi = 0.0^\circ$).
2. `test_xy_anti_phase_line`: Reta a $-45^\circ$ para sinais em oposição de fase ($\Delta\phi = 180.0^\circ$).
3. `test_xy_quadrature_circle`: Círculo perfeito com raio constante e estimativa de fase em $\Delta\phi = 90.0^\circ$.
4. `test_xy_quadrature_ellipse_different_amplitudes`: Elipse em quadratura com semi-eixos desiguais.
5. `test_xy_intermediate_phase_lissajous`: Elipse inclinada com defasagem de $45.0^\circ$.
6. `test_xy_gap_and_discontinuity_handling`: Validação de interrupção de traço sem conectar retas falsas através de gaps.
7. `test_xy_multiplexing_deskew_compensation`: Demonstração da anulação de atraso intercanal de amostragem por deskew.
8. `test_xy_heterogeneous_physical_units`: Preservação de grandezas físicas heterogêneas (Volts vs Amperes para curvas V-I).
9. `test_oscilloscope_controller_xy_integration`: Integração ponta a ponta com `OscilloscopeController` e métodos QML.
