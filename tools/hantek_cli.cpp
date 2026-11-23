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
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"


using namespace hantek;

namespace {

void print_help(const char* prog_name) {
    std::cout << "Hantek 1008C Linux Diagnostic & Simulation CLI (C++23)\n"
              << "Uso: " << prog_name << " [opcoes]\n\n"
              << "Opcoes:\n"
              << "  --mode <sim|replay|usb>  Modo de operacao: sim (sintetico), replay (arquivo AMR) ou usb (hardware real)\n"
              << "  --file <arquivo.amr>     Arquivo AMR automotivo para replay (modo replay)\n"
              << "  --channels <1-8>         Quantidade de canais ativos (padrao: 4)\n"
              << "  --rate <2.4M|800k|400k|200k|80k|40k|20k|8k|4k|2k>  Taxa base (padrao: 200k)\n"
              << "  --duration <segundos>    Duracao da captura em segundos (padrao: 1.5)\n"
              << "  --export-csv <saida.csv> Exporta amostras capturadas para arquivo CSV\n"
              << "  --sparkline              Renderiza grafico ASCII de forma de onda\n"
              << "  --help                   Exibe esta mensagem de ajuda\n\n"
              << "Exemplo:\n"
              << "  " << prog_name << " --mode sim --channels 4 --duration 1.0 --sparkline\n"
              << "  " << prog_name << " --mode replay --file Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr --sparkline\n"
              << "  " << prog_name << " --mode usb --channels 2 --duration 2.0 --sparkline\n";
}

std::string render_sparkline(std::span<const float> samples, size_t width = 24) {
    if (samples.empty() || width == 0) return "";
    static const char levels[] = " _.-~*";
    const size_t num_levels = sizeof(levels) - 1;

    float min_v = *std::min_element(samples.begin(), samples.end());
    float max_v = *std::max_element(samples.begin(), samples.end());
    float span = max_v - min_v;
    if (span <= 1e-6f) span = 1.0f;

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
    if (r == "2.4M") return core::SampleRateCode::Rate_2_4MSa;
    if (r == "800k") return core::SampleRateCode::Rate_800kSa;
    if (r == "400k") return core::SampleRateCode::Rate_400kSa;
    if (r == "200k") return core::SampleRateCode::Rate_200kSa;
    if (r == "80k")  return core::SampleRateCode::Rate_80kSa;
    if (r == "40k")  return core::SampleRateCode::Rate_40kSa;
    if (r == "20k")  return core::SampleRateCode::Rate_20kSa;
    if (r == "8k")   return core::SampleRateCode::Rate_8kSa;
    if (r == "4k")   return core::SampleRateCode::Rate_4kSa;
    if (r == "2k")   return core::SampleRateCode::Rate_2kSa;
    return core::SampleRateCode::Rate_200kSa;
}

} // namespace

int main(int argc, char* argv[]) {
    std::string mode = "sim";
    std::string file_path = "";
    int channels = 4;
    std::string rate_str = "200k";
    double duration = 1.5;
    std::string export_csv = "";
    bool show_sparkline = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_help(argv[0]);
            return 0;
        } else if (arg == "--mode" && i + 1 < argc) {
            mode = argv[++i];
        } else if (arg == "--file" && i + 1 < argc) {
            file_path = argv[++i];
        } else if (arg == "--channels" && i + 1 < argc) {
            channels = std::clamp(std::stoi(argv[++i]), 1, 8);
        } else if (arg == "--rate" && i + 1 < argc) {
            rate_str = argv[++i];
        } else if (arg == "--duration" && i + 1 < argc) {
            duration = std::max(0.1, std::stod(argv[++i]));
        } else if (arg == "--export-csv" && i + 1 < argc) {
            export_csv = argv[++i];
        } else if (arg == "--sparkline") {
            show_sparkline = true;
        }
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
            auto load_res = sim->load_amr_file(file_path);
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

        for (int ch = 0; ch < 8; ++ch) {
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

    std::cout << "Duracao    : " << duration << " segundos\n"
              << "---------------------------------------------------------\n";

    // Estruturas de agregacao de metricas
    std::atomic<uint64_t> total_batches{0};
    std::atomic<uint64_t> total_samples{0};
    core::SampleBatch last_batch{};
    std::mutex batch_mutex;

    // Buffer de exportacao CSV se solicitado
    std::vector<std::vector<float>> recorded_channels(8);

    device->set_data_callback([&](const core::SampleBatch& batch) {
        total_batches++;
        std::lock_guard<std::mutex> lock(batch_mutex);
        last_batch = batch;

        for (size_t ch = 0; ch < 8; ++ch) {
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
    std::cout << "=== RELATORIO E METRICAS DOS CANAIS ANALOGICOS ===\n";
    std::cout << std::left
              << std::setw(6)  << "Canal"
              << std::setw(10) << "Amostras"
              << std::setw(10) << "Min (V)"
              << std::setw(10) << "Max (V)"
              << std::setw(10) << "Vpp (V)"
              << std::setw(10) << "Vrms (V)"
              << std::setw(12) << "Freq (Hz)";
    if (show_sparkline) {
        std::cout << std::setw(26) << "Forma de Onda (ASCII)";
    }
    std::cout << "\n";
    std::cout << std::string(show_sparkline ? 94 : 68, '-') << "\n";

    {
        std::lock_guard<std::mutex> lock(batch_mutex);
        for (size_t ch = 0; ch < 8; ++ch) {
            if (!last_batch.is_channel_active(ch)) continue;

            std::cout << std::left
                      << std::setw(6)  << ("CH" + std::to_string(ch + 1))
                      << std::setw(10) << last_batch.sample_count(ch);
            const auto stats = last_batch.calculate_statistics(ch);
            if (!stats.valid) {
                std::cout << "Medidas em volts indisponiveis\n";
                continue;
            }
            std::cout << std::fixed << std::setprecision(3)
                      << std::setw(10) << stats.min_volts
                      << std::setw(10) << stats.max_volts
                      << std::setw(10) << stats.vpp_volts
                      << std::setw(10) << stats.rms_volts
                      << std::setw(12) << (stats.estimated_freq_hz > 0 ? std::to_string(static_cast<int>(stats.estimated_freq_hz)) : "N/A");
            if (show_sparkline) {
                std::cout << std::setw(26) << render_sparkline(last_batch.channels[ch], 24);
            }
            std::cout << "\n";
        }
    }
    std::cout << std::string(show_sparkline ? 94 : 68, '-') << "\n\n";

    // Exportacao CSV se solicitada
    if (!export_csv.empty()) {
        if (std::ranges::none_of(recorded_channels, [](const auto& channel) { return !channel.empty(); })) {
            std::cerr << "Nenhuma amostra em volts para exportar\n";
            return 1;
        }
        std::ofstream csv(export_csv);
        if (csv.is_open()) {
            std::cout << "Exportando dados para CSV: " << export_csv << " ... ";
            csv << "sample_index";
            for (size_t ch = 0; ch < 8; ++ch) {
                if (!recorded_channels[ch].empty()) {
                    csv << ",CH" << (ch + 1) << "_volts";
                }
            }
            csv << "\n";

            size_t max_rows = 0;
            for (size_t ch = 0; ch < 8; ++ch) {
                max_rows = std::max(max_rows, recorded_channels[ch].size());
            }

            for (size_t i = 0; i < max_rows; ++i) {
                csv << i;
                for (size_t ch = 0; ch < 8; ++ch) {
                    if (!recorded_channels[ch].empty()) {
                        csv << ",";
                        if (i < recorded_channels[ch].size()) csv << recorded_channels[ch][i];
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
