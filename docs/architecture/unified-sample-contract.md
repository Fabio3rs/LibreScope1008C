# Contrato Unificado de Amostras, Unidades, Tempo e Validade (G09)
## LibreScope1008C — Arquitetura de Dados em C++23

Este documento define formalmente o contrato comum de dados que governa todas as camadas do LibreScope1008C: ingestão USB física, backend simulado, importadores e exportadores de arquivos legados (AMR, RFC, CSV), gravador e leitor de sessões de alta integridade (LSREC v1/v2), canais de referência e canais matemáticos (FFT, operações algébricas).

---

## 1. Princípios Fundamentais

1. **Separação Estrita entre Dado Físico e Apresentação Visual:**
   - O dado analógico medido em cada canal representa uma grandeza física real no ponto de medição (ex: Tensão em Volts, Corrente em Amperes, Temperatura em °C).
   - Ajustes de zoom na grade (segundos/divisão, volts/divisão), translação horizontal (pan) e deslocamento vertical na interface gráfica são propriedades estritamente de renderização e **nunca** alteram os vetores de amostras, as estatísticas automáticas, os cálculos de FFT ou os diagnósticos automotivos.
2. **Preservação de Dados Brutos e Rastreabilidade:**
   - O lote de amostras (`SampleBatch`) preserva tanto as palavras cruas do conversor A/D de 12 bits (`RawSample`, 0..4095) quanto as amostras convertidas em grandezas físicas (`VoltageSample`, float).
   - A conversão é regida pela estrutura `ChannelTransform`, que documenta ponto zero (`cal_zero`), ganho da calibração EEPROM (`cal_gain`), resolução nominal de hardware (`v_per_lsb`) e atenuação da ponta de prova ou transdutor (`probe_attenuation`).
3. **Qualidade Temporal e Invalidação de Medidas:**
   - Todo lote de dados carrega sua proveniência temporal (`TimeQuality`).
   - Quando a taxa de amostragem é desconhecida (`TimeQuality::Unknown`), ausente ou não finita, qualquer cálculo que dependa de base de tempo exata (como estimativa de frequência, período, duty cycle e tempo de subida) é invalidado (`freq_valid = false`, `estimated_freq_hz = 0.0f`).
4. **Tratamento Honesto de Descontinuidades (Gaps):**
   - Perdas de pacotes USB, sobrecargas de fila do gravador ou interrupções temporais são sinalizadas explicitamente por meio de `has_discontinuity = true` e `gap_duration_ns`.
   - **Proibição de Amostras Inventadas:** É estritamente proibido preencher lacunas de amostragem com zeros falsos ou interpolações lineares artificiais em nível de aquisição e gravação.

---

## 2. Estrutura do Lote de Amostras (`core::SampleBatch`)

A definição em `include/hantek/core/samples.hpp` unifica os seguintes campos:

```cpp
struct SampleBatch {
    // 1. Identidade e Proveniência
    uint64_t sequence_id{0};                      // Número sequencial contínuo e monotônico do bloco
    std::string session_id{""};                   // Identificador único da sessão de aquisição
    SignalSource source{SignalSource::UsbHardware};// Origem do sinal (USB, Simulado, Replay, etc.)
    uint32_t configuration_segment_id{0};         // ID do segmento homogêneo de configuração

    // 2. Temporização e Rastreabilidade
    double timestamp_seconds{0.0};                // Timestamp relativo do início do lote em segundos
    double sample_rate_hz{0.0};                   // Taxa de amostragem efetiva de cada canal
    TimeQuality time_quality{TimeQuality::HardwareClock}; // Qualidade do relógio (Hardware, Monotônico, etc.)
    uint64_t utc_anchor_ns{0};                    // Âncora absoluta UTC (nanossegundos desde Unix Epoch)
    std::optional<uint64_t> host_timestamp_ns{};  // Timestamp monotônico do host (steady_clock) ao processar
    std::optional<uint64_t> host_arrival_ns{};    // Instante de recepção do pacote USB pelo host

    // 3. Trigger e Desvio Intercanal (Skew)
    std::optional<size_t> trigger_sample_index{}; // Índice da amostra em que o evento de trigger ocorreu
    std::array<double, 8> channel_skew_ns{};      // Atraso temporal entre canais devido ao mux do ADC

    // 4. Lacunas e Descontinuidades
    bool has_discontinuity{false};                // Sinaliza ocorrência de gap ou perda antes deste lote
    uint64_t gap_duration_ns{0};                  // Duração estimada do intervalo ausente em nanossegundos

    // 5. Dados Físicos, Dados Brutos e Transformações
    std::array<std::vector<VoltageSample>, 8> channels; // Amostras convertidas em grandezas físicas
    std::array<std::vector<RawSample>, 8> raw_channels; // Códigos brutos do ADC de 12 bits (0..4095)
    std::array<ChannelTransform, 8> transforms;         // Regra de transformação para cada canal

    // 6. Varredura Parcial
    std::vector<RawSample> trailing_adc_words;    // Amostras parciais no final da varredura
    uint8_t physical_scan_width{0};               // Largura da varredura física multiplexada
};
```

---

## 3. Origem do Sinal (`SignalSource`)

| Enum | Descrição |
|---|---|
| `UsbHardware` | Amostragem física obtida do osciloscópio USB Hantek 1008C em tempo real. |
| `Simulated` | Gerador sintetizado interno para testes sem hardware e demonstração. |
| `RecordingReplay` | Reprodução de dados pré-gravados (LSREC v1/v2, AMR, CSV). |
| `ReferenceTrace` | Traço estático congelado ou importado como curva de referência (RFC). |
| `MathChannel` | Sinal resultante de processamento matemático (A+B, A-B, FFT, etc.). |

---

## 4. Qualidade Temporal e Relógios (`TimeQuality`)

No Hantek 1008C, a amostragem analógica é governada pelo timer de hardware do microcontrolador STM32. No entanto, os pacotes trafegam pelo barramento USB através de transferências Bulk, sujeitas a bufferização pelo driver e pelo sistema operacional:

- **`HardwareClock`:** Taxa nominal exata calculada a partir do código de divisor USB (`0xA3`) e quantidade de canais físicos ativados (`protocol::triggered_channel_rate_hz` ou `protocol::continuous_channel_rate_hz`).
- **`HostMonotonic`:** Intervalo medido pelo relógio `std::chrono::steady_clock` do host. Útil para auditoria de jitter e latência de entrega.
- **`InterpolatedOrInferred`:** Taxa deduzida a partir de contadores ou timestamps externos de arquivos sem cabeçalho explícito.
- **`Unknown`:** Quando a taxa de amostragem não é conhecida ou não pôde ser determinada. Nesse estado, medições de tempo e frequência são estritamente desabilitadas na UI e nas estatísticas.

---

## 5. Transformação Rastreável de Canal (`ChannelTransform`)

A conversão física de uma amostra bruta do ADC $D_{\text{raw}} \in [0, 4095]$ em sua grandeza física $V_{\text{phys}}$ segue:

$$V_{\text{phys}} = (D_{\text{raw}} - \text{cal\_zero}) \times (\text{v\_per\_lsb} \times \text{cal\_gain}) \times \text{probe\_attenuation} + \text{cal\_offset}$$

E a operação inversa exata:

$$D_{\text{raw}} = \text{clamp}\left(\text{cal\_zero} + \frac{V_{\text{phys}} - \text{cal\_offset}}{\text{v\_per\_lsb} \times \text{cal\_gain} \times \text{probe\_attenuation}}, 0, 4095\right)$$

### Unidades Físicas Suportadas (`PhysicalUnit`)
- **`Volts` (V)** e **`Millivolts` (mV)**: Sinais normais de osciloscópio com pontas 1X ou 10X.
- **`Amperes` (A)** e **`Milliamperes` (mA)**: Medição de corrente com garras amperimétricas Hantek CC-65 (10 mV/A ou 1 mV/A) ou CC-650.
- **`Celsius` (°C)**: Telemetria de temperatura do microcontrolador ARM (`0xE4`/`0xE6`).
- **`Hertz` (Hz)** e **`Seconds` (s)**: Espectros FFT e domínios temporais.
- **`RawCounts` (counts)**: Inspeção direta do conversor A/D (depuração e calibração).
