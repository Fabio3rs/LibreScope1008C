#include <algorithm>
#include <iostream>
#include <array>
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
#include <fstream>
#include <limits>
#include <sstream>
#include <utility>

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


namespace hantek::service {

int verify_capture(const std::filesystem::path& capture_path, std::ostream& errors,
                   std::optional<uint64_t> expected_blocks, uint64_t expected_gaps) {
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
        if (reader.gaps_detected()) {
            errors << "Gaps de sequencia: " << reader.gaps_detected() << "\n";
        }
        const auto& flags = reader.acquisition_errors();
        if (flags.first_sequence) {
            errors << "Flags de aquisicao: primeira sequencia "
                   << *flags.first_sequence << ", overruns: " << flags.overruns
                   << ", blocos marcados como truncados: "
                   << flags.truncated_blocks
                   << ", erros de hardware: " << flags.hardware_errors << "\n";
        }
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

namespace {

std::unique_ptr<core::IDevice> open_device(AcquisitionOptions& o, const AcquisitionPlan& plan,
                                           std::unique_ptr<protocol::ITransport> usb_transport,
                                           std::optional<recording::ChannelRanges>& ranges,
                                           std::optional<recording::CaptureTransformExtension>& transforms,
                                           std::ostream& errors) {
    using hantek::core::AcquisitionMode;
    std::unique_ptr<hantek::core::IDevice> device;
    if (o.device_type == "usb") {
        using UsbDevice = hantek::backends::UsbDevice;
        const bool raw_only = o.storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16;
        const auto samples = raw_only ? UsbDevice::Samples::RawOnly : UsbDevice::Samples::VoltsOnly;
        device = usb_transport
            ? std::make_unique<UsbDevice>(std::move(usb_transport), samples, plan.mode)
            : std::make_unique<UsbDevice>(samples, plan.mode);
    } else {
        device = std::make_unique<hantek::backends::SimulatedDevice>();
    }

    if (o.usb_timing) {
        static_cast<hantek::backends::UsbDevice *>(device.get())
            ->enable_usb_timing();
    }

    // 2. Configura canais e taxa
    if (o.device_type == "usb") {
        ranges.emplace();
    }
    if (o.storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16) {
        transforms.emplace();
    }
    for (int ch = 0; ch < AcquisitionOptions::CHANNEL_SLOTS; ++ch) {
        auto& cfg = o.channel_settings[ch];
        cfg.enabled = (o.channel_mask & (1U << ch)) != 0;
        if (ranges && cfg.enabled) {
            (*ranges)[ch] = static_cast<uint8_t>(cfg.range);
        }
        if (transforms && cfg.enabled) {
            auto& saved = transforms->channels[ch];
            const auto nominal = hantek::core::ChannelTransform::from_config(cfg);
            saved.v_per_lsb = nominal.v_per_lsb;
            saved.cal_offset = nominal.cal_offset;
            saved.probe_attenuation = nominal.probe_attenuation;
            saved.unit = static_cast<uint8_t>(o.probe_units[ch]);
            saved.inverted = (o.inverted_channels_mask & (1U << ch)) != 0;
        }
        cfg.name = "CH" + std::to_string(ch + 1);
        if (auto configured = device->configure_channel(static_cast<uint8_t>(ch), cfg); !configured) {
            errors << "CH" << ch + 1 << ": " << to_string(configured.error()) << "\n";
            device->close();
            return nullptr;
        }
    }

    if (auto result = device->configure_sample_rate(o.rate_code); !result) {
        errors << "[ERRO] Falha ao configurar taxa: " << to_string(result.error()) << "\n";
        device->close();
        return nullptr;
    }

    if (o.device_type == "usb" && plan.mode == AcquisitionMode::Triggered) {
        const bool automatic = o.trigger == "auto" || (o.trigger.empty() && !o.single_mode);
        const auto percent = static_cast<uint8_t>(o.pre_trigger.value_or(50));
        auto slope = o.trigger_edge.value_or(hantek::core::TriggerSlope::Rising);
        if (plan.trigger_inverted) {
            slope = (slope == hantek::core::TriggerSlope::Rising)
                ? hantek::core::TriggerSlope::Falling
                : hantek::core::TriggerSlope::Rising;
        }
        float raw_trigger_level = o.trigger_level.value_or(0);
        if (plan.trigger_inverted) {
            raw_trigger_level = -raw_trigger_level;
        }
        if (auto result = device->configure_trigger({.channel = plan.trigger_source, .slope = slope, .level_volts = raw_trigger_level,
                .pre_trigger_percent = percent, .auto_trigger = automatic}); !result) {
            errors << "[ERRO] Falha ao configurar disparo: " << to_string(result.error()) << "\n";
            return nullptr;
        }
        std::cout << "Disparo: " << (automatic ? "auto" : "normal") << "\n";
    }
    auto open_res = device->open();
    if (!open_res) {
        errors << "[ERRO] Falha ao abrir backend " << o.device_type << ": "
                  << to_string(open_res.error()) << "\n";
        return nullptr;
    }
    if (o.usb_calibration) {
        auto& usb = static_cast<backends::UsbDevice&>(*device);
        if (const auto installed = usb.set_calibration(*o.usb_calibration); !installed) {
            errors << "Perfil USB: " << to_string(installed.error()) << '\n';
            return nullptr;
        }
        if (transforms) {
            for (int ch = 0; ch < AcquisitionOptions::CHANNEL_SLOTS; ++ch) {
                if (o.channel_settings[ch].enabled) {
                    const auto effective = usb.channel_transform(static_cast<uint8_t>(ch));
                    transforms->channels[ch].cal_zero = effective.cal_zero;
                    transforms->channels[ch].cal_gain = effective.cal_gain;
                    if (effective.voltage_curve.complete()) {
                        transforms->curves[ch] = effective.voltage_curve;
                    }
                }
            }
        }
    }

    auto* sim_dev = dynamic_cast<hantek::backends::SimulatedDevice*>(device.get());
    if (sim_dev && o.sim_ch1_hz) {
        constexpr float REFERENCE_TONE_PEAK_V = 2.5F;
        hantek::backends::SyntheticChannelParams params;
        params.frequency_hz = *o.sim_ch1_hz;
        params.amplitude_volts = REFERENCE_TONE_PEAK_V;
        sim_dev->set_synthetic_channel(0, params);
    }
    if (sim_dev && o.single_mode) {
        sim_dev->set_single_shot(true);
    }
    return device;
}

bool recoverable_usb_error(core::DeviceError error) {
    using core::DeviceError;
    return error == DeviceError::Timeout || error == DeviceError::CommunicationFailed ||
           error == DeviceError::DeviceNotFound || error == DeviceError::BufferOverflow ||
           error == DeviceError::IoError;
}

// Reopening the USB session after an interrupted read.
struct UsbRecovery {
    bool reopening{false};
    std::optional<uint64_t> sequence;            // first sequence the interruption lost
    std::chrono::steady_clock::time_point started;
    size_t attempts{0};
    size_t discarded_bytes{0};                   // received but unpublished when the reads stopped

    // Closes the interrupted session and records the gap; false when the
    // acquisition ended normally or the error is not recoverable.
    bool begin(backends::UsbDevice& usb, uint64_t next_sequence, Preview* preview);
    void try_rearm(backends::UsbDevice& usb, core::AcquisitionMode mode, const std::atomic_bool& running,
                   bool report_timing);
};

bool UsbRecovery::begin(backends::UsbDevice& usb, uint64_t next_sequence, Preview* preview) {
    const auto ended = usb.stop_acquisition();
    if (ended || !recoverable_usb_error(ended.error())) {
        return false;
    }
    started = std::chrono::steady_clock::now();
    attempts = 0;
    discarded_bytes += usb.unpublished_stream_bytes();
    const auto failed_exchange = usb.failed_usb_exchange();
    usb.close();
    reopening = true;
    sequence = next_sequence;
    if (preview) {
        Preview::UsbGapCause cause{ended.error(), std::nullopt};
        if (failed_exchange) {
            cause.opcode = failed_exchange->opcode;
            cause.inbound = failed_exchange->inbound;
        }
        preview->begin_usb_recovery(next_sequence, cause);
    }
    std::cout << "\n[LACUNA] Leitura USB interrompida (" << to_string(ended.error()) << ")";
    if (failed_exchange) {
        std::cout << " no comando USB 0x" << std::hex << std::uppercase << unsigned(failed_exchange->opcode)
                  << std::nouppercase << std::dec << (failed_exchange->inbound ? " IN" : " OUT");
    }
    std::cout << "; reabrindo a sessao na sequencia esperada " << next_sequence << ".\n";
    return true;
}

void UsbRecovery::try_rearm(backends::UsbDevice& usb, core::AcquisitionMode mode, const std::atomic_bool& running,
                            bool report_timing) {
    ++attempts;
    if (!usb.open()) {
        return;
    }
    // A new handshake resets the bank cursors. Reserve a sequence for the
    // interruption; the missing physical duration is unknown.
    if (!running || !usb.start_acquisition(mode, *sequence + 1)) {
        usb.close();
        return;
    }
    reopening = false;
    if (report_timing) {
        const auto elapsed = std::chrono::steady_clock::now() - started;
        std::cout << "[USB] Rearme apos " << attempts << " tentativa(s), em "
                  << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                  << " ms; primeira sequencia prevista " << *sequence + 1 << ".\n";
    }
}

recording::ClosureReason closure_reason(const AcquisitionOptions& o, core::DeviceError queue_error, bool device_failed,
                                        bool terminal_gap, uint64_t total_blocks) {
    using recording::ClosureReason;
    if (queue_error == core::DeviceError::DiskSpaceLow) {
        return ClosureReason::DiskSpaceLow;
    }
    if (queue_error == core::DeviceError::IoError) {
        return ClosureReason::IoError;
    }
    if (device_failed) {
        return ClosureReason::DeviceDisconnected;
    }
    if (queue_error != core::DeviceError::None || terminal_gap ||
        total_blocks == 0) {
        return ClosureReason::Interrupted;
    }
    if (o.single_mode) {
        return ClosureReason::SingleCompleted;
    }
    return o.max_samples > 0 ? ClosureReason::MaxSamplesReached : ClosureReason::Normal;
}

// MemAvailable from /proc/meminfo, when the platform has it.
std::optional<std::uint64_t> available_memory_bytes() {
    constexpr std::string_view AVAILABLE_MEMORY_FIELD = "MemAvailable:";
    constexpr int BYTES_PER_KIB = 1024;
    std::ifstream meminfo("/proc/meminfo");
    std::string line;
    while (std::getline(meminfo, line)) {
        if (!line.starts_with(AVAILABLE_MEMORY_FIELD)) {
            continue;
        }
        std::istringstream fields(line.substr(AVAILABLE_MEMORY_FIELD.size()));
        std::uint64_t kib = 0;
        if (fields >> kib) {
            return kib * BYTES_PER_KIB;
        }
    }
    return std::nullopt;
}

// Default queue RAM cap: 5% of the memory available at start, between 16 MiB and
// 512 MiB. On a Pi 4 with ~7 GiB free that is ~350 MiB; on a Pi 3B+ with ~600 MiB
// free, ~30 MiB. Without the figure the cap stays off, as before.
std::uint64_t queue_memory_budget(const AcquisitionOptions& o) {
    if (o.queue_memory_bytes) {
        return *o.queue_memory_bytes;
    }
    const auto available = available_memory_bytes();
    if (!available) {
        return 0;
    }
    constexpr int AUTO_QUEUE_MEMORY_DIVISOR = 20;
    constexpr auto AUTO_QUEUE_MIN_BYTES = std::uint64_t{16} << 20;
    constexpr auto AUTO_QUEUE_MAX_BYTES = std::uint64_t{512} << 20;
    return std::clamp<std::uint64_t>(*available / AUTO_QUEUE_MEMORY_DIVISOR,
                                     AUTO_QUEUE_MIN_BYTES, AUTO_QUEUE_MAX_BYTES);
}

// The live status line's queue counters.
void print_queue_status(const recording::RecordingQueue& queue, std::optional<std::uint64_t> rotation_ns,
                        std::optional<std::uint64_t> segment_sync_ns) {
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
              << " | Fila pico bytes: " << stats.peak_in_flight_bytes
              << " | Fila teto bytes: " << stats.memory_budget_bytes
              << " | Fila recusas por memoria: " << stats.memory_rejections
              << " | Fila bytes liberados: " << stats.trimmed_bytes;
    if (rotation_ns) {
        std::cout << " | Rotacao max ns: " << *rotation_ns;
    }
    if (segment_sync_ns) {
        std::cout << " | Sync segmento max ns: " << *segment_sync_ns;
    }
}

// Losses and anomalies of the USB session; returns the bytes of the window the stop interrupted.
size_t report_usb_session(const backends::UsbDevice& usb, size_t recovery_bytes, size_t unpublished_bytes,
                          std::ostream& errors) {
    if (auto lost = usb.discarded_windows()) {
        std::cout << "Janelas USB descartadas nesta sessao: " << lost << "\n";
    }
    if (recovery_bytes) {
        std::cout << "Bytes descartados ao reabrir USB: " << recovery_bytes
                  << "\n";
    }
    const auto cancelled_bytes = usb.cancelled_window_bytes();
    if (cancelled_bytes) {
        std::cout << "Bytes da janela interrompida pela parada: "
                  << cancelled_bytes << "\n";
    }
    if (auto bytes = usb.first_nonzero_scan_count()) {
        errors << "Primeira contagem C9 diferente de zero: " << bytes << "\n";
    }
    if (auto bytes = usb.last_oversize_scan_count()) {
        errors << "Ultima contagem C9 acima de 64 bytes: " << bytes << "\n";
    }
    if (auto count = usb.quarantined_scan_packets()) {
        std::cout << "Pacotes Scan isolados: " << count << "\n";
    }
    if (unpublished_bytes) {
        errors << "Bytes USB recebidos e nao publicados: " << unpublished_bytes
               << "\n";
    }
    return cancelled_bytes;
}

void print_recording_summary(const recording::RecordingQueue::Statistics& queue_stats,
                             const recording::SessionTelemetry& telemetry, std::uint64_t gap_regions,
                             int channel_count, double acquisition_seconds) {
    constexpr double BYTES_PER_MIB = 1024.0 * 1024.0;
    std::cout << "Blocos recusados pela fila: " << queue_stats.rejected
              << ", abandonados na fila: " << queue_stats.abandoned << "\n";
    const auto samples_per_channel = telemetry.total_samples() / static_cast<uint64_t>(channel_count);
    std::cout << "Total de Blocos:    " << telemetry.total_blocks() << "\n"
              << "Total de Amostras:  " << telemetry.total_samples() << "\n"
              << "Amostras por canal: " << samples_per_channel << "\n"
              << "Taxa gravada por canal: "
              << (acquisition_seconds > 0 ? samples_per_channel / acquisition_seconds : 0.0) << " Sa/s\n"
              << "Total Gravado:      " << (telemetry.total_bytes() / BYTES_PER_MIB) << " MB\n"
              << "Gaps de Sequencia:  " << gap_regions << "\n"
              << "Overruns de Buffer: " << telemetry.overrun_count() << "\n";

    if (const auto trailing = telemetry.trailing_adc_words(); trailing != 0) {
        std::cout << "Palavras ADC finais fora de uma varredura completa: " << trailing << "\n";
    }
}

} // namespace

int run_acquisition(int argc, char** argv, std::atomic_bool& running, Preview* preview,
                                    std::ostream& errors, std::stop_token stop,
                                    std::unique_ptr<protocol::ITransport> usb_transport) {
    AcquisitionOptions options;
    if (const auto exit_code =
            parse_acquisition_options(argc, argv, options, errors)) {
        return *exit_code;
    }
    return run_acquisition(std::move(options), running, preview, errors, stop, std::move(usb_transport));
}

int run_acquisition(AcquisitionOptions o, std::atomic_bool& running, Preview* preview,
                                    std::ostream& errors, std::stop_token stop,
                                    std::unique_ptr<protocol::ITransport> usb_transport) {
    using hantek::core::SampleRateCode;
    auto& device_type = o.device_type;
    auto& output_path = o.output_path;
    auto& duration_sec = o.duration_sec;
    auto& max_samples = o.max_samples;
    auto& channel_count = o.channel_count;
    auto& channel_mask = o.channel_mask;
    auto& probe_units = o.probe_units;
    auto& inverted_channels_mask = o.inverted_channels_mask;
    auto& acq_mode_str = o.acq_mode_str;
    auto& trigger = o.trigger;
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
    auto& queue_policy = o.queue_policy;
    auto& queue_blocks = o.queue_blocks;
    auto& flush_ms = o.flush_ms;
    using hantek::core::AcquisitionMode;
    const auto planned = plan_acquisition(o, errors);
    if (!planned) {
        return 1;
    }
    const auto& plan = *planned;
    const auto& [acq_mode, continuous_usb, rotating, sample_rate, channel_rate, first_channel, source,
                 source_inverted] = plan;
    if (describe_rate) {
        std::cout << rate_description(o, plan) << '\n';
        return 0;
    }
    std::cout << "========================================================\n"
              << "   LibreScope 1008C - Headless Acquisition Daemon       \n"
              << "========================================================\n"
              << "Backend:         " << device_type << "\n"
              << "Arquivo:         " << output_path << "\n"
              << "Canais Ativos:   " << channel_count << " (mascara " << unsigned(channel_mask) << ")\n"
              << "Taxa nominal por canal: " << channel_rate << " Sa/s\n";
    if (device_type == "usb") {
        std::cout << "Taxa agregada:   " << sample_rate
                  << (continuous_usb ? " palavras/s\n" : " Sa/s\n");
    }
    std::cout
              << "Duracao:         " << (duration_sec > 0.0 ? std::to_string(duration_sec) + " s" : "Continua") << "\n"
              << "Modo:            " << acq_mode_str << "\n"
              << "Validacao CRC:   " << (verify_after_run ? "Ativada" : "Desativada") << "\n"
              << "========================================================\n\n";

    std::optional<hantek::recording::ChannelRanges> ranges;
    std::optional<hantek::recording::CaptureTransformExtension> transforms;
    auto device = open_device(o, plan, std::move(usb_transport), ranges, transforms, errors);
    if (!device) {
        return 1;
    }

    // 3. Inicializa gravador append-only (se habilitado)
    hantek::recording::CaptureWriter writer;
    hantek::recording::RotatingCaptureWriter rotated;
    hantek::recording::RotationPolicy rotation;
    if (rotate_bytes) {
        rotation.max_segment_bytes = rotate_bytes;
    }
    if (rotate_seconds) {
        rotation.max_segment_duration = std::chrono::seconds(rotate_seconds);
    }
    if (disk_reserve_bytes) {
        rotation.min_disk_free_bytes = *disk_reserve_bytes;
    }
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
            if (wr_open.error() == hantek::core::DeviceError::DiskSpaceLow) {
                errors << "Espaco livre abaixo da reserva de "
                       << rotation.min_disk_free_bytes << " bytes.\n";
            }
            std::error_code ec;
            if (creation == hantek::recording::CaptureCreation::Exclusive &&
                std::filesystem::exists(capture_path, ec)) {
                errors << "O caminho ja existe. Escolha outro nome ou use --overwrite para substituir.\n";
            }
            device->close();
            return 1;
        }
    }

    // 4. Configura callback de aquisição
    hantek::recording::RecordingQueue queue(
        [&writer, &rotated, rotating, record](const auto &batch)
            -> std::expected<void, hantek::core::DeviceError> {
            if (!record) {
                return {};
            }
            return rotating ? rotated.write_batch(batch)
                            : writer.write_batch(batch);
        },
        [&writer, &rotated, rotating, &flushed_blocks, preview,
         record]() -> std::expected<void, hantek::core::DeviceError> {
            if (!record) {
                return {};
            }
            auto result = rotating ? rotated.flush() : writer.flush();
            if (result && preview) {
                preview->blocks = flushed_blocks();
            }
            return result;
        },
        queue_policy, static_cast<size_t>(queue_blocks),
        std::chrono::milliseconds(flush_ms));
    if (record) {
        constexpr int MIB_SHIFT = 20;
        const auto budget = queue_memory_budget(o);
        queue.set_memory_budget(static_cast<size_t>(std::min<std::uint64_t>(budget, std::numeric_limits<size_t>::max())));
        std::cout << "Fila de gravacao: " << queue.capacity() << " blocos, teto de RAM "
                  << (budget ? std::to_string(budget >> MIB_SHIFT) + " MiB" : std::string("desativado")) << "\n";
    }
    auto update_diagnostics = [&](size_t unpublished_bytes,
                                  size_t cancelled_bytes = 0) {
        if (!preview) {
            return;
        }
        const auto stats = queue.statistics();
        preview->set_recording_diagnostics(
            {stats.peak_size,
             stats.rejected,
             stats.abandoned,
             record ? telemetry.gap_count() : 0,
             record ? telemetry.overrun_count() : 0,
             unpublished_bytes,
             record ? telemetry.total_blocks() : 0,
             cancelled_bytes,
             preview->preview_drops(),
             stats.in_flight_bytes,
             queue.max_capacity(),
             queue_policy ==
                     hantek::recording::QueueOverflowPolicy::DropAndRecordGap
                 ? "drop"
                 : (queue_policy == hantek::recording::QueueOverflowPolicy::
                                        BlockProducer
                        ? "block"
                        : "stop"),
             stats.max_write_ns,
             stats.max_flush_ns,
             stats.max_queue_wait_ns,
             rotating ? rotated.max_rotation_ns() : 0,
             stats.occupied_slots,
             stats.retained_bytes,
             stats.peak_in_flight_bytes,
             record ? static_cast<unsigned>(flush_ms) : 0U});
    };
    uint64_t samples_submitted = 0;
    uint64_t next_sequence = 0;
    bool terminal_queue_gap = false;
    std::mutex stop_mutex;
    std::condition_variable stop_event;
    auto request_stop = [&] {
        {
            std::scoped_lock lock(stop_mutex);
            running = false;
        }
        stop_event.notify_one();
    };
    std::stop_callback service_stop(stop, request_stop);
    const auto preview_session_id = preview ? "live:" + std::to_string(preview->history.generation()) : std::string{};
    std::atomic_bool single_window_claimed{false};
    device->set_data_callback([&](const hantek::core::SampleBatch &input) {
        if (single_mode &&
            single_window_claimed.exchange(true, std::memory_order_relaxed)) {
            return;
        }
        if (max_samples && samples_submitted >= max_samples) {
            return;
        }
        std::optional<hantek::core::SampleBatch> inverted;
        if (inverted_channels_mask && (preview || storage == hantek::recording::SampleStorageFormat::Float32_Volts)) {
            inverted.emplace(input);
            for (size_t ch = 0; ch < inverted->channels.size(); ++ch) {
                if (!(inverted_channels_mask & (1U << ch))) {
                    continue;
                }
                inverted->transforms[ch].inverted = true;
                for (auto &volts : inverted->channels[ch]) {
                    volts = -volts;
                }
            }
        }
        const auto& batch = inverted ? *inverted : input;
        const bool sequence_gap = batch.sequence_id != next_sequence;
        if (sequence_gap) {
            std::cout << "\n[LACUNA] Sequencia esperada " << next_sequence << ", retomada " << batch.sequence_id << "\n";
            if (preview) {
                preview->mark_gap(next_sequence, batch.sequence_id);
            }
        }
        next_sequence = batch.sequence_id + 1;
        // Reserve recording first. Preview/history may drop work without losing file blocks.
        const size_t points = batch.sample_count(first_channel);
        if (record) {
            if (max_samples && points > max_samples - samples_submitted) {
                const auto remaining = static_cast<size_t>(max_samples - samples_submitted);
                const bool accepted = queue.submit(batch, remaining);
                terminal_queue_gap = !accepted;
                if (accepted) {
                    samples_submitted += remaining;
                }
                request_stop();
            } else {
                const bool accepted = queue.submit(batch);
                terminal_queue_gap = !accepted;
                if (accepted) {
                    samples_submitted += points;
                    if (max_samples && samples_submitted >= max_samples) {
                        request_stop();
                    }
                } else if (queue.error() != hantek::core::DeviceError::None) {
                    request_stop();
                }
            }
        }
        if (preview) {
            auto processed_batch = std::move(inverted).value_or(input);
            if (processed_batch.session_id.empty()) {
                processed_batch.session_id = preview_session_id;
            }
            processed_batch.has_discontinuity |= sequence_gap;
            if (device_type == "usb") {
                for (size_t ch = 0; ch < processed_batch.channels.size(); ++ch) {
                    auto& physical = processed_batch.channels[ch];
                    const auto& raw = processed_batch.raw_channels[ch];
                    if (physical.empty() && raw.empty()) {
                        continue;
                    }
                    auto& transform = processed_batch.transforms[ch];
                    transform.unit = probe_units[ch];
                    if (physical.empty()) {
                        hantek::core::convert_adc_to_physical(raw, transform,
                                                              physical);
                    }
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
            if (!closed) {
                errors << "[ERRO] Falha ao fechar arquivo de captura: "
                       << to_string(closed.error()) << "\n";
            }
        }
        if (preview) {
            preview->set_state(Preview::State::Error);
        }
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
    constexpr auto ACQUISITION_MONITOR_INTERVAL = std::chrono::milliseconds{500};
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
    UsbRecovery recovery;
    bool duration_expired = false;
    auto next_status_tp = std::chrono::steady_clock::now() + std::chrono::seconds(o.status_interval_s);
    while (running && queue.error() == hantek::core::DeviceError::None) {
        Seconds wait = ACQUISITION_MONITOR_INTERVAL;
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
            if (!usb_device) {
                break;
            }
            if (!recovery.reopening &&
                !recovery.begin(*usb_device, next_sequence, preview)) {
                break;
            }
            if (running) {
                recovery.try_rearm(*usb_device, acq_mode, running, usb_timing);
            }
        }
        {
            std::unique_lock lock(stop_mutex);
            if (stop_event.wait_for(lock, wait,
                                    [&] { return !running.load(); })) {
                break;
            }
        }
        update_diagnostics(recovery.discarded_bytes);
        // A service writing to journald or a file asks for sparse, newline-terminated
        // status lines instead of the terminal's live line every 500 ms.
        if (o.status_interval_s) {
            const auto now = std::chrono::steady_clock::now();
            if (now < next_status_tp) {
                continue;
            }
            next_status_tp = now + std::chrono::seconds(o.status_interval_s);
        }
        std::cout << (o.status_interval_s ? "" : "\r") << telemetry.format_status_line();
        print_usb_timing();
        if (record) {
            const bool synced_rotation = rotating && rotation.sync_segments;
            print_queue_status(queue, rotating ? std::optional(rotated.max_rotation_ns()) : std::nullopt,
                               synced_rotation ? std::optional(rotated.max_segment_sync_ns()) : std::nullopt);
        }
        std::cout << (o.status_interval_s ? "\n" : "") << std::flush;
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
        if (recovery.reopening) {
            const auto elapsed = std::chrono::steady_clock::now() - recovery.started;
            std::cout << "[USB] Sessao encerrada sem rearme apos " << recovery.attempts
                      << " tentativa(s), em "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                      << " ms; sequencia esperada " << *recovery.sequence << ".\n";
        }
        std::cout << "Tempos USB finais";
        print_usb_timing();
        std::cout << '\n';
    }
    // The producer has joined. A successful rearm can still have delivered no data.
    const bool final_read_failed = usb_device && !stopped && recoverable_usb_error(stopped.error());
    const size_t unpublished_bytes = usb_device && !recovery.reopening ? usb_device->unpublished_stream_bytes() : 0;
    const bool terminal_usb_gap = recovery.sequence == next_sequence || final_read_failed || unpublished_bytes != 0 ||
                              (usb_device && usb_device->discarded_since(next_sequence));
    if (terminal_usb_gap && preview) {
        preview->begin_usb_recovery(next_sequence);
    }
    const bool terminal_gap = terminal_usb_gap || terminal_queue_gap;
    const size_t cancelled_bytes =
        usb_device ? report_usb_session(*usb_device, recovery.discarded_bytes, unpublished_bytes, errors) : 0;
    device->close();
    queue.finish();
    std::cout << "Pico de ocupacao da fila: " << queue.peak_size() << "/" << queue.capacity() << "\n";
    const auto queue_timings = queue.statistics();
    std::cout << "Maior tempo no gravador (ns): " << queue_timings.max_write_ns
              << ", maior flush da fila (ns): " << queue_timings.max_flush_ns
              << ", maior espera na fila (ns): " << queue_timings.max_queue_wait_ns << "\n";
    if (rotating) {
        std::cout << "Maior rotacao concluida (ns): "
                  << rotated.max_rotation_ns() << "\n";
    }
    if (record) {
        if (terminal_usb_gap) {
            std::cout
                << "[LACUNA] Gravacao encerrada antes da retomada na sequencia "
                << next_sequence << "\n";
        }
        if (terminal_queue_gap) {
            std::cout
                << "[LACUNA] Fila de gravacao descartou o fim da captura\n";
        }
        const bool device_failed = !recovery.reopening && !final_read_failed && (stopped_early || !stopped || unpublished_bytes);
        const auto queue_error = queue.error();
        const auto reason = closure_reason(o, queue_error, device_failed, terminal_gap, telemetry.total_blocks());
        const bool record_complete = !device_failed && queue_error == hantek::core::DeviceError::None &&
                                     telemetry.total_blocks() > 0;
        auto closed = rotating ? rotated.close(reason, terminal_gap, record_complete)
                               : close_capture(terminal_gap, reason, write_trailer && record_complete);
        update_diagnostics(recovery.discarded_bytes + unpublished_bytes, cancelled_bytes);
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
            if (queue_error == hantek::core::DeviceError::DiskSpaceLow) {
                errors << "Espaco livre abaixo da reserva de "
                       << rotation.min_disk_free_bytes << " bytes.\n";
            }
            if (stopped_early) {
                errors << "Aquisicao interrompida pelo dispositivo\n";
            }
            if (!stopped) {
                errors << to_string(stopped.error()) << "\n";
            }
            if (!closed) {
                errors << to_string(closed.error()) << "\n";
            }
            if (preview) {
                preview->set_state(Preview::State::Error);
            }
            return 1;
        }
        if (telemetry.total_blocks() == 0) {
            if (single_mode && stop.stop_requested() && !terminal_gap) {
                std::cout << "[STATUS] Single cancelado antes do primeiro bloco.\n";
                if (preview) {
                    preview->set_state(Preview::State::Ready);
                }
                return 0;
            }
            if (stop.stop_requested()) {
                errors << "[SEM DADOS] Parada solicitada antes do primeiro bloco de amostras.\n";
            } else {
                errors << "[SEM DADOS] A aquisicao terminou sem receber um bloco de amostras.\n";
            }
            const bool waited_for_trigger = o.device_type == "usb" && acq_mode == AcquisitionMode::Triggered
                && (trigger == "normal" || (trigger.empty() && single_mode));
            if (waited_for_trigger && !terminal_gap) {
                // Without an edge the device keeps answering "waiting"; this is not a USB failure.
                errors << "[DISPARO] Nenhuma janela disparou no CH" << unsigned(plan.trigger_source) + 1
                       << " (nivel " << o.trigger_level.value_or(0) << " V, borda "
                       << (o.trigger_edge.value_or(hantek::core::TriggerSlope::Rising) == hantek::core::TriggerSlope::Rising
                               ? "de subida" : "de descida")
                       << "). Confira o sinal, o canal e o nivel, ou use --trigger auto.\n";
            }
            if (preview) {
                preview->set_state(Preview::State::Error);
            }
            return 1;
        }

        const auto gap_regions = telemetry.gap_count() + terminal_gap;
        print_recording_summary(queue.statistics(), telemetry, gap_regions, channel_count, acquisition_seconds);

        if (rotating) {
            const auto manifest = rotated.manifest_path().u8string();
            std::cout << "Manifesto: " << std::string(manifest.begin(), manifest.end()) << "\n";
        }
        // 6. Validacao pos-gravacao (se solicitada)
        if (verify_after_run) {
            std::cout << "\n[VALIDACAO] Verificando integridade estrutural e CRC32 do arquivo gravado...\n";
            if (rotating) {
                for (const auto& segment : rotated.segments()) {
                    if (auto result =
                            verify_capture(segment.file_path, errors,
                                           segment.total_blocks, segment.gaps);
                        result) {
                        return result;
                    }
                }
            } else if (auto result = verify_capture(capture_path, errors, telemetry.total_blocks(), gap_regions); result) {
                return result;
            }
        }
    } else {
        update_diagnostics(recovery.discarded_bytes + unpublished_bytes, cancelled_bytes);
        if (preview) {
            preview->recording = false;
        }
        const bool device_failed = !recovery.reopening && !final_read_failed && (stopped_early || !stopped || unpublished_bytes);
        if (device_failed || queue.error() != hantek::core::DeviceError::None) {
            if (stopped_early) {
                errors << "Aquisicao interrompida pelo dispositivo\n";
            }
            if (!stopped) {
                errors << to_string(stopped.error()) << "\n";
            }
            if (preview) {
                preview->set_state(Preview::State::Error);
            }
            return 1;
        }
    }

    if (!record && single_mode && duration_expired && !single_window_claimed.load()) {
        errors << "[SEM DADOS] O tempo de Single expirou antes do primeiro disparo.\n";
        if (preview) {
            preview->set_state(Preview::State::Error);
        }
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
        if (terminal_gap) {
            std::cout << "[STATUS] Gravacao interrompida com lacuna terminal; dados gravados preservados.\n";
        } else if (telemetry.gap_count()) {
            std::cout << "[STATUS] Gravacao encerrada com lacunas registradas.\n";
        } else {
            std::cout << "[STATUS] Gravacao concluida com sucesso!\n";
        }
    } else {
        std::cout << "[STATUS] Aquisicao encerrada.\n";
    }
    return 0;
}

} // namespace hantek::service
