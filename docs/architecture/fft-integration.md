# Arquitetura e Integração da Análise FFT (G21)

## 1. Visão Geral e Requisitos

A análise espectral por Transformada Rápida de Fourier (**FFT**) do LibreScope1008C oferece seis janelas e escalas de amplitude de pico e RMS. As diferenças de normalização, janelamento e tratamento de bins nulos em relação à `HTFFTDll.dll` foram medidas no [corpus diferencial](../reverse-engineering/behavior-corpus.md#3-comparação-fft-com-a-htfftdll).

Os requisitos centrais atendidos compreendem:
1. **Processamento Assíncrono Desacoplado:** O cálculo da FFT é executado em thread dedicada em segundo plano (`QtConcurrent::run`), garantindo que transformadas de até 4096 pontos não bloqueiem nem degradem a taxa de quadros (60 FPS) da interface gráfica Qt Quick.
2. **Funções de Janelamento (Windowing):** Implementação e seleção dinâmica de 6 janelas padronizadas: Retangular, Hanning (Hann), Hamming, Blackman, Flat-Top e Bartlett (Triangular).
3. **Escalas de Magnitude:** Suporte a 3 formatos de visualização espectral:
   - **Linear:** Magnitude física absoluta em volts ($V_{\text{pk}}$) calibrada na frequência de interesse.
   - **Decibels (dB):** Escala logarítmica relativa a $1\,\text{V}$ pico ($20 \log_{10}(V_{\text{pk}})$). Magnitudes de até $10^{-12}\,\text{V}$ recebem o valor de exibição de −120 dB.
   - **Decibels RMS (dBV RMS):** Escala logarítmica referenciada a $1\,\text{V}_{\text{rms}}$ ($20 \log_{10}(V_{\text{rms}})$), onde $V_{\text{rms}} = V_{\text{pk}} / \sqrt{2}$ para componentes AC.
4. **Espectro de Frequência e Fase:** Extração simultânea de magnitude e fase angular ($-\pi$ a $+\pi$ radianos) em cada compartimento (*frequency bin*), permitindo análise de defasagem entre harmônicos.
5. **Seleção de Região Arbitrária:** Capacidade de selecionar fatias ou janelas temporais (`start_offset`, `count`) dentro do buffer de captura, permitindo focar a análise FFT em eventos transientes específicos.
6. **Integração Reativa ao QML:** Propriedades observáveis (`fftEnabled`, `fftChannel`, `fftWindow`, `fftScale`, `fftSize`, `fftPeakFrequency`, `fftPeakMagnitude`, etc.) e métodos invocáveis `getFftMagnitudes()`, `getFftPhases()`, `getFftFrequencies()`.

---

## 2. Arquitetura de Execução Assíncrona

No software original `Scope.exe`, a FFT era computada na mesma thread de renderização GDI, provocando travamentos visíveis quando o tamanho da FFT excedia 1024 pontos ou quando canais rápidos eram atualizados.

No LibreScope1008C:
- Os novos lotes de amostras chegam através do `OscilloscopeController::update_channel_measurements()`.
- O método `trigger_fft_calculation()` extrai com segurança (sob `data_mutex_`) as amostras do canal selecionado e a taxa de amostragem vigente.
- A função pura `dsp::FftProcessor::compute()` é despachada para o pool de threads do Qt via `QtConcurrent::run`.
- Ao concluir o cálculo, o resultado é armazenado atomicamente sob `fft_mutex_` e o sinal `fftResultUpdated()` é despachado assincronamente para a thread de interface via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- A interface QML atualiza a exibição do espectro apenas quando um novo resultado válido estiver disponível, sem jamais suspender o loop de eventos principal.

---

## 3. Algoritmo da FFT e Normalização

O núcleo de processamento `FftProcessor` emprega o algoritmo Cooley-Tukey Radix-2 com Decimação no Tempo (*Decimation In Time - DIT*):
1. **Ajuste de Comprimento:** Se o tamanho requisitado não for uma potência de 2, ele é automaticamente ajustado para a potência de 2 imediatamente superior ($N \in \{256, 512, 1024, 2048, 4096\}$). As amostras ausentes recebem preenchimento com zeros (*zero-padding*).
2. **Aplicação da Janela e Coeficiente de Normalização:**
   Cada amostra temporal $x[i]$ é multiplicada pelo coeficiente de ponderação $w[i]$:
   $$x_w[i] = x[i] \cdot w[i]$$
   A energia acumulada da janela $\sum_{i=0}^{N-1} w[i]$ é computada para restabelecer o ganho unitário na frequência central:
   $$\text{norm} = \frac{1}{0.5 \sum_{i=0}^{N-1} w[i]}$$
   Para o componente contínuo (DC, bin 0):
   $$\text{norm}_{\text{DC}} = \frac{1}{\sum_{i=0}^{N-1} w[i]}$$
3. **Reversão de Bits (Bit-Reversal Permutation):** Reordena o vetor de entrada de acordo com a inversão dos dígitos binários dos índices em $O(N)$.
4. **Estágios de Borboleta (Butterfly Operations):** $\log_2(N)$ estágios de combinação utilizando raízes da unidade complexas ($e^{-j \frac{2\pi}{len}}$).
5. **Extração Espectral de Fase e Magnitude:**
   Para $k = 0, \dots, \frac{N}{2}-1$:
   $$\text{Mag}[k] = |X[k]| \cdot \text{norm}$$
   $$\text{Fase}[k] = \text{atan2}(\text{Im}(X[k]), \text{Re}(X[k]))$$
   $$f_k = k \cdot \frac{f_s}{N}$$

---

## 4. Comparativo de Janelas Espectrais

| Janela | Largura do Lóbulo Principal | Atenuação do Lóbulo Lateral | Aplicação Recomendada |
|---|---|---|---|
| **Retangular** | Estreita ($2 \times \frac{f_s}{N}$) | Fraca (-13 dB) | Transitórios rápidos, impulsos ou senoides síncronas |
| **Hanning (Hann)** | Moderada ($4 \times \frac{f_s}{N}$) | Boa (-31 dB) | Uso geral, sinais senoidais e harmônicos contínuos |
| **Hamming** | Moderada ($4 \times \frac{f_s}{N}$) | Muito boa (-42 dB) | Análise de sinais de voz e faixas acústicas |
| **Blackman** | Larga ($6 \times \frac{f_s}{N}$) | Excelente (-58 dB) | Detecção de harmônicos fracos adjacentes a sinais fortes |
| **Flat-Top** | Muito larga ($10 \times \frac{f_s}{N}$) | Razoável (-44 dB) | Medição de amplitude com exatidão máxima de calibração |
| **Bartlett** | Moderada ($4 \times \frac{f_s}{N}$) | Média (-26 dB) | Decomposição triangular suave |

---

## 5. Suíte de Testes Automatizados (`test_fft_integration.cpp`)

A suíte abrange 8 cenários determinísticos e de estresse:
1. `test_fft_sine_peak_frequency_accuracy`: Validação da exatidão da frequência e da magnitude em senoide analítica de frequência calibrada.
2. `test_fft_window_spectral_leakage_comparison`: Comparação do espalhamento de energia fora da banda entre janelas Retangular, Hanning e Blackman com tom dessincronizado.
3. `test_fft_scales_linear_db_dbrms`: Verificação de coerência matemática entre Linear, dB ($20\log_{10}$) e dBV RMS ($V_{\text{pk}}/\sqrt{2}$).
4. `test_fft_harmonics_detection_square_wave`: Detecção de série harmônica ímpar ($f_0, 3f_0, 5f_0$) com razão de amplitudes decrescente ($1, 1/3, 1/5$) em onda quadrada sintética.
5. `test_fft_phase_sine_vs_cosine`: Verificação de quadratura de fase ($\Delta\phi \approx 90^\circ$ ou $\pi/2$ radianos) entre senoide e cossenoide.
6. `test_fft_region_selection`: Validação de fatiamento temporal de subintervalos (`start_offset`, `count`).
7. `test_fft_insufficient_samples_and_unknown_rate`: Tratamento robusto e não-bloqueante para taxas de amostragem nulas ou buffers menores que 16 amostras.
8. `test_oscilloscope_controller_async_fft_integration`: Teste de integração ponta a ponta com `OscilloscopeController`, execução assíncrona com `QtConcurrent` e entrega reativa de sinais via Qt Event Loop.
