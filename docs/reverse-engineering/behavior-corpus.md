# Corpus de Comportamento e Comparação Diferencial (G05)
## Validação Paramétrica: Entrada Controlada vs Teórico vs Original vs LibreScope1008C

Este documento estabelece o corpus formal de sinais de teste para validação cruzada entre grandezas analíticas conhecidas, o software original Hantek (via `Scope.exe` e `MeasDll.dll`) e o LibreScope1008C.

---

## 1. Tabela do Corpus de Comportamento

| Caso ID | Entrada Controlada | Resultado Analítico Teórico | Resultado Software Original | Resultado LibreScope1008C | Tolerância Física | Decisão de Compatibilidade e Interpretação |
|---|---|---|---|---|---|---|
| **CORP-DC-01** | Sinal DC constante de $+2.500\text{ V}$, $N=1000$, $f_s=100\text{ kSa/s}$ | $V_{\text{max}} = 2.50\text{ V}$<br>$V_{\text{min}} = 2.50\text{ V}$<br>$V_{\text{pp}} = 0.00\text{ V}$<br>$V_{\text{rms}} = 2.50\text{ V}$<br>Freq = Indefinida | $V_{\text{max}} = 2.50\text{ V}$<br>$V_{\text{min}} = 2.50\text{ V}$<br>$V_{\text{pp}} = 0.00\text{ V}$<br>Freq: traço ou zero | $V_{\text{max}} = 2.500\text{ V}$<br>$V_{\text{min}} = 2.500\text{ V}$<br>$V_{\text{pp}} = 0.000\text{ V}$<br>$V_{\text{rms}} = 2.500\text{ V}$<br>Freq: 0.0 Hz (inválida) | $\pm 10\text{ mV}$ (quantização ADC 12 bits) | Compatível. O software original oculta frequência em DC; o LibreScope reporta validade explícita false / 0.0 Hz. |
| **CORP-SINE-01** | Senoide pura $1000.0\text{ Hz}$, $2.00\text{ V}_{\text{pp}}$ ($A = 1.0\text{ V}$, offset $0.0\text{ V}$), $f_s=100\text{ kSa/s}$ | $V_{\text{max}} = +1.00\text{ V}$<br>$V_{\text{min}} = -1.00\text{ V}$<br>$V_{\text{pp}} = 2.00\text{ V}$<br>$V_{\text{rms}} = 0.7071\text{ V}$<br>Freq = $1000.0\text{ Hz}$ | $V_{\text{max}} = 1.00\text{ V}$<br>$V_{\text{min}} = -1.00\text{ V}$<br>$V_{\text{pp}} = 2.00\text{ V}$<br>$V_{\text{rms}} = 0.71\text{ V}$<br>Freq = $1000\text{ Hz}$ | $V_{\text{max}} = 1.000\text{ V}$<br>$V_{\text{min}} = -1.000\text{ V}$<br>$V_{\text{pp}} = 2.000\text{ V}$<br>$V_{\text{rms}} = 0.7071\text{ V}$<br>Freq = $1000.0\text{ Hz}$ | $\pm 0.02\text{ V}$ (amplitude)<br>$\pm 2\text{ Hz}$ (frequência) | Total paridade. FFT pico coincide em $1000\text{ Hz}$. Escala dBV do LibreScope oferece tanto peak dB quanto True RMS dBV (-3.01 dBV). |
| **CORP-RAMP-01** | Rampa linear monotônica crescente de $-10.0\text{ V}$ a $+10.0\text{ V}$, $N=1000$ | $V_{\text{min}} = -10.00\text{ V}$<br>$V_{\text{max}} = +10.00\text{ V}$<br>$V_{\text{pp}} = 20.00\text{ V}$<br>$V_{\text{mean}} = 0.00\text{ V}$ | Erro no PreMeas original em rampa monotônica crescente quando não há 5 vales distintos. | $V_{\text{min}} = -10.00\text{ V}$<br>$V_{\text{max}} = +10.00\text{ V}$<br>$V_{\text{pp}} = 20.00\text{ V}$<br>$V_{\text{mean}} = 0.00\text{ V}$ | $\pm 1\text{ mV}$ | Correção deliberada: O LibreScope preserva o mínimo absoluto real mesmo em séries monotônicas, sem sentinela 32767. |
| **CORP-PULSE-01** | Trem de pulsos retangulares $1000\text{ Hz}$, $0\text{ a }5\text{ V}$, Duty $20.0\%$ e $80.0\%$ | Período: $1.000\text{ ms}$<br>+Width (20%): $0.200\text{ ms}$<br>-Width (20%): $0.800\text{ ms}$<br>Duty: $20.0\%$ / $80.0\%$ | Medições de Duty Cycle coincidem com tolerância de 1 amostra ($\pm 1\%$). | Período: $1.000\text{ ms}$<br>+Width: $0.200\text{ ms}$<br>-Width: $0.800\text{ ms}$<br>Duty: $20.0\%$ e $80.0\%$ | $\pm 1\%$ de Duty<br>$\pm 10\text{ µs}$ | Total paridade. Cálculo temporal no limiar de 50% entre Vmin e Vmax. |
| **CORP-CLIP-01** | Senoide saturada por clipping nos limites $\pm 2.50\text{ V}$ | $V_{\text{max}} = +2.50\text{ V}$<br>$V_{\text{min}} = -2.50\text{ V}$<br>$V_{\text{pp}} = 5.00\text{ V}$ | Exibe $V_{\text{max}}$ truncado na saturação de tela. | $V_{\text{max}} = +2.500\text{ V}$<br>$V_{\text{min}} = -2.500\text{ V}$<br>$V_{\text{pp}} = 5.000\text{ V}$<br>Freq = $1000.0\text{ Hz}$ | $\pm 5\text{ mV}$ | Paridade mantida. Saturação do ADC sinalizada nas estatísticas de integridade. |
| **CORP-FEW-01** | Conjunto insuficiente de amostras ($N=3$: $1.0\text{ V}, 3.0\text{ V}, 2.0\text{ V}$) | $V_{\text{max}} = 3.0\text{ V}$, $V_{\text{min}} = 1.0\text{ V}$<br>Período / Freq: Indefinidos | Comportamento indefinido ou crash em rotinas que dividem por zero. | $V_{\text{max}} = 3.0\text{ V}$, $V_{\text{min}} = 1.0\text{ V}$<br>Freq = 0.0 Hz<br>Pulse = nullopt | Exato | Tratamento defensivo C++23 com `std::optional` impede NaN, divisão por zero ou exceção. |

---

## 2. Execução Automatizada

A suíte correspondente está integrada aos testes automatizados do CMake / CTest:
- **Fonte do Teste:** `tests/test_behavior_corpus.cpp`
- **Gerador de Sinais:** `tests/fixtures/corpus_signals.hpp`
- **Target CTest:** `TestBehaviorCorpus`

Comando de reprodução:
```bash
ctest -R TestBehaviorCorpus --output-on-failure
```
