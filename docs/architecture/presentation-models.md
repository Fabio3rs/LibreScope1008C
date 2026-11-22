# Modelos da Camada de Apresentação (Presentation Layer)

Este documento descreve a ponte entre a lógica de instrumentação em C++23 e o ecossistema declarativo do Qt Quick/QML, centrada nos controladores `OscilloscopeController` e `GeneratorController`.

---

## 1. Princípio de Separação de Responsabilidades

Para garantir máxima performance e evitar que o runtime JavaScript/V4 do QML execute operações numéricas pesadas:
- O **QML** atua puramente como orquestrador visual de layout, bindings de propriedades de alto nível, controle de fluxos de diálogos e reações a eventos do usuário (clique, arrasto, roda de zoom).
- O **C++23** armazena os buffers de aquisição, realiza o cálculo de medições escalares ($V_{\text{pp}}$, $V_{\text{max}}$, $V_{\text{min}}$, $V_{\text{mean}}$, $V_{\text{rms}}$, Frequência), executa a análise de ignição secundária e gera cópias thread-safe para o renderizador gráfico.

---

## 2. `OscilloscopeController`

Localizado em `include/hantek/presentation/oscilloscope_controller.hpp` e implementado em `src/presentation/oscilloscope_controller.cpp`.

### Propriedades Expostas ao QML (`Q_PROPERTY`):
- `running` (`bool`): Indica se o pipeline de aquisição está ativo.
- `mode` (`int`): Modo de operação (0 = Sintético, 1 = Replay AMR, 2 = Hardware USB Real).
- `timebaseIndex` (`int`): Índice da taxa de amostragem selecionada (500 ns/div a 500 µs/div).
- `timebaseText` (`QString`): Texto legível da taxa de amostragem atual (ex.: `"200 kSa/s"`).
- `triggerChannel` (`int`): Canal de disparo selecionado (0 a 7).
- `triggerLevel` (`double`): Tensão de disparo em Volts.
- `triggerSlope` (`int`): Borda de subida (0) ou descida (1).
- `diagnosticText` (`QString`): Linha de diagnóstico automotivo em tempo real (`FIRE`, `BURN VOLT`, `BURN TIME`).
- `currentPresetName` (`QString`): Nome do preset automotivo ativo.
- `currentAmrFile` (`QString`): Nome do arquivo de captura carregado.

### Métodos de Alta Performance (`Q_INVOKABLE`):
- `void start()`, `void stop()`, `void single()`: Controle de fluxo do instrumento.
- `bool loadAmrFile(const QString& filePath)`: Parser do formato AMR proprietário Hantek com reprodução em loop.
- `bool applyPreset(const QString& presetId)`: Aplicação dos presets originais do banco de dados automotivo.
- `bool exportCsv(const QString& filePath)`: Exportação tabular de amostras capturadas.
- `QString getMeasurement(int channel, const QString& param)`: Leitura instantânea de telemetria pré-calculada em C++.
- `std::vector<float> get_channel_data_copy(size_t ch)`: Extração thread-safe com bloqueio por `std::mutex` consumida exclusivamente pelo `WaveformSceneGraphItem`.

---

## 3. `GeneratorController`

Localizado em `include/hantek/presentation/generator_controller.hpp` e implementado em `src/presentation/generator_controller.cpp`.

### Recursos Implementados:
- **8 Trilhas Lógicas Independentes:** Geradas no domínio angular normalizado de $0^\circ$ a $720^\circ$ (ciclo de quatro tempos do motor).
- **Padrão de Roda Fônica CKP 60-2:** Simulação exata de sensor indutivo/hall de virabrequim com 58 dentes ativos e gap de 2 dentes para referência de PMS (Ponto Morto Superior).
- **Sincronismo com Comando CMP:** Pulso largo de comando de válvulas na trilha D2 correlacionado com a rotação do virabrequim na trilha D1.
- **Cursores Temporais $T_1$ e $T_2$:** Ajustáveis interativamente via mouse ou propriedades QML, com banner de leitura automática:
  $$\Delta T = |T_2 - T_1|, \quad \text{Ângulo do Ciclo} = \frac{\Delta T}{T_{\text{ciclo}}} \times 720^\circ$$
- **Ajuste Fino:** Frequência de 10 Hz a 100 kHz e Duty Cycle de 1% a 99%.
