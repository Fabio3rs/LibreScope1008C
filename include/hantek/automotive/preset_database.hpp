#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include "hantek/core/types.hpp"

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

struct AutomotivePreset {
    std::string id;
    std::string name;
    DiagnosticCategory category;
    std::string description;
    std::string reference_wfm_path;
    uint8_t recommended_channels{1};
    core::VoltageRange recommended_range{core::VoltageRange::Range_20V};
    float recommended_attenuation{1.0f}; // 20.0f para atenuador 20:1 obrigatório em bicos e primário
    core::SampleRateCode recommended_rate{core::SampleRateCode::Rate_200kSa};
    core::TriggerConfig recommended_trigger{};
};

class PresetDatabase {
public:
    static const std::vector<AutomotivePreset>& get_all_presets();
    static std::vector<AutomotivePreset> get_by_category(DiagnosticCategory cat);
    static std::optional<AutomotivePreset> find_by_id(std::string_view id);
};

} // namespace hantek::automotive
