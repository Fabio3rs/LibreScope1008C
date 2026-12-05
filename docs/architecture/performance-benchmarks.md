# Rendering Performance Benchmarks: QPainter vs. Qt Quick Scene Graph

This report consolidates the automated performance measurements obtained through the dedicated benchmark tool (`tests/benchmark_renderer.cpp`), executed on the infrastructure of **Hantek 1008C Native**.

---

## 1. Benchmark Methodology

The test directly compares the computational cost per frame between:
1. **Traditional Approach (Qt Widgets / QPainter):**Rasterization in CPU via software/engine raster, iterating on the sample vectors and tracing `QPainter::drawPolyline`.
2. **Modern Approach (Qt Quick / Scene Graph):**Min/Max envelope decimal algorithm (peak-detect) generating arrays of compact vertices fed on `QSGGeometryNode` nodes consumed directly by GPU via Qt RHI.

### Test Environment Settings:
- **Processor:**x86_64 (unregistered model)
- **Compiler:** MinGW GCC 13.1.0 C++23 with optimization `-O3`
- **Qt Version:** Qt 6.7.0 RHI
- **Iterations by Scenario:**50 frames per test for calculation of mean, 95 percentile (P95) and exact count of vertices generated.

---

## 2. Consolidated Results

| Active Channels | Samples / Channel | Total Samples | Average QPainter (ms) | QPainter P95 (ms) | QSG Scene Graph Average (ms) | QSG Scene Graph P95 (ms) | Vertices GPU | Speedup QSG |
|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| **1 canal** | 10.000 | 10.000 | 0.006 ms | 0.011 ms | 0.006 ms | 0.007 ms | 3.840 | 0,96x |
| **1 canal** | 100.000 | 100.000 | 0.062 ms | 0.072 ms | 0.050 ms | 0.060 ms | 3.840 | **1,24x** |
| **1 canal** | 1.000.000 | 1.000.000 | 0.635 ms | 0.646 ms | 0.437 ms | 0.454 ms | 3.840 | **1,45x** |
| **4 channels** | 10.000 | 40.000 | 0.025 ms | 0.030 ms | 0.028 ms | 0.033 ms | 15.360 | 0,90x |
| **4 channels** | 100.000 | 400.000 | 0.254 ms | 0.267 ms | 0.204 ms | 0.219 ms | 15.360 | **1,24x** |
| **4 channels** | 1.000.000 | 4.000.000 | 2,557 ms | 2,596 ms | 1,758 ms | 1,848 ms | 15.360 | **1,45x** |
| **8 channels** | 10.000 | 80.000 | 0.051 ms | 0.058 ms | 0.056 ms | 0.061 ms | 30.720 | 0,90x |
| **8 channels** | 100.000 | 800.000 | 0.508 ms | 0.521 ms | 0.409 ms | 0.425 ms | 30.720 | **1,24x** |
| **8 channels** | 1.000.000 | **8.000.000** | 5,160 ms | 5,475 ms | **3,585 ms** | **4,013 ms** | 30.720 | **1,43x** |

---

## 3. Results Analysis

### 3.1. Scan cost and geometry volume

In the continuous benchmark scenario, envelope geometry has up to two vertices
per column and channel, totaling 30.720 in eight channels the 1920 px. The
min/max scan still visits the N visible samples and has linear cost in N.
Lacunas also influence the geometry that the application needs to represent.

The geometry preparation for Scene Graph, in eight million samples, took 3,58
ms on average, with P95 of 4.01 ms. This isolated measurement characterizes
the test on the desktop. Upload, GPU, presentation cadence and interaction
latency are measured by the application with the recorded graphic backend.
[Performance study](../benchmarks/performance-optimization-study.md)
