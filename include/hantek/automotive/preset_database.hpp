#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <cstdint>
#include <limits>
#include "hantek/core/types.hpp"
#include "hantek/calibration/probe_profile.hpp"

namespace hantek::automotive {

enum class DiagnosticCategory {
    Ignition,         // Ignição primária, secundária, DIS, COP
    Actuators,        // Injetores, atuador de marcha-lenta, válvula do canister, EGR
    Sensors,          // Rotação (indutivo/Hall), fase, TPS, MAP, MAF, Lambda, ABS
    CommunicationBus, // Barramento CAN (High/Low), LIN
    ChargingStarting  // Alternador (ripple/diodos), motor de partida (corrente)
};

[[nodiscard]] constexpr std::string_view to_string(DiagnosticCategory cat) noexcept {
    switch (cat) {
        case DiagnosticCategory::Ignition: return "Ignicao (Primaria / Secundaria / DIS / COP)";
        case DiagnosticCategory::Actuators: return "Atuadores (Injetores, Solenoides, Marcha-lenta)";
        case DiagnosticCategory::Sensors: return "Sensores (Rotacao, Fase, TPS, MAP, MAF, Lambda)";
        case DiagnosticCategory::CommunicationBus: return "Redes Automotivas (CAN Bus, LIN)";
        case DiagnosticCategory::ChargingStarting: return "Carga e Partida (Alternador, Motor de Partida)";
    }
    return "Outros";
}

struct ChannelPresetConfig {
    bool enabled{true};
    core::VoltageRange range{core::VoltageRange::Range_20V};
    double volt_div{1.0};
    double offset_volts{0.0};
    calibration::ProbeType probe_type{calibration::ProbeType::Voltage1X};
    bool inverted{false};
    std::string channel_label{"Sinal"};
};

struct AutomotivePreset {
    std::string id;
    std::string name;
    DiagnosticCategory category{DiagnosticCategory::Ignition};
    std::string description;
    std::string help_procedure;
    std::string reference_wfm_path;

    // Configurações globais de aquisição (G26)
    core::SampleRateCode sample_rate{core::SampleRateCode::Rate_200kSa};
    core::AcquisitionMode acquisition_mode{core::AcquisitionMode::Triggered};
    core::TriggerConfig trigger{};

    // Configurações por canal (até 8 canais)
    std::vector<ChannelPresetConfig> channel_configs;

    // Medidas recomendadas a serem monitoradas na UI (G20 + G26)
    std::vector<std::string> recommended_measurements;

    // Sinaliza se ativa módulo especializado (ex: Ignição Secundária)
    bool requires_ignition_analysis{false};

    // Campos mantidos para retrocompatibilidade
    uint8_t recommended_channels{1};
    core::VoltageRange recommended_range{core::VoltageRange::Range_20V};
    float recommended_attenuation{1.0F};
    core::SampleRateCode recommended_rate{core::SampleRateCode::Rate_200kSa};
    core::TriggerConfig recommended_trigger{};

    [[nodiscard]] uint8_t channel_mask() const noexcept {
        uint8_t mask = 0;
        constexpr int CHANNEL_MASK_BITS = std::numeric_limits<decltype(mask)>::digits;
        for (size_t i = 0; i < channel_configs.size() && i < CHANNEL_MASK_BITS; ++i) {
            if (channel_configs[i].enabled) {
                mask |= static_cast<uint8_t>(1 << i);
            }
        }
        return (mask != 0) ? mask : 1;
    }
};

class PresetDatabase {
public:
    static const std::vector<AutomotivePreset>& get_all_presets();
    static std::vector<AutomotivePreset> get_by_category(DiagnosticCategory cat);
    static std::optional<AutomotivePreset> find_by_id(std::string_view id);

    /**
     * @brief Resolve o caminho absoluto de um arquivo de referência wfm (AMR ou RFC)
     * Busca no ambiente LIBRESCOPE_RESOURCE_DIR, diretórios relativos e fixtures.
     */
    static std::optional<std::string> resolve_reference_path(const std::string& relative_path);
};

} // namespace hantek::automotive
