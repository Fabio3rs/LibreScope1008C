#include <iostream>
#include <array>
#include <string_view>
#include <string>
#include <vector>
#include <memory>
#include <csignal>
#include <atomic>
#include <thread>
#include <chrono>
#include <iomanip>

#include "hantek/core/device.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/protocol/packets.hpp"

namespace {

std::atomic<bool> g_running{true};

void signal_handler(int signum) {
    if (signum == SIGINT || signum == SIGTERM) {
        g_running = false;

    }
}

void print_help(const char* prog) {
    std::cout << "LibreScope 1008C - Servico Headless de Aquisicao e Datalogging\n"
              << "Uso: " << prog << " [opcoes]\n\n"
              << "Opcoes:\n"
              << "  --device <sim|usb>        Backend de aquisicao (padrao: sim)\n"
              << "  --output <arquivo.lsrec>   Arquivo de gravacao binaria (padrao: capture.lsrec)\n"
              << "  --duration <segundos>     Duracao da gravacao em segundos (0 = continuo; padrao: 5)\n"
              << "  --samples <quantidade>    Limite maximo de amostras por canal (0 = ilimitado)\n"
              << "  --rate <0..9>             Indice da taxa agregada (padrao: 3 = 200 kSa/s)\n"
              << "  --channels <1..8>         Quantidade de canais ativos a partir do CH1 (padrao: 4)\n"
              << "  --mode <triggered|roll>   Modo de aquisicao de hardware (padrao: triggered)\n"
              << "  --storage <volts|raw>     Amostras em volts ou contagens ADC (raw requer USB)\n"
              << "  --verify                  Verifica estrutura, sequencia e CRC apos a gravacao\n"
#ifdef HANTEK_LOCAL_SERVICE
              << "  --serve NAME DIR          Serve local control requests and record to existing DIR\n"
#endif
              << "  --help                    Exibe esta ajuda\n";
}

} // namespace

int hantek::service::run_acquisition(int argc, char** argv, std::atomic_bool& running, Preview* preview, std::ostream& errors) {
    std::string device_type = "sim";
    std::string output_path = "capture.lsrec";
    double duration_sec = 5.0;
    uint64_t max_samples = 0;
    using hantek::core::SampleRateCode;
    auto rate_code = SampleRateCode::Rate_200kSa;
    int channel_count = 4;
    std::string acq_mode_str = "triggered";
    auto storage = hantek::recording::SampleStorageFormat::Float32_Volts;
    bool verify_after_run = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--device" && i + 1 < argc) {
            device_type = argv[++i];
        } else if (arg == "--output" && i + 1 < argc) {
            output_path = argv[++i];
        } else if (arg == "--duration" && i + 1 < argc) {
            duration_sec = std::stod(argv[++i]);
        } else if (arg == "--samples" && i + 1 < argc) {
            max_samples = std::stoull(argv[++i]);
        } else if (arg == "--rate") {
            const std::string_view value = i + 1 < argc ? argv[++i] : "";
            if (value.size() != 1 || value.front() < '0' || value.front() > '9') {
                errors << "[ERRO] --rate requer um indice de 0 a 9.\n";
                return 1;
            }
            rate_code = hantek::core::selectable_sample_rates[value.front() - '0'];
        } else if (arg == "--channels" && i + 1 < argc) {
            channel_count = std::clamp(std::stoi(argv[++i]), 1, 8);
        } else if (arg == "--mode" && i + 1 < argc) {
            acq_mode_str = argv[++i];
        } else if (arg == "--storage") {
            const std::string_view value = i + 1 < argc ? argv[++i] : "";
            if (value == "raw") storage = hantek::recording::SampleStorageFormat::RawAdc12_Int16;
            else if (value == "volts") storage = hantek::recording::SampleStorageFormat::Float32_Volts;
            else { errors << "Expected --storage volts or raw\n"; return 1; }
        } else if (arg == "--verify") {
            verify_after_run = true;
        } else if (arg == "--help") {
            print_help(argv[0]);
            return 0;
        }
    }

    std::cout << "========================================================\n"
              << "   LibreScope 1008C - Headless Acquisition Daemon       \n"
              << "========================================================\n"
              << "Backend:         " << device_type << "\n"
              << "Arquivo:         " << output_path << "\n"
              << "Canais Ativos:   " << channel_count << " (CH1 .. CH" << channel_count << ")\n"
              << "Taxa agregada:   " << hantek::core::aggregate_sample_rate_hz(rate_code) << " Sa/s" << "\n"
              << "Duracao:         " << (duration_sec > 0.0 ? std::to_string(duration_sec) + " s" : "Continua") << "\n"
              << "Modo:            " << acq_mode_str << "\n"
              << "Validacao CRC:   " << (verify_after_run ? "Ativada" : "Desativada") << "\n"
              << "========================================================\n\n";

    if ((device_type != "sim" && device_type != "usb") ||
        (acq_mode_str != "triggered" && acq_mode_str != "roll")) {
        errors << "Unknown device or acquisition mode\n";
        return 1;
    }
    if (storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16 && device_type != "usb") {
        errors << "Raw ADC recording requires a physical ADC source\n";
        return 1;
    }

    // 1. Instancia backend de dispositivo
    std::unique_ptr<hantek::core::IDevice> device;
    if (device_type == "usb") {
        device = std::make_unique<hantek::backends::UsbDevice>();
    } else {
        device = std::make_unique<hantek::backends::SimulatedDevice>();
    }

    auto open_res = device->open();
    if (!open_res) {
        errors << "[ERRO] Falha ao abrir backend " << device_type << ": "
                  << static_cast<int>(open_res.error()) << "\n";
        return 1;
    }

    // 2. Configura canais e taxa
    uint8_t channel_mask = 0;
    for (int ch = 0; ch < 8; ++ch) {
        hantek::core::ChannelConfig cfg{};
        cfg.enabled = (ch < channel_count);
        cfg.range = hantek::core::VoltageRange::Range_20V;
        cfg.name = "CH" + std::to_string(ch + 1);
        if (auto configured = device->configure_channel(static_cast<uint8_t>(ch), cfg); !configured) {
            errors << "CH" << ch + 1 << ": " << to_string(configured.error()) << "\n";
            device->close();
            return 1;
        }
        if (cfg.enabled) {
            channel_mask |= (1 << ch);
        }
    }

    if (auto result = device->configure_sample_rate(rate_code); !result) {
        errors << "[ERRO] Falha ao configurar taxa: " << static_cast<int>(result.error()) << "\n";
        device->close();
        return 1;
    }
    double sample_rate = hantek::core::aggregate_sample_rate_hz(rate_code);

    // 3. Inicializa gravador append-only
    hantek::recording::CaptureWriter writer;
    double channel_rate = 0;
    if (device_type == "sim") channel_rate = sample_rate;
    else if (acq_mode_str == "triggered") {
        channel_rate = hantek::protocol::triggered_channel_rate_hz(rate_code, static_cast<uint8_t>(channel_count));
    }
    const auto capture_path = preview ? std::filesystem::path(std::u8string(output_path.begin(), output_path.end())) : std::filesystem::path(output_path);
    auto wr_open = writer.open(capture_path, sample_rate, channel_mask, storage, channel_rate);
    if (!wr_open) {
        errors << "[ERRO] Falha ao criar arquivo de captura: " << output_path << "\n";
        device->close();
        return 1;
    }

    // 4. Configura callback de aquisição
    hantek::recording::RecordingQueue queue([&writer](const auto& batch) {
        return writer.write_batch(batch);
    });
    uint64_t samples_submitted = 0;
    device->set_data_callback([&](const hantek::core::SampleBatch& batch) {
        if (max_samples && samples_submitted >= max_samples) return;
        if (preview) preview->publish(batch);
        const size_t points = batch.channels[0].size();
        if (max_samples && points > max_samples - samples_submitted) {
            auto final_batch = batch;
            final_batch.trailing_adc_words.clear();
            final_batch.physical_scan_width = 0;
            const auto remaining = static_cast<size_t>(max_samples - samples_submitted);
            for (auto& ch : final_batch.channels) if (!ch.empty()) ch.resize(std::min(ch.size(), remaining));
            for (auto& ch : final_batch.raw_channels) if (!ch.empty()) ch.resize(std::min(ch.size(), remaining));
            if (queue.submit(final_batch)) samples_submitted += remaining;
            running = false;
        } else if (queue.submit(batch)) {
            samples_submitted += points;
            if (max_samples && samples_submitted >= max_samples) running = false;
        } else {
            running = false;
        }
    });

    // 5. Inicia aquisição
    auto acq_mode = (acq_mode_str == "roll") ? hantek::core::AcquisitionMode::Roll : hantek::core::AcquisitionMode::Triggered;
    auto start_res = device->start_acquisition(acq_mode);
    if (!start_res) {
        errors << "[ERRO] Falha ao iniciar aquisicao: " << static_cast<int>(start_res.error()) << "\n";
        writer.close();
        device->close();
        return 1;
    }

    std::cout << "[STATUS] Gravando fluxo de captura... Pressione Ctrl+C para encerrar.\n";

    if (preview) preview->recording = true;
    auto start_tp = std::chrono::steady_clock::now();
    while (running && device->is_acquiring() && queue.error() == hantek::core::DeviceError::None) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (preview) preview->blocks = writer.telemetry().total_blocks();
        std::cout << "\r" << writer.telemetry().format_status_line() << std::flush;

        if (duration_sec > 0.0) {
            auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_tp).count();
            if (elapsed >= duration_sec) {
                break;
            }
        }
    }

    std::cout << "\n\n[STATUS] Concluindo sessao e sincronizando buffers no disco...\n";
    const bool stopped_early = !device->is_acquiring();
    auto stopped = device->stop_acquisition();
    device->close();
    queue.finish();
    auto closed = writer.close();
    if (preview) {
        preview->blocks = writer.telemetry().total_blocks();
        preview->recording = false;
    }
    if (stopped_early || !stopped || !closed || queue.error() != hantek::core::DeviceError::None ||
        writer.telemetry().total_blocks() == 0 || writer.telemetry().gap_count()) {
        errors << "[ERRO] Blocos gravados: " << writer.telemetry().total_blocks()
                  << ", descartados: " << queue.dropped() << ", gaps: " << writer.telemetry().gap_count()
                  << ", fila: " << to_string(queue.error()) << "\n";
        if (stopped_early) errors << "Aquisicao interrompida pelo dispositivo\n";
        if (!stopped) errors << to_string(stopped.error()) << "\n";
        if (!closed) errors << to_string(closed.error()) << "\n";
        return 1;
    }

    std::cout << "[STATUS] Gravacao concluida com sucesso!\n"
              << "Total de Blocos:    " << writer.telemetry().total_blocks() << "\n"
              << "Total de Amostras:  " << writer.telemetry().total_samples() << "\n"
              << "Total Gravado:      " << (writer.telemetry().total_bytes() / (1024.0 * 1024.0)) << " MB\n"
              << "Gaps de Sequencia:  " << writer.telemetry().gap_count() << "\n"
              << "Overruns de Buffer: " << writer.telemetry().overrun_count() << "\n";

    if (const auto trailing = writer.telemetry().trailing_adc_words(); trailing != 0) {
        std::cout << "Palavras ADC finais fora de uma varredura completa: " << trailing << "\n";
    }

    // 6. Validacao pos-gravacao (se solicitada)
    if (verify_after_run) {
        std::cout << "\n[VALIDACAO] Verificando integridade estrutural e CRC32 do arquivo gravado...\n";
        hantek::recording::CaptureReader reader;
        auto rd_open = reader.open(capture_path);
        if (!rd_open) {
            errors << "[ERRO] Falha ao abrir arquivo para validacao: " << to_string(rd_open.error()) << "\n";
            return 1;
        }

        auto batches_res = reader.verify_remaining();
        if (!batches_res) {
            errors << "[FALHA] Erro de leitura/corrupcao no arquivo: " << to_string(batches_res.error()) << ", blocos validos: " << reader.valid_blocks_read() << "\n";
            return 1;
        }

        if (reader.valid_blocks_read() != writer.telemetry().total_blocks()) {
            errors << "[FALHA] Contagem de blocos diverge da sessao de gravacao\n";
            return 1;
        }
        std::cout << "[VALIDACAO OK] Estrutura, sequencia, contagem e CRC verificados.\n"
                  << "Blocos Lidos e Validados: " << reader.valid_blocks_read() << "\n"
                  << "Blocos Corrompidos:       " << reader.corrupted_blocks_count() << "\n"
                  << "Gaps Identificados:       " << reader.gaps_detected() << "\n"
                  << "Truncamento Anomalo:      " << (reader.is_truncated() ? "Sim" : "Nao") << "\n";
    }

    return 0;
}

#ifdef HANTEK_LOCAL_SERVICE
namespace hantek::service { int serve(int argc, char** argv, const std::atomic_bool& keep_serving); }
#endif

int main(int argc, char** argv) {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
    if (argc > 1 && std::string_view(argv[1]) == "--serve") {
#ifdef HANTEK_LOCAL_SERVICE
        return hantek::service::serve(argc, argv, g_running);
#else
        std::cerr << "Local service mode requires Qt Core and Network at build time.\n";
        return 1;
#endif
    }
    return hantek::service::run_acquisition(argc, argv, g_running, nullptr, std::cerr);
}
