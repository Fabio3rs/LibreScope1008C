#include "hantek/dsp/reference_trace.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/storage/rfc_format.hpp"
#include "hantek/core/amr_parser.hpp"
#include "hantek/core/staged_output.hpp"
#include <fstream>
#include <filesystem>
#include <cmath>
#include <algorithm>

namespace hantek::dsp {

static std::string utf8_path(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

ReferenceTrace ReferenceManager::capture_from_channel(
    int channel_index,
    const core::SampleBatch& batch,
    const core::ChannelTransform& transform,
    std::string_view name)
{
    ReferenceTrace ref;
    ref.name = std::string(name);
    ref.source_description = "Captura de CH" + std::to_string(channel_index + 1) +
        " (" + std::string(core::to_string(batch.source)) + ")";
    ref.unit = transform.unit;
    ref.probe_attenuation = transform.probe_attenuation;
    for (const auto range : {core::VoltageRange::Range_400mV, core::VoltageRange::Range_2V5,
                             core::VoltageRange::Range_20V}) {
        if (transform.v_per_lsb == static_cast<float>(core::volts_per_lsb(range))) {
            ref.nominal_range = range;
            break;
        }
    }
    ref.sample_rate_hz = batch.is_sample_rate_valid() ? batch.sample_rate_hz : 0.0;

    if (channel_index >= 0 && channel_index < static_cast<int>(batch.channels.size()) &&
        batch.has_voltage_samples(channel_index)) {
        ref.samples = batch.channels[channel_index];
        ref.acquisition = ReferenceAcquisition{
            transform.cal_gain, transform.cal_zero, transform.v_per_lsb,
            transform.cal_offset, transform.inverted, batch.channel_skew_ns[channel_index]
        };
        ref.timing = ReferenceTiming{
            batch.time_quality, batch.host_timestamp_ns, batch.has_gap_before(),
            batch.gap_duration_ns
                ? std::optional{batch.gap_duration_ns} : std::nullopt
        };
    }

    ref.statistics = SignalProcessor::calculate_all_measurements(ref.samples, ref.sample_rate_hz);
    return ref;
}

std::expected<ReferenceTrace, std::string> ReferenceManager::load_rfc_file(
    const std::filesystem::path& filepath,
    core::VoltageRange fallback_range,
    double fallback_sample_rate)
{
    std::ifstream ifs(filepath, std::ios::binary);
    if (!ifs.is_open()) {
        return std::unexpected("Arquivo RFC não encontrado: " + utf8_path(filepath));
    }

    auto rfc_res = storage::RfcFormat::read(ifs);
    if (!rfc_res) {
        return std::unexpected("Erro de formato ao analisar arquivo RFC");
    }

    const auto& rfc = *rfc_res;
    ReferenceTrace ref;
    ref.name = utf8_path(filepath.stem());
    ref.source_description = "RFC: " + utf8_path(filepath.filename());
    constexpr auto MIN_NOMINAL_RANGE_CODE = static_cast<uint16_t>(core::VoltageRange::Range_400mV);
    constexpr auto MAX_NOMINAL_RANGE_CODE = static_cast<uint16_t>(core::VoltageRange::Range_20V);
    ref.nominal_range = (rfc.volt_div >= MIN_NOMINAL_RANGE_CODE && rfc.volt_div <= MAX_NOMINAL_RANGE_CODE)
        ? static_cast<core::VoltageRange>(rfc.volt_div) : fallback_range;
    ref.probe_attenuation = 1.0F;
    ref.unit = core::PhysicalUnit::Volts;
    ref.sample_rate_hz = std::isfinite(fallback_sample_rate) && fallback_sample_rate > 0.0
        ? fallback_sample_rate : 0.0;

    const float v_per_lsb = static_cast<float>(core::volts_per_lsb(ref.nominal_range));
    ref.samples.resize(rfc.num_points);

    for (size_t i = 0; i < rfc.num_points; ++i) {
        ref.samples[i] = (static_cast<float>(rfc.samples[i]) - static_cast<float>(rfc.zero_pos)) * v_per_lsb;
    }

    ref.statistics = SignalProcessor::calculate_all_measurements(ref.samples, ref.sample_rate_hz);
    return ref;
}

std::expected<void, std::string> ReferenceManager::save_rfc_file(
    const ReferenceTrace& ref,
    const std::filesystem::path& filepath)
{
    if (ref.samples.empty()) {
        return std::unexpected("Curva de referência vazia");
    }
    if (!std::ranges::all_of(ref.samples, [](float sample) { return std::isfinite(sample); })) {
        return std::unexpected("O formato RFC não preserva lacunas na curva de referência");
    }
    if (ref.samples.size() > storage::RfcWaveform::kMaxPoints) {
        return std::unexpected(
            "A referência excede o limite de amostras do formato RFC");
    }
    double volts_per_unit = 1.0;
    if (ref.unit == core::PhysicalUnit::Millivolts) {
        constexpr double VOLTS_PER_MILLIVOLT = 0.001;
        volts_per_unit = VOLTS_PER_MILLIVOLT;
    } else if (ref.unit == core::PhysicalUnit::Kilovolts) {
        constexpr double VOLTS_PER_KILOVOLT = 1000.0;
        volts_per_unit = VOLTS_PER_KILOVOLT;
    } else if (ref.unit != core::PhysicalUnit::Volts) {
        return std::unexpected("O formato RFC só aceita referências de tensão");
    }

    storage::RfcWaveform rfc;
    rfc.num_points = static_cast<uint32_t>(ref.samples.size());
    rfc.volt_div = static_cast<uint16_t>(ref.nominal_range);
    rfc.samples.resize(rfc.num_points);

    // RFC imports apply the encoded ADC range and have no probe factor.
    const double volts_per_lsb = core::volts_per_lsb(ref.nominal_range);
    constexpr double MAX_EXPORT_ADC_CODE = 4095.0;
    const double zero_code = static_cast<double>(rfc.zero_pos);

    for (size_t i = 0; i < rfc.num_points; ++i) {
        const double raw = std::round(zero_code + ref.samples[i] * volts_per_unit / volts_per_lsb);
        if (raw < 0.0 || raw > MAX_EXPORT_ADC_CODE) {
            return std::unexpected(
                "A tensão da referência excede a faixa selecionada para RFC");
        }
        rfc.samples[i] = static_cast<int16_t>(raw);
    }

    core::StagedOutput staging;
    if (!staging.prepare(filepath, true)) {
        return std::unexpected("Falha ao preparar arquivo temporário para RFC");
    }
    std::ofstream ofs(staging.file(), std::ios::binary);
    if (!ofs.is_open()) {
        return std::unexpected("Falha ao abrir arquivo para escrita: " + utf8_path(filepath));
    }

    auto written = storage::RfcFormat::write(ofs, rfc);
    if (!written) {
        return std::unexpected("Erro de formato ao escrever RFC");
    }
    ofs.close();
    if (!ofs) {
        return std::unexpected("Falha de I/O ao fechar o arquivo RFC");
    }
    if (!staging.publish(filepath, true)) {
        return std::unexpected("Falha ao substituir o arquivo RFC");
    }

    return {};
}

std::expected<ReferenceTrace, std::string> ReferenceManager::load_from_amr_file(
    const std::filesystem::path& filepath,
    int channel_index,
    double fallback_sample_rate)
{
    auto doc_res = core::AmrParser::parse_file(filepath);
    if (!doc_res) {
        return std::unexpected("Falha ao analisar arquivo AMR: " + utf8_path(filepath));
    }

    const auto& doc = *doc_res;
    if (channel_index < 0 || static_cast<size_t>(channel_index) >= doc.channels.size()) {
        return std::unexpected("Canal inválido no arquivo AMR");
    }

    ReferenceTrace ref;
    ref.name = "REF_" + utf8_path(filepath.stem()) + "_CH" + std::to_string(channel_index + 1);
    ref.source_description = "AMR: " + utf8_path(filepath.filename()) + " (CH" + std::to_string(channel_index + 1) + ")";
    ref.samples = doc.channels[channel_index].samples;
    ref.sample_rate_hz = std::isfinite(fallback_sample_rate) && fallback_sample_rate > 0.0
        ? fallback_sample_rate : 0.0;
    ref.unit = core::PhysicalUnit::Volts;
    ref.nominal_range = core::VoltageRange::Range_20V;

    ref.statistics = SignalProcessor::calculate_all_measurements(ref.samples, ref.sample_rate_hz);
    return ref;
}

} // namespace hantek::dsp
