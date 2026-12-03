# Pipeline de Análises Automotivas Especializadas (G28)

## 1. Visão Geral
A tarefa **G28** completa o **Marco M5 (Fluxo automotivo)** entregando um pipeline desacoplado e unificado de análises especializadas para os principais subsistemas veiculares:
1. **Ignição (Secundária e Primária):** DIS, COP, Distribuidor, bobina individual.
2. **Sensor de Rotação (CKP):** Rodas fônicas 60-2 e 36-1, sensores indutivos e Hall.
3. **Sincronismo de Fase (CKP x CMP):** Defasagem angular em graus de virabrequim (0..720°) e dentes de tolerância.
4. **Eletroinjetores de Combustível:** Tempo de injeção $T_i$, pico de corte indutivo (flyback), tensão de alimentação e corrente de pico.

Todos os algoritmos processam **amostras em unidades físicas absolutas** ($\text{V}$, $\text{kV}$, $\text{A}$, $\text{s}$), sem qualquer dependência da escala visual de exibição ($V/\text{div}$, deslocamento vertical ou pixels em tela).

---

## 2. Modelos de Diagnóstico

### 2.1 Ignição (`IgnitionDiagnostic`)
Capta e decompõe as etapas fundamentais da queima da mistura ar-combustível:
- **Tensão de Disparo (`fire_peak_voltage`):** Pico elétrico necessário para vencer o gap da vela e ionizar a mistura (típico: 8 a 22 kV na secundária, 200 a 400 V no primário).
- **Tensão da Linha de Queima (`burn_voltage`):** Tensão média durante a sustentação do arco voltaico (típico: 1.0 a 2.5 kV).
- **Tempo de Queima (`burn_time_ms`):** Duração do arco elétrico (típico: 1.0 a 2.2 ms).
- **Tempo de Dwell (`dwell_time_ms`):** Tempo de saturação magnética e carga da bobina.
- **Oscilações Residuais (`coil_oscillations`):** Quantidade de oscilações LC amortecidas após a queima, indicando integridade do enrolamento da bobina (mínimo esperado: 2 a 3 ciclos).
- **Polaridade (`IgnitionPolarity`):** Detecção automática ou forçada (Positiva para cilindros diretos, Negativa para cilindros companheiros em sistemas DIS).
- **Avaliação Qualitativa:** Emissão de diagnósticos claros (ex.: "Tempo de queima curto - Mistura pobre ou folga excessiva de vela", "Tempo de queima longo - Vela em curto ou mistura rica", "Fuga no enrolamento da bobina").

### 2.2 Sensor de Rotação (`CrankshaftDiagnostic`)
Processa o sinal da roda dentada do virabrequim:
- **Classificação do Sensor (`sensor_type`):** Diferenciação entre "Indutivo (CA)" (tensão alternada simétrica) e "Hall (Digital)" (níveis lógicos 0V e 5V).
- **Detecção de Falha de Dentes (`missing_tooth_detected`):** Localização do vão de sincronismo de referência do cilindro 1 em PMS.
- **Reconhecimento de Padrão (`detected_pattern`):** Identificação matemática entre padrões comuns:
  - `60-2`: Relação entre o intervalo da falha e o período mediano dos dentes $\ge 2{,}5$.
  - `36-1`: Relação entre o intervalo da falha e o período mediano dos dentes $\ge 1{,}75$ e $< 2{,}5$.
  - `Regular`: Roda sem falha identificada.
- **Cálculo de Rotação (`engine_rpm`):** Estimativa exata da rotação instantânea em RPM a partir da frequência de dentes e número de dentes por volta.

### 2.3 Correlação CKP x CMP (`CkpCmpCorrelation`)
Avalia a sincronização mecânica entre a árvore de manivelas (CKP) e a árvore de comando de válvulas (CMP):
- **Defasagem Angular (`phase_offset_deg`):** Posição angular da borda de fase em relação à falha da roda fônica, expressa em graus de virabrequim no ciclo completo de 4 tempos ($0^\circ$ a $720^\circ$).
- **Defasagem em Dentes (`tooth_offset`):** Defasagem arredondada em unidades de 6°, usando 60 posições por volta como referência inclusive quando o CKP identifica uma roda 36-1.
- **Tolerância Mecânica (`in_tolerance`):** Validação para verificação de corrente/correia dentada fora de ponto ou folgas em variadores de fase (VVT).

### 2.4 Eletroinjetor (`InjectorDiagnostic`)
Analisa o comando eletrônico dos injetores de combustível:
- **Tempo de Injeção Efetivo ($T_i$):** Período em que o transistor da ECU comuta o circuito ao terra ($\text{V} < 3.0\text{V}$).
- **Pico Indutivo de Corte (`flyback_voltage_v`):** Tensão de colapso do campo magnético induzida no corte do transistor (típico: 60V a 80V em sistemas indiretos com supressor zener).
- **Tensão de Alimentação (`supply_voltage_v`):** Linha de base da bateria no início do ciclo.
- **Corrente de Pico (`peak_current_a`):** Amostragem simultânea em canal com garra de corrente CC-65.

---

## 3. Robustez e Tratamento de Exceções

O pipeline segue estritamente a diretriz de **separar grandezas, interpretação e condições insuficientes para diagnóstico**:
- **Buffers Insuficientes:** Amostras com contagem inferior à janela mínima do evento ($\le 50$ pontos) resultam em `valid = false` com motivo explícito.
- **Detecção de Saturação (Clipping):** Sinalização preventiva quando o sinal satura os limites do conversor A/D ($\pm 20\text{V}$), instruindo o operador a utilizar atenuação ou alterar o ganho.
- **Ruído / Ausência de Sinal:** Sinais com amplitude pico a pico inferior ao limiar de corte ($V_{pp} < 0.2\text{V}$) são categorizados como ausentes/inválidos, sem falsos positivos.

---

## 4. Equivalência e Paridade: Ao Vivo vs Replay

Em conformidade com o critério de aceite de **G28**:
> *Captura e replay da mesma amostra produzem resultados equivalentes.*

1. **Ao Vivo (Simulador / Hardware):** Os algoritmos de `AutomotiveAnalyzer` processam diretamente o lote `latest_batch_` mantido sob proteção de mutex (`data_mutex_`).
2. **Replay (Capturas AMR / LSREC):** No avanço de blocos do `CaptureReader` ou no carregamento de formas de onda `.amr`, o mesmo lote de grandezas é alimentado, garantindo diagnósticos matematicamente idênticos.
3. **Escala Visual:** A alteração de $V/\text{div}$, posição vertical ou base de tempo da interface não recalcula nem distorce os parâmetros físicos extraídos.

---

## 5. Integração com a Apresentação (`OscilloscopeController`)

O controlador expõe métodos `Q_INVOKABLE` que retornam estruturas estruturadas `QVariantMap` para a interface gráfica e atualizam reativamente a propriedade `diagnosticText`:

```cpp
Q_INVOKABLE QVariantMap runIgnitionAnalysis(int channel = 0, int polarity = 0);
Q_INVOKABLE QVariantMap runCrankshaftAnalysis(int channel = 0);
Q_INVOKABLE QVariantMap runCkpCmpCorrelation(int ckp_channel = 0, int cmp_channel = 1);
Q_INVOKABLE QVariantMap runInjectorAnalysis(int channel = 0, int current_channel = -1);
```

Quando um procedimento com diagnóstico automatizado é selecionado via `applyProcedure()`, a análise pertinente é disparada automaticamente na chegada de novos dados ou no avanço do replay, atualizando a leitura do diagnóstico veicular em tempo real.

---

## 6. Cobertura de Testes Automatizados

A suíte `test_automotive_analyzer` valida:
- Sintético de ignição secundária com polaridades positiva e negativa (DIS).
- Forma de onda real `.amr` de ignição secundária (`AM_IGNITION_S_SDPL.amr`).
- Sintético de CKP 60-2 indutivo e 36-1 Hall com aferição exata de RPM.
- Correlação de fase angular CKP x CMP em graus e contagem de dentes.
- Sintético e sinal real de eletroinjetor (`AM_ACTUATORS_IP_IVC.amr`).
- Rejeição e relatório explícito de falhas por clipping, dados insuficientes e roda regular sem falha.
- Integração ponta a ponta com `OscilloscopeController`.


## Análise automática por janela

O controlador Qt executa o diagnóstico automático ao receber a janela uniforme do daemon, ao publicar um bloco local e ao navegar entre vizinhos de uma lacuna no replay. O identificador do procedimento define o analisador e o canal. O procedimento combinado de ignição primária e secundária usa CH2 para a análise secundária. Procedimentos DIS podem fixar a polaridade. A seleção de um procedimento com preset só ativa seu diagnóstico após a aplicação do preset retornar sucesso.

Cada chamada analisa o bloco atual. A integração ainda precisa de validação com sinais automotivos reais, correlação entre primário e secundário e confirmação transacional dos presets no daemon.
