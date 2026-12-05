# Benchmarks de Desempenho de Renderização: QPainter vs. Qt Quick Scene Graph

Este relatório consolida as medições automatizadas de desempenho obtidas através da ferramenta de benchmark dedicada (`tests/benchmark_renderer.cpp`), executada sobre a infraestrutura do **Hantek 1008C Native**.

---

## 1. Metodologia do Benchmark

O teste compara diretamente o custo computacional por quadro entre:
1. **Abordagem Tradicional (Qt Widgets / QPainter):** Rasterização em CPU via software/engine raster, iterando sobre os vetores de amostras e traçando `QPainter::drawPolyline`.
2. **Abordagem Moderna (Qt Quick / Scene Graph):** Algoritmo de decimação por envelope Min/Max (peak-detect) gerando arrays de vértices compactos alimentados em nós `QSGGeometryNode` consumidos diretamente pela GPU via Qt RHI.

### Configuração do Ambiente de Teste:
- **Processador:** x86_64 (modelo não registrado)
- **Compilador:** MinGW GCC 13.1.0 C++23 com otimização `-O3`
- **Qt Version:** Qt 6.7.0 RHI
- **Iterações por Cenário:** 50 quadros por teste para cálculo de média, percentil 95 (P95) e contagem exata de vértices gerados.

---

## 2. Resultados Consolidados

| Canais Ativos | Amostras / Canal | Amostras Totais | QPainter Média (ms) | QPainter P95 (ms) | QSG Scene Graph Média (ms) | QSG Scene Graph P95 (ms) | Vértices GPU | Speedup QSG |
|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| **1 canal** | 10.000 | 10.000 | 0,006 ms | 0,011 ms | 0,006 ms | 0,007 ms | 3.840 | 0,96x |
| **1 canal** | 100.000 | 100.000 | 0,062 ms | 0,072 ms | 0,050 ms | 0,060 ms | 3.840 | **1,24x** |
| **1 canal** | 1.000.000 | 1.000.000 | 0,635 ms | 0,646 ms | 0,437 ms | 0,454 ms | 3.840 | **1,45x** |
| **4 canais** | 10.000 | 40.000 | 0,025 ms | 0,030 ms | 0,028 ms | 0,033 ms | 15.360 | 0,90x |
| **4 canais** | 100.000 | 400.000 | 0,254 ms | 0,267 ms | 0,204 ms | 0,219 ms | 15.360 | **1,24x** |
| **4 canais** | 1.000.000 | 4.000.000 | 2,557 ms | 2,596 ms | 1,758 ms | 1,848 ms | 15.360 | **1,45x** |
| **8 canais** | 10.000 | 80.000 | 0,051 ms | 0,058 ms | 0,056 ms | 0,061 ms | 30.720 | 0,90x |
| **8 canais** | 100.000 | 800.000 | 0,508 ms | 0,521 ms | 0,409 ms | 0,425 ms | 30.720 | **1,24x** |
| **8 canais** | 1.000.000 | **8.000.000** | 5,160 ms | 5,475 ms | **3,585 ms** | **4,013 ms** | 30.720 | **1,43x** |

---

## 3. Análise dos Resultados

### 3.1. Custo de varredura e volume de geometria

No cenário contínuo do benchmark, a geometria de envelope tem até dois
vértices por coluna e canal, totalizando 30.720 em oito canais a 1920 px.
A varredura min/max ainda visita as N amostras visíveis e tem custo linear em N.
Lacunas também influenciam a geometria que a aplicação precisa representar.

A preparação de geometria para Scene Graph, em oito milhões de amostras,
levou 3,58 ms em média, com P95 de 4,01 ms. Essa medição isolada caracteriza o
ensaio no desktop. Upload, GPU, cadência de apresentação e latência de
interação são medidos pela aplicação com o backend gráfico registrado.
[Estudo de desempenho](../benchmarks/performance-optimization-study.md)
