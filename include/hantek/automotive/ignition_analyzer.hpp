#pragma once

#include <cstdint>
#include <span>
#include <optional>
#include <string>

namespace hantek::automotive {

/// Resultado dos parâmetros medidos de uma centelha de ignição secundária
struct SecondaryIgnitionResult {
    bool valid{false};              ///< Indica se uma centelha válida foi identificada
    double fire_peak_voltage{0.0};  ///< Tensão de disparo (pico de ionização) em Volts/kV
    double burn_voltage{0.0};       ///< Tensão média da linha de queima do arco elétrico em Volts
    double burn_time_seconds{0.0};  ///< Duração da queima da centelha em segundos (típico: 1.0 a 2.5 ms)
    double spark_duration_seconds{0.0}; ///< Duração de subida do arco em segundos
    int16_t peak_adc_counts{0};     ///< Delta de amplitude bruta do ADC
    int16_t burn_adc_counts{0};     ///< Nível médio bruto do ADC na linha de queima

    /// Formata os resultados de diagnóstico automotivo no padrão original do Scope.exe
    [[nodiscard]] std::string format_diagnosis(int channel_number) const;
};

/**
 * @brief Analisador de formas de onda de ignição secundária automotiva
 * 
 * Reconstrução em C++23 do algoritmo proprietário extraído de:
 * - MeasDll.dll: RVA 0x10001D00 (AMCalSecondaryIgnitionPlugLead)
 * - Scope.exe:   RVA 0x00401360 (CAutomotive::FormatDiagnosis)
 */
class IgnitionAnalyzer {
public:
    /**
     * @brief Analisa buffer de amostras e calcula métricas da centelha de ignição
     * 
     * @param samples Amostras brutas de 12/16 bits (com sinal ou centralizadas)
     * @param dt Intervalo de amostragem em segundos (1.0 / sample_rate)
     * @param volt_div Sensibilidade vertical configurada (Volts por divisão, ex: 1000.0 V/div p/ ponta 10000:1)
     * @return SecondaryIgnitionResult Contendo pico kV, tempo e tensão de queima
     */
    [[nodiscard]] static SecondaryIgnitionResult analyze_secondary(
        std::span<const int16_t> samples,
        double dt,
        double volt_div = 1.0
    );

    /**
     * @brief Analisa buffer de tensões em ponto flutuante (Volts calibrados)
     * 
     * Converte as tensões para contagens equivalentes de ADC via relação de escala exata:
     * adc_counts = (voltage * 4095.0) / (volt_div * 8.0)
     */
    [[nodiscard]] static SecondaryIgnitionResult analyze_secondary(
        std::span<const float> voltage_samples,
        double dt,
        double volt_div = 1.0
    );
};

} // namespace hantek::automotive
