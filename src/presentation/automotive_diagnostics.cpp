#include "hantek/presentation/automotive_diagnostics.hpp"

#include "hantek/automotive/automotive_analyzer.hpp"
#include "hantek/automotive/catalog.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/core/samples.hpp"

#include <QStringList>
#include <array>

namespace hantek::presentation {
namespace {

struct PresetCategoryOption {
    automotive::DiagnosticCategory category;
    const char* label;
};

constexpr int ALL_CATEGORIES_INDEX = 0;
constexpr int FIRST_FILTERED_CATEGORY_INDEX = 1;
constexpr std::array PRESET_CATEGORY_OPTIONS{
    PresetCategoryOption{automotive::DiagnosticCategory::Ignition, "Ignição (Primária & Secundária)"},
    PresetCategoryOption{automotive::DiagnosticCategory::Actuators, "Atuadores e Injetores"},
    PresetCategoryOption{automotive::DiagnosticCategory::Sensors, "Sensores do Motor"},
    PresetCategoryOption{automotive::DiagnosticCategory::CommunicationBus, "Redes de Comunicação (CAN/LIN)"},
    PresetCategoryOption{automotive::DiagnosticCategory::ChargingStarting, "Carga e Partida"},
};
constexpr int CHANNEL_SLOTS = static_cast<int>(core::SampleBatch::CHANNEL_SLOTS);
constexpr int NO_SECOND_CHANNEL = -1;

constexpr bool valid_channel(int channel) noexcept {
    return channel >= 0 && channel < CHANNEL_SLOTS;
}

} // namespace

QVariantList AutomotiveDiagnostics::getPresetCategories() const {
    QVariantList categories{"Todas as Categorias"};
    for (const auto& option : PRESET_CATEGORY_OPTIONS) {
        categories.append(option.label);
    }
    return categories;
}

QVariantList AutomotiveDiagnostics::getPresetsForCategory(int categoryIndex) const {
    QVariantList list;
    const bool all = categoryIndex == ALL_CATEGORIES_INDEX;
    if (!all && (categoryIndex < FIRST_FILTERED_CATEGORY_INDEX ||
                 categoryIndex >= FIRST_FILTERED_CATEGORY_INDEX + static_cast<int>(PRESET_CATEGORY_OPTIONS.size()))) {
        return list;
    }
    const auto& presets = automotive::PresetDatabase::get_all_presets();

    for (const auto& p : presets) {
        if (all || p.category == PRESET_CATEGORY_OPTIONS[categoryIndex - FIRST_FILTERED_CATEGORY_INDEX].category) {
            QVariantMap item;
            item["id"] = QString::fromStdString(p.id);
            item["name"] = QString::fromStdString(p.name);
            item["description"] = QString::fromStdString(p.description);
            item["help_procedure"] = QString::fromStdString(p.help_procedure);
            item["channel_count"] = static_cast<int>(p.recommended_channels);
            QStringList rec_meas;
            for (const auto& m : p.recommended_measurements) {
                rec_meas.append(QString::fromStdString(m));
            }
            item["recommended_measurements"] = rec_meas;
            list.append(item);
        }
    }
    return list;
}

QVariantList AutomotiveDiagnostics::getDiagnosticCatalog(const QString& categoryFilter, const QString& searchQuery) const {
    std::vector<automotive::DiagnosticProcedure> list;

    if (!searchQuery.trimmed().isEmpty()) {
        list = automotive::AutomotiveCatalog::search(searchQuery.toStdString());
    } else {
        list = automotive::AutomotiveCatalog::get_all_procedures();
    }

    const QString cat_filter = categoryFilter.trimmed();
    QVariantList result;
    for (const auto& proc : list) {
        if (!cat_filter.isEmpty() && cat_filter != "Todas as Categorias" && cat_filter != "All") {
            const QString cat_name = QString::fromStdString(std::string(automotive::to_string(proc.category)));
            if (!cat_name.contains(cat_filter, Qt::CaseInsensitive)) {
                continue;
            }
        }

        QVariantMap item;
        item["id"] = QString::fromStdString(proc.id);
        item["category"] = QString::fromStdString(std::string(automotive::to_string(proc.category)));
        item["subcategory"] = QString::fromStdString(proc.subcategory);
        item["name_pt"] = QString::fromStdString(proc.name_pt);
        item["name_en"] = QString::fromStdString(proc.name_en);
        item["objective"] = QString::fromStdString(proc.objective);
        item["channels_required"] = proc.channels_required;
        item["recommended_probe"] = QString::fromStdString(proc.recommended_probe);
        item["has_automated_analysis"] = proc.has_automated_analysis;
        item["has_preset"] = !proc.associated_preset_id.empty();
        item["has_reference"] = proc.has_reference();
        result.append(item);
    }
    return result;
}

QVariantMap AutomotiveDiagnostics::getProcedureDetails(const QString& procedureId) const {
    auto proc = automotive::AutomotiveCatalog::find_by_id(procedureId.toStdString());
    if (!proc.has_value()) {
        return {};
    }

    const auto& p = *proc;
    QVariantMap details;
    details["id"] = QString::fromStdString(p.id);
    details["category"] = QString::fromStdString(std::string(automotive::to_string(p.category)));
    details["subcategory"] = QString::fromStdString(p.subcategory);
    details["name_pt"] = QString::fromStdString(p.name_pt);
    details["name_en"] = QString::fromStdString(p.name_en);
    details["objective"] = QString::fromStdString(p.objective);
    details["channels_required"] = p.channels_required;
    details["recommended_probe"] = QString::fromStdString(p.recommended_probe);
    details["test_conditions"] = QString::fromStdString(p.test_conditions);
    details["physical_quantities"] = QString::fromStdString(p.physical_quantities);
    details["reference_amr_file"] = QString::fromStdString(p.reference_amr_file);
    details["help_guide_text"] = QString::fromStdString(p.help_guide_text);
    details["has_automated_analysis"] = p.has_automated_analysis;
    details["associated_preset_id"] = QString::fromStdString(p.associated_preset_id);

    // Verificar se o arquivo de referência está presente no disco
    bool ref_found = false;
    if (!p.reference_amr_file.empty()) {
        auto resolved = automotive::PresetDatabase::resolve_reference_path(p.reference_amr_file);
        ref_found = resolved.has_value();
        if (resolved.has_value()) {
            details["resolved_reference_path"] = QString::fromStdString(*resolved);
        }
    }
    details["reference_available"] = ref_found;

    return details;
}

QVariantMap AutomotiveDiagnostics::getCatalogSummary() const {
    auto s = automotive::AutomotiveCatalog::get_summary();
    QVariantMap map;
    map["total_procedures"] = static_cast<qulonglong>(s.total_procedures);
    map["ignition_count"] = static_cast<qulonglong>(s.ignition_count);
    map["actuators_count"] = static_cast<qulonglong>(s.actuators_count);
    map["sensors_count"] = static_cast<qulonglong>(s.sensors_count);
    map["bus_count"] = static_cast<qulonglong>(s.bus_count);
    map["charging_starting_count"] = static_cast<qulonglong>(s.charging_starting_count);
    map["with_preset_count"] = static_cast<qulonglong>(s.with_preset_count);
    map["with_automated_analysis_count"] = static_cast<qulonglong>(s.with_automated_analysis_count);
    map["with_reference_count"] = static_cast<qulonglong>(s.with_reference_count);
    return map;
}

QVariantMap AutomotiveDiagnostics::runIgnitionAnalysis(int channel, int polarity) {
    QVariantMap res;
    if (!valid_channel(channel)) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    auto traces = traces_ ? traces_(channel, NO_SECOND_CHANNEL) : Traces{};
    auto& samples = traces.first;
    const double sample_rate = traces.sample_rate_hz;
    const auto unit = traces.first_unit;

    if (samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = samples.empty() ? "Sem dados no canal selecionado" : "Taxa de amostragem indisponível";
        return res;
    }

    auto pol = static_cast<automotive::IgnitionPolarity>(polarity);
    auto diag = automotive::AutomotiveAnalyzer::analyze_ignition(samples, sample_rate, unit, pol);

    res["valid"] = diag.valid;
    res["polarity"] = static_cast<int>(diag.polarity);
    res["polarity_string"] = (diag.polarity == automotive::IgnitionPolarity::Negative) ? "Negativa" : "Positiva";
    res["fire_peak_voltage"] = diag.fire_peak_voltage;
    res["burn_voltage"] = diag.burn_voltage;
    res["burn_time_ms"] = diag.burn_time_ms;
    res["dwell_time_ms"] = diag.dwell_time_ms;
    res["coil_oscillations"] = diag.coil_oscillations;
    res["estimated_rpm"] = diag.estimated_rpm;
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["unit"] = QString::fromStdString(diag.unit);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    if (report_) {
        report_(res["report"].toString());
    }
    return res;
}

QVariantMap AutomotiveDiagnostics::runCrankshaftAnalysis(int channel) {
    QVariantMap res;
    if (!valid_channel(channel)) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    auto traces = traces_ ? traces_(channel, NO_SECOND_CHANNEL) : Traces{};
    auto& samples = traces.first;
    const double sample_rate = traces.sample_rate_hz;

    if (samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = samples.empty() ? "Sem dados no canal selecionado" : "Taxa de amostragem indisponível";
        return res;
    }

    auto diag = automotive::AutomotiveAnalyzer::analyze_crankshaft(samples, sample_rate);

    res["valid"] = diag.valid;
    res["detected_pattern"] = QString::fromStdString(diag.detected_pattern);
    res["missing_tooth_detected"] = diag.missing_tooth_detected;
    res["missing_tooth_index"] = static_cast<qulonglong>(diag.missing_tooth_index);
    res["engine_rpm"] = diag.engine_rpm;
    res["vpp_volts"] = diag.vpp_volts;
    res["sensor_type"] = QString::fromStdString(diag.sensor_type);
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    if (report_) {
        report_(res["report"].toString());
    }
    return res;
}

QVariantMap AutomotiveDiagnostics::runCkpCmpCorrelation(int ckp_channel, int cmp_channel) {
    QVariantMap res;
    if (!valid_channel(ckp_channel) || !valid_channel(cmp_channel)) {
        res["valid"] = false;
        res["diagnostic_summary"] = "Canais inválidos";
        return res;
    }

    auto traces = traces_ ? traces_(ckp_channel, cmp_channel) : Traces{};
    auto& ckp_samples = traces.first;
    auto& cmp_samples = traces.second;
    const double sample_rate = traces.sample_rate_hz;

    if (ckp_samples.empty() || cmp_samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["diagnostic_summary"] = ckp_samples.empty() || cmp_samples.empty()
            ? "Amostras insuficientes nos canais de correlação" : "Taxa de amostragem indisponível";
        return res;
    }

    auto corr = automotive::AutomotiveAnalyzer::correlate_ckp_cmp(ckp_samples, cmp_samples, sample_rate, ckp_channel, cmp_channel);

    res["valid"] = corr.valid;
    res["ckp_channel"] = corr.ckp_channel;
    res["cmp_channel"] = corr.cmp_channel;
    res["phase_offset_deg"] = corr.phase_offset_deg;
    res["tooth_offset"] = corr.tooth_offset;
    res["engine_rpm"] = corr.engine_rpm;
    res["in_tolerance"] = corr.in_tolerance;
    res["diagnostic_summary"] = QString::fromStdString(corr.diagnostic_summary);
    res["report"] = QString::fromStdString(corr.format_report());

    if (report_) {
        report_(res["report"].toString());
    }
    return res;
}

QVariantMap AutomotiveDiagnostics::runInjectorAnalysis(int channel, int current_channel) {
    QVariantMap res;
    if (!valid_channel(channel)) {
        res["valid"] = false;
        res["quality_assessment"] = "Canal inválido";
        return res;
    }

    const int current = valid_channel(current_channel) ? current_channel : NO_SECOND_CHANNEL;
    auto traces = traces_ ? traces_(channel, current) : Traces{};
    auto& v_samples = traces.first;
    auto& i_samples = traces.second;
    const double sample_rate = traces.sample_rate_hz;

    if (v_samples.empty() || sample_rate <= 0.0) {
        res["valid"] = false;
        res["quality_assessment"] = v_samples.empty() ? "Sem dados no canal de injeção" : "Taxa de amostragem indisponível";
        return res;
    }

    auto diag = automotive::AutomotiveAnalyzer::analyze_injector(v_samples, sample_rate, i_samples);

    res["valid"] = diag.valid;
    res["injection_time_ms"] = diag.injection_time_ms;
    res["flyback_voltage_v"] = diag.flyback_voltage_v;
    res["supply_voltage_v"] = diag.supply_voltage_v;
    res["peak_current_a"] = diag.peak_current_a;
    res["duty_cycle_percent"] = diag.duty_cycle_percent;
    res["quality_assessment"] = QString::fromStdString(diag.quality_assessment);
    res["report"] = QString::fromStdString(diag.format_report(channel));

    if (report_) {
        report_(res["report"].toString());
    }
    return res;
}

} // namespace hantek::presentation
