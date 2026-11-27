#include <iostream>
#include <cstdio>
#include <new>
#include <string>
#include <vector>
#include <filesystem>
#include <csignal>
#include <atomic>
#include <iomanip>
#include <charconv>
#include <limits>
#include <string_view>
#include <algorithm>
#include <fstream>
#include <locale>

#include "hantek/core/errors.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/storage/scope_csv.hpp"
#include "hantek/storage/scope_drc.hpp"

namespace {

std::atomic<bool> g_cancelled{false};

void signal_handler(int) {
    g_cancelled.store(true);
}

template <typename Integer>
bool parse_nonnegative(std::string_view text, Integer& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && value >= 0;
}

void print_usage(const char* prog) {
    std::cout << "LibreScope1008C Streaming Exporter (G19)\n"
              << "Uso: " << prog << " <arquivo.lsrec | session_manifest.json> [opcoes]\n\n"
              << "     " << prog << " --drc-csv arquivo.drc -o saida.csv\n"
              << "     " << prog << " --drc-session-csv <nome.N.drc | nome.dfr> -o saida.csv\n\n"
              << "Opcoes:\n"
              << "  -o, --output <caminho>     Novo arquivo de saida (obrigatorio)\n"
              << "  -f, --format <formato>     Formato: csv (padrao), tsv, amr, scope-csv (Scope.exe 1.0.30)\n"
              << "  --scope-template <csv>    Copia CLOCK, PROBE e VOLTDIV para scope-csv\n"
              << "  --channels <lista>         Canais separados por virgula (ex: 1,2,3) ou 'all' (padrao: all)\n"
              << "  --time-ref <ref>           Referencia temporal: relative (padrao), absolute, sample\n"
              << "                             absolute: carimbo do host no arquivo, sem garantia de UTC\n"
              << "  --start <amostra>          Indice da amostra inicial (padrao: 0)\n"
              << "  --count <qtd>              Quantidade de amostras a exportar (padrao: ate o final)\n"
              << "  --chunk <tamanho>          Tamanho do lote de streaming (padrao: 4096)\n"
              << "  --replay-cache-mib <N>    Limite de cache dos blocos (padrao: 0, desativado)\n"
              << "  --precision <digitos>      Casas decimais no CSV/TSV (padrao: 5)\n"
              << "                             scope-csv preserva o valor da amostra para leitura em double\n"
              << "  --keep-partial             Preserva arquivo parcial em caso de cancelamento\n"
              << "  -h, --help                 Exibe esta ajuda\n";
}

int export_drc_csv(const std::filesystem::path& input_path, const std::filesystem::path& output_path,
                   bool recover_session) {
    using namespace hantek::storage;
    std::ifstream input;
    if (!recover_session) input.open(input_path, std::ios::binary);
    hantek::core::StagedOutput staging;
    if ((!recover_session && !input) || !staging.prepare(output_path)) {
        std::cerr << "Erro ao abrir DRC ou preparar novo destino.\n";
        return 1;
    }
    std::ofstream output(staging.file(), std::ios::binary);
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<float>::max_digits10)
           << "Frame,Channel,SampleInFrame,ProbeIndex,VerticalScaleIndex,TimebaseIndex,Raw,NominalValue,Unit";
    if (recover_session) output << ",GapBeforeFrame,TerminalGapAfterFrame";
    output << '\n';
    const auto write = [&](const ScopeDrcWaveform& waveform, bool gap_before, bool terminal_gap) {
        if (g_cancelled.load() || !output) return false;
        if (waveform.probe_index >= 12) {
            std::cerr << "Perfil de ponta DRC sem unidade confirmada em CH" << waveform.channel << ".\n";
            return false;
        }
        const char* unit = waveform.probe_index < 6 ? "V" : "A";
        auto sample_index = waveform.sample_offset;
        for (const auto sample : waveform.samples) {
            const auto physical = scope_export_raw_to_physical(
                sample, waveform.probe_index, waveform.vertical_scale_index);
            if (!physical) return false;
            output << waveform.frame << ',' << waveform.channel << ',' << sample_index++ << ','
                   << waveform.probe_index << ',' << waveform.vertical_scale_index << ','
                   << waveform.timebase_index << ',' << sample << ',' << *physical << ',' << unit;
            if (recover_session) output << ',' << gap_before << ',' << terminal_gap;
            output << '\n';
        }
        return static_cast<bool>(output);
    };
    std::uint64_t frames = 0;
    std::size_t damaged = 0;
    if (recover_session) {
        auto session = IndexedScopeDrcSession::open(input_path, &g_cancelled);
        if (session && session->visit_frames(write)) {
            frames = session->frame_count();
            damaged = session->damaged_segment_count();
        }
    } else {
        const auto result = read_scope_drc(input,
            [&](const ScopeDrcWaveform& waveform) { return write(waveform, false, false); });
        frames = result.value_or(0);
    }
    output.close();
    if (!frames || !output || g_cancelled.load() || !staging.publish(output_path)) {
        std::cerr << "Falha ao exportar o segmento DRC.\n";
        return 1;
    }
    std::cout << "Quadros DRC exportados: " << frames << '\n';
    if (damaged) std::cout << "Segmentos com erro de leitura: " << damaged << '\n';
    return 0;
}

} // namespace

static int run_export(int argc, char* argv[]) try {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }
    const std::string_view operation = argv[1];
    if (operation == "--drc-csv" || operation == "--drc-session-csv") {
        if (argc != 5 || (std::string_view(argv[3]) != "-o" && std::string_view(argv[3]) != "--output")) {
            print_usage(argv[0]);
            return 1;
        }
        std::signal(SIGINT, signal_handler);
        std::signal(SIGTERM, signal_handler);
        return export_drc_csv(hantek::service::argument_path(argv[2]), hantek::service::argument_path(argv[4]),
                              operation == "--drc-session-csv");
    }

    std::filesystem::path input_path;
    std::filesystem::path output_path;
    std::filesystem::path scope_template;
    hantek::recording::ExportOptions options;
    constexpr size_t mib = 1024 * 1024;
    size_t cache_limit = 0;

    const auto bad_argument = [](std::string_view name) {
        std::cerr << "Erro: argumento ausente ou invalido para " << name << ".\n";
        return 1;
    };
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        } else if ((arg == "-o" || arg == "--output") && i + 1 < argc) {
            output_path = hantek::service::argument_path(argv[++i]);
        } else if ((arg == "-f" || arg == "--format") && i + 1 < argc) {
            std::string fmt = argv[++i];
            if (fmt == "csv") options.format = hantek::recording::ExportFileFormat::Csv;
            else if (fmt == "tsv" || fmt == "txt") options.format = hantek::recording::ExportFileFormat::LegacyTsv;
            else if (fmt == "amr") options.format = hantek::recording::ExportFileFormat::Amr;
            else if (fmt == "scope-csv") options.format = hantek::recording::ExportFileFormat::ScopeCsv;
            else {
                std::cerr << "Erro: formato desconhecido '" << fmt << "'. Escolha: csv, tsv, amr, scope-csv.\n";
                return 1;
            }
        } else if (arg == "--scope-template" && i + 1 < argc) {
            scope_template = hantek::service::argument_path(argv[++i]);
        } else if (arg == "--channels" && i + 1 < argc) {
            std::string chs = argv[++i];
            if (chs != "all") {
                uint8_t mask = 0;
                size_t pos = 0;
                while (pos <= chs.size()) {
                    size_t comma = chs.find(',', pos);
                    std::string token = chs.substr(pos, (comma == std::string::npos) ? std::string::npos : (comma - pos));
                    unsigned ch = 0;
                    if (!parse_nonnegative(token, ch) || ch < 1 || ch > 8)
                        return bad_argument(arg);
                    mask |= static_cast<uint8_t>(1u << (ch - 1));
                    if (comma == std::string::npos) break;
                    pos = comma + 1;
                }
                options.channel_mask = mask;
            }
        } else if (arg == "--time-ref" && i + 1 < argc) {
            std::string tr = argv[++i];
            if (tr == "relative") options.time_reference = hantek::recording::TimeReference::RelativeSeconds;
            else if (tr == "absolute") options.time_reference = hantek::recording::TimeReference::AbsoluteTimestamp;
            else if (tr == "sample") options.time_reference = hantek::recording::TimeReference::SampleIndex;
            else {
                std::cerr << "Erro: referencia de tempo invalida '" << tr << "'.\n";
                return 1;
            }
        } else if ((arg == "--start" || arg == "--count") && i + 1 < argc) {
            uint64_t value = 0;
            if (!parse_nonnegative(argv[++i], value)) return bad_argument(arg);
            (arg == "--start" ? options.start_sample : options.sample_count) = value;
        } else if (arg == "--chunk" && i + 1 < argc) {
            if (!parse_nonnegative(argv[++i], options.chunk_samples)) return bad_argument(arg);
        } else if (arg == "--replay-cache-mib") {
            const std::string_view value = i + 1 < argc ? argv[++i] : "";
            size_t count = 0;
            if (!parse_nonnegative(value, count) || count > std::numeric_limits<size_t>::max() / mib)
                return bad_argument(arg);
            cache_limit = count * mib;
        } else if (arg == "--precision" && i + 1 < argc) {
            if (!parse_nonnegative(argv[++i], options.float_precision)) return bad_argument(arg);
        } else if (arg == "--keep-partial") {
            options.keep_partial_on_error = true;
        } else if (input_path.empty() && !arg.empty() && arg[0] != '-') {
            input_path = hantek::service::argument_path(arg);
        } else {
            return bad_argument(arg);
        }
    }

    if (input_path.empty()) {
        std::cerr << "Erro: arquivo de entrada nao especificado.\n";
        return 1;
    }
    if (output_path.empty()) {
        std::cerr << "Erro: caminho de saida (-o) nao especificado.\n";
        return 1;
    }
    if (options.format == hantek::recording::ExportFileFormat::ScopeCsv) {
        if (scope_template.empty()) return bad_argument("--scope-template");
        const auto settings = hantek::storage::read_scope_csv(scope_template);
        if (!settings) return bad_argument("--scope-template");
        if (!hantek::storage::valid_scope_csv_clock(settings->clock_setting_seconds)) {
            std::cerr << "Erro: CLOCK do modelo fora da tabela de bases de tempo do Scope.exe.\n";
            return 1;
        }
        options.scope_csv_settings = {settings->clock_setting_seconds, settings->probe_index,
                                      settings->volt_div_index};
    } else if (!scope_template.empty()) {
        return bad_argument("--scope-template");
    }

    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    using hantek::recording::IndexedCaptureReader;
    IndexedCaptureReader reader(IndexedCaptureReader::EnvelopeMode::Skip);
    reader.set_cache_memory_limit(cache_limit);
    const bool is_manifest = std::ranges::equal(input_path.extension().u8string(),
        std::u8string_view(u8".json"), [](char8_t actual, char8_t expected) {
            return actual == expected || (actual >= u8'A' && actual <= u8'Z' &&
                                         actual - u8'A' + u8'a' == expected);
        });
    std::expected<void, hantek::core::DeviceError> open_res;
    if (is_manifest) {
        open_res = reader.open_session(input_path, &g_cancelled);
    } else {
        open_res = reader.open_file(input_path, &g_cancelled);
    }

    if (!open_res) {
        std::cerr << "Erro ao abrir gravacao: " << hantek::core::to_string(open_res.error()) << "\n";
        if (is_manifest && open_res.error() != hantek::core::DeviceError::OperationCancelled) {
            std::cerr << "Para reconstruir a sessao, use librescope_recovery --rebuild-manifest "
                         "<base.lsrec> [--skip-damaged]. Salve o JSON em um novo arquivo ao lado dos segmentos.\n";
        }
        return 2;
    }

    std::cout << "[INFO] Sessao aberta: " << reader.total_blocks() << " blocos, "
              << reader.total_samples_per_channel() << " amostras/ch, "
              << reader.sample_rate_hz() << " Hz\n";

    hantek::recording::StreamingExporter exporter;

    auto progress_callback = [](const hantek::recording::ExportProgress& prog) -> bool {
        const int bar_width = 40;
        int filled = static_cast<int>(prog.progress_fraction * bar_width);
        std::cout << "\r[EXPORTANDO] [";
        for (int i = 0; i < bar_width; ++i) {
            if (i < filled) std::cout << "=";
            else if (i == filled) std::cout << ">";
            else std::cout << " ";
        }
        std::cout << "] " << std::fixed << std::setprecision(1) << (prog.progress_fraction * 100.0) << "% ("
                  << prog.samples_written << "/" << prog.total_samples << ")" << std::flush;
        return !g_cancelled.load();
    };

    auto res = exporter.export_to_file(reader, output_path, options, progress_callback, &g_cancelled);
    std::cout << "\n";

    if (!res) {
        std::cerr << "[FALHA] Exportacao interrompida: " << hantek::core::to_string(res.error()) << "\n";
        if (res.error() == hantek::core::DeviceError::NotSupported) {
            if (options.format == hantek::recording::ExportFileFormat::Csv) {
                std::cerr << "Selecione um intervalo com unidade constante para cada canal exportado.\n";
                if (options.time_reference == hantek::recording::TimeReference::RelativeSeconds)
                    std::cerr << "Para blocos sem relogio conhecido, use --time-ref sample ou absolute.\n";
            } else if (options.format == hantek::recording::ExportFileFormat::ScopeCsv) {
                std::cerr << "O Scope CSV requer um intervalo sem lacunas, com taxa constante e amostras em volts representaveis na escala do modelo.\n";
            } else {
                std::cerr << "Use CSV para preservar lacunas, mudancas de taxa ou canais e unidades por canal.\n";
            }
        } else if (res.error() == hantek::core::DeviceError::InvalidParameter &&
                   options.format == hantek::recording::ExportFileFormat::ScopeCsv) {
            std::cerr << "Selecione um canal, duas ou mais amostras e um modelo valido. Nao use --keep-partial.\n";
        }
        return 3;
    }

    const auto& sum = *res;
    if (options.sample_count && sum.samples_written_per_channel < *options.sample_count) {
        std::cerr << "[AVISO] Foram solicitadas " << *options.sample_count << " amostras por canal, mas apenas "
                  << sum.samples_written_per_channel << " estavam disponiveis no intervalo aberto.\n";
    }
    if (sum.host_time_regressions) {
        std::cerr << "[AVISO] Retrocessos no tempo estimado do host: " << sum.host_time_regressions
                  << ". Consulte HostTimeRegressionAtSampleIndex no CSV.\n";
    }
    const auto output_utf8 = sum.output_path.u8string();
    std::cout << "[SUCESSO] Exportacao concluida com exito!\n"
              << "  Arquivo:           " << std::string(output_utf8.begin(), output_utf8.end()) << "\n"
              << "  Canais:            " << sum.active_channels_count << "\n"
              << "  Amostras / canal:  " << sum.samples_written_per_channel << "\n"
              << "  Tamanho em disco:  " << sum.bytes_written << " bytes\n"
              << "  Duracao das amostras (sem intervalos): ";
    if (sum.duration_seconds > 0) std::cout << std::fixed << std::setprecision(4) << sum.duration_seconds << " s\n";
    else std::cout << "desconhecida\n";
    std::cout << "  Lacunas (gaps):    " << sum.gaps_recorded << "\n";

    return 0;
} catch (const std::bad_alloc&) {
    std::fputs("[FALHA] Memoria insuficiente para exportar a sessao.\n", stderr);
    return 3;
}

#ifdef _WIN32
int wmain(int argc, wchar_t** wide_args) {
    std::vector<std::string> arguments;
    arguments.reserve(argc);
    for (int i = 0; i < argc; ++i) {
        const auto utf8 = std::filesystem::path(wide_args[i]).u8string();
        arguments.emplace_back(utf8.begin(), utf8.end());
    }
    std::vector<char*> argv;
    for (auto& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    return run_export(argc, argv.data());
}
#else
int main(int argc, char** argv) {
    return run_export(argc, argv);
}
#endif
