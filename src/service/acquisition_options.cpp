#include "hantek/service/acquisition_options.hpp"

#include "hantek/calibration/probe_profile.hpp"
#include "hantek/core/device.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/service/usb_calibration.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>
#include <string>
#include <string_view>

#include "vendor/json11/json11.hpp"

namespace hantek::service {

namespace {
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
              << "  --queue-blocks N          Blocos em espera para o gravador (2..4096, padrao 4096)\n"
              << "  --queue-memory-bytes N    Teto de RAM da fila de gravacao (0 = sem teto;\n"
              << "                            padrao: 5% da RAM disponivel, entre 16 MiB e 512 MiB)\n"
              << "  --queue-policy <stop|drop|block> Em fila cheia: para (padrao), descarta com lacuna ou aguarda vaga\n"
              << "  --flush-ms N              Intervalo de flush do buffer C (1..60000, padrao 250)\n"
              << "  --status-interval N       Uma linha de status a cada N s (1..86400), para logs e journald\n"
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
              << "  --calibrate-zero <perfil.json> Mede zero USB nas tres faixas e salva um novo perfil\n"
              << "  --calibrate-amplitude <perfil> <novo-perfil> CH FAIXA VOLTS Mede ganho com uma referencia DC\n"
              << "  --usb-calibration <perfil.json> Aplica um perfil a uma aquisicao USB\n"
              << "  --scan-gaps <arquivo>      Localiza lacunas e retoma a leitura no proximo bloco valido (JSONL)\n"
              << "  --verify                  Verifica estrutura, sequencia e CRC apos a gravacao\n"
              << "  --serve NAME DIR          Serve local control requests and record to existing DIR\n"
              << "  --rpc-schema              Print the binary RPC contracts as JSON for external tools\n"
              << "  --help                    Exibe esta ajuda\n";
}
} // namespace

std::optional<int> parse_acquisition_options(int argc, char** argv, AcquisitionOptions& o, std::ostream& errors) {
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
    constexpr std::array<std::string_view, 26> options{
        "--range", "--trigger-level",
        "--channel-mask", "--trigger-edge", "--trigger-channel",
        "--device", "--output", "--duration", "--samples", "--rate", "--channels", "--mode", "--storage", "--trigger", "--pre-trigger",
        "--probe", "--invert", "--queue-policy", "--queue-blocks", "--queue-memory-bytes", "--flush-ms", "--status-interval", "--rotate-bytes", "--rotate-seconds", "--disk-reserve-bytes", "--sim-ch1-hz"
    };
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--usb-calibration") {
            if (i + 1 == argc || !*argv[i + 1] || std::string_view(argv[i + 1]).starts_with("--")) {
                errors << "--usb-calibration requer um perfil JSON\n";
                return 1;
            }
            auto profile = read_usb_calibration(argument_path(argv[++i]));
            if (!profile) {
                errors << profile.error() << '\n';
                return 1;
            }
            o.usb_calibration = std::move(*profile);
            continue;
        }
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
                if (range == "400mV") {
                    channel_settings[ch].range = VoltageRange::Range_400mV;
                } else if (range == "2.5V") {
                    channel_settings[ch].range = VoltageRange::Range_2V5;
                } else if (range == "20V") {
                    channel_settings[ch].range = VoltageRange::Range_20V;
                } else {
                    valid = false;
                }
                ranges_specified |= 1U << ch;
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
                } else {
                    valid = false;
                }
            }
        } else if (arg == "--invert") {
            valid = value.size() == 1 && value[0] >= '1' && value[0] <= '8';
            if (valid) {
                const unsigned ch = value[0] - '1';
                inverted_channels_mask |= (1U << ch);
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
            valid = parse_nonnegative(value, channel) && channel >= 1 &&
                    channel <= static_cast<unsigned>(AcquisitionOptions::CHANNEL_SLOTS);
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
            valid = parse_nonnegative(value, percent) &&
                    percent <= static_cast<unsigned>(core::TriggerConfig::MAX_PRE_TRIGGER_PERCENT);
            pre_trigger = percent;
        } else if (arg == "--storage") {
            valid = value == "volts" || value == "raw";
            storage = value == "raw" ? hantek::recording::SampleStorageFormat::RawAdc12_Int16
                                     : hantek::recording::SampleStorageFormat::Float32_Volts;
        } else if (arg == "--rate") {
            size_t index{};
            valid = parse_nonnegative(value, index) && index < hantek::core::selectable_sample_rates.size();
            if (valid) {
                rate_code = hantek::core::selectable_sample_rates[index];
            }
            rate_specified = true;
        } else if (arg == "--samples") {
            valid = parse_nonnegative(value, max_samples);
        } else if (arg == "--channels") {
            count_specified = true;
            valid = parse_nonnegative(value, channel_count) && channel_count >= 1 &&
                    channel_count <= AcquisitionOptions::CHANNEL_SLOTS;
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
            if (valid) {
                disk_reserve_bytes = bytes;
            }
        } else if (arg == "--sim-ch1-hz") {
            float hz = 0;
            valid = parse_number(value, hz) && std::isfinite(hz) && hz > 0;
            if (valid) {
                sim_ch1_hz = hz;
            }
        } else if (arg == "--queue-blocks") {
            valid = parse_nonnegative(value, queue_blocks) &&
                    queue_blocks >= hantek::recording::RecordingQueue::min_capacity &&
                    queue_blocks <= hantek::recording::RecordingQueue::max_capacity_limit;
        } else if (arg == "--flush-ms") {
            valid = parse_nonnegative(value, flush_ms) && flush_ms >= 1 &&
                    flush_ms <= AcquisitionOptions::MAX_RECORDING_FLUSH_MS;
        } else if (arg == "--status-interval") {
            constexpr int MAX_STATUS_INTERVAL_S = 86'400;
            valid = parse_nonnegative(value, o.status_interval_s) && o.status_interval_s >= 1 &&
                    o.status_interval_s <= MAX_STATUS_INTERVAL_S;
        } else if (arg == "--queue-memory-bytes") {
            uint64_t bytes = 0;
            valid = parse_nonnegative(value, bytes);
            if (valid) {
                o.queue_memory_bytes = bytes;
            }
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

std::optional<AcquisitionPlan> plan_acquisition(AcquisitionOptions& o, std::ostream& errors) {
    using hantek::core::AcquisitionMode;
    using hantek::core::SampleRateCode;
    AcquisitionPlan plan;
    plan.rotating = o.rotate_bytes || o.rotate_seconds || o.disk_reserve_bytes.has_value();
    if ((plan.rotating || o.sync_on_close) && !o.record) {
        errors << "Rotacao, reserva de disco e sincronizacao exigem gravacao de captura\n";
        return std::nullopt;
    }

    if (o.storage == hantek::recording::SampleStorageFormat::RawAdc12_Int16 && o.device_type != "usb") {
        errors << "--storage raw requer --device usb\n";
        return std::nullopt;
    }

    if (o.usb_timing && o.device_type != "usb") {
        errors << "--usb-timing requer dispositivo USB.\n";
        return std::nullopt;
    }
    if (o.usb_calibration && o.device_type != "usb") {
        errors << "--usb-calibration requer --device usb\n";
        return std::nullopt;
    }

    if (o.count_specified && o.channel_mask) {
        errors << "Escolha --channels ou --channel-mask\n";
        return std::nullopt;
    }
    if (!o.channel_mask) {
        o.channel_mask = static_cast<uint8_t>((1U << o.channel_count) - 1);
    }
    o.channel_count = std::popcount(o.channel_mask);
    if (o.ranges_specified && (o.device_type != "usb" || (o.ranges_specified & ~o.channel_mask))) {
        errors << "--range requer um canal USB ativo\n";
        return std::nullopt;
    }
    plan.first_channel = static_cast<uint8_t>(std::countr_zero(o.channel_mask));
    if (o.single_mode && o.acq_mode_str != "triggered") {
        errors << "--single requer --mode triggered\n";
        return std::nullopt;
    }
    if ((!o.trigger.empty() || o.pre_trigger || o.trigger_edge || o.trigger_channel || o.trigger_level) && (o.device_type != "usb" || o.acq_mode_str != "triggered")) {
        errors << "Opcoes de disparo requerem --device usb e --mode triggered\n";
        return std::nullopt;
    }
    if (o.trigger_channel &&
        !(o.channel_mask & (1U << (*o.trigger_channel - 1)))) {
        errors << "--trigger-channel requer um canal ativo\n";
        return std::nullopt;
    }
    if (o.rate_code == SampleRateCode::Rate_2_4MSa &&
        o.pre_trigger.value_or(protocol::PEAK_RATE_PRE_TRIGGER_PERCENT) != protocol::PEAK_RATE_PRE_TRIGGER_PERCENT) {
        errors << "A taxa 0 requer pre-trigger de 50%\n";
        return std::nullopt;
    }
    plan.trigger_source = static_cast<uint8_t>(o.trigger_channel.value_or(plan.first_channel + 1) - 1);
    plan.trigger_inverted =
        (o.inverted_channels_mask & (1U << plan.trigger_source)) != 0;
    if (o.trigger_level) {
        const float check_level = plan.trigger_inverted ? -(*o.trigger_level) : *o.trigger_level;
        const auto& config = o.channel_settings[plan.trigger_source];
        core::ChannelTransform orientation{};
        orientation.inverted = plan.trigger_inverted;
        const auto edge = protocol::effective_trigger_slope(orientation, o.trigger_edge.value_or(core::TriggerSlope::Rising));
        const auto code = o.usb_calibration
            ? protocol::trigger_level_code(o.usb_calibration->transform(config, plan.trigger_source), check_level, edge)
            : protocol::trigger_level_code(config, check_level);
        if (!code) {
            errors << "--trigger-level fora da faixa do canal de disparo\n";
            return std::nullopt;
        }
    }
    plan.mode = AcquisitionMode::Triggered;
    if (o.acq_mode_str == "roll") {
        plan.mode = AcquisitionMode::Roll;
    }
    if (o.acq_mode_str == "scan") {
        plan.mode = AcquisitionMode::Scan;
    }
    plan.continuous_usb = o.device_type == "usb" && plan.mode != AcquisitionMode::Triggered;
    if (plan.continuous_usb && !o.rate_specified) {
        o.rate_code = SampleRateCode::Rate_Roll;
    }
    plan.sample_rate = hantek::core::aggregate_sample_rate_hz(o.rate_code);
    if (plan.continuous_usb) {
        plan.sample_rate =
            hantek::protocol::continuous_word_rate_hz(plan.mode, o.rate_code);
    } else if (o.device_type == "usb") {
        plan.sample_rate =
            hantek::protocol::triggered_aggregate_rate_hz(o.rate_code);
    }
    const bool supported = o.device_type == "usb"
        ? hantek::protocol::supports_usb_rate(plan.mode, o.rate_code)
        : plan.mode != AcquisitionMode::Scan && o.rate_code != SampleRateCode::Rate_Roll;
    if (!supported) {
        errors << "Combinacao de --device, --mode e --rate indisponivel\n";
        return std::nullopt;
    }

    plan.channel_rate = configured_channel_rate_hz(o.device_type, plan.mode, o.rate_code, o.channel_count);
    if (o.sim_ch1_hz && (o.device_type != "sim" || !(o.channel_mask & 1) || *o.sim_ch1_hz >= plan.channel_rate / 2)) {
        errors << "--sim-ch1-hz exige CH1 simulado e frequencia abaixo de Nyquist\n";
        return std::nullopt;
    }
    return plan;
}

std::string rate_description(const AcquisitionOptions& o, const AcquisitionPlan& plan) {
    using hantek::core::SampleRateCode;
    const auto& rates = hantek::core::selectable_sample_rates;
    const int index = static_cast<int>(std::ranges::find(rates, o.rate_code) - rates.begin());
    json11::Json::object result{{"device", o.device_type}, {"mode", o.acq_mode_str}, {"rate_index", index},
        {"channel_mask", static_cast<int>(o.channel_mask)}, {"channel_rate_hz", plan.channel_rate}};
    if (o.device_type == "usb") {
        result[plan.continuous_usb ? "aggregate_words_per_second" : "window_aggregate_samples_per_second"] = plan.sample_rate;
        const auto words_per_row = plan.continuous_usb
            ? hantek::protocol::continuous_row_words(plan.mode, o.channel_count)
            : hantek::protocol::triggered_scan_width(o.rate_code, o.channel_count);
        result["wire_words_per_row"] = static_cast<int>(words_per_row);
        if (!plan.continuous_usb) {
            const auto window_words = hantek::protocol::triggered_position_reference_words(o.rate_code);
            result["nominal_timing_window_words"] = static_cast<int>(window_words);
            result["nominal_timing_window_samples_per_channel"] = static_cast<int>(window_words / words_per_row);
            result["nominal_timing_window_trailing_words"] = static_cast<int>(window_words % words_per_row);
            result["nominal_timing_window_duration_seconds"] = window_words / plan.sample_rate;
        }
        if (o.rate_code == SampleRateCode::Rate_2_4MSa) {
            result["note"] = "Shortened CH1 calibration pulses at peak rate were observed in USB captures from both the LibreScope and original Windows software";
        }
    }
    return json11::Json(result).dump();
}

} // namespace hantek::service
