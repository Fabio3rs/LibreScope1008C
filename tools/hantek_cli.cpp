#include <iostream>
#include <iomanip>
#include <string>
#include <string_view>
#include <vector>
#include <fstream>
#include <chrono>
#include <thread>
#include <atomic>
#include <span>
#include <algorithm>
#include <memory>
#include <cerrno>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <unistd.h>
#endif
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/generator/digital_pattern_model.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/storage/scope_set.hpp"
#include "hantek/storage/session_document.hpp"

using namespace hantek;

namespace {

int import_set_vertical(const char* set_path, const char* session_path) {
    std::ifstream input(service::argument_path(set_path), std::ios::binary);
    if (!input) {
        std::cerr << "Não foi possível abrir o arquivo SET.\n";
        return 1;
    }
    const auto settings = storage::read_scope_set_channels(input);
    if (!settings) {
        std::cerr << (settings.error() == storage::ScopeSetError::InvalidHeader
                      ? "Cabeçalho SET inválido.\n" : "Tabela de canais SET truncada.\n");
        return 1;
    }
    auto [session, result] = storage::SessionDocument::load_from_file(service::argument_path(session_path));
    if (!session) {
        std::cerr << result.error << '\n';
        return 1;
    }
    for (const auto &warning : result.warnings) {
        std::cerr << warning << '\n';
    }
    const auto applied = storage::apply_scope_set_vertical(*settings, *session);
    if (!applied) {
        std::cerr << applied.error() << '\n';
        return 1;
    }
    if (applied->coupling_omitted) {
        std::cerr << "O acoplamento do arquivo SET não foi aplicado.\n";
    }
    if (applied->bandwidth_limit_omitted) {
        std::cerr << "O limite de banda do arquivo SET não foi aplicado.\n";
    }
    std::cout << session->to_json_string(true) << '\n';
    return std::cout ? 0 : 1;
}

int run_doctor(const char* cli_path, std::span<char*> options) {
#ifdef _WIN32
    (void)cli_path;
    constexpr int MODULE_PATH_BUFFER_WCHARS = 32'768;
    std::wstring module(MODULE_PATH_BUFFER_WCHARS, L'\0');
    const auto length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) {
        std::cerr << "Falha ao localizar hantek_cli.exe\n";
        return 1;
    }
    module.resize(length);
    const auto directory = std::filesystem::path(module).parent_path();
    const auto sibling = (directory / L"librescope_doctor.exe").wstring();
    std::vector<const wchar_t*> args{L"librescope_doctor.exe"};
    for (const std::string_view option : options) {
        if (option == "--json") {
            args.push_back(L"--json");
        } else if (option == "--claim") {
            args.push_back(L"--claim");
        } else if (option == "--protocol") {
            args.push_back(L"--protocol");
        } else {
            args.push_back(L"--unknown");
        }
    }
    args.push_back(nullptr);
    auto result = directory.empty() ? _wspawnvp(_P_WAIT, args[0], args.data())
                                    : _wspawnv(_P_WAIT, sibling.c_str(), args.data());
    if (result == -1 && errno == ENOENT && !directory.empty()) {
        result = _wspawnvp(_P_WAIT, args[0], args.data());
    }
    if (result != -1) {
        return static_cast<int>(result);
    }
#else
    const auto directory = std::filesystem::path(cli_path).parent_path();
    const auto sibling = directory / "librescope_doctor";
    char executable[] = "librescope_doctor";
    std::vector<char*> args{executable};
    args.insert(args.end(), options.begin(), options.end());
    args.push_back(nullptr);
    if (!directory.empty()) execv(sibling.c_str(), args.data());
    if (directory.empty() || errno == ENOENT) execvp(executable, args.data());
#endif
    std::cerr << "Falha ao executar librescope_doctor (errno " << errno << ")\n";
    return 1;
}

void print_help(const char* prog_name) {
    std::cout << "Hantek 1008C Linux Diagnostic & Simulation CLI (C++23)\n"
              << "Uso: " << prog_name << " [opcoes]\n\n"
              << "Opcoes de Aquisicao:\n"
              << "  --mode <sim|replay|usb>  Modo de operacao: sim (sintetico), replay (arquivo AMR) ou usb (hardware real)\n"
              << "  --file <arquivo.amr>     Arquivo AMR automotivo para replay (modo replay)\n"
              << "  --channels <1-8>         Quantidade de canais ativos (padrao: 4)\n"
              << "  --rate <2.4M|800k|400k|200k|80k|40k|20k|8k|4k|2k>  Taxa base (padrao: 200k)\n"
              << "  --duration <segundos>    Duracao da captura em segundos (padrao: 1.5)\n"
              << "  --export-csv <saida.csv> Exporta amostras capturadas para arquivo CSV\n"
              << "  --sparkline              Renderiza grafico ASCII de forma de onda\n\n"
              << "Opcoes do Gerador Digital D0..D7 (G30/G31):\n"
              << "  --generator              Executa teste/ensaio do gerador de sinais\n"
              << "  --gen-preset <preset>    Preset: square, ckp60_2, ckp36_1, stepper (padrao: square)\n"
              << "  --gen-speed-us <us>      Passo de tempo por ponto em microsegundos (padrao: 50.0)\n"
              << "  --gen-suspend <segundos> Aguarda antes de solicitar a parada (padrao: 2.0)\n"
              << "  --gen-readback           Executa leitura reversa (0xBA) da tabela gravada no hardware\n\n"
              << "Opcoes de Diagnostico e Portabilidade (G38):\n"
              << "  --doctor [--json] [--claim|--protocol]  Diagnostico USB, passivo por padrao\n"
              << "  --import-set-vertical SET SESSION  Importa escala, sonda e inversão para sessão JSON em stdout\n"
              << "  --help                   Exibe esta mensagem de ajuda\n\n"
              << "Exemplo:\n"
              << "  " << prog_name << " --mode sim --channels 4 --duration 1.0 --sparkline\n"
              << "  " << prog_name << " --mode replay --file Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr --sparkline\n"
              << "  " << prog_name << " --mode sim --generator --gen-preset ckp60_2 --gen-speed-us 25 --gen-readback\n"
              << "  " << prog_name << " --mode usb --channels 2 --duration 2.0 --sparkline\n";
}

std::string render_sparkline(std::span<const float> samples, size_t width) {
    if (samples.empty() || width == 0) {
        return "";
    }
    static const char levels[] = " _.-~*";
    const size_t num_levels = sizeof(levels) - 1;

    float min_v = *std::ranges::min_element(samples);
    float max_v = *std::ranges::max_element(samples);
    float span = max_v - min_v;
    constexpr float SPARKLINE_FLAT_SPAN_V = 1e-6F;
    if (span <= SPARKLINE_FLAT_SPAN_V) {
        span = 1.0F;
    }

    std::string spark;
    spark.reserve(width);
    const size_t step = std::max<size_t>(1, samples.size() / width);

    for (size_t i = 0; i < width && (i * step) < samples.size(); ++i) {
        float val = samples[i * step];
        float norm = (val - min_v) / span;
        size_t idx = std::min<size_t>(static_cast<size_t>(norm * (num_levels - 1)), num_levels - 1);
        spark += levels[idx];
    }
    return spark;
}

core::SampleRateCode parse_rate(std::string_view r) {
    if (r == "2.4M") {
        return core::SampleRateCode::Rate_2_4MSa;
    }
    if (r == "800k") {
        return core::SampleRateCode::Rate_800kSa;
    }
    if (r == "400k") {
        return core::SampleRateCode::Rate_400kSa;
    }
    if (r == "200k") {
        return core::SampleRateCode::Rate_200kSa;
    }
    if (r == "80k") {
        return core::SampleRateCode::Rate_80kSa;
    }
    if (r == "40k") {
        return core::SampleRateCode::Rate_40kSa;
    }
    if (r == "20k") {
        return core::SampleRateCode::Rate_20kSa;
    }
    if (r == "8k") {
        return core::SampleRateCode::Rate_8kSa;
    }
    if (r == "4k") {
        return core::SampleRateCode::Rate_4kSa;
    }
    if (r == "2k") {
        return core::SampleRateCode::Rate_2kSa;
    }
    return core::SampleRateCode::Rate_200kSa;
}

} // namespace

static int run_cli(int argc, char* argv[]) {
    if (argc > 1 && std::string_view(argv[1]) == "--import-set-vertical") {
        if (argc == 4) {
            return import_set_vertical(argv[2], argv[3]);
        }
        std::cerr << "Uso: hantek_cli --import-set-vertical entrada.set sessao.json\n";
        return 2;
    }
    std::string mode = "sim";
    std::string file_path;
    int channels = 4;
    std::string rate_str = "200k";
    constexpr double DEFAULT_CAPTURE_DURATION_S = 1.5;
    constexpr double MIN_CAPTURE_DURATION_S = 0.1;
    double duration = DEFAULT_CAPTURE_DURATION_S;
    std::string export_csv;
    bool show_sparkline = false;
    bool run_generator = false;
    std::string gen_preset = "square";
    double gen_speed_us = generator::DigitalPatternModel::kDefaultSpeedUs;
    constexpr double DEFAULT_GENERATOR_RUN_S = 2.0;
    double gen_suspend_sec = DEFAULT_GENERATOR_RUN_S;
    bool gen_readback = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_help(argv[0]);
            return 0;
        } else if (arg == "--doctor") {
            return run_doctor(argv[0], std::span(argv + i + 1, static_cast<size_t>(argc - i - 1)));
        } else if (arg == "--mode" && i + 1 < argc) {
            mode = argv[++i];
        } else if (arg == "--file" && i + 1 < argc) {
            file_path = argv[++i];
        } else if (arg == "--channels" && i + 1 < argc) {
            channels = std::clamp(std::stoi(argv[++i]), 1, protocol::ANALOG_INPUT_CHANNELS);
        } else if (arg == "--rate" && i + 1 < argc) {
            rate_str = argv[++i];
        } else if (arg == "--duration" && i + 1 < argc) {
            duration = std::max(MIN_CAPTURE_DURATION_S, std::stod(argv[++i]));
        } else if (arg == "--export-csv" && i + 1 < argc) {
            export_csv = argv[++i];
        } else if (arg == "--sparkline") {
            show_sparkline = true;
        } else if (arg == "--generator") {
            run_generator = true;
        } else if (arg == "--gen-preset" && i + 1 < argc) {
            run_generator = true;
            gen_preset = argv[++i];
        } else if (arg == "--gen-speed-us" && i + 1 < argc) {
            run_generator = true;
            gen_speed_us = std::stod(argv[++i]);
        } else if (arg == "--gen-suspend" && i + 1 < argc) {
            run_generator = true;
            gen_suspend_sec = std::stod(argv[++i]);
        } else if (arg == "--gen-readback") {
            run_generator = true;
            gen_readback = true;
        }
    }

    if (run_generator &&
        (!std::isfinite(gen_speed_us) ||
         gen_speed_us < generator::DigitalPatternModel::kMinSpeedUs ||
         gen_speed_us > generator::DigitalPatternModel::kMaxSpeedUs ||
         !std::isfinite(gen_suspend_sec) || gen_suspend_sec < 0.0)) {
        std::cerr << "Intervalo por ponto ou duracao do ensaio invalido.\n";
        return 2;
    }

    if (mode != "sim" && mode != "replay" && mode != "usb") {
        std::cerr << "Modo desconhecido: " << mode << "\n";
        return 1;
    }
    std::cout << "=========================================================\n"
              << "          HANTEK 1008C LINUX NATIVE CLI (C++23)          \n"
              << "=========================================================\n";

    std::unique_ptr<core::IDevice> device;
    if (mode == "usb") {
        device = std::make_unique<backends::UsbDevice>();
        std::cout << "Modo       : Hardware Fisico USB (libusb-1.0)\n";
    } else {
        auto sim = std::make_unique<backends::SimulatedDevice>();
        if (mode == "replay") {
            if (file_path.empty()) {
                std::cerr << "ERRO: Modo 'replay' requer parametro --file <arquivo.amr>\n";
                return 1;
            }
            std::cout << "Modo       : Replay de Arquivo AMR Automotivo\n"
                      << "Arquivo    : " << file_path << "\n";
            auto load_res = sim->load_amr_file(service::argument_path(file_path));
            if (!load_res) {
                std::cerr << "ERRO: Falha ao carregar arquivo AMR: " << static_cast<int>(load_res.error()) << "\n";
                return 1;
            }
        } else {
            std::cout << "Modo       : Gerador Sintetico Multicanal\n";
        }
        device = std::move(sim);
    }

    if (mode != "replay") {
        const auto rate_code = parse_rate(rate_str);
        const auto hz = mode == "usb" ? protocol::triggered_aggregate_rate_hz(rate_code)
                                      : core::aggregate_sample_rate_hz(rate_code);
        std::cout << "Canais     : " << channels << " canais ativos\n"
                  << "Taxa Base  : " << rate_str << " (" << hz << " Sa/s)\n";

        for (int ch = 0; ch < protocol::ANALOG_INPUT_CHANNELS; ++ch) {
            core::ChannelConfig cfg{};
            cfg.enabled = (ch < channels);
            cfg.range = core::VoltageRange::Range_20V;
            cfg.name = "CH" + std::to_string(ch + 1);
            if (auto result = device->configure_channel(ch, cfg); !result) {
                std::cerr << "Falha ao configurar CH" << ch + 1 << ": " << core::to_string(result.error()) << "\n";
                return 1;
            }
        }
        if (auto result = device->configure_sample_rate(rate_code); !result) {
            std::cerr << "Falha ao configurar taxa: " << core::to_string(result.error()) << "\n";
            return 1;
        }
    }

    auto open_res = device->open();
    if (!open_res) {
        std::cerr << "ERRO: Falha ao abrir dispositivo: " << core::to_string(open_res.error()) << "\n";
        return 1;
    }

    if (auto* usb = dynamic_cast<backends::UsbDevice*>(device.get())) {
        if (auto version = usb->read_arm_version(); !version) {
            std::cerr << "Falha ao ler firmware ARM: " << core::to_string(version.error()) << "\n";
            return 1;
        }
    }
    auto info = device->get_device_info();
    if (info) {
        std::cout << "Dispositivo : " << info->manufacturer << " " << info->product << "\n"
                  << "Identificadores: VID 0x" << std::hex << std::setw(4) << std::setfill('0') << info->vid
                  << " | PID 0x" << std::setw(4) << info->pid << std::dec << std::setfill(' ') << "\n"
                  << "Firmware   : " << info->firmware_version << "\n"
                  << "Serial     : " << (info->serial_number.empty() ? "desconhecido" : info->serial_number) << "\n";
    }

    if (run_generator) {
        constexpr double SQUARE_PRESET_FREQUENCY_HZ = 1000.0;
        constexpr int SQUARE_PRESET_POSITIONS = 40;
        constexpr double CKP_PRESET_SPEED_RPM = 1000.0;
        constexpr int CKP_PRESET_POSITIONS = 720;
        std::cout << "\n--- TESTE E ENSAIO DO GERADOR DIGITAL D0..D7 (G30/G31) ---\n";
        generator::DigitalPatternModel pat_model;
        if (gen_preset == "square") {
            pat_model = generator::DigitalPatternModel::make_square_wave(SQUARE_PRESET_FREQUENCY_HZ, SQUARE_PRESET_POSITIONS);
        } else if (gen_preset == "ckp60_2") {
            pat_model = generator::DigitalPatternModel::make_ckp_60_2(CKP_PRESET_SPEED_RPM, CKP_PRESET_POSITIONS);
        } else if (gen_preset == "ckp36_1") {
            pat_model = generator::DigitalPatternModel::make_ckp_36_1(CKP_PRESET_SPEED_RPM, CKP_PRESET_POSITIONS);
        } else if (gen_preset == "stepper") {
            pat_model = generator::DigitalPatternModel::make_stepper_motor();
        } else {
            pat_model = generator::DigitalPatternModel::make_default();
        }
        const auto step_us = static_cast<uint32_t>(std::round(gen_speed_us));
        pat_model.set_step_us(step_us);
        auto positions = pat_model.to_byte_positions();
        std::cout << "Preset         : " << pat_model.name() << "\n"
                  << "Pontos (N)     : " << pat_model.point_count() << "\n"
                  << "Trilhas        : " << pat_model.track_count() << " (D0..D7)\n"
                  << "Passo (us)     : " << pat_model.step_us() << " us\n"
                  << "Frequencia     : " << pat_model.frequency_hz() << " Hz\n"
                  << "Rotacao 720deg : " << pat_model.rpm(true) << " RPM\n";

        std::cout << "Enviando configuracao do gerador... ";
        auto cfg_res = device->configure_generator(step_us, positions);
        if (!cfg_res) {
            std::cerr << "FALHA: " << core::to_string(cfg_res.error()) << "\n";
            device->close();
            return 1;
        }
        std::cout << "OK (confirmado)\n";

        std::cout << "Solicitando ativacao do gerador... ";
        auto start_res = device->start_generator();
        if (!start_res) {
            std::cerr << "FALHA: " << core::to_string(start_res.error()) << "\n";
            device->close();
            return 1;
        }
        std::cout << "OK (backend confirmou a ativacao)\n";

        std::cout << "Aguardando " << gen_suspend_sec << " segundos antes da parada.\n";
        std::this_thread::sleep_for(std::chrono::duration<double>(gen_suspend_sec));

        std::cout << "Solicitando parada do gerador... ";
        if (const auto stopped = device->stop_generator(); !stopped) {
            std::cerr << "FALHA: parada sem confirmacao (" << core::to_string(stopped.error()) << ")\n";
            device->close();
            return 1;
        }
        std::cout << "OK (backend confirmou a parada)\n";

        if (gen_readback) {
            std::cout << "Lendo tabela apos a parada... ";
            const auto readback = device->readback_generator_pattern();
            if (!readback) {
                std::cerr << "FALHA: " << core::to_string(readback.error()) << "\n";
                device->close();
                return 1;
            }
            if (*readback != positions) {
                std::cerr << "FALHA: tabela lida diverge da tabela enviada\n";
                device->close();
                return 1;
            }
            std::cout << "OK (" << readback->size() << " pontos identicos)\n";
        }

        device->close();
        return 0;
    }

    std::cout << "Duracao    : " << duration << " segundos\n"
              << "---------------------------------------------------------\n";

    // Estruturas de agregacao de metricas
    std::atomic<uint64_t> total_batches{0};
    std::atomic<uint64_t> total_samples{0};
    core::SampleBatch last_batch{};
    std::mutex batch_mutex;

    // Buffer de exportacao CSV se solicitado
    std::vector<std::vector<float>> recorded_channels(protocol::ANALOG_INPUT_CHANNELS);

    device->set_data_callback([&](const core::SampleBatch& batch) {
        total_batches++;
        std::scoped_lock lock(batch_mutex);
        last_batch = batch;

        for (size_t ch = 0; ch < recorded_channels.size(); ++ch) {
            if (batch.is_channel_active(ch)) {
                total_samples += batch.sample_count(ch);
                if (!export_csv.empty() && batch.has_voltage_samples(ch)) {
                    auto& rec = recorded_channels[ch];
                    rec.insert(rec.end(), batch.channels[ch].begin(), batch.channels[ch].end());
                }
            }
        }
    });

    std::cout << "Iniciando aquisicao...";
    auto start_res = device->start_acquisition(core::AcquisitionMode::Triggered);
    if (!start_res) {
        std::cerr << "\nERRO ao iniciar aquisicao: " << core::to_string(start_res.error()) << "\n";
        return 1;
    }
    std::cout << " OK. Coletando dados...\n";

    const auto sleep_time = std::chrono::duration<double>(duration);
    std::this_thread::sleep_for(sleep_time);

    if (auto stopped = device->stop_acquisition(); !stopped) {
        std::cerr << "Falha de aquisicao: " << core::to_string(stopped.error()) << "\n";
        return 1;
    }
    std::cout << "Aquisicao concluida!\n"
              << "Lotes processados: " << total_batches.load() << "\n"
              << "Amostras totais:   " << total_samples.load() << "\n\n";

    // Exibe tabela de estatisticas dos canais
    constexpr int CHANNEL_COLUMN_CHARS = 6;
    constexpr int METRIC_COLUMN_CHARS = 10;
    constexpr int FREQUENCY_COLUMN_CHARS = 12;
    constexpr int WAVEFORM_COLUMN_CHARS = 26;
    constexpr int STANDARD_TABLE_CHARS = CHANNEL_COLUMN_CHARS + 5 * METRIC_COLUMN_CHARS + FREQUENCY_COLUMN_CHARS;
    constexpr int SPARKLINE_CHARS = 24;
    const std::string table_rule(STANDARD_TABLE_CHARS + (show_sparkline ? WAVEFORM_COLUMN_CHARS : 0), '-');
    std::cout << "=== RELATORIO E METRICAS DOS CANAIS ANALOGICOS ===\n";
    std::cout << std::left
              << std::setw(CHANNEL_COLUMN_CHARS) << "Canal"
              << std::setw(METRIC_COLUMN_CHARS) << "Amostras"
              << std::setw(METRIC_COLUMN_CHARS) << "Min (V)"
              << std::setw(METRIC_COLUMN_CHARS) << "Max (V)"
              << std::setw(METRIC_COLUMN_CHARS) << "Vpp (V)"
              << std::setw(METRIC_COLUMN_CHARS) << "Vrms (V)"
              << std::setw(FREQUENCY_COLUMN_CHARS) << "Freq (Hz)";
    if (show_sparkline) {
        std::cout << std::setw(WAVEFORM_COLUMN_CHARS) << "Forma de Onda (ASCII)";
    }
    std::cout << '\n' << table_rule << '\n';

    {
        std::scoped_lock lock(batch_mutex);
        for (size_t ch = 0; ch < last_batch.channels.size(); ++ch) {
            if (!last_batch.is_channel_active(ch)) {
                continue;
            }

            std::cout << std::left
                      << std::setw(CHANNEL_COLUMN_CHARS) << ("CH" + std::to_string(ch + 1))
                      << std::setw(METRIC_COLUMN_CHARS) << last_batch.sample_count(ch);
            const auto stats = last_batch.calculate_statistics(ch);
            if (!stats.valid) {
                std::cout << "Medidas em volts indisponiveis\n";
                continue;
            }
            std::cout << std::fixed << std::setprecision(3)
                      << std::setw(METRIC_COLUMN_CHARS) << stats.min_volts
                      << std::setw(METRIC_COLUMN_CHARS) << stats.max_volts
                      << std::setw(METRIC_COLUMN_CHARS) << stats.vpp_volts
                      << std::setw(METRIC_COLUMN_CHARS) << stats.rms_volts
                      << std::setw(FREQUENCY_COLUMN_CHARS) << (stats.estimated_freq_hz > 0 ? std::to_string(static_cast<int>(stats.estimated_freq_hz)) : "N/A");
            if (show_sparkline) {
                std::cout << std::setw(WAVEFORM_COLUMN_CHARS) << render_sparkline(last_batch.channels[ch], SPARKLINE_CHARS);
            }
            std::cout << "\n";
        }
    }
    std::cout << table_rule << "\n\n";

    // Exportacao CSV se solicitada
    if (!export_csv.empty()) {
        if (std::ranges::none_of(recorded_channels, [](const auto& channel) { return !channel.empty(); })) {
            std::cerr << "Nenhuma amostra em volts para exportar\n";
            return 1;
        }
        std::ofstream csv(service::argument_path(export_csv));
        if (csv.is_open()) {
            std::cout << "Exportando dados para CSV: " << export_csv << " ... ";
            csv << "sample_index";
            for (size_t ch = 0; ch < recorded_channels.size(); ++ch) {
                if (!recorded_channels[ch].empty()) {
                    csv << ",CH" << (ch + 1) << "_volts";
                }
            }
            csv << "\n";

            size_t max_rows = 0;
            for (const auto& channel : recorded_channels) {
                max_rows = std::max(max_rows, channel.size());
            }

            for (size_t i = 0; i < max_rows; ++i) {
                csv << i;
                for (const auto& channel : recorded_channels) {
                    if (!channel.empty()) {
                        csv << ",";
                        if (i < channel.size()) {
                            csv << channel[i];
                        }
                    }
                }
                csv << "\n";
            }
            csv.close();
            if (!csv) {
                std::cerr << "Erro ao gravar CSV: " << export_csv << "\n";
                return 1;
            }
            std::cout << "OK (" << max_rows << " linhas gravadas)\n";
        } else {
            std::cerr << "Nao foi possivel abrir o arquivo CSV para gravacao: " << export_csv << "\n";
            return 1;
        }
    }

    device->close();
    return 0;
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
    argv.reserve(arguments.size() + 1);
    for (auto &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    return run_cli(argc, argv.data());
}
#else
int main(int argc, char** argv) {
    return run_cli(argc, argv);
}
#endif
