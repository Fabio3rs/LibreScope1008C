#include "hantek/storage/session_document.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/generator/digital_pattern_model.hpp"
#include <fstream>
#include <sstream>
#include <filesystem>
#include <chrono>
#include <iomanip>
#include <algorithm>
#include <cmath>
#include <limits>
#include <charconv>

namespace hantek::storage {

namespace {

static const std::array<std::string, SessionDocument::ANALOG_CHANNEL_COUNT> OFFICIAL_HEX_COLORS = {
    "#FFE600", // CH1 Amarelo
    "#00E5FF", // CH2 Ciano
    "#FF007F", // CH3 Magenta
    "#00E676", // CH4 Verde
    "#FF9100", // CH5 Laranja
    "#2979FF", // CH6 Azul Elétrico
    "#E040FB", // CH7 Roxo
    "#B0BEC5"  // CH8 Cinza Prateado
};

std::string get_iso_timestamp() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss;
    ss << std::put_time(std::gmtime(&in_time_t), "%Y-%m-%dT%H:%M:%SZ");
    return ss.str();
}

std::string pretty_print_json(const std::string& compact_json) {
    std::string result;
    result.reserve(compact_json.size() * 2);
    int indent = 0;
    bool in_string = false;
    bool escape = false;

    for (char c : compact_json) {
        if (escape) {
            result += c;
            escape = false;
            continue;
        }

        if (c == '\\') {
            result += c;
            escape = true;
            continue;
        }

        if (c == '"') {
            in_string = !in_string;
            result += c;
            continue;
        }

        if (in_string) {
            result += c;
            continue;
        }

        if (c == '{' || c == '[') {
            result += c;
            result += '\n';
            indent += 2;
            result.append(indent, ' ');
        } else if (c == '}' || c == ']') {
            result += '\n';
            indent = std::max(0, indent - 2);
            result.append(indent, ' ');
            result += c;
        } else if (c == ',') {
            result += c;
            result += '\n';
            result.append(indent, ' ');
        } else if (c == ':') {
            result += ": ";
        } else if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            result += c;
        }
    }
    return result;
}

} // namespace

// ============================================================================
// ChannelSessionConfig
// ============================================================================

json11::Json ChannelSessionConfig::to_json() const {
    return json11::Json::object{
        {"active", active},
        {"range", static_cast<int>(range)},
        {"volt_div", volt_div},
        {"offset_volts", offset_volts},
        {"inverted", inverted},
        {"color", color},
        {"probe_type", static_cast<int>(probe_type)},
        {"probe", probe.to_json()},
        {"calibration", profile.to_json()}
    };
}

ChannelSessionConfig ChannelSessionConfig::from_json(
    const json11::Json& json, int ch_idx, std::vector<std::string>& warnings)
{
    ChannelSessionConfig c;
    const std::string ch_name = "CH" + std::to_string(ch_idx + 1);

    if (!json.is_object()) {
        warnings.push_back(ch_name + ": Configuração ausente ou inválida; usando padrões.");
        c.active = (ch_idx < 4);
        c.color = OFFICIAL_HEX_COLORS[ch_idx % SessionDocument::ANALOG_CHANNEL_COUNT];
        c.profile = calibration::CalibrationProfile::make_nominal(static_cast<uint8_t>(ch_idx), core::VoltageRange::Range_20V);
        return c;
    }

    if (json["active"].is_bool()) {
        c.active = json["active"].bool_value();
    } else {
        c.active = (ch_idx < 4);
    }

    if (json["volt_div"].is_number()) {
        double vd = json["volt_div"].number_value();
        if (vd <= 0.0) {
            warnings.push_back(ch_name + ": volt_div <= 0 (" + std::to_string(vd) + "); corrigido para 1.0 V/div.");
            c.volt_div = 1.0;
        } else {
            c.volt_div = vd;
        }
    }

    if (json["offset_volts"].is_number()) {
        c.offset_volts = json["offset_volts"].number_value();
    }

    if (json["inverted"].is_bool()) {
        c.inverted = json["inverted"].bool_value();
    }

    if (json["color"].is_string() && !json["color"].string_value().empty()) {
        c.color = json["color"].string_value();
    } else {
        c.color = OFFICIAL_HEX_COLORS[ch_idx % SessionDocument::ANALOG_CHANNEL_COUNT];
    }

    if (json["range"].is_number()) {
        int r = json["range"].int_value();
        if (r >= 1 && r <= 3) {
            c.range = static_cast<core::VoltageRange>(r);
        } else {
            warnings.push_back(ch_name + ": range inválido (" + std::to_string(r) + "); usando +/- 20V.");
            c.range = core::VoltageRange::Range_20V;
        }
    }

    if (json["probe"].is_object()) {
        if (auto p_res = calibration::ProbeSpec::from_json(json["probe"]); p_res.has_value()) {
            c.probe = *p_res;
            c.probe_type = c.probe.type;
        }
    } else if (json["probe_type"].is_number()) {
        c.probe_type = static_cast<calibration::ProbeType>(json["probe_type"].int_value());
        c.probe = calibration::get_standard_probe(c.probe_type);
    }

    if (json["calibration"].is_object()) {
        if (auto cal_res = calibration::CalibrationProfile::from_json(json["calibration"]); cal_res.has_value()) {
            c.profile = *cal_res;
        } else {
            warnings.push_back(ch_name + ": Falha ao ler perfil de calibração; usando nominal.");
            c.profile = calibration::CalibrationProfile::make_nominal(static_cast<uint8_t>(ch_idx), c.range);
        }
    } else {
        c.profile = calibration::CalibrationProfile::make_nominal(static_cast<uint8_t>(ch_idx), c.range);
    }

    return c;
}

// ============================================================================
// TriggerSessionConfig
// ============================================================================

json11::Json TriggerSessionConfig::to_json() const {
    return json11::Json::object{
        {"channel", channel},
        {"slope", slope},
        {"level_volts", level_volts},
        {"pre_trigger_percent", pre_trigger_percent},
        {"auto_trigger", auto_trigger}
    };
}

TriggerSessionConfig TriggerSessionConfig::from_json(
    const json11::Json& json, std::vector<std::string>& warnings)
{
    TriggerSessionConfig t;
    if (!json.is_object()) {
        warnings.push_back("Trigger: Seção ausente; usando padrões (CH1, Rising, 0.0V).");
        return t;
    }

    if (json["channel"].is_number()) {
        int ch = json["channel"].int_value();
        if (ch >= 0 && ch < SessionDocument::ANALOG_CHANNEL_COUNT) {
            t.channel = ch;
        } else {
            warnings.push_back("Trigger: Canal fora da faixa 0..7 (" + std::to_string(ch) + "); corrigido para CH1.");
            t.channel = 0;
        }
    }

    if (json["slope"].is_number()) {
        int sl = json["slope"].int_value();
        t.slope = (sl == 1) ? 1 : 0;
    }

    if (json["level_volts"].is_number()) {
        t.level_volts = json["level_volts"].number_value();
    }

    if (json["pre_trigger_percent"].is_number()) {
        int pt = json["pre_trigger_percent"].int_value();
        t.pre_trigger_percent = std::clamp(pt, 0, core::TriggerConfig::MAX_PRE_TRIGGER_PERCENT);
    }

    if (json["auto_trigger"].is_bool()) {
        t.auto_trigger = json["auto_trigger"].bool_value();
    }

    return t;
}

// ============================================================================
// AcquisitionSessionConfig
// ============================================================================

json11::Json AcquisitionSessionConfig::to_json() const {
    return json11::Json::object{
        {"device", device},
        {"mode", mode},
        {"sample_rate_code", sample_rate_code},
        {"timebase_index", timebase_index},
        {"channel_mask", channel_mask}
    };
}

AcquisitionSessionConfig AcquisitionSessionConfig::from_json(
    const json11::Json& json, std::vector<std::string>& warnings)
{
    AcquisitionSessionConfig a;
    if (!json.is_object()) {
        warnings.push_back("Acquisition: Seção ausente; usando valores padrão.");
        return a;
    }

    if (json["device"].is_string()) {
        std::string dev = json["device"].string_value();
        if (dev == "sim" || dev == "usb") {
            a.device = dev;
        } else {
            warnings.push_back("Acquisition: Dispositivo '" + dev + "' desconhecido; usando 'sim'.");
            a.device = "sim";
        }
    }

    if (json["mode"].is_string()) {
        std::string m = json["mode"].string_value();
        if (m == "triggered" || m == "roll" || m == "scan") {
            a.mode = m;
        } else {
            warnings.push_back("Acquisition: Modo '" + m + "' desconhecido; usando 'triggered'.");
            a.mode = "triggered";
        }
    }

    if (json["sample_rate_code"].is_number()) {
        a.sample_rate_code = json["sample_rate_code"].int_value();
    }

    if (json["timebase_index"].is_number()) {
        int tb = json["timebase_index"].int_value();
        if (tb >= 0 && tb <= AcquisitionSessionConfig::LAST_TIMEBASE_INDEX) {
            a.timebase_index = tb;
        } else {
            warnings.push_back("Acquisition: Índice de base de tempo fora da faixa (" + std::to_string(tb) + "); corrigido para 3 (200 kSa/s).");
            a.timebase_index = AcquisitionSessionConfig::DEFAULT_TIMEBASE_INDEX;
        }
    }

    if (json["channel_mask"].is_number()) {
        int mask = json["channel_mask"].int_value();
        if (mask >= 1 && mask <= AcquisitionSessionConfig::MAX_CHANNEL_MASK) {
            a.channel_mask = mask;
        } else {
            warnings.push_back("Acquisition: Máscara de canais inválida (" + std::to_string(mask) + "); corrigido para 0x0F.");
            a.channel_mask = AcquisitionSessionConfig::DEFAULT_CHANNEL_MASK;
        }
    }

    return a;
}

// ============================================================================
// FftSessionConfig
// ============================================================================

json11::Json FftSessionConfig::to_json() const {
    return json11::Json::object{
        {"enabled", enabled},
        {"channel", channel},
        {"window", window},
        {"scale", scale},
        {"size", size}
    };
}

FftSessionConfig FftSessionConfig::from_json(
    const json11::Json& json, std::vector<std::string>& warnings)
{
    FftSessionConfig f;
    if (!json.is_object()) {
        return f; // Padrão desativado
    }

    if (json["enabled"].is_bool()) {
        f.enabled = json["enabled"].bool_value();
    }
    if (json["channel"].is_number()) {
        int ch = json["channel"].int_value();
        f.channel = (ch >= 0 && ch < SessionDocument::ANALOG_CHANNEL_COUNT) ? ch : 0;
    }
    if (json["window"].is_number()) {
        int w = json["window"].int_value();
        if (w >= 0 && w <= static_cast<int>(dsp::FftWindowType::Flattop)) {
            f.window = w;
        }
    }
    if (json["scale"].is_number()) {
        int sc = json["scale"].int_value();
        if (sc >= 0 && sc <= static_cast<int>(dsp::FftScaleType::LinearRms)) {
            f.scale = sc;
        }
    }
    if (json["size"].is_number()) {
        const double size = json["size"].number_value();
        if (size >= dsp::FftProcessor::MIN_CONFIGURED_FFT_SAMPLES &&
            size <= dsp::FftProcessor::MAX_FFT_SAMPLES && std::trunc(size) == size &&
            dsp::FftProcessor::valid_configured_size(static_cast<int>(size))) {
            f.size = static_cast<int>(size);
        } else {
            warnings.push_back("FFT: Tamanho inválido; ajustado para 1024.");
        }
    }

    return f;
}

// ============================================================================
// MathSessionConfig
// ============================================================================

json11::Json MathSessionConfig::to_json() const {
    return json11::Json::object{
        {"enabled", enabled},
        {"op", op},
        {"channel_a", channel_a},
        {"channel_b", channel_b},
        {"scalar_b", scalar_b},
        {"use_scalar_b", use_scalar_b},
        {"filter_cutoff_hz", filter_cutoff_hz}
    };
}

MathSessionConfig MathSessionConfig::from_json(
    const json11::Json& json, [[maybe_unused]] std::vector<std::string>& warnings)
{
    MathSessionConfig m;
    if (!json.is_object()) {
        return m;
    }

    if (json["enabled"].is_bool()) {
        m.enabled = json["enabled"].bool_value();
    }
    if (json["op"].is_number()) {
        int o = json["op"].int_value();
        m.op = (o >= 0 && o <= 4) ? o : 0;
    }
    if (json["channel_a"].is_number()) {
        int a = json["channel_a"].int_value();
        m.channel_a = (a >= 0 && a < SessionDocument::ANALOG_CHANNEL_COUNT) ? a : 0;
    }
    if (json["channel_b"].is_number()) {
        int b = json["channel_b"].int_value();
        m.channel_b = (b >= 0 && b < SessionDocument::ANALOG_CHANNEL_COUNT) ? b : 1;
    }
    if (json["scalar_b"].is_number()) {
        m.scalar_b = json["scalar_b"].number_value();
    }
    if (json["use_scalar_b"].is_bool()) {
        m.use_scalar_b = json["use_scalar_b"].bool_value();
    }
    if (json["filter_cutoff_hz"].is_number()) {
        m.filter_cutoff_hz = json["filter_cutoff_hz"].number_value();
    }

    return m;
}

// ============================================================================
// XySessionConfig
// ============================================================================

json11::Json XySessionConfig::to_json() const {
    return json11::Json::object{
        {"enabled", enabled},
        {"channel_x", channel_x},
        {"channel_y", channel_y},
        {"deskew_seconds", deskew_seconds}
    };
}

XySessionConfig XySessionConfig::from_json(
    const json11::Json& json, [[maybe_unused]] std::vector<std::string>& warnings)
{
    XySessionConfig x;
    if (!json.is_object()) {
        return x;
    }

    if (json["enabled"].is_bool()) {
        x.enabled = json["enabled"].bool_value();
    }
    if (json["channel_x"].is_number()) {
        int cx = json["channel_x"].int_value();
        x.channel_x = (cx >= 0 && cx < SessionDocument::ANALOG_CHANNEL_COUNT) ? cx : 0;
    }
    if (json["channel_y"].is_number()) {
        int cy = json["channel_y"].int_value();
        x.channel_y = (cy >= 0 && cy < SessionDocument::ANALOG_CHANNEL_COUNT) ? cy : 1;
    }
    if (json["deskew_seconds"].is_number()) {
        x.deskew_seconds = json["deskew_seconds"].number_value();
    }

    return x;
}

// ============================================================================
// CursorSessionConfig
// ============================================================================

json11::Json CursorSessionConfig::to_json() const {
    return json11::Json::object{
        {"mode", mode},
        {"source", source},
        {"cursor1_time", cursor1_time},
        {"cursor2_time", cursor2_time},
        {"cursor1_voltage", cursor1_voltage},
        {"cursor2_voltage", cursor2_voltage}
    };
}

CursorSessionConfig CursorSessionConfig::from_json(
    const json11::Json& json, [[maybe_unused]] std::vector<std::string>& warnings)
{
    CursorSessionConfig c;
    if (!json.is_object()) {
        return c;
    }

    if (json["mode"].is_number()) {
        int m = json["mode"].int_value();
        c.mode = (m >= 0 && m <= 4) ? m : 0;
    }
    if (json["source"].is_number()) {
        int s = json["source"].int_value();
        c.source = (s >= 0 && s <= REFERENCE_SOURCE_ID) ? s : 0;
    }
    if (json["cursor1_time"].is_number()) {
        c.cursor1_time = json["cursor1_time"].number_value();
    }
    if (json["cursor2_time"].is_number()) {
        c.cursor2_time = json["cursor2_time"].number_value();
    }
    if (json["cursor1_voltage"].is_number()) {
        c.cursor1_voltage = json["cursor1_voltage"].number_value();
    }
    if (json["cursor2_voltage"].is_number()) {
        c.cursor2_voltage = json["cursor2_voltage"].number_value();
    }

    return c;
}

// ============================================================================
// ReferenceSessionConfig
// ============================================================================

json11::Json ReferenceSessionConfig::to_json() const {
    json11::Json::array smp_array;
    smp_array.reserve(samples.size());
    for (const float sample : samples) {
        if (std::isfinite(sample)) {
            smp_array.emplace_back(static_cast<double>(sample));
        } else {
            smp_array.emplace_back(nullptr);
        }
    }

    json11::Json::object reference{
        {"enabled", enabled},
        {"name", name},
        {"source_description", source_description},
        {"volt_div", volt_div},
        {"offset_volts", offset_volts},
        {"unit", unit},
        {"sample_rate_hz", sample_rate_hz},
        {"nominal_range", nominal_range},
        {"probe_attenuation", probe_attenuation},
        {"samples", std::move(smp_array)}
    };
    if (acquisition) {
        reference["acquisition"] = json11::Json::object{
            {"cal_gain", acquisition->cal_gain},
            {"cal_zero", acquisition->cal_zero},
            {"v_per_lsb", acquisition->v_per_lsb},
            {"cal_offset", acquisition->cal_offset},
            {"inverted", acquisition->inverted},
            {"channel_skew_ns", acquisition->channel_skew_ns}
        };
    }
    if (timing) {
        json11::Json::object fields{
            {"quality", static_cast<int>(timing->quality)}, {"gap_before", timing->gap_before}
        };
        if (timing->host_timestamp_ns) {
            fields["host_timestamp_ns"] =
                std::to_string(*timing->host_timestamp_ns);
        }
        if (timing->gap_duration_ns) {
            fields["gap_duration_ns"] =
                std::to_string(*timing->gap_duration_ns);
        }
        reference["timing"] = std::move(fields);
    }
    return reference;
}

ReferenceSessionConfig ReferenceSessionConfig::from_json(
    const json11::Json& json, std::vector<std::string>& warnings)
{
    ReferenceSessionConfig r;
    if (!json.is_object()) {
        return r;
    }

    if (json["enabled"].is_bool()) {
        r.enabled = json["enabled"].bool_value();
    }
    if (json["name"].is_string()) {
        r.name = json["name"].string_value();
    }
    if (json["source_description"].is_string()) {
        r.source_description = json["source_description"].string_value();
    }
    if (json["volt_div"].is_number()) {
        double vd = json["volt_div"].number_value();
        r.volt_div = (vd > 0.0) ? vd : 1.0;
    }
    if (json["offset_volts"].is_number()) {
        r.offset_volts = json["offset_volts"].number_value();
    }
    if (json["unit"].is_string()) {
        r.unit = json["unit"].string_value();
    }
    const double rate = json["sample_rate_hz"].number_value();
    if (std::isfinite(rate) && rate > 0.0) {
        r.sample_rate_hz = rate;
    }
    const auto range = json["nominal_range"].number_value();
    if (range == 1 || range == 2 || range == 3) {
        r.nominal_range = static_cast<int>(range);
    }
    const double attenuation = json["probe_attenuation"].number_value();
    if (std::isfinite(attenuation) && attenuation > 0.0 &&
        attenuation <= std::numeric_limits<float>::max()) {
        r.probe_attenuation = attenuation;
    }

    const auto& acquisition = json["acquisition"];
    if (!acquisition.is_null()) {
        const auto finite_float = [&acquisition](const char* key) {
            const auto& value = acquisition[key];
            return value.is_number() && std::isfinite(value.number_value()) &&
                std::abs(value.number_value()) <= std::numeric_limits<float>::max();
        };
        const auto& skew = acquisition["channel_skew_ns"];
        if (finite_float("cal_gain") && finite_float("cal_zero") &&
            finite_float("v_per_lsb") && finite_float("cal_offset") &&
            acquisition["inverted"].is_bool() && skew.is_number() &&
            std::isfinite(skew.number_value())) {
            r.acquisition = dsp::ReferenceAcquisition{
                static_cast<float>(acquisition["cal_gain"].number_value()),
                static_cast<float>(acquisition["cal_zero"].number_value()),
                static_cast<float>(acquisition["v_per_lsb"].number_value()),
                static_cast<float>(acquisition["cal_offset"].number_value()),
                acquisition["inverted"].bool_value(),
                skew.number_value()
            };
        } else {
            warnings.emplace_back("Metadados de aquisição da referência inválidos.");
        }
    }

    const auto& timing = json["timing"];
    if (!timing.is_null()) {
        dsp::ReferenceTiming metadata;
        const auto parse_ns = [](const json11::Json &field,
                                 std::optional<uint64_t> &output) {
            if (field.is_null()) {
                return true;
            }
            if (!field.is_string()) {
                return false;
            }
            const auto& text = field.string_value();
            uint64_t value{};
            const auto end = text.data() + text.size();
            const auto [ptr, error] = std::from_chars(text.data(), end, value);
            if (error != std::errc{} || ptr != end) {
                return false;
            }
            output = value;
            return true;
        };
        const auto quality = timing["quality"].number_value();
        metadata.gap_before = timing["gap_before"].bool_value();
        if (timing["quality"].is_number() && quality >= 0 &&
            quality <= static_cast<int>(core::TimeQuality::Unknown) && std::floor(quality) == quality &&
            timing["gap_before"].is_bool() &&
            parse_ns(timing["host_timestamp_ns"], metadata.host_timestamp_ns) &&
            parse_ns(timing["gap_duration_ns"], metadata.gap_duration_ns) &&
            (!metadata.gap_duration_ns || metadata.gap_before)) {
            metadata.quality = static_cast<core::TimeQuality>(quality);
            r.timing = metadata;
        } else {
            warnings.emplace_back("Metadados temporais da referência inválidos.");
        }
    }

    if (json["samples"].is_array()) {
        const auto& arr = json["samples"].array_items();
        r.samples.reserve(arr.size());
        for (const auto& item : arr) {
            const double sample = item.number_value();
            if (item.is_number() && std::isfinite(sample) &&
                std::abs(sample) <= std::numeric_limits<float>::max()) {
                r.samples.push_back(static_cast<float>(sample));
            } else {
                r.samples.push_back(std::numeric_limits<float>::quiet_NaN());
            }
        }
    }
    if (!r.samples.empty() && r.sample_rate_hz == 0.0) {
        warnings.push_back("REF sem taxa de amostragem conhecida");
    }

    return r;
}

// ============================================================================
// GeneratorSessionConfig (CRITICAL: running is ALWAYS forced to false on restore)
// ============================================================================

json11::Json GeneratorSessionConfig::to_json() const {
    json11::Json::array bytes_arr;
    bytes_arr.reserve(pattern_bytes.size());
    for (uint8_t b : pattern_bytes) {
        bytes_arr.push_back(static_cast<int>(b));
    }

    json11::Json::object result{
        {"configured", configured},
        {"running", false}, // Sempre falso no arquivo salvo para segurança de bancada
        {"preset_name", preset_name},
        {"step_us", step_us},
        {"point_count", point_count},
        {"track_count", track_count},
        {"pattern_bytes", bytes_arr}
    };
    if (std::ranges::any_of(initial_levels, [](uint16_t level) { return level != 0; })) {
        json11::Json::array levels;
        for (uint16_t level : initial_levels) {
            levels.emplace_back(static_cast<int>(level));
        }
        result["initial_levels"] = std::move(levels);
    }
    return result;
}

GeneratorSessionConfig GeneratorSessionConfig::from_json(
    const json11::Json& json, std::vector<std::string>& warnings)
{
    GeneratorSessionConfig g;
    if (!json.is_object()) {
        g.configured = false;
        g.running = false;
        return g;
    }

    if (json["configured"].is_bool()) {
        g.configured = json["configured"].bool_value();
    }

    // REGRA DE SEGURANÇA G32:
    // Evite reativar automaticamente a saída do gerador ao restaurar uma sessão;
    // recupere o padrão e os parâmetros, deixando clara a ação de iniciar.
    if (json["running"].is_bool() && json["running"].bool_value()) {
        warnings.push_back("Segurança de bancada: Saída do gerador foi desativada ao restaurar sessão; inicie manualmente.");
    }
    g.running = false;

    if (json["preset_name"].is_string()) {
        g.preset_name = json["preset_name"].string_value();
    }

    if (json["step_us"].is_number()) {
        const double step = json["step_us"].number_value();
        if (std::isfinite(step)) {
            g.step_us =
                std::clamp(step, generator::DigitalPatternModel::kMinSpeedUs,
                           generator::DigitalPatternModel::kMaxSpeedUs);
        }
    }

    if (json["point_count"].is_number()) {
        const double points = json["point_count"].number_value();
        if (std::isfinite(points)) {
            g.point_count = static_cast<int>(
                std::clamp(points, 1.0,
                           static_cast<double>(
                               generator::DigitalPatternModel::kMaxPoints)));
        }
    }

    if (json["track_count"].is_number()) {
        const double tracks = json["track_count"].number_value();
        if (tracks == 3 || tracks == 5 || tracks == 8) {
            g.track_count = static_cast<int>(tracks);
        } else {
            warnings.push_back(
                "Gerador: número de trilhas inválido; ajustado para 8.");
        }
    }

    if (json["pattern_bytes"].is_array()) {
        constexpr int MAX_POSITION_MASK = std::numeric_limits<uint8_t>::max();
        const auto& arr = json["pattern_bytes"].array_items();
        g.pattern_bytes.resize(static_cast<size_t>(g.point_count), 0);
        const auto count = std::min(arr.size(), g.pattern_bytes.size());
        bool invalid = arr.size() != g.pattern_bytes.size();
        for (size_t i = 0; i < count; ++i) {
            const auto& item = arr[i];
            const double value = item.number_value();
            if (item.is_number() && value >= 0 && value <= MAX_POSITION_MASK && std::trunc(value) == value) {
                g.pattern_bytes[i] = static_cast<uint8_t>(value);
            } else {
                invalid = true;
            }
        }
        if (invalid) {
            warnings.push_back("Gerador: posições inválidas ou ausentes foram zeradas; posições excedentes foram ignoradas.");
        }
    }
    if (const auto& levels = json["initial_levels"]; !levels.is_null()) {
        const auto& values = levels.array_items();
        if (values.size() == g.initial_levels.size() &&
            std::ranges::all_of(values, [](const auto& item) {
                constexpr int MAX_INITIAL_LEVEL_WORD = std::numeric_limits<uint16_t>::max();
                const double value = item.number_value();
                return item.is_number() && value >= 0 && value <= MAX_INITIAL_LEVEL_WORD && std::trunc(value) == value;
            })) {
            std::ranges::transform(values, g.initial_levels.begin(),
                [](const auto& item) { return static_cast<uint16_t>(item.number_value()); });
        } else {
            warnings.push_back("Gerador: níveis iniciais inválidos; ajustados para zero.");
        }
    }

    return g;
}

// ============================================================================
// PreferencesSessionConfig
// ============================================================================

json11::Json PreferencesSessionConfig::to_json() const {
    return json11::Json::object{
        {"theme", theme},
        {"grid_style", grid_style},
        {"grid_intensity", grid_intensity},
        {"show_grid", show_grid},
        {"show_sidebar", show_sidebar},
        {"show_measurements", show_measurements},
        {"language", language},
        {"window_width", window_width},
        {"window_height", window_height}
    };
}

PreferencesSessionConfig PreferencesSessionConfig::from_json(
    const json11::Json& json, [[maybe_unused]] std::vector<std::string>& warnings)
{
    PreferencesSessionConfig p;
    if (!json.is_object()) {
        return p;
    }

    if (json["theme"].is_string()) {
        std::string t = json["theme"].string_value();
        p.theme = (t == "light") ? "light" : "dark";
    }
    if (json["grid_style"].is_string()) {
        std::string gs = json["grid_style"].string_value();
        p.grid_style = (gs == "cross" || gs == "dots") ? gs : "full";
    }
    if (json["grid_intensity"].is_number()) {
        p.grid_intensity = std::clamp(json["grid_intensity"].number_value(),
                                      presentation::MIN_GRID_INTENSITY, presentation::MAX_GRID_INTENSITY);
    }
    if (json["show_grid"].is_bool()) {
        p.show_grid = json["show_grid"].bool_value();
    }
    if (json["show_sidebar"].is_bool()) {
        p.show_sidebar = json["show_sidebar"].bool_value();
    }
    if (json["show_measurements"].is_bool()) {
        p.show_measurements = json["show_measurements"].bool_value();
    }
    if (json["language"].is_string()) {
        std::string lang = json["language"].string_value();
        p.language = (lang == "en-US") ? "en-US" : "pt-BR";
    }
    if (json["window_width"].is_number()) {
        constexpr int MIN_RESTORED_WINDOW_WIDTH_PX = 800;
        p.window_width = std::max(MIN_RESTORED_WINDOW_WIDTH_PX, json["window_width"].int_value());
    }
    if (json["window_height"].is_number()) {
        constexpr int MIN_RESTORED_WINDOW_HEIGHT_PX = 480;
        p.window_height = std::max(MIN_RESTORED_WINDOW_HEIGHT_PX, json["window_height"].int_value());
    }

    return p;
}

// ============================================================================
// SessionDocument
// ============================================================================

SessionDocument SessionDocument::create_default() {
    SessionDocument doc;
    doc.schema_version = kCurrentSchemaVersion;
    doc.app_version = std::string(kCurrentAppVersion);
    doc.timestamp = get_iso_timestamp();
    doc.session_name = "Configuração de Fábrica";
    doc.notes = "Valores padrão originais do instrumento.";

    doc.acquisition.device = "sim";
    doc.acquisition.mode = "triggered";

    doc.trigger.channel = 0;
    doc.trigger.slope = 0; // Rising
    doc.trigger.level_volts = 0.0;
    doc.trigger.auto_trigger = true;

    for (size_t i = 0; i < doc.channels.size(); ++i) {
        doc.channels[i].active = (doc.acquisition.channel_mask & (1 << i)) != 0;
        doc.channels[i].range = core::VoltageRange::Range_20V;
        doc.channels[i].volt_div = 1.0;
        doc.channels[i].offset_volts = 0.0;
        doc.channels[i].inverted = false;
        doc.channels[i].color = OFFICIAL_HEX_COLORS[i];
        doc.channels[i].probe_type = calibration::ProbeType::Voltage1X;
        doc.channels[i].probe = calibration::get_standard_probe(calibration::ProbeType::Voltage1X);
        doc.channels[i].profile = calibration::CalibrationProfile::make_nominal(
            static_cast<uint8_t>(i), core::VoltageRange::Range_20V);
        doc.channel_measurements[i] = {"vpp", "vrms", "freq", "vmax", "vmin"};
    }

    doc.fft.enabled = false;
    doc.fft.channel = 0;

    doc.math.enabled = false;
    doc.math.op = 0; // Add
    doc.math.channel_a = 0;
    doc.math.channel_b = 1;
    doc.math.scalar_b = 0.0;
    doc.math.use_scalar_b = false;

    doc.xy.enabled = false;
    doc.xy.channel_x = 0;
    doc.xy.channel_y = 1;
    doc.xy.deskew_seconds = 0.0;

    doc.cursors.mode = 0; // Off
    doc.cursors.source = 0;
    doc.cursors.cursor1_time = 0.0;
    doc.cursors.cursor1_voltage = 0.0;
    doc.cursors.cursor2_voltage = 1.0;

    doc.reference.enabled = false;
    doc.reference.name = "REF";
    doc.reference.samples.clear();

    doc.generator.configured = false;
    doc.generator.running = false;
    doc.generator.preset_name = "Onda Quadrada 1 kHz";
    doc.generator.pattern_bytes.resize(static_cast<size_t>(doc.generator.point_count), 0x00);
    // Metade alta, metade baixa para onda quadrada padrão D0
    for (size_t i = 0; i < doc.generator.pattern_bytes.size() / 2; ++i) {
        doc.generator.pattern_bytes[i] = 0x01;
    }

    doc.preferences.theme = "dark";
    doc.preferences.grid_style = "full";
    doc.preferences.show_grid = true;
    doc.preferences.show_sidebar = true;
    doc.preferences.show_measurements = true;
    doc.preferences.language = "pt-BR";

    return doc;
}

json11::Json SessionDocument::to_json() const {
    json11::Json::array ch_array;
    ch_array.reserve(channels.size());
    for (size_t i = 0; i < channels.size(); ++i) {
        ch_array.push_back(channels[i].to_json());
    }

    json11::Json::object meas_object;
    for (size_t i = 0; i < channel_measurements.size(); ++i) {
        json11::Json::array arr;
        for (const auto& m : channel_measurements[i]) {
            arr.push_back(m);
        }
        meas_object["ch" + std::to_string(i + 1)] = arr;
    }

    return json11::Json::object{
        {"schema_version", schema_version},
        {"app_version", app_version},
        {"timestamp", timestamp.empty() ? get_iso_timestamp() : timestamp},
        {"session_name", session_name},
        {"notes", notes},
        {"acquisition", acquisition.to_json()},
        {"trigger", trigger.to_json()},
        {"channels", ch_array},
        {"measurements", meas_object},
        {"fft", fft.to_json()},
        {"math", math.to_json()},
        {"xy", xy.to_json()},
        {"cursors", cursors.to_json()},
        {"reference", reference.to_json()},
        {"generator", generator.to_json()},
        {"preferences", preferences.to_json()}
    };
}

std::string SessionDocument::to_json_string(bool pretty) const {
    std::string compact = to_json().dump();
    return pretty ? pretty_print_json(compact) : compact;
}

std::expected<void, std::string> SessionDocument::save_to_file(const std::filesystem::path& path) const {
    const std::string content = to_json_string(true);
    core::StagedOutput staging;
    if (!staging.prepare(path, true)) {
        return std::unexpected(
            "Falha ao preparar arquivo temporário para a sessão");
    }
    std::ofstream out(staging.file(), std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    if (!out) {
        return std::unexpected("Falha de I/O ao gravar conteúdo da sessão");
    }
    if (!staging.publish(path, true)) {
        return std::unexpected("Falha ao substituir o arquivo de sessão");
    }
    return {};
}

std::pair<std::optional<SessionDocument>, SessionRestoreResult>
SessionDocument::from_json_string(const std::string& json_str)
{
    SessionRestoreResult res;
    std::string err;
    json11::Json root = json11::Json::parse(json_str, err);

    if (!err.empty() || !root.is_object()) {
        res.success = false;
        res.error = "Sintaxe JSON corrompida ou raiz não é objeto: " + err;
        return {std::nullopt, res};
    }

    SessionDocument doc = create_default();

    // 1. Verificação de versão e migração (G32)
    if (root["schema_version"].is_number()) {
        doc.schema_version = root["schema_version"].int_value();
        if (doc.schema_version > kCurrentSchemaVersion) {
            res.warnings.push_back("Aviso: Documento possui versão de schema (" +
                std::to_string(doc.schema_version) + ") mais recente que a aplicação (" +
                std::to_string(kCurrentSchemaVersion) + "); campos não reconhecidos serão ignorados.");
        }
    } else {
        res.warnings.push_back("Aviso: Documento sem campo 'schema_version'; migrado automaticamente para v1.");
        doc.schema_version = 1;
    }

    if (root["app_version"].is_string()) {
        doc.app_version = root["app_version"].string_value();
    }
    if (root["timestamp"].is_string()) {
        doc.timestamp = root["timestamp"].string_value();
    }
    if (root["session_name"].is_string()) {
        doc.session_name = root["session_name"].string_value();
    }
    if (root["notes"].is_string()) {
        doc.notes = root["notes"].string_value();
    }

    // 2. Aquisição
    if (root["acquisition"].is_object()) {
        doc.acquisition = AcquisitionSessionConfig::from_json(root["acquisition"], res.warnings);
        res.sections_restored.push_back("acquisition");
    } else {
        res.warnings.push_back("Seção 'acquisition' ausente; mantidos parâmetros padrão.");
    }

    // 3. Trigger
    if (root["trigger"].is_object()) {
        doc.trigger = TriggerSessionConfig::from_json(root["trigger"], res.warnings);
        res.sections_restored.push_back("trigger");
    } else {
        res.warnings.push_back("Seção 'trigger' ausente; mantidos parâmetros padrão.");
    }

    // 4. Canais
    if (root["channels"].is_array()) {
        const auto& ch_arr = root["channels"].array_items();
        for (size_t i = 0; i < doc.channels.size(); ++i) {
            if (i < ch_arr.size()) {
                doc.channels[i] = ChannelSessionConfig::from_json(ch_arr[i], static_cast<int>(i), res.warnings);
            } else {
                res.warnings.push_back("CH" + std::to_string(i + 1) + ": Ausente no array de canais; inicializado padrão.");
            }
        }
        res.sections_restored.push_back("channels");
    } else {
        res.warnings.push_back("Seção 'channels' ausente; mantidos canais padrão.");
    }

    // 5. Medições
    if (root["measurements"].is_object()) {
        for (size_t i = 0; i < doc.channel_measurements.size(); ++i) {
            const std::string key = "ch" + std::to_string(i + 1);
            if (root["measurements"][key].is_array()) {
                doc.channel_measurements[i].clear();
                for (const auto& m_item : root["measurements"][key].array_items()) {
                    if (m_item.is_string()) {
                        doc.channel_measurements[i].push_back(m_item.string_value());
                    }
                }
            }
        }
        res.sections_restored.push_back("measurements");
    }

    // 6. Ferramentas analíticas: FFT, Math, XY, Cursores
    if (root["fft"].is_object()) {
        doc.fft = FftSessionConfig::from_json(root["fft"], res.warnings);
        res.sections_restored.push_back("fft");
    }
    if (root["math"].is_object()) {
        doc.math = MathSessionConfig::from_json(root["math"], res.warnings);
        res.sections_restored.push_back("math");
    }
    if (root["xy"].is_object()) {
        doc.xy = XySessionConfig::from_json(root["xy"], res.warnings);
        res.sections_restored.push_back("xy");
    }
    if (root["cursors"].is_object()) {
        doc.cursors = CursorSessionConfig::from_json(root["cursors"], res.warnings);
        res.sections_restored.push_back("cursors");
    }

    // 7. Curva de Referência (REF)
    if (root["reference"].is_object()) {
        doc.reference = ReferenceSessionConfig::from_json(root["reference"], res.warnings);
        res.sections_restored.push_back("reference");
    }

    // 8. Gerador Digital D0..D7
    if (root["generator"].is_object()) {
        doc.generator = GeneratorSessionConfig::from_json(root["generator"], res.warnings);
        res.sections_restored.push_back("generator");
    }

    // 9. Preferências de Layout e Interface
    if (root["preferences"].is_object()) {
        doc.preferences = PreferencesSessionConfig::from_json(root["preferences"], res.warnings);
        res.sections_restored.push_back("preferences");
    }

    res.success = true;
    return {doc, res};
}

std::pair<std::optional<SessionDocument>, SessionRestoreResult>
SessionDocument::load_from_file(const std::filesystem::path& path)
{
    SessionRestoreResult res;
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        res.success = false;
        res.error = "Não foi possível abrir o arquivo de sessão para leitura";
        return {std::nullopt, res};
    }

    std::stringstream buffer;
    buffer << in.rdbuf();
    in.close();

    return from_json_string(buffer.str());
}

} // namespace hantek::storage
