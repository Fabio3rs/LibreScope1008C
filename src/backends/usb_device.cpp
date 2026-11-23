#include "hantek/backends/usb_device.hpp"
#include <chrono>
#include <thread>
#include <iostream>

namespace hantek::backends {

UsbDevice::UsbDevice()
    : transport_(std::make_unique<UsbTransport>()) {
    for (size_t i = 0; i < 8; ++i) {
        channels_config_[i].enabled = (i < 2);
        channels_config_[i].range = core::VoltageRange::Range_20V;
        channels_config_[i].name = "CH" + std::to_string(i + 1);
    }
}

UsbDevice::UsbDevice(std::unique_ptr<protocol::ITransport> transport)
    : transport_(std::move(transport)) {
    for (size_t i = 0; i < 8; ++i) {
        channels_config_[i].enabled = (i < 2);
        channels_config_[i].range = core::VoltageRange::Range_20V;
        channels_config_[i].name = "CH" + std::to_string(i + 1);
    }
}

UsbDevice::~UsbDevice() {
    close();
}

std::expected<void, core::DeviceError> UsbDevice::open() {
    if (connected_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }

    if (auto* usb_tr = dynamic_cast<UsbTransport*>(transport_.get())) {
        auto tr_open = usb_tr->open();
        if (!tr_open) {
            return std::unexpected(tr_open.error());
        }
    }

    // 1. Handshake Inicial (0xB0)
    auto init_pkt = protocol::encode_init();
    auto w_res = transport_->write_bulk(init_pkt, 1000);
    if (!w_res) {
        return std::unexpected(w_res.error());
    }

    std::array<uint8_t, 64> rx_buf{};
    auto r_res = transport_->read_bulk(rx_buf, 1000);
    if (!r_res || *r_res < 1 || rx_buf[0] != 0xB0) {
        return std::unexpected(core::DeviceError::HardwareFault);
    }

    // 2. Watchdog Start Ping (0xF3)
    auto ping_pkt = protocol::encode_watchdog_ping();
    w_res = transport_->write_bulk(ping_pkt, 500);
    if (!w_res) {
        return std::unexpected(w_res.error());
    }

    r_res = transport_->read_bulk(rx_buf, 500);
    if (!r_res || *r_res < 1 || rx_buf[0] != 0xF3) {
        return std::unexpected(core::DeviceError::HardwareFault);
    }

    connected_ = true;

    // 3. Sincroniza configuração inicial
    auto sync_res = sync_hardware_configuration();
    if (!sync_res) {
        close();
        return std::unexpected(sync_res.error());
    }

    return {};
}

void UsbDevice::close() {
    if (acquiring_) {
        (void)stop_acquisition();
    }

    if (connected_) {
        auto end_watch = protocol::encode_end_watch();
        (void)transport_->write_bulk(end_watch, 200);
        connected_ = false;
    }

    if (auto* usb_tr = dynamic_cast<UsbTransport*>(transport_.get())) {
        usb_tr->close();
    }
}

bool UsbDevice::is_connected() const noexcept {
    return connected_;
}

std::expected<core::DeviceInfo, core::DeviceError> UsbDevice::get_device_info() const {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    core::DeviceInfo info{};
    info.vid = 0x0783;
    info.pid = 0x5725;
    info.manufacturer = "Hantek";
    info.product = "1008C USB Automotive Oscilloscope";
    info.firmware_version = "v1.0.14";
    info.serial_number = "HTK1008C-HW";
    return info;
}

std::expected<void, core::DeviceError> UsbDevice::configure_channel(uint8_t ch, const core::ChannelConfig& config) {
    if (ch >= 8) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    std::lock_guard<std::mutex> lock(config_mutex_);
    channels_config_[ch] = config;
    if (connected_) {
        return sync_hardware_configuration();
    }
    return {};
}

std::expected<void, core::DeviceError> UsbDevice::configure_sample_rate(core::SampleRateCode rate) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    sample_rate_ = rate;
    if (connected_) {
        return sync_hardware_configuration();
    }
    return {};
}

std::expected<void, core::DeviceError> UsbDevice::configure_trigger(const core::TriggerConfig& trigger) {
    if (trigger.channel >= 8) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    std::lock_guard<std::mutex> lock(config_mutex_);
    trigger_config_ = trigger;
    return {};
}

void UsbDevice::set_data_callback(DataCallback callback) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    data_callback_ = std::move(callback);
}

std::expected<void, core::DeviceError> UsbDevice::sync_hardware_configuration() {
    uint8_t active_count = 0;
    std::array<bool, 8> mask{};
    std::array<core::VoltageRange, 8> ranges{};

    for (size_t i = 0; i < 8; ++i) {
        mask[i] = channels_config_[i].enabled;
        ranges[i] = channels_config_[i].range;
        if (mask[i]) ++active_count;
    }

    if (active_count == 0) {
        active_count = 1;
        mask[0] = true;
    }

    std::array<uint8_t, 64> ack_buf{};

    // 0xA0: Quantidade de canais fisicos
    auto ch_count_pkt = protocol::encode_set_channel_count(active_count);
    auto res = transport_->write_bulk(ch_count_pkt);
    if (!res) return res;
    auto ack_res = transport_->read_bulk(ack_buf, 500);
    if (!ack_res || *ack_res < 1 || ack_buf[0] != 0xA0) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    // 0xAA: Mascara de canais
    auto open_pkt = protocol::encode_set_channel_open(mask);
    res = transport_->write_bulk(open_pkt);
    if (!res) return res;
    ack_res = transport_->read_bulk(ack_buf, 500);
    if (!ack_res || *ack_res < 1 || ack_buf[0] != 0xAA) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    // 0xA2: Faixas de tensao
    auto volt_pkt = protocol::encode_set_channel_volt(ranges);
    res = transport_->write_bulk(volt_pkt);
    if (!res) return res;
    ack_res = transport_->read_bulk(ack_buf, 500);
    if (!ack_res || *ack_res < 1 || ack_buf[0] != 0xA2) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    // 0xA3: Taxa de amostragem
    auto rate_pkt = protocol::encode_set_sample_rate(sample_rate_);
    res = transport_->write_bulk(rate_pkt);
    if (!res) return res;
    ack_res = transport_->read_bulk(ack_buf, 500);
    if (!ack_res || *ack_res < 1 || ack_buf[0] != 0xA3) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    return {};
}

std::expected<void, core::DeviceError> UsbDevice::start_acquisition(core::AcquisitionMode mode) {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (acquiring_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }

    mode_ = mode;
    acquiring_ = true;

    if (mode_ == core::AcquisitionMode::Roll) {
        worker_thread_ = std::jthread([this](std::stop_token stop_tok) {
            roll_acquisition_loop(stop_tok);
        });
    } else {
        worker_thread_ = std::jthread([this](std::stop_token stop_tok) {
            triggered_acquisition_loop(stop_tok);
        });
    }

    return {};
}

std::expected<void, core::DeviceError> UsbDevice::stop_acquisition() {
    if (!acquiring_) {
        return {};
    }
    acquiring_ = false;
    if (worker_thread_.joinable()) {
        worker_thread_.request_stop();
        worker_thread_.join();
    }
    return {};
}

bool UsbDevice::is_acquiring() const noexcept {
    return acquiring_;
}

std::expected<void, core::DeviceError> UsbDevice::configure_generator([[maybe_unused]] uint32_t period_us, [[maybe_unused]] std::span<const uint8_t> pattern) {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    return {};
}

std::expected<void, core::DeviceError> UsbDevice::start_generator() {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    generator_running_ = true;
    return {};
}

std::expected<void, core::DeviceError> UsbDevice::stop_generator() {
    generator_running_ = false;
    return {};
}

bool UsbDevice::is_generator_running() const noexcept {
    return generator_running_;
}

std::expected<std::vector<uint8_t>, core::DeviceError> UsbDevice::read_bank(uint8_t bank_id, std::stop_token stop_tok) {
    auto query_pkt = protocol::encode_query_bank_length(bank_id);
    auto w_res = transport_->write_bulk(query_pkt, 500);
    if (!w_res) return std::unexpected(w_res.error());

    std::array<uint8_t, 64> rx_buf{};
    auto r_res = transport_->read_bulk(rx_buf, 500);
    if (!r_res || *r_res < 2) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    uint16_t length = protocol::decode_bank_length_response(std::span(rx_buf.data(), *r_res));
    if (length == 0) {
        return std::vector<uint8_t>{};
    }

    // Calcula quantidade de pacotes de 64 bytes
    const size_t packet_count = (length / 64) + ((length % 64) != 0 ? 1 : 0);
    std::vector<uint8_t> bank_bytes;
    bank_bytes.reserve(length);

    auto read_pkt = protocol::encode_read_bank_chunk(bank_id);
    for (size_t p = 0; p < packet_count; ++p) {
        if (stop_tok.stop_requested()) break;

        w_res = transport_->write_bulk(read_pkt, 500);
        if (!w_res) return std::unexpected(w_res.error());

        r_res = transport_->read_bulk(rx_buf, 500);
        if (!r_res) return std::unexpected(r_res.error());

        // Corta bytes excedentes do último pacote de 64 bytes (padding da FIFO USB)
        size_t bytes_to_add = std::min(*r_res, static_cast<size_t>(length - bank_bytes.size()));
        bank_bytes.insert(bank_bytes.end(), rx_buf.begin(), rx_buf.begin() + bytes_to_add);
    }

    return bank_bytes;
}

void UsbDevice::triggered_acquisition_loop(std::stop_token stop_tok) {
    uint64_t seq = 0;

    while (!stop_tok.stop_requested() && acquiring_) {
        std::array<uint8_t, 64> rx_buf{};

        // 1. Arma captura (0xA4 0x01)
        auto start_pkt = protocol::encode_start_capture(core::AcquisitionMode::Triggered);
        if (!transport_->write_bulk(start_pkt, 500)) break;
        auto ack_a4 = transport_->read_bulk(rx_buf, 500);
        if (!ack_a4 || *ack_a4 < 1 || rx_buf[0] != 0xA4) break;

        // 2. Habilita hardware trigger (0xC0)
        auto trig_pkt = protocol::encode_trigger_enable();
        if (!transport_->write_bulk(trig_pkt, 500)) break;
        auto ack_c0 = transport_->read_bulk(rx_buf, 500);
        if (!ack_c0 || *ack_c0 < 1 || rx_buf[0] != 0xC0) break;

        // 3. Polling de status (0xA5 0x5A)
        auto poll_pkt = protocol::encode_poll_capture();
        bool ready = false;

        for (int retry = 0; retry < 100 && !stop_tok.stop_requested(); ++retry) {
            if (!transport_->write_bulk(poll_pkt, 200)) break;
            auto r_res = transport_->read_bulk(rx_buf, 200);
            if (r_res && *r_res >= 2) {
                if (protocol::decode_poll_capture_response(std::span(rx_buf.data(), *r_res))) {
                    ready = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        if (!ready || stop_tok.stop_requested()) {
            continue;
        }

        // 4. Lê Bancos 0x02 e 0x03
        auto bank2 = read_bank(0x02, stop_tok);
        auto bank3 = read_bank(0x03, stop_tok);
        if (!bank2 || !bank3) continue;

        std::vector<uint8_t> all_bytes;
        all_bytes.reserve(bank2->size() + bank3->size());
        all_bytes.insert(all_bytes.end(), bank2->begin(), bank2->end());
        all_bytes.insert(all_bytes.end(), bank3->begin(), bank3->end());

        // 5. Identifica canais ativos
        std::vector<uint8_t> active_indices;
        std::array<core::ChannelConfig, 8> local_cfg;
        DataCallback local_callback = nullptr;
        core::SampleRateCode local_rate;

        {
            std::lock_guard<std::mutex> lock(config_mutex_);
            local_rate = sample_rate_;
            local_cfg = channels_config_;
            local_callback = data_callback_;
            for (size_t i = 0; i < 8; ++i) {
                if (local_cfg[i].enabled) {
                    active_indices.push_back(static_cast<uint8_t>(i));
                }
            }
        }

        if (!local_callback || active_indices.empty()) continue;

        // 6. Desentrelaçamento
        std::array<std::vector<core::RawSample>, 8> raw_channels;
        protocol::deinterleave_triggered_samples(all_bytes, active_indices, raw_channels);

        // 7. Conversão para Volts e criação do SampleBatch
        core::SampleBatch batch{};
        batch.sequence_id = seq++;
        batch.sample_rate_hz = protocol::triggered_channel_rate_hz(local_rate, static_cast<uint8_t>(active_indices.size()));

        for (uint8_t ch : active_indices) {
            const auto& raw_s = raw_channels[ch];
            auto& out_v = batch.channels[ch];
            out_v.resize(raw_s.size());

            const double lsb_v = core::volts_per_lsb(local_cfg[ch].range);
            const float atten = local_cfg[ch].probe_attenuation;
            const float offset = local_cfg[ch].offset_volts;

            for (size_t i = 0; i < raw_s.size(); ++i) {
                // 12-bit ADC offset binary: 2048 é 0V central
                float unscaled = (static_cast<float>(raw_s[i]) - 2048.0f) * static_cast<float>(lsb_v);
                out_v[i] = unscaled * atten + offset;
            }
        }

        local_callback(batch);
    }
}

void UsbDevice::roll_acquisition_loop(std::stop_token stop_tok) {
    uint64_t seq = 0;

    // 1. Arma captura em modo Roll (0xA4 0x02)
    auto start_pkt = protocol::encode_start_capture(core::AcquisitionMode::Roll);
    if (!transport_->write_bulk(start_pkt, 500)) return;

    std::array<uint8_t, 64> rx_buf{};

    while (!stop_tok.stop_requested() && acquiring_) {
        // 2. Consulta contagem de bytes disponíveis (0xC7)
        auto query_pkt = protocol::encode_query_roll_count();
        if (!transport_->write_bulk(query_pkt, 200)) break;

        auto r_res = transport_->read_bulk(rx_buf, 200);
        if (!r_res || *r_res < 2) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        uint16_t avail_bytes = protocol::decode_roll_count_response(std::span(rx_buf.data(), *r_res));
        if (avail_bytes == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        if (avail_bytes > 8000) avail_bytes = 8000;
        const size_t packet_count = (avail_bytes / 64) + ((avail_bytes % 64) != 0 ? 1 : 0);

        std::vector<uint8_t> roll_raw;
        roll_raw.reserve(packet_count * 64);

        auto drain_pkt = protocol::encode_drain_roll_chunk();
        bool read_ok = true;
        for (size_t p = 0; p < packet_count && !stop_tok.stop_requested(); ++p) {
            if (!transport_->write_bulk(drain_pkt, 200)) {
                read_ok = false;
                break;
            }
            auto d_res = transport_->read_bulk(rx_buf, 200);
            if (!d_res || *d_res == 0) {
                read_ok = false;
                break;
            }
            roll_raw.insert(roll_raw.end(), rx_buf.begin(), rx_buf.begin() + *d_res);
        }

        if (!read_ok || roll_raw.empty() || stop_tok.stop_requested()) continue;

        // 3. Desentrelaça amostras do modo Roll
        std::vector<uint8_t> active_indices;
        std::array<core::ChannelConfig, 8> local_cfg;
        DataCallback local_callback = nullptr;

        {
            std::lock_guard<std::mutex> lock(config_mutex_);
            local_cfg = channels_config_;
            local_callback = data_callback_;
            for (size_t i = 0; i < 8; ++i) {
                if (local_cfg[i].enabled) active_indices.push_back(static_cast<uint8_t>(i));
            }
        }

        if (!local_callback || active_indices.empty()) continue;

        std::array<std::vector<core::RawSample>, 8> raw_channels;
        protocol::deinterleave_roll_samples(roll_raw, active_indices, raw_channels);

        // 4. Cria e emite SampleBatch
        core::SampleBatch batch{};
        batch.sequence_id = seq++;
        batch.sample_rate_hz = core::aggregate_sample_rate_hz(sample_rate_);

        for (uint8_t ch : active_indices) {
            const auto& raw_s = raw_channels[ch];
            auto& out_v = batch.channels[ch];
            out_v.resize(raw_s.size());

            const double lsb_v = core::volts_per_lsb(local_cfg[ch].range);
            const float atten = local_cfg[ch].probe_attenuation;
            const float offset = local_cfg[ch].offset_volts;

            for (size_t i = 0; i < raw_s.size(); ++i) {
                float unscaled = (static_cast<float>(raw_s[i]) - 2048.0f) * static_cast<float>(lsb_v);
                out_v[i] = unscaled * atten + offset;
            }
        }

        local_callback(batch);
    }
}

std::expected<double, core::DeviceError> UsbDevice::read_temperature() {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    std::lock_guard<std::mutex> lock(config_mutex_);

    // Inicia amostragem do sensor de temperatura interno (0xE4 0x01)
    auto start_pkt = protocol::encode_start_temperature();
    auto w_res = transport_->write_bulk(start_pkt, 500);
    if (!w_res) return std::unexpected(w_res.error());

    std::array<uint8_t, 64> rx_buf{};
    auto r_res = transport_->read_bulk(rx_buf, 500);
    if (!r_res || *r_res < 1 || rx_buf[0] != 0xE4) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    // Lê palavras de 16 bits do sensor (0xE6 0x01, 10 bytes)
    auto read_pkt = protocol::encode_read_temperature();
    w_res = transport_->write_bulk(read_pkt, 500);
    if (!w_res) return std::unexpected(w_res.error());

    r_res = transport_->read_bulk(rx_buf, 500);
    if (!r_res || *r_res < 10) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    return protocol::decode_temperature_response(std::span(rx_buf.data(), *r_res));
}

std::expected<protocol::ArmVersion, core::DeviceError> UsbDevice::read_arm_version() {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    std::lock_guard<std::mutex> lock(config_mutex_);

    // 0xE9: Consulta versão de firmware ARM
    auto pkt = protocol::encode_get_arm_version();
    auto w_res = transport_->write_bulk(pkt, 500);
    if (!w_res) return std::unexpected(w_res.error());

    std::array<uint8_t, 64> rx_buf{};
    auto r_res = transport_->read_bulk(rx_buf, 500);
    if (!r_res || *r_res < 2) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    return protocol::decode_arm_version_response(std::span(rx_buf.data(), *r_res));
}

std::expected<uint16_t, core::DeviceError> UsbDevice::read_cal_temperature() {
    if (!connected_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    std::lock_guard<std::mutex> lock(config_mutex_);

    // 0xE5: Consulta temperatura de calibração de fábrica
    auto pkt = protocol::encode_get_cal_temperature();
    auto w_res = transport_->write_bulk(pkt, 500);
    if (!w_res) return std::unexpected(w_res.error());

    std::array<uint8_t, 64> rx_buf{};
    auto r_res = transport_->read_bulk(rx_buf, 500);
    if (!r_res || *r_res < 2) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    return protocol::decode_cal_temperature_response(std::span(rx_buf.data(), *r_res));
}

} // namespace hantek::backends
