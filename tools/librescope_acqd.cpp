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
#include "hantek/service/usb_calibration.hpp"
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
    if (!input) {
        return report_scope_csv_error(
            hantek::storage::ScopeCsvError::OpenFailed);
    }
    hantek::core::StagedOutput staged;
    if (staged.prepare(destination)) {
        std::ofstream output(staged.file(), std::ios::binary);
        if (output) {
            const auto capture = hantek::storage::parse_scope_csv(input, &output);
            if (!capture) {
                return report_scope_csv_error(capture.error());
            }
            output.close();
            if (output && staged.publish(destination)) {
                return 0;
            }
        }
    }
    std::cerr << "[ERRO] Nao foi possivel criar um novo CSV no destino.\n";
    return 1;
}

int inspect_scope_csv(const std::filesystem::path& path) {
    const auto capture = hantek::storage::read_scope_csv(path);
    if (!capture) {
        return report_scope_csv_error(capture.error());
    }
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
    if (raw) {
        result["raw_conversion"] =
            reader.transform_extension() ? "stored_channel_transforms"
            : (h.reserved_flags & HAS_CHANNEL_RANGES) ? "nominal_channel_ranges"
                                                      : "legacy_nominal_20v";
    }
    if (extended && (h.reserved_flags & HAS_CHANNEL_RATE)) {
        result["channel_rate_hz"] = double(h.channel_rate_hz);
    }
    if (extended && (h.reserved_flags & HAS_FIRST_SEQUENCE)) {
        result["first_sequence"] = std::to_string(h.first_sequence);
    }
    if (extended && (h.reserved_flags & HAS_CHANNEL_RANGES)) {
        Json::object ranges;
        for (size_t ch = 0; ch < h.channel_ranges.size(); ++ch) {
            const auto code = h.channel_ranges[ch];
            if (code) {
                ranges[std::to_string(ch + 1)] = code == 1   ? "400mV"
                                                 : code == 2 ? "2.5V"
                                                             : "20V";
            }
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
    if (auto opened = device.open_for_diagnostics(); !opened) {
        return report_error("USB", opened.error());
    }
    const auto version = device.read_arm_version();
    if (!version) {
        return report_error("Firmware ARM", version.error());
    }
    const auto calibration = device.read_cal_temperature();
    if (!calibration) {
        return report_error("Temperatura de calibracao", calibration.error());
    }
    const auto temperature = device.read_temperature();
    if (!temperature) {
        return report_error("Temperatura", temperature.error());
    }
    const auto info = device.get_device_info();
    if (!info) {
        return report_error("Identificacao USB", info.error());
    }
    Json::object diagnostic{
        {"vid", int(info->vid)}, {"pid", int(info->pid)},
        {"firmware_arm", info->firmware_version},
        {"serial_number", info->serial_number.empty() ? Json() : Json(info->serial_number)},
        {"calibration_temperature_word", int(*calibration)},
        {"temperature_protocol_value", *temperature}
    };
    if (include_calibration) {
        const auto tables = device.read_factory_calibration();
        if (!tables) {
            return report_error("Tabelas de calibracao", tables.error());
        }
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
        auto seconds = [](std::optional<uint64_t> ns) {
            constexpr double NANOSECONDS_PER_SECOND = 1e9;
            return ns ? Json(static_cast<double>(*ns) / NANOSECONDS_PER_SECOND) : Json();
        };
        std::optional<uint64_t> missing_blocks;
        if (gap.expected_sequence && gap.resumed_sequence &&
            *gap.resumed_sequence > *gap.expected_sequence) {
            missing_blocks = *gap.resumed_sequence - *gap.expected_sequence;
        }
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
        if (gap) {
            report(*gap, time_ns);
        }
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
    if (report.first_verified_sequence) {
        out["first_verified_sequence"] =
            std::to_string(*report.first_verified_sequence);
    }
    if (report.last_verified_sequence) {
        out["last_verified_sequence"] =
            std::to_string(*report.last_verified_sequence);
    }
    if (report.first_verified_timestamp_ns) {
        out["first_verified_timestamp_ns"] =
            std::to_string(*report.first_verified_timestamp_ns);
    }
    if (report.last_verified_timestamp_ns) {
        out["last_verified_timestamp_ns"] =
            std::to_string(*report.last_verified_timestamp_ns);
    }
    out["max_verified_block_interval_ns"] = std::to_string(report.max_verified_block_interval_ns);
    out["block_timestamp_regressions"] = std::to_string(report.block_timestamp_regressions);
    out["max_block_timestamp_regression_ns"] = std::to_string(report.max_block_timestamp_regression_ns);
    out["estimated_host_time_regressions"] = std::to_string(report.estimated_host_time_regressions);
    out["max_estimated_host_time_regression_ns"] = std::to_string(report.max_estimated_host_time_regression_ns);
    if (report.last_estimated_sample_host_time_ns) {
        out["last_estimated_sample_host_time_ns"] =
            std::to_string(*report.last_estimated_sample_host_time_ns);
    }
    if (report.max_interval_end_sequence) {
        out["max_interval_end_sequence"] =
            std::to_string(*report.max_interval_end_sequence);
    }
    if (report.max_interval_end_timestamp_ns) {
        out["max_interval_end_timestamp_ns"] =
            std::to_string(*report.max_interval_end_timestamp_ns);
    }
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

} // namespace

namespace hantek::service {
int serve(int argc, char** argv, const std::atomic_bool& keep_serving);
std::string rpc_schema();
}

static int run_calibration(int argc, char** argv, bool amplitude, bool multipoint) {
    using hantek::backends::UsbDevice;
    using hantek::core::VoltageRange;
    using namespace hantek::service;
    if ((!amplitude && argc != 3 && argc != 4) || (amplitude && argc != 7)) {
        std::cerr << "Uso: --calibrate-zero <novo-perfil.json> [perfil-existente.json]\n"
                  << "     --calibrate-point <perfil.json> <novo-perfil.json> CH FAIXA VOLTS\n"
                  << "     --calibrate-amplitude <perfil.json> <novo-perfil.json> CH FAIXA VOLTS\n";
        return 1;
    }
    unsigned channel{};
    VoltageRange range{};
    double volts{};
    std::optional<UsbDevice::Calibration> profile;
    const auto output = argument_path(argv[amplitude ? 3 : 2]);
    std::error_code error;
    if (output.empty() || std::filesystem::exists(output, error) || error) {
        std::cerr << "Escolha um arquivo de destino novo.\n";
        return 1;
    }
    if (amplitude) {
        const std::string_view name(argv[5]);
        if (name == "400mV") range = VoltageRange::Range_400mV;
        else if (name == "2.5V") range = VoltageRange::Range_2V5;
        else if (name == "20V") range = VoltageRange::Range_20V;
        if (!parse_number(argv[4], channel) || channel == 0 ||
            channel > hantek::protocol::ANALOG_INPUT_CHANNELS || range == VoltageRange{} ||
            !parse_number(argv[6], volts) || !std::isfinite(volts) || volts == 0 ||
            std::abs(volts) >= hantek::core::range_span_volts(range) / 2) {
            std::cerr << "Informe CH 1–8, faixa 400mV, 2.5V ou 20V e uma tensão DC dentro da faixa.\n";
            return 1;
        }
        auto loaded = read_usb_calibration(argument_path(argv[2]));
        if (!loaded) {
            std::cerr << loaded.error() << '\n';
            return 1;
        }
        profile = std::move(*loaded);
    }
    if (!amplitude && argc == 4) {
        auto loaded = read_usb_calibration(argument_path(argv[3]));
        if (!loaded) {
            std::cerr << loaded.error() << '\n';
            return 1;
        }
        profile = std::move(*loaded);
    }
    UsbDevice device;
    if (const auto opened = device.open(); !opened) {
        std::cerr << "USB: " << hantek::core::to_string(opened.error()) << '\n';
        return 1;
    }
    std::stop_source operation;
    std::jthread watch([&](std::stop_token done) {
        while (!done.stop_requested() && g_running) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (!g_running) {
            operation.request_stop();
        }
    });
    if (amplitude) {
        const auto measure = multipoint ? &UsbDevice::calibrate_point : &UsbDevice::calibrate_amplitude;
        const auto measured = (device.*measure)(*profile, static_cast<uint8_t>(channel - 1), range,
                                                volts, operation.get_token());
        if (!measured) {
            std::cerr << "Calibração de amplitude: " << hantek::core::to_string(measured.error()) << '\n';
            return 1;
        }
    } else {
        auto measured = device.calibrate_zero(operation.get_token());
        if (!measured) {
            std::cerr << "Calibração de zero: " << hantek::core::to_string(measured.error()) << '\n';
            return 1;
        }
        if (profile && profile->device_id != measured->device_id) {
            std::cerr << "O perfil pertence a outro aparelho.\n";
            return 1;
        }
        if (profile) {
            profile->zero = measured->zero;
        } else {
            profile = std::move(*measured);
        }
        const auto temperature = device.read_temperature();
        profile->zero_temperature = temperature ? std::optional(*temperature) : std::nullopt;
        profile->zero_timestamp = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    }
    if (!g_running) {
        return 1;
    }
    const auto saved = write_usb_calibration(output, *profile);
    if (!saved) {
        std::cerr << saved.error() << '\n';
        return 1;
    }
    return 0;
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
        constexpr int RECOVERY_ARGUMENT_COUNT = 5;
        if (argc != RECOVERY_ARGUMENT_COUNT || !*argv[2] || std::string_view(argv[3]) != "--recover-out" || !*argv[4]) {
            std::cerr << "Uso: --recover <input.lsrec> --recover-out <output.lsrec>\n";
            return 1;
        }
        return recover_file(hantek::service::argument_path(argv[2]), hantek::service::argument_path(argv[4]));
    }
    if (argc > 1 && std::string_view(argv[1]) == "--verify-file") {
        constexpr int VERIFY_WITH_BLOCK_COUNT_ARGUMENTS = 5;
        std::optional<uint64_t> expected;
        if (argc == VERIFY_WITH_BLOCK_COUNT_ARGUMENTS && std::string_view(argv[3]) == "--expect-blocks") {
            uint64_t count{};
            if (hantek::service::parse_nonnegative(std::string_view(argv[4]),
                                                   count)) {
                expected = count;
            }
        }
        if ((argc != 3 && !expected) || !*argv[2]) {
            std::cerr << "Uso: --verify-file <arquivo.lsrec> [--expect-blocks N]\n";
            return 1;
        }
        return hantek::service::verify_capture(hantek::service::argument_path(argv[2]), std::cerr, expected);
    }
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
#ifdef SIGBREAK
    std::signal(SIGBREAK, signal_handler);
#endif
    if (argc > 1 && (std::string_view(argv[1]) == "--calibrate-zero" ||
                     std::string_view(argv[1]) == "--calibrate-amplitude" ||
                     std::string_view(argv[1]) == "--calibrate-point")) {
        return run_calibration(argc, argv, std::string_view(argv[1]) != "--calibrate-zero",
                               std::string_view(argv[1]) == "--calibrate-point");
    }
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
    for (auto &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    return run_command(argc, argv.data());
}
#else
int main(int argc, char** argv) {
    return run_command(argc, argv);
}
#endif
#endif

