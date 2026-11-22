# Mapa de Chamadas Multi-Binário (Scope.exe -> DLLs -> USB Hardware)

Este documento documenta os caminhos de execução, convenções de chamada e contratos de interface entre a interface MFC (`Scope.exe`), os módulos de processamento matemático (`MeasDll.dll`, `HTFFTDll.dll`), de renderização (`HTDisplayDll.dll`) e de controle USB (`HTNTLVDll.dll`).

---

## 1. Visão Geral da Arquitetura Multi-Módulo

```text
               +-------------------------------------------------------+
               |                       Scope.exe                       |
               | (Interface MFC: CMainFrame, CGraphView, CAutomotive)  |
               +---------------------------+---------------------------+
                                           |
         +--------------------+------------+------------+--------------------+
         |                    |                         |                    |
         v                    v                         v                    v
+-----------------+  +-----------------+       +-----------------+  +-----------------+
|   MeasDll.dll   |  |   HTFFTDll.dll  |       | HTDisplayDll.dll|  |  HTNTLVDll.dll  |
|  (Medições &    |  | (Espectro FFT & |       |  (GDI/GDI+ Wave |  |  (Protocolo &   |
|  Diagnósticos)  |  |   Janelamento)  |       |  & Grid Draw)   |  |   USB HAL)      |
+-----------------+  +-----------------+       +-----------------+  +--------+--------+
                                                                             |
                                                                             v
                                                                    +-----------------+
                                                                    |    Hardware     |
                                                                    |  Hantek 1008C   |
                                                                    |   (VID 0x0783   |
                                                                    |    PID 0x5725)  |
                                                                    +-----------------+
```

---

## 2. Rastreamento Detalhado dos Fluxos de Execução

### 2.1. Fluxo de Diagnóstico Automotivo: Análise de Ignição Secundária

* **Ação do Usuário:** Seleciona menu automotivo `Vehicle -> Ignition -> Secondary Ignition (Plug Lead)`.
* **Cadeia de Chamadas:**
  1. `Scope.exe:CAutomotive::OnMenuSecondaryIgnition` carrega o arquivo de referência correspondente (`AM_IGNITION_S_PL.amr`) e ajusta a base de tempo para $1\text{ ms/div}$ e canal 1 para $10\text{ kV/div}$ (atenuação 10000:1).
  2. A cada quadro de aquisição recebido, `Scope.exe` invoca a rotina de análise automotiva em `0x00401360`:
     - Itera pelos 8 canais analógicos.
     - Obtém o buffer de amostras brutas (`short*`) e taxa de amostragem $dt$.
     - Chama dinamicamente `MeasDll.dll:AMCalSecondaryIgnitionPlugLead(samples, count, dt, &dur, &fire_peak, &burn_time, &burn_volt)`.
  3. `MeasDll.dll` executa o algoritmo:
     - Varre as amostras para detectar o pico máximo e mínimo (suportando polaridade positiva ou invertida de bobinas waste-spark).
     - Calcula a tensão de pico da centelha (`fire_peak = abs(max - min)`).
     - Pula 50 amostras após o pico de disparo para entrar na linha de queima estável.
     - Identifica a oscilação final da bobina para demarcar o fim da queima (`burn_time`).
     - Calcula a média aritmética da linha de queima (`burn_volt`).
  4. `Scope.exe:0x00401360` converte os valores brutos para unidades físicas de engenharia:
     $$\text{Fire Peak (kV)} = \frac{\text{fire\_peak} \times V_{\text{div}} \times 8.0}{4095.0}$$
     $$\text{Burn Voltage (V)} = \frac{\text{burn\_volt} \times V_{\text{div}} \times 8.0}{4095.0}$$
     $$\text{Burn Time (ms)} = \text{burn\_time} \times 1000.0$$
  5. Formata o texto para exibição na barra de status / overlay gráfico:
     `CH%d Automitve: FIRE=%s, BURN VOLT=%s, BURN TIME=%s, DUR=%s`

---

### 2.2. Fluxo de Medições Automáticas do Osciloscópio

* **Ação do Usuário:** Habilita medições automáticas de Vpp, RMS, Frequência e Duty Cycle.
* **Cadeia de Chamadas:**
  1. `Scope.exe:CGraphView::UpdateMeasurements()`
  2. Chama `MeasDll.dll:PreMeas(top_max, top_min, samples, count)`:
     - Preenche arrays de 5 picos e 5 vales com histerese para rejeição de transientes espúrios.
  3. Chama `MeasDll.dll:CalVpp(top_max, top_min, volt_div, 4095)`:
     - Retorna a amplitude pico a pico calibrada.
  4. Chama `MeasDll.dll:FindPeriod(&period_info, top_max, top_min, samples, count)`:
     - Calcula o limiar de 50% entre o pico aparado e o vale aparado.
     - Aplica histerese de $\pm 6\text{ LSB}$.
     - Detecta 1ª borda de subida ($t_0$), borda de descida ($t_1$) e 2ª borda de subida ($t_2$).
  5. Se o período foi encontrado com sucesso:
     - Chama `MeasDll.dll:CalFrequency(&period_info, dt)` $\rightarrow$ retorna $1.0 / (t_2 - t_0)$.
     - Chama `MeasDll.dll:CalPDutyCycle(&period_info)` $\rightarrow$ retorna $(t_1 - t_0) / (t_2 - t_0)$.
     - Chama `MeasDll.dll:CalPPulseWidth(&period_info, dt)` $\rightarrow$ retorna $(t_1 - t_0) \times dt$.

---

### 2.3. Fluxo de Análise Espectral FFT

* **Ação do Usuário:** Ativa a janela matemática FFT.
* **Cadeia de Chamadas:**
  1. `Scope.exe:CMainFrame::OnMathFFT()`
  2. Prepara buffer complexo intercalado com partes reais (amostras) e imaginárias (zero).
  3. Chama `HTFFTDll.dll:dsoHTFFT(complex_in, N, window_type, out_magnitudes, is_db)`:
     - `FUN_100010c0` gera a janela de ponderação selecionada (Hanning, Hamming, Blackman, etc.).
     - Multiplica a janela pelo sinal de entrada.
     - Executa o algoritmo FFT Radix-2 com borboletas de Cooley-Tukey e reversão de bits.
     - Calcula a magnitude euclidiana: $\sqrt{\text{Re}^2 + \text{Im}^2} / (\sum w \times 0.5)$.
     - Se `is_db == 1`, aplica $20 \log_{10}(\text{mag})$.
  4. Retorna os $N/2$ bins espectrais para exibição no gráfico em escala logarítmica ou linear.

---

### 2.4. Fluxo de Renderização de Formas de Onda

* **Ação do Usuário:** Aquisição contínua ou redimensionamento de janela.
* **Cadeia de Chamadas:**
  1. `Scope.exe:CGraphView::OnDraw(CDC* pDC)`
  2. Configura retângulo de visualização e chama `HTDisplayDll.dll:HTDrawGridNew(...)` para desenhar os eixos e grade de 8 divisões verticais por 10 horizontais.
  3. Para cada canal ativo:
     - Chama `HTDisplayDll.dll:HTDrawWaveInYTNew(hdc, left, top, right, bottom, color, pen_width, samples, sample_count, display_points, trigger_pos, offset_samples, v_zero_ref, time_zoom, v_zoom)`:
       - Fator horizontal: $dx = (\text{width} / \text{display\_points}) / \text{time\_zoom}$.
       - Fator vertical: $dy = (\text{height} \times 0.0002442002442) / \text{v\_zoom}$ (onde $0.0002442 \approx 1/4095$).
       - Converte cada amostra para coordenadas de tela: $Y = (\text{v\_zero\_ref} - \text{sample}) \times dy + \text{top}$.
       - Traça as linhas contínuas entre as amostras mapeadas usando `MoveToEx` e `LineTo`.
