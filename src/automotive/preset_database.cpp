#include "hantek/automotive/preset_database.hpp"
#include <algorithm>

namespace hantek::automotive {

namespace {

const std::vector<AutomotivePreset> PRESET_CATALOG = {
    // 1. Ignição (Ignition)
    {
        .id = "IGN_PRI_CURRENT",
        .name = "Ignicao Primaria (Corrente)",
        .category = DiagnosticCategory::Ignition,
        .description = "Verificacao do tempo de Dwell e rampa de carga da bobina de ignicao",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PC.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_2V5,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_200kSa,
        .recommended_trigger = {.channel = 0, .slope = core::TriggerSlope::Rising, .level_volts = 1.0f}
    },
    {
        .id = "IGN_PRI_VOLT_CURR",
        .name = "Ignicao Primaria (Tensao e Corrente)",
        .category = DiagnosticCategory::Ignition,
        .description = "Tensao de primario com pico indutivo e corrente simultaneos",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PVC.amr",
        .recommended_channels = 2,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 20.0f, // Atenuador 20:1 obrigatorio para suportar picos de 400V
        .recommended_rate = core::SampleRateCode::Rate_400kSa,
        .recommended_trigger = {.channel = 0, .slope = core::TriggerSlope::Falling, .level_volts = 5.0f}
    },
    {
        .id = "IGN_PRI_PATTERN",
        .name = "Ignicao Primaria Padrao",
        .category = DiagnosticCategory::Ignition,
        .description = "Forma de onda tipica de primario de ignicao",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_P_P.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 20.0f,
        .recommended_rate = core::SampleRateCode::Rate_200kSa
    },
    {
        .id = "IGN_SECONDARY_PL",
        .name = "Ignicao Secundaria (Cabo de Vela)",
        .category = DiagnosticCategory::Ignition,
        .description = "Analise de tensao de queima, pico kV de disparo e tempo de centelha (AMCalSecondaryIgnitionPlugLead)",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDPL.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 10000.0f,
        .recommended_rate = core::SampleRateCode::Rate_200kSa
    },
    // 2. Atuadores (Actuators)
    {
        .id = "ACT_INJECTOR_VOLT",
        .name = "Injetor Gasolina/Etanol (Tensao e Corrente)",
        .category = DiagnosticCategory::Actuators,
        .description = "Tempo de injecao (pulso negativo) e pico de corte indutivo (~60V-80V)",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_IP_IVC.amr",
        .recommended_channels = 2,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 20.0f, // Atenuador 20:1 obrigatorio
        .recommended_rate = core::SampleRateCode::Rate_200kSa,
        .recommended_trigger = {.channel = 0, .slope = core::TriggerSlope::Falling, .level_volts = 6.0f}
    },
    {
        .id = "ACT_INJECTOR_COMMON_RAIL",
        .name = "Injetor Diesel Common Rail",
        .category = DiagnosticCategory::Actuators,
        .description = "Injecao piloto, principal e pos-injecao piezelétrica / solenoide",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ID_CRD.amr",
        .recommended_channels = 4,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 20.0f,
        .recommended_rate = core::SampleRateCode::Rate_400kSa
    },
    {
        .id = "ACT_CARBON_CANISTER",
        .name = "Valvula do Canister (Purga)",
        .category = DiagnosticCategory::Actuators,
        .description = "Sinal PWM de controle da eletrovalvula de purga do cânister",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_80kSa
    },
    // 3. Sensores (Sensors)
    {
        .id = "SEN_CRANK_INDUCTIVE",
        .name = "Sensor de Rotacao (CKP Indutivo)",
        .category = DiagnosticCategory::Sensors,
        .description = "Senoide alternada com falha de dentes da roda fonica (ex: 60-2)",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_C_I.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_200kSa,
        .recommended_trigger = {.channel = 0, .slope = core::TriggerSlope::Rising, .level_volts = 0.5f}
    },
    {
        .id = "SEN_CRANK_HALL",
        .name = "Sensor de Rotacao (CKP Hall)",
        .category = DiagnosticCategory::Sensors,
        .description = "Onda quadrada 0-5V digital com falha de dentes",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_C_HE.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_200kSa
    },
    {
        .id = "SEN_LAMBDA_ZIRCONIA",
        .name = "Sonda Lambda (Zirconio)",
        .category = DiagnosticCategory::Sensors,
        .description = "Oscilacao lenta entre 0.1V (pobre) e 0.9V (rica)",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_L_Z.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_2V5,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_20kSa
    },
    {
        .id = "SEN_THROTTLE_POSITION",
        .name = "Sensor de Posicao da Borboleta (TPS)",
        .category = DiagnosticCategory::Sensors,
        .description = "Pista potenciometrica de aceleracao sem ruidos de contato",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_TP_TP.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_2V5,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_40kSa
    },
    {
        .id = "SEN_KNOCK",
        .name = "Sensor de Detonacao (Knock Sensor)",
        .category = DiagnosticCategory::Sensors,
        .description = "Sinal piezeletrico de deteccao de batida de pino",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_KNOCK.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_2V5,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_200kSa
    },
    // 4. Redes Automotivas (Communication Bus)
    {
        .id = "BUS_CAN_HIGH_LOW",
        .name = "Rede CAN Bus (CAN-High + CAN-Low)",
        .category = DiagnosticCategory::CommunicationBus,
        .description = "Par trancado CAN: Recessivo 2.5V, Dominante CAN-H 3.5V e CAN-L 1.5V",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_CAN_LHLC.amr",
        .recommended_channels = 2,
        .recommended_range = core::VoltageRange::Range_2V5,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_2_4MSa,
        .recommended_trigger = {.channel = 0, .slope = core::TriggerSlope::Rising, .level_volts = 2.8f}
    },
    {
        .id = "BUS_CAN_DIFFERENTIAL",
        .name = "Rede CAN Bus (Tensao Diferencial)",
        .category = DiagnosticCategory::CommunicationBus,
        .description = "Tensao diferencial CAN (CAN_H - CAN_L)",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_CAN_DV.amr",
        .recommended_channels = 1,
        .recommended_range = core::VoltageRange::Range_2V5,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_2_4MSa
    },
    // 5. Carga e Partida (Charging & Starting)
    {
        .id = "CS_CRANKING_CURR_VOLT",
        .name = "Partida (Corrente e Queda de Tensao)",
        .category = DiagnosticCategory::ChargingStarting,
        .description = "Corrente de partida e queda de tensao da bateria durante a partida",
        .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_CS_CC_CV.amr",
        .recommended_channels = 2,
        .recommended_range = core::VoltageRange::Range_20V,
        .recommended_attenuation = 1.0f,
        .recommended_rate = core::SampleRateCode::Rate_40kSa
    }
};

} // namespace

const std::vector<AutomotivePreset>& PresetDatabase::get_all_presets() {
    return PRESET_CATALOG;
}

std::vector<AutomotivePreset> PresetDatabase::get_by_category(DiagnosticCategory cat) {
    std::vector<AutomotivePreset> result;
    for (const auto& p : PRESET_CATALOG) {
        if (p.category == cat) {
            result.push_back(p);
        }
    }
    return result;
}

std::optional<AutomotivePreset> PresetDatabase::find_by_id(std::string_view id) {
    auto it = std::find_if(PRESET_CATALOG.begin(), PRESET_CATALOG.end(), [&](const AutomotivePreset& p) {
        return p.id == id;
    });
    if (it != PRESET_CATALOG.end()) {
        return *it;
    }
    return std::nullopt;
}

} // namespace hantek::automotive
