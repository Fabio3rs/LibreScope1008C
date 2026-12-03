#pragma once

#include <cstdint>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <expected>
#include <algorithm>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/protocol/calibration.hpp"
#include "vendor/json11/json11.hpp"

namespace hantek::calibration {

/// Origem e rastreabilidade da calibração (G13)
enum class CalibrationSource : uint8_t {
    Nominal       = 0, // Conversão nominal (sem coeficientes finos, zero 2048)
    FactoryEeprom = 1, // Calibração de fábrica gravada na EEPROM do hardware
    UserCustom    = 2  // Calibração e tara ajustadas pelo usuário
};

[[nodiscard]] constexpr std::string_view to_string(CalibrationSource source) noexcept {
    switch (source) {
        case CalibrationSource::Nominal:       return "Nominal";
        case CalibrationSource::FactoryEeprom: return "FactoryEeprom";
        case CalibrationSource::UserCustom:    return "UserCustom";
    }
    return "Unknown";
}

[[nodiscard]] inline std::optional<CalibrationSource> calibration_source_from_string(std::string_view str) noexcept {
    if (str == "Nominal") {
        return CalibrationSource::Nominal;
    }
    if (str == "FactoryEeprom") {
        return CalibrationSource::FactoryEeprom;
    }
    if (str == "UserCustom") {
        return CalibrationSource::UserCustom;
    }
    return std::nullopt;
}

/// Tipos de ponta de prova e transdutores confirmados (G13)
enum class ProbeType : uint8_t {
    Voltage1X               = 0,  // Ponta direta 1:1
    Voltage10X              = 1,  // Ponta atenuadora 10:1
    Voltage20X              = 2,  // Atenuador automotivo 20:1 (Hantek HT-201)
    Voltage100X             = 3,  // Ponta atenuadora 100:1
    Voltage1000X            = 4,  // Ponta de alta tensão 1000:1
    CurrentClamp_CC65_10mA  = 5,  // Hantek CC-65 (1 mV / 10 mA = 100 mV/A -> 10 A/V, até 20 A)
    CurrentClamp_CC65_100mA = 6,  // Hantek CC-65 (1 mV / 100 mA = 10 mV/A -> 100 A/V, até 65 A)
    CurrentClamp_CC650_100mA= 7,  // Hantek CC-650 (1 mV / 100 mA = 10 mV/A -> 100 A/V, até 100 A)
    CurrentClamp_CC650_1A   = 8,  // Hantek CC-650 (1 mV / 1 A = 1 mV/A -> 1000 A/V, até 650 A)
    SecondaryIgnition_HT25  = 9,  // Sonda de ignição secundária capacitiva HT-25 (10.000:1 -> kV)
    Custom                  = 10  // Transdutor customizado pelo usuário
};

[[nodiscard]] constexpr std::string_view to_string(ProbeType type) noexcept {
    switch (type) {
        case ProbeType::Voltage1X:               return "1X";
        case ProbeType::Voltage10X:              return "10X";
        case ProbeType::Voltage20X:              return "20:1";
        case ProbeType::Voltage100X:             return "100X";
        case ProbeType::Voltage1000X:            return "1000X";
        case ProbeType::CurrentClamp_CC65_10mA:  return "CC-65 (10mA/mV)";
        case ProbeType::CurrentClamp_CC65_100mA: return "CC-65 (100mA/mV)";
        case ProbeType::CurrentClamp_CC650_100mA:return "CC-650 (100mA/mV)";
        case ProbeType::CurrentClamp_CC650_1A:   return "CC-650 (1A/mV)";
        case ProbeType::SecondaryIgnition_HT25:  return "HT-25";
        case ProbeType::Custom:                  return "Custom";
    }
    return "Unknown";
}

[[nodiscard]] inline std::optional<ProbeType> probe_type_from_string(std::string_view str) noexcept {
    if (str == "1X" || str == "1x" || str == "1:1") {
        return ProbeType::Voltage1X;
    }
    if (str == "10X" || str == "10x" || str == "10:1") {
        return ProbeType::Voltage10X;
    }
    if (str == "20X" || str == "20x" || str == "20:1") {
        return ProbeType::Voltage20X;
    }
    if (str == "100X" || str == "100x" || str == "100:1") {
        return ProbeType::Voltage100X;
    }
    if (str == "1000X" || str == "1000x" || str == "1000:1") {
        return ProbeType::Voltage1000X;
    }
    if (str == "CC-65 (10mA/mV)" || str == "cc65-10" || str == "CC65_10mA") {
        return ProbeType::CurrentClamp_CC65_10mA;
    }
    if (str == "CC-65 (100mA/mV)" || str == "cc65-100" || str == "CC65_100mA") {
        return ProbeType::CurrentClamp_CC65_100mA;
    }
    if (str == "CC-650 (100mA/mV)" || str == "cc650-100" ||
        str == "CC650_100mA") {
        return ProbeType::CurrentClamp_CC650_100mA;
    }
    if (str == "CC-650 (1A/mV)" || str == "cc650-1a" || str == "CC650_1A") {
        return ProbeType::CurrentClamp_CC650_1A;
    }
    if (str == "HT-25" || str == "ht25" || str == "SecondaryIgnition") {
        return ProbeType::SecondaryIgnition_HT25;
    }
    if (str == "Custom" || str == "custom") {
        return ProbeType::Custom;
    }
    return std::nullopt;
}

struct ProbeSpec;
[[nodiscard]] ProbeSpec get_standard_probe(ProbeType type);

/// Especificação técnica da ponta ou transdutor
struct ProbeSpec {
    ProbeType type{ProbeType::Voltage1X};
    std::string name{"1X (Direta)"};
    float scale_factor{1.0F}; // Fator multiplicador em relação à tensão no BNC
    core::PhysicalUnit unit{core::PhysicalUnit::Volts};
    float max_physical_range{20.0F}; // Limite superior típico do sensor
    bool is_current_clamp{false};
    bool is_high_voltage{false};

    [[nodiscard]] json11::Json to_json() const {
        return json11::Json::object{
            {"type", std::string(to_string(type))},
            {"name", name},
            {"scale_factor", static_cast<double>(scale_factor)},
            {"unit", std::string(core::to_string(unit))},
            {"max_physical_range", static_cast<double>(max_physical_range)},
            {"is_current_clamp", is_current_clamp},
            {"is_high_voltage", is_high_voltage}
        };
    }

    [[nodiscard]] static std::expected<ProbeSpec, std::string> from_json(const json11::Json& json) {
        if (!json.is_object()) {
            return std::unexpected("ProbeSpec JSON must be an object");
        }
        ProbeSpec spec;
        if (json["type"].is_string()) {
            if (auto ptype = probe_type_from_string(json["type"].string_value())) {
                spec = get_standard_probe(*ptype);
            }
        }
        if (json["name"].is_string()) {
            spec.name = json["name"].string_value();
        }
        if (json["unit"].is_string()) {
            const auto ustr = json["unit"].string_value();
            if (ustr == "A") {
                spec.unit = core::PhysicalUnit::Amperes;
            } else if (ustr == "mA") {
                spec.unit = core::PhysicalUnit::Milliamperes;
            } else if (ustr == "kV") {
                spec.unit = core::PhysicalUnit::Kilovolts;
            } else if (ustr == "mV") {
                spec.unit = core::PhysicalUnit::Millivolts;
            } else if (ustr == "bar") {
                spec.unit = core::PhysicalUnit::Bar;
            } else if (ustr == "psi") {
                spec.unit = core::PhysicalUnit::Psi;
            } else if (ustr == "kPa") {
                spec.unit = core::PhysicalUnit::KPa;
            } else if (ustr == "V") {
                spec.unit = core::PhysicalUnit::Volts;
            }
        }
        if (json["scale_factor"].is_number()) {
            spec.scale_factor =
                static_cast<float>(json["scale_factor"].number_value());
        }
        if (json["max_physical_range"].is_number()) {
            spec.max_physical_range =
                static_cast<float>(json["max_physical_range"].number_value());
        }
        if (json["is_current_clamp"].is_bool()) {
            spec.is_current_clamp = json["is_current_clamp"].bool_value();
        }
        if (json["is_high_voltage"].is_bool()) {
            spec.is_high_voltage = json["is_high_voltage"].bool_value();
        }
        return spec;
    }
};

/// Catálogo de pontas padrão confirmadas
inline const std::vector<ProbeSpec>& standard_probes() {
    static const std::vector<ProbeSpec> catalog = {
        {ProbeType::Voltage1X, "1X (Direta)", 1.0F, core::PhysicalUnit::Volts,
         20.0F, false, false},
        {ProbeType::Voltage10X, "10X", 10.0F, core::PhysicalUnit::Volts, 200.0F,
         false, false},
        {ProbeType::Voltage20X, "20:1 Automotiva (HT-201)", 20.0F,
         core::PhysicalUnit::Volts, 400.0F, false, false},
        {ProbeType::Voltage100X, "100X", 100.0F, core::PhysicalUnit::Volts,
         2000.0F, false, false},
        {ProbeType::Voltage1000X, "1000X", 1000.0F, core::PhysicalUnit::Volts,
         20000.0F, false, true},
        {ProbeType::CurrentClamp_CC65_10mA, "Pinça CC-65 (10 mA/mV)", 10.0F,
         core::PhysicalUnit::Amperes, 20.0F, true, false},
        {ProbeType::CurrentClamp_CC65_100mA, "Pinça CC-65 (100 mA/mV)", 100.0F,
         core::PhysicalUnit::Amperes, 65.0F, true, false},
        {ProbeType::CurrentClamp_CC650_100mA, "Pinça CC-650 (100 mA/mV)",
         100.0F, core::PhysicalUnit::Amperes, 100.0F, true, false},
        {ProbeType::CurrentClamp_CC650_1A, "Pinça CC-650 (1 A/mV)", 1000.0F,
         core::PhysicalUnit::Amperes, 650.0F, true, false},
        {ProbeType::SecondaryIgnition_HT25, "Secundária HT-25 (10.000:1)",
         10000.0F, core::PhysicalUnit::Kilovolts, 50.0F, false, true},
        {ProbeType::Custom, "Personalizada", 1.0F, core::PhysicalUnit::Volts,
         1000.0F, false, false}};
    return catalog;
}

[[nodiscard]] inline ProbeSpec get_standard_probe(ProbeType type) {
    for (const auto& probe : standard_probes()) {
        if (probe.type == type) {
            return probe;
        }
    }
    return standard_probes().front();
}

/// Resultado da conversão inversa de trigger físico para o domínio do hardware (G13)
struct TriggerTransformResult {
    uint16_t adc_code{2048};                           // Código DAC/ADC para comando 0xAB (0..4095)
    core::TriggerSlope effective_slope{core::TriggerSlope::Rising}; // Borda efetiva ajustada pela inversão
    bool clamped{false};                               // Verdadeiro se o valor solicitado extrapolou a faixa ADC
    float effective_physical_level{
        0.0F}; // Nível físico efetivo alcançado após quantização e clamping
};

/// Perfil de Calibração e Rastreabilidade Completo por Canal e Faixa (G13)
struct CalibrationProfile {
    static constexpr float NOMINAL_ZERO_ADC_CODE = 2048.0F;
    static constexpr float MAX_ADC_CODE = static_cast<float>(core::MAX_RAW_ADC_CODE);

    std::string profile_id{"nominal_v1"};              // Identificador persistente e auditável do perfil
    uint32_t version{1};                               // Versão do formato do perfil
    uint8_t channel{0};                                // Índice do canal (0..7)
    core::VoltageRange range{core::VoltageRange::Range_20V}; // Faixa analógica de entrada
    CalibrationSource source{CalibrationSource::Nominal};    // Nominal, FactoryEeprom, UserCustom
    ProbeSpec probe{get_standard_probe(ProbeType::Voltage1X)}; // Ponta ou transdutor conectado
    bool inverted{false};                              // Inversão de polaridade (afeta sinal e borda de trigger)

    // Coeficientes do estágio analógico e conversor ADC
    float zero_offset_adc{NOMINAL_ZERO_ADC_CODE}; // Ponto zero em contagens ADC (0..4095)
    float gain_correction{
        1.0F}; // Ganho de calibração relativo (fator multiplicador)
    float v_per_lsb{0.010F};      // Resolução nominal da faixa em V/LSB
    float user_zero_offset{0.0F}; // Offset de tara do usuário na unidade física
                                  // (ex: zero da pinça)

    /// Gera o ChannelTransform de execução do pipeline comum
    [[nodiscard]] core::ChannelTransform to_transform() const noexcept {
        core::ChannelTransform tf;
        tf.unit = probe.unit;
        tf.probe_attenuation = probe.scale_factor;
        tf.cal_gain = gain_correction;
        tf.cal_zero = zero_offset_adc;
        tf.v_per_lsb = v_per_lsb;
        tf.cal_offset = user_zero_offset;
        tf.inverted = inverted;
        return tf;
    }

    /// Conversão física direta estrita:
    /// 1. Subtrai offset zero ADC: delta = raw - zero_offset_adc
    /// 2. Aplica ganho de calibração e resolução: v_adc = delta * (v_per_lsb * gain_correction)
    /// 3. Aplica atenuação de ponta ou transdutor: y_probe = v_adc * probe.scale_factor
    /// 4. Aplica offset de tara do usuário: y_tared = y_probe + user_zero_offset
    /// 5. Aplica inversão de polaridade: y_final = inverted ? -y_tared : y_tared
    [[nodiscard]] constexpr float raw_to_physical(core::RawSample raw) const noexcept {
        const float delta = static_cast<float>(raw) - zero_offset_adc;
        const float v_adc = delta * (v_per_lsb * gain_correction);
        const float y_probe = v_adc * probe.scale_factor;
        const float y_tared = y_probe + user_zero_offset;
        return inverted ? -y_tared : y_tared;
    }

    /// Conversão física inversa estrita (físico -> ADC):
    /// 1. Desfaz inversão: y_uninv = inverted ? -physical_value : physical_value
    /// 2. Desfaz tara: y_untared = y_uninv - user_zero_offset
    /// 3. Desfaz escala do transdutor: v_adc = y_untared / probe.scale_factor
    /// 4. Desfaz calibração: delta = v_adc / (v_per_lsb * gain_correction)
    /// 5. Adiciona offset zero ADC: raw = zero_offset_adc + delta
    [[nodiscard]] constexpr core::RawSample physical_to_raw(float physical_value) const noexcept {
        const float y_uninv = inverted ? -physical_value : physical_value;
        const float y_untared = y_uninv - user_zero_offset;
        const float denom = (v_per_lsb * gain_correction) * probe.scale_factor;
        if (denom == 0.0F) {
            return static_cast<core::RawSample>(
                std::clamp(zero_offset_adc, 0.0F, MAX_ADC_CODE));
        }
        const float raw = zero_offset_adc + (y_untared / denom);
        return static_cast<core::RawSample>(std::clamp(raw, 0.0F, MAX_ADC_CODE));
    }

    /// Mapeamento bidirecional de Trigger com preservação física (G13):
    /// Converte o nível físico de disparo em código de comando do hardware (0xAB),
    /// invertendo a inclinação (Rising <-> Falling) caso a inversão esteja ativa e
    /// identificando se houve saturação/clamping do ADC.
    [[nodiscard]] TriggerTransformResult transform_trigger(
        float physical_level,
        core::TriggerSlope physical_slope
    ) const noexcept {
        TriggerTransformResult result;

        // Inversão da borda de trigger quando o canal está invertido:
        if (inverted) {
            result.effective_slope = (physical_slope == core::TriggerSlope::Rising)
                ? core::TriggerSlope::Falling
                : core::TriggerSlope::Rising;
        } else {
            result.effective_slope = physical_slope;
        }

        const float y_uninv = inverted ? -physical_level : physical_level;
        const float y_untared = y_uninv - user_zero_offset;
        const float denom = (v_per_lsb * gain_correction) * probe.scale_factor;

        if (denom == 0.0F) {
            result.adc_code = static_cast<uint16_t>(
                std::clamp(zero_offset_adc, 0.0F, MAX_ADC_CODE));
            result.effective_physical_level = raw_to_physical(result.adc_code);
            result.clamped = true;
            return result;
        }

        const float raw_f = zero_offset_adc + (y_untared / denom);

        if (raw_f < 0.0F || raw_f > MAX_ADC_CODE) {
            result.clamped = true;
        }

        const auto clamped_raw = static_cast<core::RawSample>(
            std::clamp(std::lround(raw_f), 0L, static_cast<long>(core::MAX_RAW_ADC_CODE)));
        result.adc_code = clamped_raw;
        result.effective_physical_level = raw_to_physical(clamped_raw);
        return result;
    }

    /// Serialização para JSON para gravação na sessão e metadados LSREC
    [[nodiscard]] json11::Json to_json() const {
        return json11::Json::object{
            {"profile_id", profile_id},
            {"version", static_cast<int>(version)},
            {"channel", static_cast<int>(channel)},
            {"range", static_cast<int>(range)},
            {"source", std::string(to_string(source))},
            {"probe", probe.to_json()},
            {"inverted", inverted},
            {"zero_offset_adc", static_cast<double>(zero_offset_adc)},
            {"gain_correction", static_cast<double>(gain_correction)},
            {"v_per_lsb", static_cast<double>(v_per_lsb)},
            {"user_zero_offset", static_cast<double>(user_zero_offset)}
        };
    }

    /// Desserialização com validação estrutural a partir de JSON
    [[nodiscard]] static std::expected<CalibrationProfile, std::string> from_json(const json11::Json& json) {
        if (!json.is_object()) {
            return std::unexpected("CalibrationProfile JSON must be an object");
        }
        CalibrationProfile p;
        if (json["profile_id"].is_string()) {
            p.profile_id = json["profile_id"].string_value();
        }
        if (json["version"].is_number()) {
            p.version = static_cast<uint32_t>(json["version"].int_value());
        }
        if (json["channel"].is_number()) {
            p.channel = static_cast<uint8_t>(json["channel"].int_value());
        }
        if (json["range"].is_number()) {
            p.range =
                static_cast<core::VoltageRange>(json["range"].int_value());
        }
        if (json["source"].is_string()) {
            if (auto s = calibration_source_from_string(
                    json["source"].string_value())) {
                p.source = *s;
            }
        }
        if (json["probe"].is_object()) {
            auto probe_res = ProbeSpec::from_json(json["probe"]);
            if (probe_res) {
                p.probe = *probe_res;
            }
        }
        if (json["inverted"].is_bool()) {
            p.inverted = json["inverted"].bool_value();
        }
        if (json["zero_offset_adc"].is_number()) {
            p.zero_offset_adc =
                static_cast<float>(json["zero_offset_adc"].number_value());
        }
        if (json["gain_correction"].is_number()) {
            p.gain_correction =
                static_cast<float>(json["gain_correction"].number_value());
        }
        if (json["v_per_lsb"].is_number()) {
            p.v_per_lsb = static_cast<float>(json["v_per_lsb"].number_value());
        }
        if (json["user_zero_offset"].is_number()) {
            p.user_zero_offset =
                static_cast<float>(json["user_zero_offset"].number_value());
        }
        return p;
    }

    /// Cria perfil nominal padrão (sem calibração fina de hardware)
    [[nodiscard]] static CalibrationProfile make_nominal(
        uint8_t channel,
        core::VoltageRange range,
        ProbeType probe_type = ProbeType::Voltage1X,
        bool inverted = false
    ) {
        CalibrationProfile p;
        p.profile_id = "nominal_ch" + std::to_string(channel) + "_r" + std::to_string(static_cast<int>(range));
        p.version = 1;
        p.channel = channel;
        p.range = range;
        p.source = CalibrationSource::Nominal;
        p.probe = get_standard_probe(probe_type);
        p.inverted = inverted;
        p.zero_offset_adc = NOMINAL_ZERO_ADC_CODE;
        p.gain_correction = 1.0F;
        p.v_per_lsb = static_cast<float>(core::volts_per_lsb(range));
        p.user_zero_offset = 0.0F;
        return p;
    }

    /// Cria perfil de fábrica a partir da calibração decodificada da EEPROM
    [[nodiscard]] static CalibrationProfile make_factory(
        const protocol::ParsedCalibration& cal,
        uint8_t channel,
        core::VoltageRange range,
        ProbeType probe_type = ProbeType::Voltage1X,
        bool inverted = false
    ) {
        CalibrationProfile p;
        p.profile_id = "factory_eeprom_ch" + std::to_string(channel) + "_r" + std::to_string(static_cast<int>(range));
        p.version = 1;
        p.channel = channel;
        p.range = range;
        p.source = CalibrationSource::FactoryEeprom;
        p.probe = get_standard_probe(probe_type);
        p.inverted = inverted;
        p.zero_offset_adc = static_cast<float>(cal.zero_table.zero_offset(channel, range));
        p.gain_correction = cal.zero_table.gain_correction(channel, range);
        p.v_per_lsb = static_cast<float>(core::volts_per_lsb(range));
        p.user_zero_offset = 0.0F;
        return p;
    }

    /// Cria perfil customizado pelo usuário (e.g. tara de corrente, sensor de pressão customizado)
    [[nodiscard]] static CalibrationProfile
    make_user_custom(const std::string &id, uint8_t channel,
                     core::VoltageRange range, const ProbeSpec &probe,
                     float zero_adc, float gain_corr,
                     float user_zero_offset = 0.0F, bool inverted = false) {
        CalibrationProfile p;
        p.profile_id = id;
        p.version = 1;
        p.channel = channel;
        p.range = range;
        p.source = CalibrationSource::UserCustom;
        p.probe = probe;
        p.inverted = inverted;
        p.zero_offset_adc = zero_adc;
        p.gain_correction = gain_corr;
        p.v_per_lsb = static_cast<float>(core::volts_per_lsb(range));
        p.user_zero_offset = user_zero_offset;
        return p;
    }
};

/// Reprocessamento explícito não-destrutivo de lote com novo perfil (G13):
/// Preserva o lote original e seus dados brutos de ADC intactos, gerando um novo SampleBatch
/// com os canais físicos recomputados pelo perfil fornecido.
[[nodiscard]] inline core::SampleBatch reprocess_batch_with_profile(
    const core::SampleBatch& source_batch,
    uint8_t channel,
    const CalibrationProfile& profile
) {
    core::SampleBatch reprocessed = source_batch;
    if (channel < reprocessed.transforms.size()) {
        reprocessed.transforms[channel] = profile.to_transform();
    }
    if (channel < reprocessed.raw_channels.size() && !reprocessed.raw_channels[channel].empty()) {
        const auto& raw = reprocessed.raw_channels[channel];
        auto& phys = reprocessed.channels[channel];
        phys.resize(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            phys[i] = profile.raw_to_physical(raw[i]);
        }
    } else if (channel < reprocessed.channels.size()) {
        if (profile.inverted) {
            for (auto &v : reprocessed.channels[channel]) {
                v = -v;
            }
        }
    }
    return reprocessed;
}

} // namespace hantek::calibration
