#pragma once

#include <cstdint>
#include <span>
#include <vector>
#include <string>
#include <optional>
#include "hantek/core/types.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

namespace hantek::automotive {

/// Polaridade da centelha de ignição
enum class IgnitionPolarity : uint8_t {
    Auto     = 0, ///< Detecção automática baseada na maior excursão
    Positive = 1, ///< Centelha de polaridade positiva (DIS canal positivo)
    Negative = 2  ///< Centelha de polaridade negativa (DIS canal invertido)
};

/// Diagnóstico de Ignição Primária e Secundária (G28)
struct IgnitionDiagnostic {
    bool valid{false};
    IgnitionPolarity polarity{IgnitionPolarity::Auto};
    double fire_peak_voltage{0.0};  ///< Tensão de disparo (pico kV na secundária, pico V no primário)
    double burn_voltage{0.0};       ///< Tensão média da linha de queima
    double burn_time_ms{0.0};       ///< Duração de queima do arco elétrico em ms (típico: 1.0 a 2.2 ms)
    double dwell_time_ms{0.0};      ///< Tempo de carga / dwell da bobina em ms
    int coil_oscillations{0};       ///< Quantidade de oscilações residuais amortecidas após a queima
    double estimated_rpm{0.0};      ///< Rotação calculada pelo intervalo entre disparos
    std::string quality_assessment; ///< Avaliação qualitativa do disparo
    std::string unit{"kV"};         ///< "kV" para secundária, "V" para primário

    [[nodiscard]] std::string format_report(int channel_idx = 0) const;
};

/// Diagnóstico de Sensor de Rotação CKP (G28)
struct CrankshaftDiagnostic {
    bool valid{false};
    std::string detected_pattern{"60-2"}; ///< Padrão da roda fônica (ex: "60-2", "36-1", "Padrão Regular")
    bool missing_tooth_detected{false};   ///< Presença da falha de dentes de sincronismo
    size_t missing_tooth_index{0};        ///< Índice da amostra da falha
    double engine_rpm{0.0};               ///< Rotação calculada em RPM
    double vpp_volts{0.0};                ///< Amplitude pico a pico do sinal
    std::string sensor_type{"Indutivo"};  ///< "Indutivo" (senoide CA) ou "Hall" (digital 0-5V)
    std::string quality_assessment;

    [[nodiscard]] std::string format_report(int channel_idx = 0) const;
};

/// Diagnóstico de Correlação CKP x CMP (Fase e Sincronismo) (G28)
struct CkpCmpCorrelation {
    bool valid{false};
    int ckp_channel{0};
    int cmp_channel{1};
    double phase_offset_deg{0.0};   ///< Posição angular da borda de fase em graus de virabrequim (0..720°)
    int tooth_offset{0};            ///< Posição em número de dentes após a falha
    double engine_rpm{0.0};
    bool in_tolerance{true};        ///< Se o sincronismo mecânico está dentro da tolerância esperada
    std::string diagnostic_summary;

    [[nodiscard]] std::string format_report() const;
};

/// Diagnóstico de Eletroinjetor de Combustível (G28)
struct InjectorDiagnostic {
    bool valid{false};
    double injection_time_ms{0.0};  ///< Tempo de injeção efetivo Ti (largura de pulso negativo)
    double flyback_voltage_v{0.0};  ///< Pico indutivo de corte (típico: 60V a 80V)
    double supply_voltage_v{0.0};   ///< Tensão de repouso / bateria
    double peak_current_a{0.0};     ///< Corrente de pico (se canal de corrente fornecido)
    double duty_cycle_percent{0.0}; ///< Razão cíclica de injeção
    std::string quality_assessment;

    [[nodiscard]] std::string format_report(int channel_idx = 0) const;
};

class AutomotiveAnalyzer {
public:
    /**
     * @brief Análise unificada de Ignição (Secundária ou Primária)
     */
    [[nodiscard]] static IgnitionDiagnostic analyze_ignition(
        std::span<const float> samples,
        double sample_rate_hz,
        core::PhysicalUnit unit = core::PhysicalUnit::Kilovolts,
        IgnitionPolarity polarity = IgnitionPolarity::Auto);

    /**
     * @brief Análise de Sensor de Rotação (CKP) com reconhecimento de roda fônica
     */
    [[nodiscard]] static CrankshaftDiagnostic analyze_crankshaft(
        std::span<const float> samples,
        double sample_rate_hz);

    /**
     * @brief Análise de Correlação CKP (virabrequim) x CMP (comando de válvulas)
     */
    [[nodiscard]] static CkpCmpCorrelation correlate_ckp_cmp(
        std::span<const float> ckp_samples,
        std::span<const float> cmp_samples,
        double sample_rate_hz,
        int ckp_channel = 0,
        int cmp_channel = 1);

    /**
     * @brief Análise de Eletroinjetor de Combustível (Tensão e opcionalmente Corrente)
     */
    [[nodiscard]] static InjectorDiagnostic analyze_injector(
        std::span<const float> voltage_samples,
        double sample_rate_hz,
        std::span<const float> current_samples = {});
};

} // namespace hantek::automotive
