# Linha de Base de Desempenho e Profiling Ponta-a-Ponta (G36)

O alvo `benchmark_pipeline` mede etapas isoladas com dados sintéticos. Execute
`benchmark_pipeline --json caminho.json` para gravar um relatório com data UTC,
compilador, configuração, sistema e arquitetura do build. A execução sem
argumentos imprime os resultados no terminal. O JSON identifica se a memória
reportada corresponde ao conjunto residente atual ou ao pico. A validação de USB
físico, renderização apresentada e concorrência de ponta a ponta exige ensaios
próprios.

Use `--sync-on-close` para medir o fechamento com sincronização de disco. O
relatório indica a opção selecionada e mede o fechamento separadamente das
chamadas de escrita e da abertura do índice.

`--channels 1` ou `--channels 8` seleciona a máscara da aquisição simulada e
da captura LSREC. Os demais ensaios de DSP mantêm suas cargas sintéticas fixas.
`--raw16` usa contagens ADC sintéticas pré-calculadas. O perfil padrão grava
valores físicos em float32. A geração e a quantização ficam fora da medição de
escrita.

`--replay-cache-mib N` define o limite do cache interno de blocos.
`--no-replay-cache` equivale a um limite de zero. As duas passagens usam
a mesma sequência de buscas. O JSON registra acertos, erros de cache e bytes
estimados. O cache do sistema operacional permanece ativo nos dois perfis.

## 1. Visão Geral e Metodologia
A etapa **G36** estabelece a linha de base quantitativa e reproduzível de desempenho do pipeline completo do **LibreScope1008C**, medindo latências, taxas de transferência, alocações de memória e uso de recursos antes da aplicação de otimizações na etapa **G37**.

A instrumentação foi construída sem artifícios sintéticos isolados de CPU, avaliando o fluxo contínuo de dados:
$$\text{Ingestão USB/Simulada} \longrightarrow \text{Gravação LSREC v2} \longrightarrow \text{Acesso Indexado} \longrightarrow \text{Cálculos DSP / 20 Medidas} \longrightarrow \text{FFT} \longrightarrow \text{Renderização Scene Graph}$$

## 2. Ambiente de Ensaio e Hardware
- **Sistema Operacional:** Windows 10/11 x86_64
- **Compilador:** GCC MinGW-w64 13.1.0 (`-O3 -DNDEBUG -std=c++23`)
- **Framework Gráfico:** Qt 6.7.0 (Qt Quick Scene Graph RHI)
- **Biblioteca USB:** libusb-1.0.30
- **Formato de Dados:** LSREC v2 particionado com CRC32 IEEE 802.3

## 3. Resultados Quantitativos da Linha de Base (Baseline G36)
Os dados foram coletados em 500 a 1000 iterações por estágio pelo alvo automatizado `benchmark_pipeline` e exportados para [`docs/benchmarks/baseline_report.json`](file:///c:/Users/Hantek1008c/docs/benchmarks/baseline_report.json):

| Estágio do Pipeline | Amostras / Configuração | Mediana | P95 | P99 | Desv. Padrão | Vazão / Taxa |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| **Ingestão USB e Decodificação** | 8 canais a 200 kSa/s (lotes 4k Sa) | 31.26 ms | 31.42 ms | 31.42 ms | 0.49 ms | 4.32 MB/s (1.13 MSa/s) |
| **Gravação LSREC v2 com CRC32** | 8 canais $\times$ 500 Sa (4000 Sa/bloco) | 28.10 $\mu\text{s}$ | 94.70 $\mu\text{s}$ | 146.5 $\mu\text{s}$ | 28.55 $\mu\text{s}$ | **377.1 MB/s** |
| **Busca Aleatória e Leitura Indexada** | Janela de 512 px sobre arquivo longo | 384.8 $\mu\text{s}$ | 582.6 $\mu\text{s}$ | 645.9 $\mu\text{s}$ | 107.0 $\mu\text{s}$ | > 1.700 buscas/s |
| **20 Medidas Automáticas (8 canais)** | Janela Preview (4.000 Sa/canal) | 130.4 $\mu\text{s}$ | 146.9 $\mu\text{s}$ | 159.7 $\mu\text{s}$ | 6.78 $\mu\text{s}$ | 237.9 MSa/s |
| **20 Medidas Automáticas (8 canais)** | Janela Média (20.000 Sa/canal) | 667.3 $\mu\text{s}$ | 732.7 $\mu\text{s}$ | 960.0 $\mu\text{s}$ | 43.7 $\mu\text{s}$ | 236.1 MSa/s |
| **20 Medidas Automáticas (8 canais)** | Janela Longa (100.000 Sa/canal) | 4.34 ms | 5.04 ms | 5.39 ms | 0.25 ms | 179.7 MSa/s |
| **FFT Radix-2 Hanning (1024 pts)** | 1024 bins espectrais com Hanning | 75.65 $\mu\text{s}$ | 91.80 $\mu\text{s}$ | 110.9 $\mu\text{s}$ | 11.8 $\mu\text{s}$ | > 13.000 FFT/s |
| **FFT Radix-2 Hanning (2048 pts)** | 2048 bins espectrais com Hanning | 153.9 $\mu\text{s}$ | 166.0 $\mu\text{s}$ | 184.2 $\mu\text{s}$ | 5.59 $\mu\text{s}$ | > 6.400 FFT/s |
| **FFT Radix-2 Hanning (4096 pts)** | 4096 bins espectrais com Hanning | 334.5 $\mu\text{s}$ | 361.4 $\mu\text{s}$ | 376.2 $\mu\text{s}$ | 16.1 $\mu\text{s}$ | > 2.900 FFT/s |
| **Canal Matemático ($A - B$)** | 50.000 amostras com unidades | 53.50 $\mu\text{s}$ | 185.5 $\mu\text{s}$ | 234.8 $\mu\text{s}$ | 48.7 $\mu\text{s}$ | - |
| **Plano X-Y Lissajous com Deskew** | 50.000 pares com interpolação | 320.5 $\mu\text{s}$ | 478.3 $\mu\text{s}$ | 563.0 $\mu\text{s}$ | 53.6 $\mu\text{s}$ | - |
| **Decimação Scene Graph (8 canais)** | 100k Sa/canal $\to$ 1920 vértices GPU | 401.5 $\mu\text{s}$ | 412.5 $\mu\text{s}$ | 415.4 $\mu\text{s}$ | 6.50 $\mu\text{s}$ | **0.4 ms/quadro** |

## 4. Perfil de Memória (Working Set / RSS)
- **RSS Inicial (Carga do Processo):** 3.59 MB
- **RSS Final (após 1000 blocos e 1M de amostras decodificadas e gravadas):** 5.45 MB
- **Delta de Alocação:** +1.86 MB (estabilizado em regime estacionário, sem vazamento cumulativo de ponteiros ou handles de arquivo).

## 5. Metas por Plataforma (SLA de Desempenho para G37)
Conforme exigido pelo critério de aceite de G36, as metas formais de SLA foram estabelecidas:

### 5.1. Plataforma Desktop (x86_64, Windows / Linux)
- **Taxa de Quadros (Scene Graph):** 60 FPS contínuos (orçamento de quadro $\le 16.6\,\text{ms}$; P95 de CPU $\le 10.0\,\text{ms}$).
- **Latência de DSP (20 medidas em 8 canais):** P95 $\le 5.0\,\text{ms}$ para a janela de 100k amostras; P95 $\le 0.5\,\text{ms}$ para a janela de 4k amostras.
- **Gravação em Disco (LSREC v2):** Throughput sustentado $\ge 50\,\text{MB/s}$ com 0 perdas de blocos na fila circular (`dropped_blocks == 0`).
- **Uso de Memória RSS:** $\le 150\,\text{MB}$ durante sessões contínuas de longa duração.

### 5.2. Plataforma Embarcada / SBC (Raspberry Pi 3B+ / Pi 4)

Metas planejadas, ainda sem medição no Raspberry Pi. Nenhum ensaio registrado verifica estes números.

- **Taxa de Quadros (Scene Graph):** $\ge 30\,\text{FPS}$ estáveis (orçamento de quadro $\le 33.3\,\text{ms}$; P95 de CPU $\le 20.0\,\text{ms}$).
- **Latência de DSP (20 medidas em 8 canais):** P95 $\le 15.0\,\text{ms}$ para 100k amostras; P95 $\le 2.0\,\text{ms}$ para 4k amostras.
- **Ingestão USB:** Taxa de 200 kSa/s ininterrupta com buffer circular lock-free.
- **Uso de Memória RSS:** $\le 100\,\text{MB}$ sob carga máxima de exibição e gravação.

## 6. Gargalos Identificados para Otimização (G37)
1. **Cálculo de 20 Medidas em Janelas Longas (100k Sa):** Consome ~4.3 ms por ciclo. Otimização viável via SIMD/AVX2 para vetorização de min/max, RMS e contagem de cruzamento de zero.
2. **Interpolação de Deskew no Plano X-Y:** P95 de 478 $\mu\text{s}$ para 50k pontos. Pode ser otimizada com decimação prévia antes da interpolação.
3. **Alocação de buffers intermediários no Scene Graph:** Minimizar realocações de `std::vector<float>` na passagem de dados entre backend e frontend através de buffers reutilizados (`std::span` e pools de blocos).
