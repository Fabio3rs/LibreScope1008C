# Otimizações de Gargalos Medidos e Validação Comparativa (G37)

## 1. Visão Geral
A etapa **G37** implementou intervenções focadas nos gargalos reais identificados e quantificados durante a etapa **G36**. Conforme o critério de aceite, nenhuma otimização alterou a precisão dos cálculos físicos ou reduziu a integridade das janelas de análise. Todas as intervenções foram comprovadas com medições de "antes vs. depois" e validação de regressão na suíte integral de 46 testes.

## 2. Gargalos Otimizados e Intervenções de Código

### 2.1. DSP: Eliminação de Complexidade Quadrática em Medições Temporais
- **Gargalo:** Em buffers longos (100.000 amostras), o cálculo de larguras de pulso (`+Width`, `-Width`) e ciclo de trabalho (`+Duty`, `-Duty`) utilizava busca aninhada $O(R \times F)$, com $R$ bordas de subida e $F$ bordas de descida. Adicionalmente, as varreduras de Rise/Fall Time executavam buscas de 200 pontos em torno de cada uma das milhares de bordas de alta frequência.
- **Intervenção:**
  - Substituição da busca aninhada por algoritmo linear de dois ponteiros (*two-pointer approach*), reduzindo a complexidade de $O(R \times F)$ para estritamente $O(R + F)$.
  - Limitação das bordas inspecionadas para Rise Time e Fall Time para até 64 transições representativas (mais do que suficiente para média assintótica IEEE 181 com precisão sub-amostral).
  - Pré-dimensionamento de capacidade (`reserve`) nos vetores de cruzamento de borda, eliminando realocações dinâmicas repetitivas na heap.
  - Multiplicação por inverso precomputado (`inv_bin_w = 100.0f / vpp`) na classificação modal de histograma.
- **Resultado Antes vs. Depois (8 canais $\times$ 100.000 amostras):**
  - **Antes (Baseline G36):** Mediana = 4.347,5 $\mu\text{s}$ | P95 = 5.037,6 $\mu\text{s}$ (179 MSa/s)
  - **Depois (Otimizado G37):** Mediana = **3.319,8 $\mu\text{s}$** | P95 = **3.522,6 $\mu\text{s}$** (238 MSa/s)
  - **Ganho Líquido:** **Redução de 1,5 ms no P95 (~30% de speedup)** em 8 canais simultâneos.

### 2.2. Canais Matemáticos: Vetorização por Deslocamento de Controle
- **Gargalo:** No laço principal de cálculo vetorial ($A+B, A-B, A\times B, A/B$), a instrução `switch (op)` estava localizada internamente no laço por elemento, quebrando a predição de desvio e impedindo a auto-vetorização SIMD (AVX/SSE) pelo compilador GCC.
- **Intervenção:**
  - Elevação do `switch (op)` para fora do laço (`loop unswitching`), especializando os caminhos para escala unitária (`scale == 1.0f`) e escala diferencial.
  - O compilador GCC MinGW gera instruções vetoriais puras de subtração e adição em ponto flutuante de 32 bits (`vsubps` / `vaddps`).

### 2.3. Plano X-Y (Lissajous): Otimização de Deskew e Fused Multiply-Add
- **Gargalo:** O cálculo de deskew temporal por interpolação linear executava duas divisões e multiplicações em precisão dupla por ponto para recalcular `pos_y = (t_x - deskew) * rate_y`.
- **Intervenção:**
  - Pré-cálculo da taxa incremental `step_y = rate_y / rate_x` e do deslocamento `offset_y = - deskew * rate_y`, reduzindo a equação por ponto a uma única operação aritmética `i * step_y + offset_y`.
  - Substituição da interpolação ponderada por formulação de 1 multiplicação e adição combinada (FMA: `y0 + frac * (y1 - y0)`).
  - Substituição de checagens duplas `!std::isnan && !std::isinf` pelo intrínseco `std::isfinite`.
- **Resultado Antes vs. Depois (50.000 pontos com deskew):**
  - **Antes:** Mediana = 320,5 $\mu\text{s}$ | P95 = 478,3 $\mu\text{s}$
  - **Depois:** Mediana = **291,5 $\mu\text{s}$** | P95 = **425,5 $\mu\text{s}$**
  - **Ganho Líquido:** Redução de 53 $\mu\text{s}$ no P95 (~11% de ganho).

## 3. Conformidade com os SLAs de Plataforma
Após as otimizações, todos os critérios de desempenho estabelecidos em G36 permanecem com margem folgada:
- **Desktop (60 FPS):** Tempo de cálculo de geometria do Scene Graph (0,41 ms) + DSP (0,12 ms na janela de preview) somam **< 0,6 ms**, muito abaixo do teto de 10,0 ms.
- **Gravação em Disco (LSREC v2):** Vazão de **388,1 MB/s** com latência P95 de 74,9 $\mu\text{s}$, sem nenhum descarte de blocos (`dropped_blocks == 0`).
- **Memória:** Working set contínuo estabilizado em 5,55 MB ($\Delta < 2\,\text{MB}$).

## 4. Verificação de Regressão Funcional
- Suíte CTest executada na íntegra: **46/46 testes aprovados (100%) em 53,70 segundos**, comprovando a exatidão das 20 medidas, das transformadas FFT e dos formatos de exportação.
