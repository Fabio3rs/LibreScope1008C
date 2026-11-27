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

### Observação direta da MeasDll

As linhas acima comparam LibreScope com o comportamento esperado do original. Em 25/11/2026 o original foi executado de fato: `tools/vendor_meas_probe.cpp`, compilado para x86 com GCC 16.2 (`C:\mingw32_msvcrt_posix`), carregou a `MeasDll.dll` instalada (SHA-256 `b082bf76496ceb78aaef167399d5c3d532857f7474e6986edf72fc9f0eef1365`) e chamou `PreMeas`, `CalMaxVolt`, `CalTopVolt`, `CalVpp`, `CalAverage`, `FindPeriod` e `CalFrequency` com contagens int16 sintéticas. Escala usada: 1 V/div e divisor 8000, logo 1 contagem = 1 mV. A [saída da execução](fixtures/vendor-meas-20261125.jsonl) contém sete casos sintéticos. A cópia versionada usa LF e tem SHA-256 `4fbf9f851568a0337a63aa2afdc443a86cef3dea59f1b4ea737e19faa708004e`. Os campos `cal_average` e `expected_mean` estão em contagens brutas.

| Caso | Esperado analítico | Observado na MeasDll | LibreScope | Explicação |
| --- | --- | --- | --- | --- |
| Rampa crescente −1000…999 | mín −1,000 V; Vpp 1,999 V | `min5` = 32767 ×5; mín +32,767 V; **Vpp −31,768 V** | mín −1,000 V (`test_pre_meas_increasing_ramp_minimum_defect_fixed`) | Toda amostra supera `max5[0]` e nunca chega ao ramo de mínimos. |
| Rampa decrescente 999…−1000 | mín −1,000 V; base −0,996 V | mín −1,000 V; **base +32,767 V** (`min5[1..4]` = 32767) | correto | Só a primeira amostra abaixo de todos os máximos entra em `min5[0]`; as demais posições ficam no sentinela. |
| Mínimo global entre as cinco primeiras amostras (−2000, depois senoide ±500) | mín −2,000 V; Vpp 2,5 V | **mín −0,5 V; Vpp 1,0 V** | mín −2,000 V (`test_pre_meas_early_minimum`) | A amostra −2000 supera o valor inicial −32767 de `max5` e ocupa uma posição de máximo, depois é sobrescrita. Classe de defeito não registrada antes. |
| Senoide com período de 100 amostras a 100 kSa/s | 1000,0 Hz | 1000,0 Hz | 1000,0 Hz | Período múltiplo de 2. |
| Período de 101 amostras | 990,10 Hz | **980,39 Hz (−0,98%)** | dentro de 0,1% (`test_frequency_non_integer_period`) | `FindPeriod` mede um único período e examina uma amostra a cada duas. |
| Período de 37 amostras | 2702,70 Hz | **2631,58 Hz (−2,6%)** | dentro de 0,1% | Mesma quantização de duas amostras. |
| Quadrada 1 kHz, 300/−100 contagens a 200 kSa/s | 1000 Hz; média 100 | 1000 Hz; média 100 | correto | Sem divergência. |

Reprodução, no Windows com o aplicativo original instalado:

```bash
C:/mingw32_msvcrt_posix/bin/g++ -std=c++23 -O2 -static -o vendor_meas_probe.exe tools/vendor_meas_probe.cpp
vendor_meas_probe.exe "C:/Program Files (x86)/Hantek1008C/MeasDll.dll"
```

Em `389ae187`, o probe recompilado com GCC MinGW x86 e o gerador compartilhado executou as sete entradas na DLL instalada com o mesmo SHA-256. Após normalizar as quebras de linha para LF, a saída coincidiu byte a byte com o JSONL versionado.

---

## 2. Execução Automatizada

A suíte correspondente está integrada aos testes automatizados do CMake / CTest:
- **Fonte do Teste:** `tests/test_behavior_corpus.cpp`
- **Gerador de Sinais:** `tests/fixtures/corpus_signals.hpp`
- **Target CTest:** `TestBehaviorCorpus`

O probe x86 e o teste CTest compartilham o gerador `tests/fixtures/vendor_measurement_signals.hpp`. O teste lê os sete registros observados e verifica extremos e média contra os valores de referência. Para os sinais periódicos, usa tolerância de 0,1% em relação à frequência teórica. O caso de mínimo isolado no início expôs uma falha do limiar de frequência no LibreScope. Dividir o histograma pela média das amostras mantém os dois modos da senoide em lados distintos nesse caso. O cálculo recupera 1 kHz e preserva o mínimo absoluto de −2 V.

Comando de reprodução:
```bash
ctest -R TestBehaviorCorpus --output-on-failure
```

## 3. Comparação FFT com a HTFFTDll

No Windows x86, compile o target CMake `vendor_fft_probe` e execute-o com o caminho absoluto da `HTFFTDll.dll`. A [DLL do ensaio](binary-inventory.md) corresponde ao SHA-256 `C9CA173DBD06B65F73617AF9B6DAF23F7ACA332CB7C854293A7DFF44C7FB8075`. O ponto de entrada `dsoHTFFT` está em `0x10001350` na imagem analisada. O JSONL registra as magnitudes da DLL e do `FftProcessor` para três sinais, seis janelas e duas escalas, sempre com N=1.024. Valores não finitos são `null`, com contadores separados. Um código de saída diferente de zero sinaliza falha de execução ou resultado incompleto. Diferenças numéricas permanecem nos dados para inspeção.

Na execução MinGW x86 Release, as 36 chamadas originais retornaram 1 e todos os bins eram finitos. A DLL devolveu 512 bins, e o LibreScope devolveu 513, incluindo Nyquist. O JSONL local `.work/vendor-fft/differential.jsonl` tem SHA-256 `cdf4985abc2a9859333b8de1990015b91a3e6d48802f2ec510ce0573973c2de3`.

O rebuild de `1acd179` com MinGW x86 Release e a mesma DLL reproduziu o SHA-256 acima em `.work/vendor-fft/differential-1acd179.jsonl`. O verificador com DFT direta aprovou a nova execução.

O probe e o verificador aceitam um tamanho opcional `256`, `1024` ou `2048`. Com a mesma DLL, os 108 pares passaram nas tolerâncias documentadas. Os resultados estão em `.work/vendor-fft/differential-n*.jsonl`. A nova execução de N=1.024 teve magnitudes do LibreScope idênticas às anteriores. Na DLL, a maior diferença linear foi de 3,85 × 10⁻¹⁵ V e a maior diferença em dB foi de 0,000218 dB, em um bin próximo de −199 dB.

O tamanho 512 também é aceito pelos dois programas. No Windows MinGW x86, a mesma DLL passou nos 36 pares de N=512 contra a DFT direta. A saída local `.work/vendor-fft/differential-n512.jsonl` tem SHA-256 `0bbaa6fdf66eeca26da6965b6c9298227b2dbf8b06fe7381ad4e634b3d57d779`.

Passe o tamanho seguido de `--impulse` ao probe e ao verificador para acrescentar um impulso de 1 V na posição N/8. Em N=512, os 48 pares passaram no Windows MinGW x86. Na janela Bartlett, o bin linear 1 foi 6,834 mV na DLL e 1,961 mV no LibreScope, de acordo com os pesos diferentes das duas janelas. A saída `.work/vendor-fft/differential-n512-impulse.jsonl` tem SHA-256 `b868e00158f115088403c5a60b29f86af6ff48acd510c9c6b9c2e621f2529419`. A opção é independente do corpus de 36 pares já publicado.

| Entrada e escala | DLL | LibreScope |
| --- | --- | --- |
| Senoide 1 V pico no bin 64, linear, janelas retangular, Hann, Hamming e Blackman | Pico no bin 64 | Mesmo pico e diferença absoluta menor que 1 µV em todos os 512 bins comuns |
| DC 1 V, retangular, linear | Bin DC de 2 V | Bin DC de 1 V, conforme a entrada constante |
| DC 1 V, retangular, dB | Bin DC de 6,0206 dB | Bin DC de 0 dB |
| Senoide de 1 V pico no bin 64,5, linear, Bartlett | Pico no bin 64, 0,75634 V | Pico no bin 65, 0,81092 V |

Os dois casos de DC foram conferidos contra os valores da tabela com tolerância absoluta de `1e-6` nas respectivas escalas. As janelas Bartlett e Flattop também apresentaram diferenças nos bins vizinhos aos picos. Próximo da faixa nula, o piso de −120 dB do LibreScope e o tratamento da DLL produzem diferenças grandes, por isso uma tolerância única para todos os bins em dB seria inadequada.

Com entrada DC de 1 V, os 512 bins lineares da janela chamada Bartlett pela DLL coincidem com o espectro de magnitude de uma rampa linear. O bin DC vale 2 V e os demais seguem `2 / ((N−1) sin(πk/N))`, com erro absoluto máximo de 5,9 × 10⁻¹⁵ V no corpus. Essa observação não determina a direção da rampa, pois a saída registra apenas magnitudes. O verificador usa esse caso para identificar mudanças na assinatura da DLL.

Uma varredura adicional enviou um impulso unitário em cada uma das 1.024 posições e leu o bin DC linear. Na janela 4, a resposta caiu de 0,00390625 V para zero e coincidiu com a rampa descendente normalizada `4(N−1−i)/(N(N−1))`, com erro máximo de 1,4 × 10⁻¹⁸ V. Na janela 5, uma segunda varredura somou um impulso de amplitude 2 na posição 512 como referência de sinal. Os pesos relativos inferidos, com sinal positivo no centro, foram `1 − 1,93 cos(x) + 0,902 cos(2x) + 0,0322 cos(4x)`, com `x = 2πi/(N−1)`. A reconstrução dos pesos normalizados teve resíduo máximo de 8,7 × 10⁻¹⁸ V. A observação vale para a DLL e o tamanho ensaiados. Dados locais em `.work/vendor-fft/impulse-windows.csv` e `.work/vendor-fft/impulse-pair-windows.csv`.

Execute `python tools/check_vendor_fft_corpus.py <differential.jsonl>` para verificar os 36 pares de espectros. O script calcula DFTs diretas para as seis janelas com os pesos e a normalização de cada implementação. Compara todos os bins lineares com tolerância absoluta de 1 µV, incluindo Nyquist no LibreScope. A comparação direta em dB cobre os bins cuja amplitude de referência é pelo menos 0,1 µV, com tolerância de 0,0001 dB. A comparação entre as duas escalas de cada implementação cobre também os bins abaixo desse limiar.

Nos 18 pares linear/dB da DLL, amplitudes positivas seguiram `20 log10(magnitude)`. Bins de magnitude zero repetiram a leitura em dB do último bin positivo. Em DC retangular de 1 V, os 511 bins nulos repetiram 6,0206 dB. Uma varredura com DC entre 0 e 10 µV observou 0 dB para entrada nula e −1.993,98 dB para 10⁻¹⁰⁰ V, confirmando ausência de um piso fixo nessa faixa. O LibreScope exibe −120 dB para magnitudes até 10⁻¹² V. Dados da varredura em `.work/vendor-fft/db-floor.csv`.

Na revisão ae4b459, reexecutei o probe Windows x86 em N=1.024 com a HTFFTDll.dll do hash acima. Os 36 pares passaram no verificador DFT. A diferença máxima entre as magnitudes novas e as de differential-n1024.jsonl foi zero em ambas as implementações. Saída local differential-ae4b459.jsonl com SHA-256 76e96c492ae0ff194aee2f06791979a4ccfe56a3b172c637ce363a39fd070530.

### Sinal na frequência de Nyquist

O argumento `--nyquist` acrescenta ao probe um sinal que alterna +1 V e −1 V a cada amostra. Execute `vendor_fft_probe <DLL> <N> --nyquist` e passe o JSONL ao `check_vendor_fft_corpus.py <JSONL> <N> --nyquist`. No Windows x86, a DLL identificada acima e o LibreScope passaram nas referências DFT independentes para N de 256, 512, 1.024 e 2.048. Foram 48 pares por tamanho, com seis janelas e duas escalas.

Com janela retangular e escala linear, a DLL retornou zero em todos os seus N/2 bins para esse sinal. O LibreScope retornou 1 V de pico no bin N/2, que está incluído em sua saída. As outras janelas foram conferidas contra suas próprias referências de ponderação. Em N=256, os modos anteriores também passaram com 36 pares no modo padrão e 48 com `--impulse`.

### Dois tons coerentes

Passe `--two-tone` ao probe e ao verificador para acrescentar a soma de duas senoides de 1 V e 0,25 V de pico nos bins 32 e 79. No Windows MinGW x86 Release, a DLL do hash acima e o LibreScope passaram na comparação com DFT direta para N de 256, 512, 1.024 e 2.048. São 48 pares por tamanho, dos quais 12 exercitam os dois tons, cobrindo seis janelas e duas escalas. JSONLs locais em `.work/vendor-fft/two-tone-*.jsonl`.

Em `cfa9425d`, a reexecução de N=512 aprovou os modos padrão, impulso e Nyquist. Os JSONLs padrão e de impulso mantiveram os SHA-256 documentados. Como controle negativo do novo modo, zerar o bin 79 da saída linear retangular do LibreScope fez o verificador retornar código 1 e indicar precisamente o bin alterado. O controle alterado fica somente em `.work/vendor-fft/two-tone-512-invalid.jsonl`.

### CH1 de uma captura USB arquivada

Use `256 --archived-ch1` no probe e no verificador para acrescentar as primeiras 256 amostras de CH1 do lote 47 de `captura1.pcapng`. O sinal inclui a transição entre os dois bancos USB. Ambos recebem os códigos ADC de 12 bits normalizados por `(adc − 2048) / 2048`. Esse valor serve à comparação espectral e não representa tensão calibrada. Em Windows MinGW x86, todos os 48 pares passaram na DFT direta, incluindo os 12 pares do sinal arquivado. O JSONL local `.work/vendor-fft/archived-ch1-256.jsonl` tem SHA-256 `3eaeb27525be71a26dd3bcf7df8313ed48b441a7e58bcbcfbe8ec4e91c645f2`.
