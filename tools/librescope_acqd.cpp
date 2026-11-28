#include <algorithm>
#include <iostream>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <string_view>
#include <string>
#include <vector>
#include <memory>
#include <csignal>
#include <atomic>
#include <thread>
#include <chrono>
#include <iomanip>
#include <optional>
#include <condition_variable>
#include <mutex>

#include "hantek/core/device.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/service/acquisition_options.hpp"
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/file_sync.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/storage/scope_csv.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/protocol/packets.hpp"
#include "vendor/json11/json11.hpp"

namespace {

std::atomic<bool> g_running{true};

void signal_handler(int) {
    g_running = false;
}

template<typename T>
bool parse_number(std::string_view text, T& number) {
    if (text.starts_with('+')) {
        text.remove_prefix(1);
        if (text.starts_with('-')) return false;
    }
    if (text.empty()) return false;
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end;
}

template<typename T>
bool parse_nonnegative(std::string_view text, T& number) {
    return !text.starts_with('-') && parse_number(text, number);
}

int verify_capture(const std::filesystem::path& capture_path, std::ostream& errors,
                   std::optional<uint64_t> expected_blocks = std::nullopt, uint64_t expected_gaps = 0) {
    using hantek::recording::CaptureReader;
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    auto rd_open = reader.open(capture_path);
    if (!rd_open) {
        errors << "[ERRO] Falha ao abrir arquivo para validacao: " << to_string(rd_open.error()) << "\n";
        return 1;
    }

    auto batches_res = reader.verify_remaining();
    if (batches_res && expected_gaps) {
        errors << "[FALHA] Marcacao de lacuna ausente no arquivo.\n";
        return 1;
    }
    const bool recorded_gaps = !batches_res && batches_res.error() == hantek::recording::ReadError::SequenceGap &&
        reader.gaps_detected() == expected_gaps && !reader.acquisition_errors().first_sequence;
    if (!batches_res && !recorded_gaps) {
        errors << "[FALHA] Verificacao do arquivo: " << to_string(batches_res.error())
               << ", blocos com estrutura e payload validados: " << reader.valid_blocks_read() << "\n";
        if (reader.gaps_detected()) errors << "Gaps de sequencia: " << reader.gaps_detected() << "\n";
        const auto& flags = reader.acquisition_errors();
        if (flags.first_sequence)
            errors << "Flags de aquisicao: primeira sequencia " << *flags.first_sequence
                   << ", overruns: " << flags.overruns << ", blocos marcados como truncados: " << flags.truncated_blocks
                   << ", erros de hardware: " << flags.hardware_errors << "\n";
        return 1;
    }

    if (reader.valid_blocks_read() == 0) {
        errors << "[FALHA] Cabecalho valido, mas o arquivo nao contem blocos de amostras.\n";
        return 1;
    }
    if (expected_blocks && reader.valid_blocks_read() != *expected_blocks) {
        errors << "[FALHA] Contagem de blocos divergente: esperados " << *expected_blocks
               << ", encontrados " << reader.valid_blocks_read() << "\n";
        return 1;
    }
    std::cout << (recorded_gaps ? "[GRAVACAO COM LACUNAS] CRCs validos. Lacunas registradas na aquisicao.\n" :
                                  "[VALIDACAO OK] Estrutura, sequencia e CRC dos blocos presentes verificados.\n")
              << "Blocos Lidos e Validados: " << reader.valid_blocks_read() << "\n"
              << "Blocos Corrompidos:       " << reader.corrupted_blocks_count() << "\n"
              << "Gaps Identificados:       " << reader.gaps_detected() << "\n"
              << "Truncamento Anomalo:      " << (reader.is_truncated() ? "Sim" : "Nao") << "\n";
    if (reader.has_completion_trailer()) {
        std::cout << "Trailer de Conclusao:     Sim (Fechamento: "
                  << to_string(static_cast<hantek::recording::ClosureReason>(reader.completion_trailer()->closure_reason)) << ")\n";
    }
    return 0;
}

int report_scope_csv_error(hantek::storage::ScopeCsvError error) {
    using hantek::storage::ScopeCsvError;
    switch (error) {
    case ScopeCsvError::OpenFailed: std::cerr << "[ERRO] Nao foi possivel abrir o CSV.\n"; break;
    case ScopeCsvError::InvalidHeader: std::cerr << "[ERRO] Cabecalho CSV do Scope.exe invalido.\n"; break;
    case ScopeCsvError::InvalidSample: std::cerr << "[ERRO] Amostra CSV invalida.\n"; break;
    case ScopeCsvError::SampleCountMismatch: std::cerr << "[ERRO] Contagem de amostras difere de #SIZE.\n"; break;
    case ScopeCsvError::ReadFailed: std::cerr << "[ERRO] Falha durante a leitura do CSV.\n"; break;
    case ScopeCsvError::TooFewSamples: std::cerr << "[ERRO] O CSV compativel requer duas ou mais amostras.\n"; break;
    case ScopeCsvError::IncompatibleScale: std::cerr << "[ERRO] Amostra ou escala fora da faixa de representacao do Scope.exe.\n"; break;
    case ScopeCsvError::IncompatibleClock: std::cerr << "[ERRO] CLOCK fora da tabela de bases de tempo do Scope.exe.\n"; break;
    }
    return 1;
}

int convert_scope_csv(const std::filesystem::path& source, const std::filesystem::path& destination) {
    std::ifstream input(source, std::ios::binary);
    if (!input) return report_scope_csv_error(hantek::storage::ScopeCsvError::OpenFailed);
    hantek::core::StagedOutput staged;
    if (staged.prepare(destination)) {
        std::ofstream output(staged.file(), std::ios::binary);
        if (output) {
            const auto capture = hantek::storage::parse_scope_csv(input, &output);
            if (!capture) return report_scope_csv_error(capture.error());
            output.close();
            if (output && staged.publish(destination)) return 0;
        }
    }
    std::cerr << "[ERRO] Nao foi possivel criar um novo CSV no destino.\n";
    return 1;
}

int inspect_scope_csv(const std::filesystem::path& path) {
    const auto capture = hantek::storage::read_scope_csv(path);
    if (!capture) return report_scope_csv_error(capture.error());
    const auto [low, high] = std::ranges::minmax(capture->samples);
    using json11::Json;
    std::cout << Json(Json::object{{"format", "scope_csv"},
        {"clock_setting_seconds_per_division", capture->clock_setting_seconds},
        {"sample_rate_hz", nullptr}, {"probe_index", static_cast<double>(capture->probe_index)},
        {"volt_div_index", static_cast<double>(capture->volt_div_index)},
        {"samples", std::to_string(capture->samples.size())}, {"minimum_volts", low},
        {"maximum_volts", high}}).dump() << '\n';
    return 0;
}

int inspect_capture(const std::filesystem::path& path) {
    using namespace hantek::recording;
    using json11::Json;
    CaptureReader reader;
    if (auto result = reader.open(path); !result) {
        std::cerr << "[ERRO] Cabecalho LSREC: " << to_string(result.error()) << '\n';
        return 1;
    }
    const auto& h = reader.header();
    const bool extended = has_extended_capture_header(h.version);
    const bool raw = extended && h.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    Json::object result{{"version", static_cast<int>(h.version)}, {"storage", raw ? "raw" : "volts"},
        {"channel_mask", h.active_channels_mask}, {"channels", h.channel_count},
        {"start_timestamp_ns", std::to_string(h.start_timestamp_ns)}, {"sample_rate_hz", h.sample_rate_hz},
        {"channel_rate_hz", nullptr}, {"channel_ranges", nullptr}, {"first_sequence", nullptr}};
    if (raw) result["raw_conversion"] = reader.transform_extension() ? "stored_channel_transforms" :
        (h.reserved_flags & HAS_CHANNEL_RANGES) ? "nominal_channel_ranges" : "legacy_nominal_20v";
    if (extended && (h.reserved_flags & HAS_CHANNEL_RATE)) result["channel_rate_hz"] = double(h.channel_rate_hz);
    if (extended && (h.reserved_flags & HAS_FIRST_SEQUENCE)) result["first_sequence"] = std::to_string(h.first_sequence);
    if (extended && (h.reserved_flags & HAS_CHANNEL_RANGES)) {
        Json::object ranges;
        for (size_t ch = 0; ch < h.channel_ranges.size(); ++ch) {
            const auto code = h.channel_ranges[ch];
            if (code) ranges[std::to_string(ch + 1)] = code == 1 ? "400mV" : code == 2 ? "2.5V" : "20V";
        }
        result["channel_ranges"] = std::move(ranges);
    }
    std::cout << Json(std::move(result)).dump() << '\n';
    return 0;
}

int inspect_usb(bool include_calibration) {
    using hantek::core::to_string;
    using json11::Json;
    hantek::backends::UsbDevice device;
    const auto report_error = [](std::string_view operation, hantek::core::DeviceError error) {
        std::cerr << operation << ": " << to_string(error) << '\n';
        return 1;
    };
    if (auto opened = device.open_for_diagnostics(); !opened) return report_error("USB", opened.error());
    const auto version = device.read_arm_version();
    if (!version) return report_error("Firmware ARM", version.error());
    const auto calibration = device.read_cal_temperature();
    if (!calibration) return report_error("Temperatura de calibracao", calibration.error());
    const auto temperature = device.read_temperature();
    if (!temperature) return report_error("Temperatura", temperature.error());
    const auto info = device.get_device_info();
    if (!info) return report_error("Identificacao USB", info.error());
    Json::object diagnostic{
        {"vid", int(info->vid)}, {"pid", int(info->pid)},
        {"firmware_arm", info->firmware_version},
        {"serial_number", info->serial_number.empty() ? Json() : Json(info->serial_number)},
        {"calibration_temperature_word", int(*calibration)},
        {"temperature_protocol_value", *temperature}
    };
    if (include_calibration) {
        const auto tables = device.read_factory_calibration();
        if (!tables) return report_error("Tabelas de calibracao", tables.error());
        const auto hex = [](std::span<const uint8_t> bytes) {
            constexpr char digits[] = "0123456789abcdef";
            std::string encoded;
            encoded.reserve(2 * bytes.size());
            for (const auto byte : bytes) {
                encoded.push_back(digits[byte >> 4]);
                encoded.push_back(digits[byte & 0xf]);
            }
            return encoded;
        };
        diagnostic["factory_offset_hex"] = hex(tables->offset_bytes);
        diagnostic["factory_amplitude_hex"] = hex(tables->amplitude_bytes);
    }
    std::cout << Json(std::move(diagnostic)).dump() << '\n';
    return 0;
}

int scan_gaps(const std::filesystem::path& path) {
    using namespace hantek::recording;
    using json11::Json;
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    if (auto opened = reader.open(path); !opened) {
        std::cerr << to_string(opened.error()) << '\n';
        return 1;
    }
    uint64_t windows = 0, gaps = 0, readable_samples = 0;
    std::optional<uint64_t> previous_time_ns;
    const auto report = [&](const CaptureGap& gap, std::optional<uint64_t> resumed_time_ns) {
        auto decimal = [](std::optional<uint64_t> value) { return value ? Json(std::to_string(*value)) : Json(); };
        auto seconds = [](std::optional<uint64_t> ns) { return ns ? Json(static_cast<double>(*ns) / 1e9) : Json(); };
        std::optional<uint64_t> missing_blocks;
        if (gap.expected_sequence && gap.resumed_sequence && *gap.resumed_sequence > *gap.expected_sequence)
            missing_blocks = *gap.resumed_sequence - *gap.expected_sequence;
        std::optional<std::string> block_time_delta_ns;
        if (previous_time_ns && resumed_time_ns) {
            const auto before = *previous_time_ns;
            const auto after = *resumed_time_ns;
            block_time_delta_ns = after >= before ? std::to_string(after - before)
                                                  : "-" + std::to_string(before - after);
        }
        std::cout << Json(Json::object{{"event", "gap"}, {"reason", std::string(to_string(gap.reason))},
            {"begin_offset", std::to_string(gap.begin_offset)}, {"end_offset", std::to_string(gap.end_offset)},
            {"sample_boundary_index", std::to_string(readable_samples)},
            {"previous_block_time_s", seconds(previous_time_ns)},
            {"resumed_block_time_s", seconds(resumed_time_ns)},
            {"previous_block_time_ns", decimal(previous_time_ns)}, {"resumed_block_time_ns", decimal(resumed_time_ns)},
            {"block_time_delta_ns", block_time_delta_ns ? Json(*block_time_delta_ns) : Json()},
            {"expected_sequence", decimal(gap.expected_sequence)}, {"resumed_sequence", decimal(gap.resumed_sequence)},
            {"missing_sequence_count", decimal(missing_blocks)}}).dump() << '\n';
        ++gaps;
    };
    for (;;) {
        std::optional<CaptureGap> gap;
        auto window = reader.read_next_header_recovering([&](const CaptureGap& found) { gap = found; });
        const auto time_ns = window ? std::optional(static_cast<uint64_t>(window->timestamp_ns)) : std::nullopt;
        if (gap) report(*gap, time_ns);
        if (window) {
            previous_time_ns = time_ns;
            readable_samples += window->points_per_channel;
            ++windows;
            continue;
        }
        if (window.error() != ReadError::EndOfFile) {
            std::cerr << to_string(window.error()) << '\n';
            return 1;
        }
        std::cout << Json(Json::object{{"event", "summary"}, {"readable_blocks", std::to_string(windows)},
            {"gap_regions", std::to_string(gaps)}}).dump() << '\n';
        return 0;
    }
}

int audit_capture(const std::filesystem::path& path) {
    using namespace hantek::recording;
    using json11::Json;
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    if (auto opened = reader.open(path); !opened) {
        std::cerr << "[ERRO] Falha ao abrir arquivo para auditoria: " << to_string(opened.error()) << '\n';
        return 1;
    }
    auto report = reader.audit_integrity();
    Json::object out{
        {"status", std::string(to_string(report.status))},
        {"total_blocks", std::to_string(report.total_blocks_found)},
        {"total_samples_per_channel", std::to_string(report.total_samples_per_channel)},
        {"gaps_detected", std::to_string(report.gaps_detected)},
        {"corrupted_blocks", std::to_string(report.corrupted_blocks_count)},
        {"is_truncated", report.is_truncated},
        {"has_completion_trailer", report.has_completion_trailer},
        {"has_terminal_gap", report.has_terminal_gap},
        {"diagnostic_message", report.diagnostic_message},
        {"demonstrated_guarantees", report.demonstrated_guarantees}
    };
    if (report.closure_reason) {
        out["closure_reason"] = std::string(to_string(*report.closure_reason));
    }
    if (report.trailer_total_blocks) {
        out["trailer_total_blocks"] = std::to_string(*report.trailer_total_blocks);
    }
    if (report.trailer_overruns) {
        out["trailer_overruns"] = std::to_string(*report.trailer_overruns);
    }
    if (report.first_verified_sequence)
        out["first_verified_sequence"] = std::to_string(*report.first_verified_sequence);
    if (report.last_verified_sequence)
        out["last_verified_sequence"] = std::to_string(*report.last_verified_sequence);
    if (report.first_verified_timestamp_ns)
        out["first_verified_timestamp_ns"] = std::to_string(*report.first_verified_timestamp_ns);
    if (report.last_verified_timestamp_ns)
        out["last_verified_timestamp_ns"] = std::to_string(*report.last_verified_timestamp_ns);
    out["max_verified_block_interval_ns"] = std::to_string(report.max_verified_block_interval_ns);
    out["block_timestamp_regressions"] = std::to_string(report.block_timestamp_regressions);
    out["max_block_timestamp_regression_ns"] = std::to_string(report.max_block_timestamp_regression_ns);
    out["estimated_host_time_regressions"] = std::to_string(report.estimated_host_time_regressions);
    out["max_estimated_host_time_regression_ns"] = std::to_string(report.max_estimated_host_time_regression_ns);
    if (report.last_estimated_sample_host_time_ns)
        out["last_estimated_sample_host_time_ns"] = std::to_string(*report.last_estimated_sample_host_time_ns);
    if (report.max_interval_end_sequence)
        out["max_interval_end_sequence"] = std::to_string(*report.max_interval_end_sequence);
    if (report.max_interval_end_timestamp_ns)
        out["max_interval_end_timestamp_ns"] = std::to_string(*report.max_interval_end_timestamp_ns);
    if (const auto& identity = reader.segment_identity()) {
        out["session_uuid"] = format_session_uuid(identity->session_uuid);
        out["segment_index"] = static_cast<double>(identity->index);
    }
    std::cout << Json(std::move(out)).dump() << '\n';
    return (report.status == CaptureIntegrityStatus::Complete ||
            report.status == CaptureIntegrityStatus::InterruptedRecoverable) ? 0 : 1;
}

int recover_file(const std::filesystem::path& in_path, const std::filesystem::path& out_path) {
    using namespace hantek::recording;
    using json11::Json;
    auto res = recover_capture(in_path, out_path);
    if (!res) {
        std::cerr << "[ERRO] Falha na recuperacao: " << hantek::core::to_string(res.error()) << '\n';
        return 1;
    }
    const auto& r = *res;
    Json::object out{
        {"success", r.success},
        {"valid_blocks_recovered", std::to_string(r.valid_blocks_recovered)},
        {"corrupted_blocks_discarded", std::to_string(r.corrupted_blocks_discarded)},
        {"gaps_detected", std::to_string(r.gaps_detected)},
        {"total_samples_per_channel", std::to_string(r.total_samples_per_channel)},
        {"original_status", std::string(to_string(r.original_status))},
        {"input_file", in_path.string()},
        {"output_file", out_path.string()},
        {"message", r.message}
    };
    if (r.gaps_detected != 0) {
        out["gap_duration_ns"] = Json();
    }
    std::cout << Json(std::move(out)).dump() << '\n';
    return r.success ? 0 : 1;
}

void print_help(const char* prog) {
    std::cout << "LibreScope 1008C - Servico Headless de Aquisicao e Datalogging\n"
              << "Uso: " << prog << " [opcoes]\n\n"
              << "Opcoes:\n"
              << "  --device <sim|usb>        Backend de aquisicao (padrao: sim)\n"
              << "  --output <arquivo.lsrec>   Arquivo de gravacao binaria (padrao: capture.lsrec)\n"
              << "  --overwrite               Permite substituir um arquivo de saida existente\n"
              << "  --duration <segundos>     Duracao da gravacao em segundos (0 = continuo; padrao: 5)\n"
              << "  --samples <quantidade>    Limite maximo de amostras por canal (0 = ilimitado)\n"
              << "  --rate <0.." << hantek::core::selectable_sample_rates.size() - 1 << ">             Indice da taxa (padrao: 3, ou 10 em USB continuo)\n"
              << "  --describe-rate           Mostra em JSON a taxa do modo e dos canais selecionados, sem gravar\n"
              << "                            USB triggered: a taxa vale dentro da janela. No indice 0 foram\n"
              << "                            observados pulsos encurtados no CH1 a 2,4 MSa/s, tambem no software original.\n"
              << "  --channels <1..8>         Quantidade de canais ativos a partir do CH1 (padrao: 4)\n"
              << "  --channel-mask <1..255>   Mascara decimal de canais; bit 0 = CH1, bit 7 = CH8\n"
              << "  --range CH=FAIXA          Canal USB numerico (1..8), ex.: --range 1=20V\n"
              << "                            Faixas: 400mV, 2.5V ou 20V (padrao)\n"
              << "  --probe CH=PROBE          Ponta / transdutor (1X, 10X, 20:1, CC-65, etc.)\n"
              << "  --invert CH               Inverte sinal e ajusta a borda do trigger no canal\n"
              << "  --mode <triggered|roll|scan> USB: triggered usa taxas 0..9, roll 8..10, scan 10\n"
              << "  --single                  Em Triggered, encerra apos a primeira janela recebida\n"
              << "                            Em USB, aguarda disparo por padrao; --trigger auto permite forcar\n"
              << "  --trigger <auto|normal>   USB triggered: auto permite disparo apos 500 ms, normal aguarda\n"
              << "  --trigger-edge <rising|falling>  Borda do disparo USB (padrao rising)\n"
              << "  --trigger-channel <1..8>  Canal ativo para disparo USB (padrao: primeiro ativo)\n"
              << "  --trigger-level <volts>   Nivel nominal de disparo USB no canal selecionado (padrao 0 V)\n"
              << "  --pre-trigger <0..100>    Posicao percentual em USB triggered (padrao 50; taxa 0 fixa em 50)\n"
              << "  --storage <volts|raw>     Amostras em volts ou contagens ADC (raw requer USB)\n"
              << "  --rotate-bytes N          Rotaciona entre blocos apos atingir N bytes de dados\n"
              << "  --rotate-seconds N        Rotaciona entre blocos apos N segundos por segmento\n"
              << "  --disk-reserve-bytes N    Reserva N bytes livres em disco durante a gravacao\n"
              << "  --usb-timing              Mede A2 e, em Roll/Scan, consultas e drenagens USB\n"
              << "  --queue-blocks N          Blocos em espera para o gravador (2..4096, padrao 64)\n"
              << "  --queue-policy <stop|drop|block> Em fila cheia: para (padrao), descarta com lacuna ou aguarda vaga\n"
              << "  --flush-ms N              Intervalo de flush do buffer C (1..60000, padrao 250)\n"
              << "  --sync-on-close           Solicita sincronizacao de cada arquivo ao fechar\n"
              << "  --sim-ch1-hz HZ           Frequencia da senoide CH1 no simulador\n"
              << "  --no-trailer              Desativa o trailer verificavel (habilitado por padrao)\n"
              << "  --audit <arquivo>         Audita integridade e encerramento do arquivo LSREC (JSON)\n"
              << "  --recover <in> --recover-out <out>  Recupera dados validos preservando arquivo original\n"
              << "  --verify-file <arquivo> [--expect-blocks N]  Verifica um arquivo e a contagem informada\n"
              << "  --inspect-file <arquivo>   Le o cabecalho LSREC e mostra os metadados em JSON\n"
              << "  --inspect-scope-csv <arquivo> Audita amostras e metadados de CSV nativo Scope.exe (JSON)\n"
              << "  --convert-scope-csv <entrada> <saida> Cria um CSV compativel com o Scope.exe 1.0.30\n"
              << "  --inspect-usb [--calibration] Le diagnosticos USB e, opcionalmente, tabelas brutas (JSON)\n"
              << "  --scan-gaps <arquivo>      Localiza lacunas e retoma a leitura no proximo bloco valido (JSONL)\n"
              << "  --verify                  Verifica estrutura, sequencia e CRC apos a gravacao\n"
              << "  --serve NAME DIR          Serve local control requests and record to existing DIR\n"
              << "  --rpc-schema              Print the binary RPC contracts as JSON for external tools\n"
              << "  --help                    Exibe esta ajuda\n";
}

} // namespace

namespace {
// Fills `o` from the CLI arguments. Returns an exit code when the run must not
// start (invalid arguments or --help).
std::optional<int> parse_acquisition_options(int argc, char** argv, hantek::service::AcquisitionOptions& o,
                                             std::ostream& errors) {
    using hantek::core::SampleRateCode;
    auto& device_type = o.device_type;
    auto& output_path = o.output_path;
    auto& duration_sec = o.duration_sec;
    auto& max_samples = o.max_samples;
    auto& rate_specified = o.rate_specified;
    auto& rate_code = o.rate_code;
    auto& channel_count = o.channel_count;
    auto& count_specified = o.count_specified;
    auto& channel_mask = o.channel_mask;
    auto& channel_settings = o.channel_settings;
    auto& probe_units = o.probe_units;
    auto& ranges_specified = o.ranges_specified;
    auto& inverted_channels_mask = o.inverted_channels_mask;
    auto& acq_mode_str = o.acq_mode_str;
    auto& trigger = o.trigger;
    auto& trigger_edge = o.trigger_edge;
    auto& trigger_channel = o.trigger_channel;
    auto& trigger_level = o.trigger_level;
    auto& pre_trigger = o.pre_trigger;
    auto& storage = o.storage;
    auto& verify_after_run = o.verify_after_run;
    auto& creation = o.creation;
    auto& describe_rate = o.describe_rate;
    auto& usb_timing = o.usb_timing;
    auto& single_mode = o.single_mode;
    auto& record = o.record;
    auto& write_trailer = o.write_trailer;
    auto& sync_on_close = o.sync_on_close;
    auto& rotate_bytes = o.rotate_bytes;
    auto& rotate_seconds = o.rotate_seconds;
    auto& disk_reserve_bytes = o.disk_reserve_bytes;
    auto& sim_ch1_hz = o.sim_ch1_hz;
    auto& queue_policy = o.queue_policy;
    auto& queue_blocks = o.queue_blocks;
    auto& flush_ms = o.flush_ms;
    bool help = false;
    constexpr std::array<std::string_view, 24> options{
        "--range", "--trigger-level",
        "--channel-mask", "--trigger-edge", "--trigger-channel",
        "--device", "--output", "--duration", "--samples", "--rate", "--channels", "--mode", "--storage", "--trigger", "--pre-trigger",
        "--probe", "--invert", "--queue-policy", "--queue-blocks", "--flush-ms", "--rotate-bytes", "--rotate-seconds", "--disk-reserve-bytes", "--sim-ch1-hz"
    };
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--describe-rate") {
            describe_rate = true;
            continue;
        }
        if (arg == "--help") {
            help = true;
            continue;
        }
        if (arg == "--verify") {
            verify_after_run = true;
            continue;
        }
        if (arg == "--overwrite") {
            creation = hantek::recording::CaptureCreation::Replace;
            continue;
        }
        if (arg == "--usb-timing") {
            usb_timing = true;
            continue;
        }
        if (arg == "--single") {
            single_mode = true;
            continue;
        }
        if (arg == "--no-record" || arg == "--preview-only") {
            record = false;
            continue;
        }
        if (arg == "--sync-on-close") {
            sync_on_close = true;
            continue;
        }
        if (arg == "--trailer" || arg == "--no-trailer") {
            write_trailer = arg == "--trailer";
            continue;
        }
        if (std::ranges::find(options, arg) == options.end()) {
            errors << "Opcao desconhecida: " << arg << "\n";
            return 1;
        }
        if (++i == argc || !*argv[i] || std::string_view(argv[i]).starts_with("--")) {
            errors << "Valor ausente para " << arg << "\n";
            return 1;
        }
        const std::string_view value(argv[i]);
        bool valid = true;
        if (arg == "--device") {
            valid = value == "sim" || value == "usb";
            device_type = value;
        } else if (arg == "--range") {
            valid = value.size() > 2 && value[1] == '=' && value[0] >= '1' && value[0] <= '8';
            if (valid) {
                const unsigned ch = value[0] - '1';
                const auto range = value.substr(2);
                using hantek::core::VoltageRange;
                if (range == "400mV") channel_settings[ch].range = VoltageRange::Range_400mV;
                else if (range == "2.5V") channel_settings[ch].range = VoltageRange::Range_2V5;
                else if (range == "20V") channel_settings[ch].range = VoltageRange::Range_20V;
                else valid = false;
                ranges_specified |= 1u << ch;
            }
        } else if (arg == "--probe") {
            valid = value.size() > 2 && value[1] == '=' && value[0] >= '1' && value[0] <= '8';
            if (valid) {
                const unsigned ch = value[0] - '1';
                const auto probe_str = value.substr(2);
                if (auto ptype = hantek::calibration::probe_type_from_string(probe_str)) {
                    const auto spec = hantek::calibration::get_standard_probe(*ptype);
                    channel_settings[ch].probe_attenuation = spec.scale_factor;
                    probe_units[ch] = spec.unit;
                } else valid = false;
            }
        } else if (arg == "--invert") {
            valid = value.size() == 1 && value[0] >= '1' && value[0] <= '8';
            if (valid) {
                const unsigned ch = value[0] - '1';
                inverted_channels_mask |= (1u << ch);
            }
        } else if (arg == "--output") {
            output_path = value;
        } else if (arg == "--mode") {
            valid = value == "triggered" || value == "roll" || value == "scan";
            acq_mode_str = value;
        } else if (arg == "--trigger") {
            valid = value == "auto" || value == "normal" || value == "single";
            if (value == "single") {
                single_mode = true;
                trigger = "normal";
            } else {
                trigger = value;
            }
        } else if (arg == "--trigger-channel") {
            unsigned channel{};
            valid = parse_nonnegative(value, channel) && channel >= 1 && channel <= 8;
            trigger_channel = channel;
        } else if (arg == "--trigger-level") {
            float level{};
            valid = parse_number(value, level) && std::isfinite(level);
            trigger_level = level;
        } else if (arg == "--trigger-edge") {
            valid = value == "rising" || value == "falling";
            trigger_edge = value == "falling" ? hantek::core::TriggerSlope::Falling : hantek::core::TriggerSlope::Rising;
        } else if (arg == "--pre-trigger") {
            unsigned percent{};
            valid = parse_nonnegative(value, percent) && percent <= 100;
            pre_trigger = percent;
        } else if (arg == "--storage") {
            valid = value == "volts" || value == "raw";
            storage = value == "raw" ? hantek::recording::SampleStorageFormat::RawAdc12_Int16
                                     : hantek::recording::SampleStorageFormat::Float32_Volts;
        } else if (arg == "--rate") {
            size_t index{};
            valid = parse_nonnegative(value, index) && index < hantek::core::selectable_sample_rates.size();
            if (valid) rate_code = hantek::core::selectable_sample_rates[index];
            rate_specified = true;
        } else if (arg == "--samples") {
            valid = parse_nonnegative(value, max_samples);
        } else if (arg == "--channels") {
            count_specified = true;
            valid = parse_nonnegative(value, channel_count) && channel_count >= 1 && channel_count <= 8;
        } else if (arg == "--channel-mask") {
            valid = parse_nonnegative(value, channel_mask) && channel_mask != 0;
        } else if (arg == "--duration") {
            valid = parse_nonnegative(value, duration_sec) && std::isfinite(duration_sec);
        } else if (arg == "--rotate-bytes") {
            valid = parse_nonnegative(value, rotate_bytes) && rotate_bytes > 0;
        } else if (arg == "--rotate-seconds") {
            valid = parse_nonnegative(value, rotate_seconds) && rotate_seconds > 0 &&
                    rotate_seconds <= static_cast<uint64_t>(std::chrono::seconds::max().count());
        } else if (arg == "--disk-reserve-bytes") {
            uint64_t bytes = 0;
            valid = parse_nonnegative(value, bytes);
            if (valid) disk_reserve_bytes = bytes;
        } else if (arg == "--sim-ch1-hz") {
            float hz = 0;
            valid = parse_number(value, hz) && std::isfinite(hz) && hz > 0;
            if (valid) sim_ch1_hz = hz;
        } else if (arg == "--queue-blocks") {
            valid = parse_nonnegative(value, queue_blocks) &&
                    queue_blocks >= hantek::recording::RecordingQueue::min_capacity &&
                    queue_blocks <= hantek::recording::RecordingQueue::max_capacity_limit;
        } else if (arg == "--flush-ms") {
            valid = parse_nonnegative(value, flush_ms) && flush_ms >= 1 && flush_ms <= 60'000;
        } else if (arg == "--queue-policy") {
            if (value == "stop") {
                queue_policy = hantek::recording::QueueOverflowPolicy::StopOnOverflow;
            } else if (value == "drop") {
                queue_policy = hantek::recording::QueueOverflowPolicy::DropAndRecordGap;
            } else if (value == "block") {
                queue_policy = hantek::recording::QueueOverflowPolicy::BlockProducer;
            } else {
                valid = false;
            }
        }
        if (!valid) {
            errors << "Valor invalido para " << arg << ": " << value << "\n";
            return 1;
        }
    }
    if (help) {
        print_help(argv[0]);
        return 0;
    }
    return std::nullopt;
}
} // namespace

int hantek::service::run_acquisition(int argc, char** argv, std::atomic_bool& running, Preview* preview,
                                    std::ostream& errors, std::stop_token stop,
                                    std::unique_ptr<protocol::ITransport> usb_transport) {
    AcquisitionOptions options;
    if (const auto exit_code = parse_acquisition_options(argc, argv, options, errors)) return *exit_code;
    return run_acquisition(std::move(options), running, preview, errors, stop, std::move(usb_transport));
}

int hantek::service::run_acquisition(AcquisitionOptions o, std::atomic_bool& running, Preview* preview,
                                    std::ostream& errors, std::stop_token stop,
                                    std::unique_ptr<protocol::ITransport> usb_transport) {
    using hantek::core::SampleRateCode;
    auto& device_type = o.device_type;
    auto& output_path = o.output_path;
    auto& duration_sec = o.duration_sec;
    auto& max_samples = o.max_samples;
    auto& rate_specified = o.rate_specified;
    auto& rate_code = o.rate_code;
    auto& channel_count = o.channel_count;
    auto& count_specified = o.count_specified;
    auto& channel_mask = o.channel_mask;
    auto& channel_settings = o.channel_settings;
    auto& probe_units = o.probe_units;
    auto& ranges_specified = o.ranges_specified;
    auto& inverted_channels_mask = o.inverted_channels_mask;
    auto& acq_mode_str = o.acq_mode_str;
    auto& trigger = o.trigger;
    auto& trigger_edge = o.trigger_edge;
    auto& trigger_channel = o.trigger_channel;
    auto& trigger_level = o.trigger_level;
    auto& pre_trigger = o.pre_trigger;
    auto& storage = o.storage;
    auto& verify_after_run = o.verify_after_run;
    auto& creation = o.creation;
    auto& describe_rate = o.describe_rate;
    auto& usb_timing = o.usb_timing;
    auto& single_mode = o.single_mode;
    auto& record = o.record;
    auto& write_trailer = o.write_trailer;
    auto& sync_on_close = o.sync_on_close;
    auto& rotate_bytes = o.rotate_bytes;
    auto& rotate_seconds = o.rotate_seconds;
    auto& disk_reserve_bytes = o.disk_reserve_bytes;
    auto& sim_ch1_hz = o.sim_ch1_hz;
    auto& queue_policy = o.queue_policy;
    auto& queue_blocks = o.queue_blocks;
    auto& flush_ms = o.flush_ms;
    const bool rotating = rotate_bytes || rotate_seconds || disk_reserve_bytes.has_value();
    if ((rotating || sync_on_close) && !record) {
        errors << "Rotacao, reserva de disco e sincronizacao exigem gravacao de captura\n";
        return 1;
    }

    if (storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16 && device_type != "usb") {
        errors << "--storage raw requer --device usb\n";
        return 1;
    }

    if (usb_timing && device_type != "usb") {
        errors << "--usb-timing requer dispositivo USB.\n";
        return 1;
    }

    if (count_specified && channel_mask) {
        errors << "Escolha --channels ou --channel-mask\n";
        return 1;
    }
    if (!channel_mask) channel_mask = static_cast<uint8_t>((1u << channel_count) - 1);
    channel_count = std::popcount(channel_mask);
    if (ranges_specified && (device_type != "usb" || (ranges_specified & ~channel_mask))) {
        errors << "--range requer um canal USB ativo\n";
        return 1;
    }
    const auto first_channel = static_cast<uint8_t>(std::countr_zero(channel_mask));
    using hantek::core::AcquisitionMode;
    if (single_mode && acq_mode_str != "triggered") {
        errors << "--single requer --mode triggered\n";
        return 1;
    }
    if ((!trigger.empty() || pre_trigger || trigger_edge || trigger_channel || trigger_level) && (device_type != "usb" || acq_mode_str != "triggered")) {
        errors << "Opcoes de disparo requerem --device usb e --mode triggered\n";
        return 1;
    }
    if (trigger_channel && !(channel_mask & (1u << (*trigger_channel - 1)))) {
        errors << "--trigger-channel requer um canal ativo\n";
        return 1;
    }
    if (rate_code == SampleRateCode::Rate_2_4MSa && pre_trigger.value_or(50) != 50) {
        errors << "A taxa 0 requer pre-trigger de 50%\n";
        return 1;
    }
    const auto source = static_cast<uint8_t>(trigger_channel.value_or(first_channel + 1) - 1);
    const bool source_inverted = (inverted_channels_mask & (1u << source)) != 0;
    if (trigger_level) {
        const float check_level = source_inverted ? -(*trigger_level) : *trigger_level;
        if (!hantek::protocol::trigger_level_code(channel_settings[source], check_level)) {
            errors << "--trigger-level fora da faixa do canal de disparo\n";
            return 1;
        }
    }
    auto acq_mode = AcquisitionMode::Triggered;
    if (acq_mode_str == "roll") acq_mode = AcquisitionMode::Roll;
    if (acq_mode_str == "scan") acq_mode = AcquisitionMode::Scan;
    const bool continuous_usb = device_type == "usb" && acq_mode != AcquisitionMode::Triggered;
    if (continuous_usb && !rate_specified) rate_code = SampleRateCode::Rate_Roll;
    double sample_rate = hantek::core::aggregate_sample_rate_hz(rate_code);
    if (continuous_usb) sample_rate = hantek::protocol::continuous_word_rate_hz(acq_mode, rate_code);
    else if (device_type == "usb") sample_rate = hantek::protocol::triggered_aggregate_rate_hz(rate_code);
    const bool supported = device_type == "usb"
        ? hantek::protocol::supports_usb_rate(acq_mode, rate_code)
        : acq_mode != AcquisitionMode::Scan && rate_code != SampleRateCode::Rate_Roll;
    if (!supported) {
        errors << "Combinacao de --device, --mode e --rate indisponivel\n";
        return 1;
    }

    const double channel_rate = configured_channel_rate_hz(device_type, acq_mode, rate_code, channel_count);
    if (sim_ch1_hz && (device_type != "sim" || !(channel_mask & 1) || *sim_ch1_hz >= channel_rate / 2)) {
        errors << "--sim-ch1-hz exige CH1 simulado e frequencia abaixo de Nyquist\n";
        return 1;
    }
    if (describe_rate) {
        const auto& rates = hantek::core::selectable_sample_rates;
        const int index = static_cast<int>(std::ranges::find(rates, rate_code) - rates.begin());
        json11::Json::object result{{"device", device_type}, {"mode", acq_mode_str}, {"rate_index", index},
            {"channel_mask", static_cast<int>(channel_mask)}, {"channel_rate_hz", channel_rate}};
        if (device_type == "usb") {
            result[continuous_usb ? "aggregate_words_per_second" : "window_aggregate_samples_per_second"] = sample_rate;
            const auto words_per_row = continuous_usb
                ? hantek::protocol::continuous_row_words(acq_mode, channel_count)
                : hantek::protocol::triggered_scan_width(rate_code, channel_count);
            result["wire_words_per_row"] = static_cast<int>(words_per_row);
            if (!continuous_usb) {
                const auto window_words = hantek::protocol::triggered_position_reference_words(rate_code);
                result["nominal_timing_window_words"] = static_cast<int>(window_words);
                result["nominal_timing_window_samples_per_channel"] = static_cast<int>(window_words / words_per_row);
                result["nominal_timing_window_trailing_words"] = static_cast<int>(window_words % words_per_row);
                result["nominal_timing_window_duration_seconds"] = window_words / sample_rate;
            }
            if (rate_code == SampleRateCode::Rate_2_4MSa)
                result["note"] = "Shortened CH1 calibration pulses at peak rate were observed in USB captures from both the LibreScope and original Windows software";
        }
        std::cout << json11::Json(result).dump() << '\n';
        return 0;
    }
    std::cout << "========================================================\n"
              << "   LibreScope 1008C - Headless Acquisition Daemon       \n"
              << "========================================================\n"
              << "Backend:         " << device_type << "\n"
              << "Arquivo:         " << output_path << "\n"
              << "Canais Ativos:   " << channel_count << " (mascara " << unsigned(channel_mask) << ")\n"
              << "Taxa nominal por canal: " << channel_rate << " Sa/s\n";
    if (device_type == "usb")
        std::cout << "Taxa agregada:   " << sample_rate << (continuous_usb ? " palavras/s\n" : " Sa/s\n");
    std::cout
              << "Duracao:         " << (duration_sec > 0.0 ? std::to_string(duration_sec) + " s" : "Continua") << "\n"
              << "Modo:            " << acq_mode_str << "\n"
              << "Validacao CRC:   " << (verify_after_run ? "Ativada" : "Desativada") << "\n"
              << "========================================================\n\n";

    // 1. Instancia backend de dispositivo
    std::unique_ptr<hantek::core::IDevice> device;
    if (device_type == "usb") {
        using UsbDevice = hantek::backends::UsbDevice;
        const bool raw_only = storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16;
        const auto samples = raw_only ? UsbDevice::Samples::RawOnly : UsbDevice::Samples::VoltsOnly;
        device = usb_transport
            ? std::make_unique<UsbDevice>(std::move(usb_transport), samples, acq_mode)
            : std::make_unique<UsbDevice>(samples, acq_mode);
    } else {
        device = std::make_unique<hantek::backends::SimulatedDevice>();
    }

    if (usb_timing)
        static_cast<hantek::backends::UsbDevice*>(device.get())->enable_usb_timing();

    // 2. Configura canais e taxa
    std::optional<hantek::recording::ChannelRanges> ranges;
    if (device_type == "usb") ranges.emplace();
    std::optional<hantek::recording::CaptureTransformExtension> transforms;
    if (storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16) transforms.emplace();
    for (int ch = 0; ch < 8; ++ch) {
        auto& cfg = channel_settings[ch];
        cfg.enabled = (channel_mask & (1u << ch)) != 0;
        if (ranges && cfg.enabled) (*ranges)[ch] = static_cast<uint8_t>(cfg.range);
        if (transforms && cfg.enabled) {
            auto& saved = transforms->channels[ch];
            const auto nominal = hantek::core::ChannelTransform::from_config(cfg);
            saved.v_per_lsb = nominal.v_per_lsb;
            saved.cal_offset = nominal.cal_offset;
            saved.probe_attenuation = nominal.probe_attenuation;
            saved.unit = static_cast<uint8_t>(probe_units[ch]);
            saved.inverted = (inverted_channels_mask & (1u << ch)) != 0;
        }
        cfg.name = "CH" + std::to_string(ch + 1);
        if (auto configured = device->configure_channel(static_cast<uint8_t>(ch), cfg); !configured) {
            errors << "CH" << ch + 1 << ": " << to_string(configured.error()) << "\n";
            device->close();
            return 1;
        }
    }

    if (auto result = device->configure_sample_rate(rate_code); !result) {
        errors << "[ERRO] Falha ao configurar taxa: " << to_string(result.error()) << "\n";
        device->close();
        return 1;
    }

    if (device_type == "usb" && acq_mode == AcquisitionMode::Triggered) {
        const bool automatic = trigger == "auto" || (trigger.empty() && !single_mode);
        const auto percent = static_cast<uint8_t>(pre_trigger.value_or(50));
        auto slope = trigger_edge.value_or(hantek::core::TriggerSlope::Rising);
        if (source_inverted) {
            slope = (slope == hantek::core::TriggerSlope::Rising)
                ? hantek::core::TriggerSlope::Falling
                : hantek::core::TriggerSlope::Rising;
        }
        float raw_trigger_level = trigger_level.value_or(0);
        if (source_inverted) {
            raw_trigger_level = -raw_trigger_level;
        }
        if (auto result = device->configure_trigger({.channel = source, .slope = slope, .level_volts = raw_trigger_level,
                .pre_trigger_percent = percent, .auto_trigger = automatic}); !result) {
            errors << "[ERRO] Falha ao configurar disparo: " << to_string(result.error()) << "\n";
            return 1;
        }
        std::cout << "Disparo: " << (automatic ? "auto" : "normal") << "\n";
    }
    auto open_res = device->open();
    if (!open_res) {
        errors << "[ERRO] Falha ao abrir backend " << device_type << ": "
                  << to_string(open_res.error()) << "\n";
        return 1;
    }

    auto* sim_dev = dynamic_cast<hantek::backends::SimulatedDevice*>(device.get());
    if (sim_dev && sim_ch1_hz) {
        hantek::backends::SyntheticChannelParams params;
        params.frequency_hz = *sim_ch1_hz;
        params.amplitude_volts = 2.5f;
        sim_dev->set_synthetic_channel(0, params);
    }
    if (sim_dev && single_mode) {
        sim_dev->set_single_shot(true);
    }

    // 3. Inicializa gravador append-only (se habilitado)
    hantek::recording::CaptureWriter writer;
    hantek::recording::RotatingCaptureWriter rotated;
    hantek::recording::RotationPolicy rotation;
    if (rotate_bytes) rotation.max_segment_bytes = rotate_bytes;
    if (rotate_seconds) rotation.max_segment_duration = std::chrono::seconds(rotate_seconds);
    if (disk_reserve_bytes) rotation.min_disk_free_bytes = *disk_reserve_bytes;
    rotation.enable_completion_trailer = write_trailer;
    rotation.sync_segments = sync_on_close;
    const auto& telemetry = rotating ? rotated.telemetry() : writer.telemetry();
    const auto flushed_blocks = [&] { return rotating ? rotated.flushed_blocks() : writer.flushed_blocks(); };
    const auto capture_path = argument_path(output_path);
    if (record) {
        auto wr_open = rotating ?
            rotated.open(capture_path, sample_rate, channel_mask, storage, channel_rate, 0, creation, ranges, rotation, transforms) :
            writer.open(capture_path, sample_rate, channel_mask, storage, channel_rate, 0, creation, ranges, false, transforms);
        if (!wr_open) {
            errors << "[ERRO] Falha ao criar arquivo de captura: " << output_path
                   << ": " << to_string(wr_open.error()) << "\n";
            if (wr_open.error() == hantek::core::DeviceError::DiskSpaceLow)
                errors << "Espaco livre abaixo da reserva de " << rotation.min_disk_free_bytes << " bytes.\n";
            std::error_code ec;
            if (creation == hantek::recording::CaptureCreation::Exclusive && std::filesystem::exists(capture_path, ec))
                errors << "O caminho ja existe. Escolha outro nome ou use --overwrite para substituir.\n";
            device->close();
            return 1;
        }
    }

    // 4. Configura callback de aquisição
    hantek::recording::RecordingQueue queue([&writer, &rotated, rotating, record](const auto& batch) -> std::expected<void, hantek::core::DeviceError> {
        if (!record) return {};
        return rotating ? rotated.write_batch(batch) : writer.write_batch(batch);
    }, [&writer, &rotated, rotating, &flushed_blocks, preview, record]() -> std::expected<void, hantek::core::DeviceError> {
        if (!record) return {};
        auto result = rotating ? rotated.flush() : writer.flush();
        if (result && preview) preview->blocks = flushed_blocks();
        return result;
    }, queue_policy, static_cast<size_t>(queue_blocks), std::chrono::milliseconds(flush_ms));
    auto update_diagnostics = [&](size_t unpublished_bytes, size_t cancelled_bytes = 0) {
        if (!preview) return;
        const auto stats = queue.statistics();
        preview->set_recording_diagnostics({stats.peak_size, stats.rejected, stats.abandoned,
            record ? telemetry.gap_count() : 0,
            record ? telemetry.overrun_count() : 0,
            unpublished_bytes,
            record ? telemetry.total_blocks() : 0,
            cancelled_bytes,
            preview->preview_drops(),
            stats.in_flight_bytes,
            queue.max_capacity(),
            queue_policy == hantek::recording::QueueOverflowPolicy::DropAndRecordGap ? "drop" :
            (queue_policy == hantek::recording::QueueOverflowPolicy::BlockProducer ? "block" : "stop"),
            stats.max_write_ns, stats.max_flush_ns, stats.max_queue_wait_ns,
            rotating ? rotated.max_rotation_ns() : 0, stats.occupied_slots, stats.retained_bytes,
            stats.peak_in_flight_bytes, record ? static_cast<unsigned>(flush_ms) : 0u});
    };
    uint64_t samples_submitted = 0;
    uint64_t next_sequence = 0;
    bool terminal_queue_gap = false;
    std::mutex stop_mutex;
    std::condition_variable stop_event;
    auto request_stop = [&] {
        {
            std::lock_guard lock(stop_mutex);
            running = false;
        }
        stop_event.notify_one();
    };
    std::stop_callback service_stop(stop, request_stop);
    const auto preview_session_id = preview ? "live:" + std::to_string(preview->history.generation()) : std::string{};
    std::atomic_bool single_window_claimed{false};
    device->set_data_callback([&](const hantek::core::SampleBatch& input) {
        if (single_mode && single_window_claimed.exchange(true, std::memory_order_relaxed)) return;
        if (max_samples && samples_submitted >= max_samples) return;
        std::optional<hantek::core::SampleBatch> inverted;
        if (inverted_channels_mask && (preview || storage == hantek::recording::SampleStorageFormat::Float32_Volts)) {
            inverted.emplace(input);
            for (size_t ch = 0; ch < inverted->channels.size(); ++ch) {
                if (!(inverted_channels_mask & (1u << ch))) continue;
                inverted->transforms[ch].inverted = true;
                for (auto& volts : inverted->channels[ch]) volts = -volts;
            }
        }
        const auto& batch = inverted ? *inverted : input;
        const bool sequence_gap = batch.sequence_id != next_sequence;
        if (sequence_gap) {
            std::cout << "\n[LACUNA] Sequencia esperada " << next_sequence << ", retomada " << batch.sequence_id << "\n";
            if (preview) preview->mark_gap(next_sequence, batch.sequence_id);
        }
        next_sequence = batch.sequence_id + 1;
        // Reserve recording first. Preview/history may drop work without losing file blocks.
        const size_t points = batch.sample_count(first_channel);
        if (record) {
            if (max_samples && points > max_samples - samples_submitted) {
                const auto remaining = static_cast<size_t>(max_samples - samples_submitted);
                const bool accepted = queue.submit(batch, remaining);
                terminal_queue_gap = !accepted;
                if (accepted) samples_submitted += remaining;
                request_stop();
            } else {
                const bool accepted = queue.submit(batch);
                terminal_queue_gap = !accepted;
                if (accepted) {
                    samples_submitted += points;
                    if (max_samples && samples_submitted >= max_samples) request_stop();
                } else if (queue.error() != hantek::core::DeviceError::None) {
                    request_stop();
                }
            }
        }
        if (preview) {
            auto processed_batch = inverted ? std::move(*inverted) : input;
            if (processed_batch.session_id.empty()) processed_batch.session_id = preview_session_id;
            processed_batch.has_discontinuity |= sequence_gap;
            if (device_type == "usb") {
                for (size_t ch = 0; ch < processed_batch.channels.size(); ++ch) {
                    auto& physical = processed_batch.channels[ch];
                    const auto& raw = processed_batch.raw_channels[ch];
                    if (physical.empty() && raw.empty()) continue;
                    auto& transform = processed_batch.transforms[ch];
                    transform.unit = probe_units[ch];
                    if (physical.empty())
                        hantek::core::convert_adc_to_physical(raw, transform, physical);
                }
            }
            preview->history.publish(processed_batch);
            preview->set_state(Preview::State::Acquiring);
            preview->publish(processed_batch);
        }
        if (single_mode) {
            if (preview) {
                preview->single_acquisitions_completed.fetch_add(1);
                preview->set_state(Preview::State::Completed);
            }
            request_stop();
        }
    });

    const auto close_capture = [&](bool terminal_gap, hantek::recording::ClosureReason reason, bool trailer) {
        auto closed = writer.close(terminal_gap, reason, trailer, sync_on_close);
#ifndef _WIN32
        if (closed && sync_on_close && !hantek::recording::sync_parent_directory(capture_path)) {
            errors << "[ERRO] Falha ao sincronizar o diretorio do arquivo de captura.\n";
            closed = std::unexpected(hantek::core::DeviceError::IoError);
        }
#endif
        return closed;
    };
    // 5. Inicia aquisição
    const auto acquisition_start = std::chrono::steady_clock::now();
    auto start_res = device->start_acquisition(acq_mode);
    if (!start_res) {
        errors << "[ERRO] Falha ao iniciar aquisicao: " << to_string(start_res.error()) << "\n";
        device->close();
        if (record) {
            queue.finish();
            update_diagnostics(0);
            constexpr auto reason = hantek::recording::ClosureReason::Interrupted;
            const auto closed = rotating ? rotated.close(reason, false, false)
                                         : close_capture(false, reason, false);
            if (!closed)
                errors << "[ERRO] Falha ao fechar arquivo de captura: " << to_string(closed.error()) << "\n";
        }
        if (preview) preview->set_state(Preview::State::Error);
        return 1;
    }

    std::cout << "[STATUS] " << (record ? "Gravando fluxo de captura..." : "Transmitindo preview sem gravacao...")
              << " Pressione Ctrl+C para encerrar.\n";

    if (preview) {
        preview->is_single.store(single_mode);
        preview->record_enabled.store(record);
        preview->recording.store(record);
        if (single_mode || (acq_mode == hantek::core::AcquisitionMode::Triggered && trigger == "normal")) {
            preview->set_state(Preview::State::Armed);
        } else {
            preview->set_state(Preview::State::Acquiring);
        }
    }
    using Seconds = std::chrono::duration<double>;
    const auto start_tp = std::chrono::steady_clock::now();
    auto* usb_device = dynamic_cast<hantek::backends::UsbDevice*>(device.get());
    const auto print_usb_timing = [&] {
        if (usb_timing && usb_device) {
            const auto range = usb_device->range_usb_timing();
            std::cout << " | A2 tentativas: " << range.attempts
                      << " | A2 OUT max ns: " << range.max_out_ns
                      << " | A2 IN max ns: " << range.max_in_ns;
            if (acq_mode != hantek::core::AcquisitionMode::Triggered) {
                const auto timing = usb_device->continuous_usb_timing();
                std::cout << " | USB consultas: " << timing.queries
                          << " | USB drenagens: " << timing.drains
                          << " | USB consulta max ns: " << timing.max_query_ns
                          << " | USB drenagem max ns: " << timing.max_drain_ns;
            }
        }
    };
    bool reopening = false;
    std::optional<uint64_t> recovery_sequence;
    std::chrono::steady_clock::time_point recovery_started;
    size_t reopen_attempts = 0;
    const auto recoverable_usb_error = [](hantek::core::DeviceError error) {
        using hantek::core::DeviceError;
        return error == DeviceError::Timeout || error == DeviceError::CommunicationFailed ||
               error == DeviceError::DeviceNotFound || error == DeviceError::BufferOverflow ||
               error == DeviceError::IoError;
    };
    size_t recovery_bytes = 0;
    bool duration_expired = false;
    while (running && queue.error() == hantek::core::DeviceError::None) {
        Seconds wait = std::chrono::milliseconds(500);
        if (duration_sec > 0.0) {
            const auto elapsed = Seconds(std::chrono::steady_clock::now() - start_tp);
            const auto remaining = Seconds(duration_sec) - elapsed;
            if (remaining <= Seconds::zero()) {
                duration_expired = true;
                break;
            }
            wait = std::min(wait, remaining);
        }
        if (!device->is_acquiring()) {
            if (!usb_device) break;
            if (!reopening) {
                const auto ended = usb_device->stop_acquisition();
                if (ended || !recoverable_usb_error(ended.error())) break;
                recovery_started = std::chrono::steady_clock::now();
                reopen_attempts = 0;
                recovery_bytes += usb_device->unpublished_stream_bytes();
                const auto failed_exchange = usb_device->failed_usb_exchange();
                usb_device->close();
                reopening = true;
                recovery_sequence = next_sequence;
                if (preview) {
                    hantek::service::Preview::UsbGapCause cause{ended.error(), std::nullopt};
                    if (failed_exchange) {
                        cause.opcode = failed_exchange->opcode;
                        cause.inbound = failed_exchange->inbound;
                    }
                    preview->begin_usb_recovery(next_sequence, cause);
                }
                std::cout << "\n[LACUNA] Leitura USB interrompida (" << to_string(ended.error())
                          << ")";
                if (failed_exchange) {
                    std::cout << " no comando USB 0x" << std::hex << std::uppercase
                              << unsigned(failed_exchange->opcode) << std::nouppercase << std::dec
                              << (failed_exchange->inbound ? " IN" : " OUT");
                }
                std::cout << "; reabrindo a sessao na sequencia esperada " << next_sequence << ".\n";
            }
            if (running) {
                ++reopen_attempts;
                if (usb_device->open()) {
                    // A new handshake resets the bank cursors. Reserve a sequence
                    // for the interruption; the missing physical duration is unknown.
                    if (running && usb_device->start_acquisition(acq_mode, *recovery_sequence + 1)) {
                        reopening = false;
                        if (usb_timing) {
                            const auto elapsed = std::chrono::steady_clock::now() - recovery_started;
                            std::cout << "[USB] Rearme apos " << reopen_attempts
                                      << " tentativa(s), em "
                                      << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                                      << " ms; primeira sequencia prevista " << *recovery_sequence + 1 << ".\n";
                        }
                    } else usb_device->close();
                }
            }
        }
        {
            std::unique_lock lock(stop_mutex);
            if (stop_event.wait_for(lock, wait, [&] { return !running.load(); })) break;
        }
        update_diagnostics(recovery_bytes);
        std::cout << "\r" << telemetry.format_status_line();
        print_usb_timing();
        if (record) {
            const auto stats = queue.statistics();
            std::cout << " | Fila pico: " << stats.peak_size << "/" << queue.capacity()
                      << " | Fila recusados: " << stats.rejected
                      << " | Fila abandonados: " << stats.abandoned
                      << " | Espera max ns: " << stats.max_queue_wait_ns
                      << " | Gravacao max ns: " << stats.max_write_ns
                      << " | Flush max ns: " << stats.max_flush_ns
                      << " | Fila atual: " << stats.occupied_slots
                      << " | Fila bytes: " << stats.in_flight_bytes
                      << " | Fila bytes retidos: " << stats.retained_bytes
                      << " | Fila pico bytes: " << stats.peak_in_flight_bytes;
            if (rotating) std::cout << " | Rotacao max ns: " << rotated.max_rotation_ns();
        }
        std::cout << std::flush;
    }

    std::cout << "\n\n[STATUS] Concluindo sessao e sincronizando buffers no disco...\n";
    const bool intentional_stop = (single_mode && preview && preview->single_acquisitions_completed.load() >= 1) ||
                                  (max_samples && samples_submitted >= max_samples) ||
                                  !running.load() ||
                                  stop.stop_requested();
    const bool stopped_early = !device->is_acquiring() && !intentional_stop;
    auto stopped = device->stop_acquisition();
    const auto acquisition_seconds = Seconds(std::chrono::steady_clock::now() - acquisition_start).count();
    if (usb_timing) {
        if (reopening) {
            const auto elapsed = std::chrono::steady_clock::now() - recovery_started;
            std::cout << "[USB] Sessao encerrada sem rearme apos " << reopen_attempts
                      << " tentativa(s), em "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                      << " ms; sequencia esperada " << *recovery_sequence << ".\n";
        }
        std::cout << "Tempos USB finais";
        print_usb_timing();
        std::cout << '\n';
    }
    // The producer has joined. A successful rearm can still have delivered no data.
    const bool final_read_failed = usb_device && !stopped && recoverable_usb_error(stopped.error());
    const size_t unpublished_bytes = usb_device && !reopening ? usb_device->unpublished_stream_bytes() : 0;
    const bool terminal_usb_gap = recovery_sequence == next_sequence || final_read_failed || unpublished_bytes != 0 ||
                              (usb_device && usb_device->discarded_since(next_sequence));
    if (terminal_usb_gap && preview) preview->begin_usb_recovery(next_sequence);
    const bool terminal_gap = terminal_usb_gap || terminal_queue_gap;
    size_t cancelled_bytes = 0;
    if (const auto* usb = usb_device) {
        if (auto lost = usb->discarded_windows())
            std::cout << "Janelas USB descartadas nesta sessao: " << lost << "\n";
        if (recovery_bytes) std::cout << "Bytes descartados ao reabrir USB: " << recovery_bytes << "\n";
        cancelled_bytes = usb->cancelled_window_bytes();
        if (cancelled_bytes)
            std::cout << "Bytes da janela interrompida pela parada: " << cancelled_bytes << "\n";
        if (auto bytes = usb->first_nonzero_scan_count())
            errors << "Primeira contagem C9 diferente de zero: " << bytes << "\n";
        if (auto bytes = usb->last_oversize_scan_count())
            errors << "Ultima contagem C9 acima de 64 bytes: " << bytes << "\n";
        if (auto count = usb->quarantined_scan_packets()) {
            std::cout << "Pacotes Scan isolados: " << count << "\n";
        }
        if (unpublished_bytes) errors << "Bytes USB recebidos e nao publicados: " << unpublished_bytes << "\n";
    }
    device->close();
    queue.finish();
    std::cout << "Pico de ocupacao da fila: " << queue.peak_size() << "/" << queue.capacity() << "\n";
    const auto queue_timings = queue.statistics();
    std::cout << "Maior tempo no gravador (ns): " << queue_timings.max_write_ns
              << ", maior flush da fila (ns): " << queue_timings.max_flush_ns
              << ", maior espera na fila (ns): " << queue_timings.max_queue_wait_ns << "\n";
    if (rotating) std::cout << "Maior rotacao concluida (ns): " << rotated.max_rotation_ns() << "\n";
    if (record) {
        if (terminal_usb_gap) std::cout << "[LACUNA] Gravacao encerrada antes da retomada na sequencia " << next_sequence << "\n";
        if (terminal_queue_gap) std::cout << "[LACUNA] Fila de gravacao descartou o fim da captura\n";
        auto closure_reason = single_mode ? hantek::recording::ClosureReason::SingleCompleted
                                          : (max_samples > 0 ? hantek::recording::ClosureReason::MaxSamplesReached
                                                             : hantek::recording::ClosureReason::Normal);
        const bool device_failed = !reopening && !final_read_failed && (stopped_early || !stopped || unpublished_bytes);
        const auto queue_error = queue.error();
        if (queue_error == hantek::core::DeviceError::DiskSpaceLow)
            closure_reason = hantek::recording::ClosureReason::DiskSpaceLow;
        else if (queue_error == hantek::core::DeviceError::IoError)
            closure_reason = hantek::recording::ClosureReason::IoError;
        else if (device_failed)
            closure_reason = hantek::recording::ClosureReason::DeviceDisconnected;
        else if (queue_error != hantek::core::DeviceError::None || terminal_gap || telemetry.total_blocks() == 0)
            closure_reason = hantek::recording::ClosureReason::Interrupted;
        const bool record_complete = !device_failed && queue_error == hantek::core::DeviceError::None &&
                                     telemetry.total_blocks() > 0;
        auto closed = rotating ? rotated.close(closure_reason, terminal_gap, record_complete)
                                   : close_capture(terminal_gap, closure_reason, write_trailer && record_complete);
        update_diagnostics(recovery_bytes + unpublished_bytes, cancelled_bytes);
        if (preview) {
            preview->blocks = flushed_blocks();
            preview->recording = false;
        }
        if (device_failed || !closed || queue.error() != hantek::core::DeviceError::None) {
            const auto stats = queue.statistics();
            errors << "[ERRO] Blocos confirmados por flush: " << flushed_blocks()
                      << ", aceitos pelo gravador: " << telemetry.total_blocks()
                      << ", descartados: " << stats.rejected + stats.abandoned
                      << ", recusados pela fila: " << stats.rejected << ", abandonados na fila: " << stats.abandoned
                      << ", gaps: " << telemetry.gap_count()
                      << ", fila: " << to_string(queue_error) << "\n";
            if (queue_error == hantek::core::DeviceError::DiskSpaceLow)
                errors << "Espaco livre abaixo da reserva de " << rotation.min_disk_free_bytes << " bytes.\n";
            if (stopped_early) errors << "Aquisicao interrompida pelo dispositivo\n";
            if (!stopped) errors << to_string(stopped.error()) << "\n";
            if (!closed) errors << to_string(closed.error()) << "\n";
            if (preview) preview->set_state(Preview::State::Error);
            return 1;
        }
        if (telemetry.total_blocks() == 0) {
            if (single_mode && stop.stop_requested() && !terminal_gap) {
                std::cout << "[STATUS] Single cancelado antes do primeiro bloco.\n";
                if (preview) preview->set_state(Preview::State::Ready);
                return 0;
            }
            if (stop.stop_requested())
                errors << "[SEM DADOS] Parada solicitada antes do primeiro bloco de amostras.\n";
            else
                errors << "[SEM DADOS] A aquisicao terminou sem receber um bloco de amostras.\n";
            if (preview) preview->set_state(Preview::State::Error);
            return 1;
        }

        const auto queue_stats = queue.statistics();
        std::cout << "Blocos recusados pela fila: " << queue_stats.rejected
                  << ", abandonados na fila: " << queue_stats.abandoned << "\n";
        const auto gap_regions = telemetry.gap_count() + terminal_gap;
        const auto samples_per_channel = telemetry.total_samples() / static_cast<uint64_t>(channel_count);
        std::cout << "Total de Blocos:    " << telemetry.total_blocks() << "\n"
                  << "Total de Amostras:  " << telemetry.total_samples() << "\n"
                  << "Amostras por canal: " << samples_per_channel << "\n"
                  << "Taxa gravada por canal: "
                  << (acquisition_seconds > 0 ? samples_per_channel / acquisition_seconds : 0.0) << " Sa/s\n"
                  << "Total Gravado:      " << (telemetry.total_bytes() / (1024.0 * 1024.0)) << " MB\n"
                  << "Gaps de Sequencia:  " << gap_regions << "\n"
                  << "Overruns de Buffer: " << telemetry.overrun_count() << "\n";

        if (const auto trailing = telemetry.trailing_adc_words(); trailing != 0) {
            std::cout << "Palavras ADC finais fora de uma varredura completa: " << trailing << "\n";
        }

        if (rotating) {
            const auto manifest = rotated.manifest_path().u8string();
            std::cout << "Manifesto: " << std::string(manifest.begin(), manifest.end()) << "\n";
        }
        // 6. Validacao pos-gravacao (se solicitada)
        if (verify_after_run) {
            std::cout << "\n[VALIDACAO] Verificando integridade estrutural e CRC32 do arquivo gravado...\n";
            if (rotating) {
                for (const auto& segment : rotated.segments()) {
                    if (auto result = verify_capture(segment.file_path, errors, segment.total_blocks, segment.gaps); result)
                        return result;
                }
            } else if (auto result = verify_capture(capture_path, errors, telemetry.total_blocks(), gap_regions); result) {
                return result;
            }
        }
    } else {
        update_diagnostics(recovery_bytes + unpublished_bytes, cancelled_bytes);
        if (preview) {
            preview->recording = false;
        }
        const bool device_failed = !reopening && !final_read_failed && (stopped_early || !stopped || unpublished_bytes);
        if (device_failed || queue.error() != hantek::core::DeviceError::None) {
            if (stopped_early) errors << "Aquisicao interrompida pelo dispositivo\n";
            if (!stopped) errors << to_string(stopped.error()) << "\n";
            if (preview) preview->set_state(Preview::State::Error);
            return 1;
        }
    }

    if (!record && single_mode && duration_expired && !single_window_claimed.load()) {
        errors << "[SEM DADOS] O tempo de Single expirou antes do primeiro disparo.\n";
        if (preview) preview->set_state(Preview::State::Error);
        return 1;
    }

    if (preview) {
        if (single_mode && preview->single_acquisitions_completed.load() >= 1) {
            preview->set_state(Preview::State::Completed);
        } else {
            preview->set_state(Preview::State::Ready);
        }
    }

    if (record) {
        if (terminal_gap)
            std::cout << "[STATUS] Gravacao interrompida com lacuna terminal; dados gravados preservados.\n";
        else if (telemetry.gap_count())
            std::cout << "[STATUS] Gravacao encerrada com lacunas registradas.\n";
        else
            std::cout << "[STATUS] Gravacao concluida com sucesso!\n";
    } else {
        std::cout << "[STATUS] Aquisicao encerrada.\n";
    }
    return 0;
}

namespace hantek::service {
int serve(int argc, char** argv, const std::atomic_bool& keep_serving);
std::string rpc_schema();
}

[[maybe_unused]] static int run_command(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--rpc-schema") {
        // Machine-readable description of the binary RPC for external tools.
        std::cout << hantek::service::rpc_schema() << '\n';
        return 0;
    }
    if (argc > 1 && std::string_view(argv[1]) == "--inspect-usb") {
        const bool tables = argc == 3 && std::string_view(argv[2]) == "--calibration";
        if (argc != 2 && !tables) {
            std::cerr << "Uso: --inspect-usb [--calibration]\n";
            return 1;
        }
        return inspect_usb(tables);
    }
    if (argc > 1 && std::string_view(argv[1]) == "--inspect-file") {
        if (argc != 3 || !*argv[2]) {
            std::cerr << "Uso: --inspect-file <arquivo.lsrec>\n";
            return 1;
        }
        return inspect_capture(hantek::service::argument_path(argv[2]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--inspect-scope-csv") {
        if (argc != 3 || !*argv[2]) {
            std::cerr << "Uso: --inspect-scope-csv <arquivo.csv>\n";
            return 1;
        }
        return inspect_scope_csv(hantek::service::argument_path(argv[2]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--convert-scope-csv") {
        if (argc != 4 || !*argv[2] || !*argv[3]) {
            std::cerr << "Uso: --convert-scope-csv <entrada.csv> <saida.csv>\n";
            return 1;
        }
        return convert_scope_csv(hantek::service::argument_path(argv[2]),
                                 hantek::service::argument_path(argv[3]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--scan-gaps") {
        if (argc != 3 || !*argv[2]) { std::cerr << "Uso: --scan-gaps <arquivo.lsrec>\n"; return 1; }
        return scan_gaps(hantek::service::argument_path(argv[2]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--audit") {
        if (argc != 3 || !*argv[2]) {
            std::cerr << "Uso: --audit <arquivo.lsrec>\n";
            return 1;
        }
        return audit_capture(hantek::service::argument_path(argv[2]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--recover") {
        if (argc < 4 || !*argv[2] || std::string_view(argv[3]) != "--recover-out" || argc != 5 || !*argv[4]) {
            std::cerr << "Uso: --recover <input.lsrec> --recover-out <output.lsrec>\n";
            return 1;
        }
        return recover_file(hantek::service::argument_path(argv[2]), hantek::service::argument_path(argv[4]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--verify-file") {
        std::optional<uint64_t> expected;
        if (argc == 5 && std::string_view(argv[3]) == "--expect-blocks") {
            uint64_t count{};
            if (parse_nonnegative(std::string_view(argv[4]), count)) expected = count;
        }
        if ((argc != 3 && !expected) || !*argv[2]) {
            std::cerr << "Uso: --verify-file <arquivo.lsrec> [--expect-blocks N]\n";
            return 1;
        }
        return verify_capture(hantek::service::argument_path(argv[2]), std::cerr, expected);
    }
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
#ifdef SIGBREAK
    std::signal(SIGBREAK, signal_handler);
#endif
    if (argc > 1 && std::string_view(argv[1]) == "--serve") {
        return hantek::service::serve(argc, argv, g_running);
    }
    return hantek::service::run_acquisition(argc, argv, g_running, nullptr, std::cerr);
}

#ifndef LIBRESCOPE_ACQD_NO_MAIN
#ifdef _WIN32
int wmain(int argc, wchar_t** wide_args) {
    std::vector<std::string> arguments;
    std::vector<char*> argv;
    arguments.reserve(argc);
    for (int i = 0; i < argc; ++i) {
        const auto utf8 = std::filesystem::path(wide_args[i]).u8string();
        arguments.emplace_back(utf8.begin(), utf8.end());
    }
    for (auto& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    return run_command(argc, argv.data());
}
#else
int main(int argc, char** argv) {
    return run_command(argc, argv);
}
#endif
#endif
