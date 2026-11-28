#include <iostream>
#include <vector>
#include <memory>
#include <chrono>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cmath>
#include <limits>
#include <future>
#include <utility>

#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/capture_replay_transport.hpp"
#include "hantek/protocol/packets.hpp"
#include "fixtures/pcap_batch47_fixture.hpp"

using namespace hantek;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... ";
    try {
        test_func();
        std::cout << "OK\n";
        ++passed_tests;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    } catch (...) {
        std::cout << "FAILED: unknown exception\n";
    }
}

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

// Configuração padrão de handshake para transações de replay
void queue_standard_handshake(protocol::CaptureReplayTransport& transport, uint8_t ch_count = 2,
                              core::SampleRateCode rate = core::SampleRateCode::Rate_200kSa) {
    // Frame 13: 0xB0 -> 0xB0
    transport.add_transaction(13, {0xB0}, {0xB0}, "Handshake Init");
    // Frame 21: 0xF3 -> 0xF3
    transport.add_transaction(21, {0xF3}, {0xF3}, "Watchdog Ping");
    // Frame 65: 0xA0 -> 0xA0
    transport.add_transaction(65, {0xA0, protocol::triggered_scan_width(rate, ch_count)}, {0xA0}, "Set Physical Channel Count");
    // Frame 69: 0xAA -> 0xAA
    std::vector<uint8_t> open_mask = {0xAA};
    for (int i = 0; i < 8; ++i) open_mask.push_back(i < ch_count ? 1 : 0);
    transport.add_transaction(69, open_mask, {0xAA}, "Set Channel Open Mask");
    // Frame 93: 0xA2 -> 0xA2 (Range_20V = 3 default)
    std::vector<uint8_t> ranges = {0xA2};
    for (int i = 0; i < 8; ++i) ranges.push_back(static_cast<uint8_t>(core::VoltageRange::Range_20V));
    // Frame 73: 0xA3 -> 0xA3 (Rate_200kSa = 0x13 default)
    transport.add_transaction(73, {0xA3, static_cast<uint8_t>(rate)}, {0xA3}, "Set Sample Rate");
    transport.add_transaction(93, ranges, {0xA2}, "Set Voltage Ranges");
}

} // namespace

// Teste 1: Handshake e sincronização estrita byte-a-byte idêntica ao trace real
void test_strict_handshake_and_config() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();
    queue_standard_handshake(*tr_ptr, 2);

    tr_ptr->add_transaction(0, {0xF4}, {0xF4}, "Session shutdown");
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(!dev.is_connected());

    auto open_res = dev.open();
    if (!open_res) {
        throw std::runtime_error("open() falhou: " + tr_ptr->last_divergence_error());
    }
    TEST_ASSERT(dev.is_connected());
    TEST_ASSERT(tr_ptr->current_tx_index() == 6);
    TEST_ASSERT(tr_ptr->last_divergence_error().empty());

    dev.close();
    TEST_ASSERT(tr_ptr->complete());
    TEST_ASSERT(!dev.is_connected());
}

// Teste 2: Diagnósticos de hardware reais (ARM Version, Cal Temp, Now Temp)
void test_temperature_and_version_replay() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();
    tr_ptr->add_transaction(0, {0xb0}, {0xb0});
    tr_ptr->add_transaction(0, {0xf3}, {0xf3});

    // Frame 1845: 0xE9 -> 0x01 0x09 (Firmware ARM v1.9)
    tr_ptr->add_transaction(1845, {0xE9}, {0x01, 0x09}, "Get ARM Version");
    // Frame 45: 0xE5 -> 0xE4 0x06 (Temperatura de calibração)
    tr_ptr->add_transaction(45, {0xE5}, {0xE4, 0x06}, "Get Cal Temperature");
    // Frame 1801/1805: 0xE4 0x01 -> 0xE4, depois 0xE6 0x01 -> 10 bytes reais de captura1
    tr_ptr->add_transaction(1801, {0xE4, 0x01}, {0xE4}, "Start Temp Conversion");
    tr_ptr->add_transaction(1805, {0xE6, 0x01}, {0xD3, 0x06, 0xCF, 0x06, 0xCD, 0x06, 0xCD, 0x06, 0xCE, 0x06}, "Read Temp Words");

    tr_ptr->add_transaction(0, {0xb5}, std::vector<uint8_t>(64, 1));
    tr_ptr->add_transaction(0, {0xb6}, std::vector<uint8_t>(64, 2));
    tr_ptr->add_transaction(0, {0xf7}, std::vector<uint8_t>(64, 3));
    tr_ptr->add_transaction(0, {0xf8}, std::vector<uint8_t>(64, 4));
    tr_ptr->add_transaction(0, {0xfa}, std::vector<uint8_t>(56, 5));

    tr_ptr->add_transaction(0, {0xF4}, {0xF4}, "Session shutdown");
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.open_for_diagnostics());

    TEST_ASSERT(dev.get_device_info()->firmware_version.empty());
    TEST_ASSERT(dev.get_device_info()->serial_number.empty());
    // 1. ARM Version
    auto arm_res = dev.read_arm_version();
    TEST_ASSERT(arm_res.has_value());
    TEST_ASSERT(arm_res->major == 0x01);
    TEST_ASSERT(arm_res->minor == 0x09);
    TEST_ASSERT(dev.get_device_info()->firmware_version == "1.9");

    // 2. Cal Temperature
    auto cal_t_res = dev.read_cal_temperature();
    TEST_ASSERT(cal_t_res.has_value());
    TEST_ASSERT(*cal_t_res == 0x06E4);

    // 3. Now Temperature (°C)
    auto now_t_res = dev.read_temperature();
    TEST_ASSERT(now_t_res.has_value());
    // Média = 1742.8 ADC counts -> ~18.6 °C
    TEST_ASSERT(*now_t_res >= 17.0 && *now_t_res <= 21.0);

    const auto tables = dev.read_factory_calibration();
    TEST_ASSERT(tables);
    const auto offsets = std::span(tables->offset_bytes);
    const auto amplitude = std::span(tables->amplitude_bytes);
    TEST_ASSERT(std::ranges::count(offsets.first<64>(), 1) == 64);
    TEST_ASSERT(std::ranges::count(offsets.last<64>(), 2) == 64);
    TEST_ASSERT(std::ranges::count(amplitude.first<64>(), 3) == 64);
    TEST_ASSERT(std::ranges::count((amplitude.subspan<64, 64>()), 4) == 64);
    TEST_ASSERT(std::ranges::count(amplitude.last<56>(), 5) == 56);

    dev.close();
    TEST_ASSERT(tr_ptr->complete());
}

void test_short_factory_calibration_reply() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& transport = *replay;
    queue_standard_handshake(transport, 2);
    transport.add_transaction(0, {0xb5}, std::vector<uint8_t>(64));
    transport.add_transaction(0, {0xb6}, std::vector<uint8_t>(62));
    backends::UsbDevice device(std::move(replay));
    TEST_ASSERT(device.open());
    const auto result = device.read_factory_calibration();
    TEST_ASSERT(!result && result.error() == core::DeviceError::CommunicationFailed);
    TEST_ASSERT(!device.is_connected());
    device.close();
    TEST_ASSERT(transport.complete());
}

// Teste 3: Replay do Batch 47 com onda quadrada real de 1.0 kHz em CH1
void test_batch47_triggered_waveform_replay() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();

    // Handshake
    tr_ptr->add_transaction(13, {0xB0}, {0xB0});
    tr_ptr->add_transaction(21, {0xF3}, {0xF3});

    // Configuração dos 8 canais
    tr_ptr->add_transaction(65, {0xA0, 0x08}, {0xA0});
    std::vector<uint8_t> open_mask = {0xAA, 1, 1, 1, 1, 1, 1, 1, 1};
    tr_ptr->add_transaction(69, open_mask, {0xAA});
    std::vector<uint8_t> ranges = {0xA2, 3, 3, 3, 3, 3, 3, 3, 3}; // Range 1V/div
    tr_ptr->add_transaction(73, {0xA3, 0x11}, {0xA3}); // 100 kSa/s por canal
    tr_ptr->add_transaction(93, ranges, {0xA2});

    // Ciclo de disparo Triggered:
    // 1. Start Capture (0xA4 0x01)
    tr_ptr->add_transaction(22933, {0xAC, 1, 0xF4, 0, 9, 0xC5, 0, 9, 0xC5}, {0xAC});
    tr_ptr->add_transaction(77, {0xC1, 0, 0}, {0xC1});
    tr_ptr->add_transaction(0, {0xAB, 7, 0xD8}, {0xAB});
    tr_ptr->add_transaction(26269, {0xA4, 0x01}, {0xA4});
    // 2. Enable Trigger (0xC0)
    tr_ptr->add_transaction(26273, {0xC0}, {0xC0});
    // 3. Status Poll (0xA5 0x5A) -> 0xA5 0x02 (Ready)
    // Advance replay time past the watchdog deadline. The trace places F3
    // between the pending and ready polls (frames 26277, 26281, 26285).
    tr_ptr->add_transaction({.reference_frame = 26277, .expected_tx = {0xA5, 0x5A},
        .response_rx = {0xA5, 0x00}, .description = "Pending trigger",
        .response_delay = std::chrono::milliseconds(35)});
    tr_ptr->add_transaction(26281, {0xF3}, {0xF3});
    tr_ptr->add_transaction(26285, {0xA5, 0x5A}, {0xA5, 0x02});

    // 4. Query Bank 2 Length (0xC6 0x02) -> 0x0F 0xA0 (4000 bytes)
    tr_ptr->add_transaction(26289, {0xC6, 0x02}, {0x0F, 0xA0});

    // 5. 63 chunks de 64 bytes para o Banco 2
    for (size_t p = 0; p < 63; ++p) {
        std::vector<uint8_t> chunk(64, 0);
        size_t offset = p * 64;
        size_t available = (offset < test::kBatch47Bank2.size()) ? (test::kBatch47Bank2.size() - offset) : 0;
        size_t copy_len = std::min(available, static_cast<size_t>(64));
        for (size_t k = 0; k < copy_len; ++k) {
            chunk[k] = test::kBatch47Bank2[offset + k];
        }
        tr_ptr->add_transaction(static_cast<uint32_t>(26293 + p * 4), {0xA6, 0x02}, chunk);
    }

    // 6. Query Bank 3 Length (0xC6 0x03) -> 0x0F 0xA0 (4000 bytes)
    tr_ptr->add_transaction(26545, {0xC6, 0x03}, {0x0F, 0xA0});

    // 7. 63 chunks de 64 bytes para o Banco 3
    for (size_t p = 0; p < 63; ++p) {
        std::vector<uint8_t> chunk(64, 0);
        size_t offset = p * 64;
        size_t available = (offset < test::kBatch47Bank3.size()) ? (test::kBatch47Bank3.size() - offset) : 0;
        size_t copy_len = std::min(available, static_cast<size_t>(64));
        for (size_t k = 0; k < copy_len; ++k) {
            chunk[k] = test::kBatch47Bank3[offset + k];
        }
        tr_ptr->add_transaction(static_cast<uint32_t>(26549 + p * 4), {0xA6, 0x03}, chunk);
    }

    tr_ptr->add_transaction(0, {0xF4}, {0xF4}, "Session shutdown");
    backends::UsbDevice dev(std::move(replay));

    // Configura os 8 canais no dispositivo antes do open
    for (uint8_t c = 0; c < 8; ++c) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        (void)dev.configure_channel(c, cfg);
    }
    (void)dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa);
    TEST_ASSERT(dev.configure_trigger({.level_volts = -0.4f}));

    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    std::mutex mtx;
    std::condition_variable cv;
    core::SampleBatch received_batch{};
    bool batch_received = false;

    dev.set_data_callback([&](const core::SampleBatch& b) {
        std::lock_guard<std::mutex> lock(mtx);
        if (!batch_received) {
            (void)dev.stop_acquisition();
            received_batch = b;
            batch_received = true;
            cv.notify_one();
        }
    });

    auto start_res = dev.start_acquisition(core::AcquisitionMode::Triggered);
    TEST_ASSERT(start_res.has_value());

    {
        std::unique_lock<std::mutex> lock(mtx);
        bool ok = cv.wait_for(lock, std::chrono::seconds(2), [&] { return batch_received; });
        TEST_ASSERT(ok);
    }

    (void)dev.stop_acquisition();
    dev.close();

    TEST_ASSERT(tr_ptr->complete());
    TEST_ASSERT(received_batch.raw_channels[0].front() == 0x07d7);
    TEST_ASSERT(received_batch.trailing_adc_words.empty());
    TEST_ASSERT(received_batch.host_arrival_ns.has_value());
    TEST_ASSERT(!received_batch.host_timestamp_ns.has_value());
    TEST_ASSERT(received_batch.time_quality == core::TimeQuality::HardwareClock);
    // Verificações rigorosas da forma de onda Batch 47
    for (int c = 0; c < 8; ++c) {
        TEST_ASSERT(received_batch.channels[c].size() == 500);
        TEST_ASSERT(received_batch.raw_channels[c].size() == 500);
        const auto& transform = received_batch.transforms[c];
        TEST_ASSERT(transform.v_per_lsb ==
                    static_cast<float>(core::volts_per_lsb(core::VoltageRange::Range_20V)));
        TEST_ASSERT(received_batch.channels[c].front() ==
                    transform.raw_to_physical(received_batch.raw_channels[c].front()));
    }

    TEST_ASSERT(received_batch.sample_rate_hz == 100'000.0);
    // CH1: Sinal quadrado real de 1.0 kHz
    const auto& ch1 = received_batch.channels[0];
    float min_ch1 = ch1[0];
    float max_ch1 = ch1[0];
    for (float v : ch1) {
        min_ch1 = std::min(min_ch1, v);
        max_ch1 = std::max(max_ch1, v);
    }
    float span_ch1 = max_ch1 - min_ch1;
    // Em Range 1V/div (ganho ~0.01V/count), 223 counts representam aprox. 2.0V
    TEST_ASSERT(span_ch1 > 1.0f);

    // Identifica transições de borda de subida para validar frequência e ciclo de trabalho
    float threshold = (min_ch1 + max_ch1) * 0.5f;
    std::vector<size_t> rising_edges;
    for (size_t i = 1; i < ch1.size(); ++i) {
        if (ch1[i - 1] < threshold && ch1[i] >= threshold) {
            rising_edges.push_back(i);
        }
    }
    // Em 500 amostras a 100 kSa/s (5.0 ms), um sinal de 1.0 kHz possui exatamente 5 ciclos completos!
    TEST_ASSERT(rising_edges.size() >= 4);
    for (size_t e = 1; e < rising_edges.size(); ++e) {
        size_t period_samples = rising_edges[e] - rising_edges[e - 1];
        // Período deve ser exatamente 100 amostras (+-1 de jitter do ADC)
        TEST_ASSERT(period_samples >= 98 && period_samples <= 102);
        const double frequency = received_batch.sample_rate_hz / period_samples;
        TEST_ASSERT(frequency >= 980.0 && frequency <= 1021.0);
    }

    // CH2..CH8 devem estar planos (nível GND, ruído < 0.1V)
    for (int c = 1; c < 8; ++c) {
        const auto& ch = received_batch.channels[c];
        float min_c = ch[0];
        float max_c = ch[0];
        for (float v : ch) {
            min_c = std::min(min_c, v);
            max_c = std::max(max_c, v);
        }
        TEST_ASSERT((max_c - min_c) < 0.2f);
    }
}

// Teste 4: Tratamento de Timeout e Desconexão simulados
void test_simulated_errors() {
    // 1. Timeout
    {
        auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
        replay->set_simulate_timeout(true);
        backends::UsbDevice dev(std::move(replay));
        auto res = dev.open();
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == core::DeviceError::Timeout);
    }

    // 2. Disconnect
    {
        auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
        replay->set_simulate_disconnect(true);
        backends::UsbDevice dev(std::move(replay));
        auto res = dev.open();
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == core::DeviceError::DeviceNotFound);
    }
}

// Teste 5: Detecção de divergência estrita no protocolo TX
void test_strict_tx_divergence_detection() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    // Espera 0xB0, mas configuramos 0xA0
    replay->add_transaction(1, {0xA0}, {0xA0});

    backends::UsbDevice dev(std::move(replay));
    auto res = dev.open();
    // UsbDevice envia 0xB0 no primeiro write_bulk -> deve falhar imediatamente em modo estrito
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == core::DeviceError::CommunicationFailed);
}

void wait_for_worker_exit(backends::UsbDevice& dev) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (dev.is_acquiring() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    TEST_ASSERT(!dev.is_acquiring());
}

void queue_ready_trigger(protocol::CaptureReplayTransport& tr, uint16_t offset = 2000) {
    tr.add_transaction(0, {0xAC, static_cast<uint8_t>(offset >> 8), static_cast<uint8_t>(offset),
                          0, 0x27, 0x11, 0, 0x27, 0x11}, {0xAC});
    tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
    tr.add_transaction(26269, {0xA4, 1}, {0xA4});
    tr.add_transaction(26273, {0xC0}, {0xC0});
    tr.add_transaction(26285, {0xA5, 0x5A}, {0xA5, 2});
}

// The number of complete F3/A5 pairs depends on the scheduler during Scan warm-up.
// Every byte, response length, pair order and command outside that window is strict.
class ScanWarmupReplay : public protocol::CaptureReplayTransport {
public:
    size_t polls{};
    std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command, uint32_t timeout) override {
        if (!armed || command.front() == 0xC2) {
            if (armed && (!expect_ping || !pending.empty() || !polls))
                return std::unexpected(core::DeviceError::CommunicationFailed);
            armed = false;
            auto result = CaptureReplayTransport::write_bulk(command, timeout);
            if (result && command.front() == 0xC0) armed = true;
            return result;
        }
        const std::vector<uint8_t> expected = expect_ping ? std::vector<uint8_t>{0xF3} :
                                                           std::vector<uint8_t>{0xA5, 0x5A};
        if (!pending.empty() || !std::ranges::equal(command, expected))
            return std::unexpected(core::DeviceError::CommunicationFailed);
        pending = expect_ping ? std::vector<uint8_t>{0xF3} : std::vector<uint8_t>{0xA5, 0};
        expect_ping = !expect_ping;
        return {};
    }
    std::expected<size_t, core::DeviceError> read_bulk(std::span<uint8_t> buffer, uint32_t timeout) override {
        if (pending.empty()) return CaptureReplayTransport::read_bulk(buffer, timeout);
        if (pending.size() > buffer.size()) return std::unexpected(core::DeviceError::BufferOverflow);
        const size_t n = pending.size();
        if (pending.front() == 0xA5) ++polls;
        std::ranges::copy(pending, buffer.begin());
        pending.clear();
        return n;
    }
private:
    bool armed{}, expect_ping{true};
    std::vector<uint8_t> pending;
};

void test_continuous_modes() {
    for (const auto& [mode, oversize] : {std::pair{core::AcquisitionMode::Roll, false},
                                        std::pair{core::AcquisitionMode::Scan, false},
                                        std::pair{core::AcquisitionMode::Scan, true}}) {
        const bool scan = mode == core::AcquisitionMode::Scan;
        std::unique_ptr<protocol::CaptureReplayTransport> replay;
        if (scan) replay = std::make_unique<ScanWarmupReplay>();
        else replay = std::make_unique<protocol::CaptureReplayTransport>();
        auto& tr = *replay;
        queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
        if (scan) tr.add_transaction(0, {0xAC, 0, 0, 0, 0, 1, 0, 0, 1}, {0xAC});
        tr.add_transaction(0, {0xF3}, {0xF3});
        tr.add_transaction(0, {0xA4, static_cast<uint8_t>(scan ? 1 : 2)}, {0xA4});
        if (scan) {
            tr.add_transaction(0, {0xE4, 1}, {0xE4});
            tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(10));
        }
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xC2}, {0xC2});
        auto poll = [&](uint16_t avail, std::vector<uint8_t> data, bool startup = true) {
            tr.add_transaction(0, {0xF3}, {0xF3});
            if (scan && startup) tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
            tr.add_transaction(0, {static_cast<uint8_t>(scan ? 0xC9 : 0xC7)},
                               {static_cast<uint8_t>(avail >> 8), static_cast<uint8_t>(avail)});
            if (!avail) return;
            data.resize(64, 0xEE);
            tr.add_transaction(0, {static_cast<uint8_t>(scan ? 0xCA : 0xC8)}, std::move(data));
        };
        if (scan) poll(0, {}); // Empty FIFO before the first positive count.
        if (scan && !oversize) poll(2992, {}); // Startup condition consumes exactly one quarantined CA packet.
        poll(2, {0x23, 0x01});   // Incomplete row spans two replies.
        if (scan) poll(6, {0x56, 0x04, 0x89, 0x07, 0xBC, 0x0A});
        else poll(10, {0x56, 0x04, 0xFF, 0x06, 0x89, 0x07, 0xBC, 0x0A, 0xFF, 0x06});
        if (oversize) {
            poll(96, std::vector<uint8_t>(64, 1), false);
            std::vector<uint8_t> tail(64, 0xEE);
            std::fill_n(tail.begin(), 32, 2);
            tr.add_transaction(0, {0xCA}, std::move(tail));
        }
        if (oversize) {
            tr.add_transaction(0, {0xF3}, {0xF3});
            tr.add_transaction(0, {0xA4, 1}, {0xA4});
            tr.add_transaction(0, {0xE4, 1}, {0xE4});
            tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(10));
            tr.add_transaction(0, {0xC0}, {0xC0});
            tr.add_transaction(0, {0xC2}, {0xC2});
            poll(4, {0x23, 0x01, 0x56, 0x04});
        }
        tr.add_transaction(0, {0xF4}, {0xF4});
        backends::UsbDevice dev(std::move(replay));
        core::SampleBatch received;
        core::SampleBatch second;
        unsigned callbacks = 0;
        dev.set_data_callback([&](const auto& b){
            ++callbacks;
            if (callbacks == 1) received = b;
            else second = b;
            if (!oversize || callbacks == 2) (void)dev.stop_acquisition();
        });
        TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll) && dev.open());
        TEST_ASSERT(dev.start_acquisition(mode));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (dev.is_acquiring() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        TEST_ASSERT(!dev.is_acquiring());
        auto stopped = dev.stop_acquisition();
        if (!stopped) throw std::runtime_error(std::string(core::to_string(mode)) + " stopped: " +
            std::string(core::to_string(stopped.error())) + ", trace index " +
            std::to_string(tr.current_tx_index()) + ", " + tr.last_divergence_error());
        TEST_ASSERT(callbacks == (oversize ? 2u : 1u));
        TEST_ASSERT(received.time_quality == core::TimeQuality::HostMonotonic);
        TEST_ASSERT(received.host_arrival_ns && !received.host_timestamp_ns);
        if (oversize) {
            std::vector<core::RawSample> expected(16, 0x101);
            expected.resize(24, 0x202);
            TEST_ASSERT(second.sequence_id == 1 && second.raw_channels[0] == expected && second.raw_channels[1] == expected);
            TEST_ASSERT(second.time_quality == core::TimeQuality::HostMonotonic);
            TEST_ASSERT(second.host_arrival_ns && !second.host_timestamp_ns);
        }
        TEST_ASSERT(dev.first_nonzero_scan_count() == (scan ? (oversize ? 2 : 2992) : 0));
        TEST_ASSERT(dev.last_oversize_scan_count() == (oversize ? 96 : scan ? 2992 : 0));
        TEST_ASSERT((received.raw_channels[0] == std::vector<core::RawSample>{0x123, 0x789}));
        TEST_ASSERT((received.raw_channels[1] == std::vector<core::RawSample>{0x456, 0xABC}));
        const double expected_rate = scan ? 800.0 / 2 : 802.0 / 3;
        // A stored binary64 rate may round differently from x87 register arithmetic.
        TEST_ASSERT(std::abs(received.sample_rate_hz - expected_rate) <=
                    std::numeric_limits<double>::epsilon() * expected_rate);
        const bool quarantined = scan && !oversize;
        TEST_ASSERT(received.sequence_id == (quarantined ? 1 : 0));
        TEST_ASSERT(dev.discarded_since(0) == quarantined && !dev.discarded_since(1));
        TEST_ASSERT(dev.quarantined_scan_packets() == (scan && !oversize ? 1 : 0));
        TEST_ASSERT(dev.unpublished_stream_bytes() == 0);
        if (oversize) {
            dev.set_data_callback([&](const auto&) {
                ++callbacks;
                (void)dev.stop_acquisition();
            });
            TEST_ASSERT(dev.start_acquisition(mode));
            const auto restart_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (dev.is_acquiring() && std::chrono::steady_clock::now() < restart_deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            TEST_ASSERT(!dev.is_acquiring() && dev.stop_acquisition());
            TEST_ASSERT(callbacks == 3);
            TEST_ASSERT(dev.first_nonzero_scan_count() == 4 && dev.last_oversize_scan_count() == 0);
        }
        dev.close();
        TEST_ASSERT(tr.complete());
    }
}

void test_roll_unpublished_partial_row_on_error() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 3, core::SampleRateCode::Rate_2kSa);
    tr.add_transaction(0, {0xA0, 4}, {0xA0}); // Roll needs a fourth physical lane.
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 2}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xC7}, {0, 2});
    tr.add_transaction(0, {0xC8}, std::vector<uint8_t>(64));
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xC7}, {0}); // malformed length, two carry bytes still outstanding
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.configure_channel(2, {.enabled = true}));
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_2kSa) && dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Roll));
    wait_for_worker_exit(dev);
    auto result = dev.stop_acquisition();
    TEST_ASSERT(!result && result.error() == core::DeviceError::CommunicationFailed);
    TEST_ASSERT(dev.unpublished_stream_bytes() == 2);
    dev.close();
    TEST_ASSERT(tr.complete());
}

void check_rows_before_failed_drain(core::AcquisitionMode mode) {
    const bool scan = mode == core::AcquisitionMode::Scan;
    std::unique_ptr<protocol::CaptureReplayTransport> replay = std::make_unique<protocol::CaptureReplayTransport>();
    if (scan) replay = std::make_unique<ScanWarmupReplay>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    if (scan) tr.add_transaction(0, {0xAC, 0, 0, 0, 0, 1, 0, 0, 1}, {0xAC});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, uint8_t(scan ? 1 : 2)}, {0xA4});
    if (scan) {
        tr.add_transaction(0, {0xE4, 1}, {0xE4});
        tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(10));
    }
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    if (scan) tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 1});
    tr.add_transaction(0, {uint8_t(scan ? 0xC9 : 0xC7)}, {0, 128});
    const uint8_t drain = scan ? 0xCA : 0xC8;
    tr.add_transaction(0, {drain}, std::vector<uint8_t>(64, 1));
    tr.add_transaction(0, {drain}, std::vector<uint8_t>(32, 2));
    backends::UsbDevice dev(std::move(replay));
    core::SampleBatch last;
    dev.set_data_callback([&](const auto& b){ last = b; });
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll) && dev.open());
    TEST_ASSERT(dev.start_acquisition(mode));
    wait_for_worker_exit(dev);
    auto stopped = dev.stop_acquisition();
    TEST_ASSERT(!stopped && stopped.error() == core::DeviceError::CommunicationFailed);
    const std::vector<core::RawSample> expected(scan ? 16 : 10, 0x101);
    TEST_ASSERT(last.raw_channels[0] == expected && last.raw_channels[1] == expected);
    TEST_ASSERT(dev.unpublished_stream_bytes() == (scan ? 0 : 4));
    const auto failed = dev.failed_usb_exchange();
    TEST_ASSERT(failed && failed->opcode == drain && failed->inbound);
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_preserves_rows_before_failed_drain() {
    check_rows_before_failed_drain(core::AcquisitionMode::Roll);
    check_rows_before_failed_drain(core::AcquisitionMode::Scan);
}

void test_reports_roll_query_write_timeout() {
    class QueryWriteTimeout final : public protocol::CaptureReplayTransport {
    public:
        std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command,
                                                         uint32_t timeout) override {
            if (!command.empty() && command.front() == 0xC7)
                return std::unexpected(core::DeviceError::Timeout);
            return CaptureReplayTransport::write_bulk(command, timeout);
        }
    };
    auto replay = std::make_unique<QueryWriteTimeout>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 2}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll) && dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Roll));
    wait_for_worker_exit(dev);
    const auto stopped = dev.stop_acquisition();
    TEST_ASSERT(!stopped && stopped.error() == core::DeviceError::Timeout);
    const auto failed = dev.failed_usb_exchange();
    TEST_ASSERT(failed && failed->opcode == 0xC7 && !failed->inbound);
    dev.close();
    TEST_ASSERT(tr.complete());
}

void check_six_lane_partial_final_scan(uint8_t count, backends::UsbDevice::Samples samples) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, count);
    queue_ready_trigger(tr, 666);
    for (uint8_t bank : {2, 3}) {
        tr.add_transaction(0, {0xC6, bank}, {0x0F, 0xA0});
        for (size_t off = 0; off < 2000; off += 32) {
            // The final physical reply has 32 bytes beyond the C6 count.
            std::vector<uint8_t> chunk(64, 0xEE);
            for (size_t j = 0; j < 32 && off + j < 2000; ++j) {
                const size_t word = (bank - 2) * 2000 + off + j;
                chunk[2 * j] = static_cast<uint8_t>(word);
                chunk[2 * j + 1] = static_cast<uint8_t>(word >> 8);
            }
            tr.add_transaction(0, {0xA6, bank}, std::move(chunk));
        }
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay), samples);
    for (uint8_t ch = 0; ch < count; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        TEST_ASSERT(dev.configure_channel(ch, cfg));
    }
    core::SampleBatch received;
    dev.set_data_callback([&](const auto& batch){
        received = batch;
        (void)dev.stop_acquisition();
    });
    if (samples == backends::UsbDevice::Samples::RawOnly) {
        TEST_ASSERT(dev.open_for_diagnostics());
        TEST_ASSERT(tr.current_tx_index() == 2); // Only B0 and F3 before starting.
    } else {
        TEST_ASSERT(dev.open());
        TEST_ASSERT(tr.current_tx_index() == 6);
    }
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered));
    wait_for_worker_exit(dev);
    TEST_ASSERT(dev.stop_acquisition());
    dev.close();
    TEST_ASSERT(tr.complete());
    for (uint8_t ch = 0; ch < count; ++ch) {
        // 666 complete scans, minus the two stale ones at A3=0x13.
        const auto last = 663 * 6 + ch;
        if (samples == backends::UsbDevice::Samples::RawOnly) {
            TEST_ASSERT(received.raw_channels[ch].size() == 664 && received.channels[ch].empty());
            for (size_t row = 0; row < 664; ++row)
                TEST_ASSERT(received.raw_channels[ch][row] == row * 6 + ch);
        } else {
            TEST_ASSERT(received.channels[ch].size() == 664 && received.raw_channels[ch].empty());
            TEST_ASSERT(std::abs(received.channels[ch].back() - (last - 2048) * 0.01f) < 1e-5f);
        }
    }
    const std::vector<core::RawSample> tail{3996, 3997, 3998, 3999};
    TEST_ASSERT(received.trailing_adc_words == tail);
    TEST_ASSERT(received.physical_scan_width == 6);
}

void test_six_lane_partial_final_scan() {
    for (uint8_t count : {5, 6}) {
        check_six_lane_partial_final_scan(count, backends::UsbDevice::Samples::RawOnly);
        check_six_lane_partial_final_scan(count, backends::UsbDevice::Samples::VoltsOnly);
    }
}

// On the device, full windows at A3=0x12 and 0x13 end with stale words: two
// scans with eight lanes, one with four, none with two. Other bases were clean.
void check_final_scans(core::SampleRateCode rate, uint8_t lanes, size_t rows) {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, lanes, rate);
    const auto position = protocol::triggered_position(rate, lanes, 50);
    tr.add_transaction(0, std::vector<uint8_t>(position.begin(), position.end()), {0xAC});
    tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
    tr.add_transaction(0, {0xA4, 1}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    for (uint8_t bank : {2, 3}) {
        tr.add_transaction(0, {0xC6, bank}, {0x0F, 0xA0});
        for (size_t off = 0; off < 2000; off += 32) {
            std::vector<uint8_t> chunk(64, 0);
            for (size_t j = 0; j < 32 && off + j < 2000; ++j) {
                const size_t word = (bank - 2) * 2000 + off + j;
                chunk[2 * j] = static_cast<uint8_t>(word);
                chunk[2 * j + 1] = static_cast<uint8_t>(word >> 8);
            }
            tr.add_transaction(0, {0xA6, bank}, std::move(chunk));
        }
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay), backends::UsbDevice::Samples::RawOnly);
    for (uint8_t ch = 0; ch < lanes; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        TEST_ASSERT(dev.configure_channel(ch, cfg));
    }
    core::SampleBatch received;
    dev.set_data_callback([&](const auto& batch){
        received = batch;
        (void)dev.stop_acquisition();
    });
    TEST_ASSERT(dev.configure_sample_rate(rate) && dev.open_for_diagnostics());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered));
    wait_for_worker_exit(dev);
    TEST_ASSERT(dev.stop_acquisition());
    dev.close();
    TEST_ASSERT(tr.complete());
    for (uint8_t ch = 0; ch < lanes; ++ch) {
        TEST_ASSERT(received.raw_channels[ch].size() == rows);
        TEST_ASSERT(received.raw_channels[ch].back() == (rows - 1) * lanes + ch);
    }
    TEST_ASSERT(received.trailing_adc_words.empty() && received.physical_scan_width == 0);
}

void test_stale_final_scans() {
    using R = core::SampleRateCode;
    check_final_scans(R::Rate_800kSa, 8, 500);
    check_final_scans(R::Rate_400kSa, 8, 498);
    check_final_scans(R::Rate_200kSa, 8, 498);
    check_final_scans(R::Rate_80kSa, 8, 500);
    check_final_scans(R::Rate_2kSa, 8, 500);
    check_final_scans(R::Rate_200kSa, 4, 999);
    check_final_scans(R::Rate_400kSa, 2, 2000);
}

void test_trigger_configuration_deltas() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    const std::array<core::TriggerConfig, 7> configs{{
        {}, {.slope = core::TriggerSlope::Falling}, {.slope = core::TriggerSlope::Falling},
        {.channel = 1, .slope = core::TriggerSlope::Falling},
        {.channel = 1, .slope = core::TriggerSlope::Falling, .level_volts = 1.0f},
        {.channel = 1, .slope = core::TriggerSlope::Falling, .level_volts = 1.0f, .pre_trigger_percent = 25},
        {.channel = 1, .slope = core::TriggerSlope::Falling, .level_volts = 1.0f, .pre_trigger_percent = 25}
    }};
    for (size_t i = 0; i < configs.size(); ++i) {
        if (i == 0) tr.add_transaction(0, {0xAC, 7, 0xD0, 0, 0x27, 0x11, 0, 0x27, 0x11}, {0xAC});
        if (i == 0) tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
        if (i == 1) tr.add_transaction(0, {0xC1, 0, 1}, {0xC1});
        if (i == 3) tr.add_transaction(0, {0xC1, 1, 1}, {0xC1});
        if (i == 0) tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
        if (i == 4) tr.add_transaction(0, {0xAB, 8, 100}, {0xAB});
        if (i == 5) tr.add_transaction(0, {0xAC, 3, 0xE8, 0, 0x13, 0x89, 0, 0x3A, 0x99}, {0xAC});
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
        tr.add_transaction(0, {0xC6, 2}, {0, 0});
        tr.add_transaction(0, {0xC6, 3}, {0, 4});
        tr.add_transaction(0, {0xA6, 3}, {1, 0, 2, 0});
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    dev.set_data_callback([&](const auto&){ (void)dev.stop_acquisition(); });
    TEST_ASSERT(dev.open());
    TEST_ASSERT(dev.configure_trigger({.channel = 7}));
    const auto disabled_source = dev.start_acquisition(core::AcquisitionMode::Triggered);
    TEST_ASSERT(!disabled_source && disabled_source.error() == core::DeviceError::InvalidParameter);
    for (const auto& config : configs) {
        TEST_ASSERT(!dev.configure_trigger({.pre_trigger_percent = 101}));
        TEST_ASSERT(dev.configure_trigger(config));
        TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered));
        wait_for_worker_exit(dev);
        TEST_ASSERT(dev.stop_acquisition());
    }
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_peak_rate_invalid_adc_window() {
    constexpr auto rate = core::SampleRateCode::Rate_2_4MSa;
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr, 6, rate);
    tr.add_transaction(0, {0xAC, 2, 0x9A, 0, 3, 0x42, 0, 3, 0x42}, {0xAC});
    tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
    tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
    for (bool invalid : {false, true, false}) {
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
        tr.add_transaction(0, {0xC6, 2}, {0, 12});
        tr.add_transaction(0, {0xA6, 2}, std::vector<uint8_t>(12, 0));
        tr.add_transaction(0, {0xC6, 3}, {0, 2});
        tr.add_transaction(0, {0xA6, 3}, {0xff, static_cast<uint8_t>(invalid ? 0x1f : 0x0f)});
    }
    tr.add_transaction(0, {0xF4}, {0xF4});
    queue_standard_handshake(tr, 6, rate);
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    for (uint8_t ch = 0; ch < 6; ++ch) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        TEST_ASSERT(dev.configure_channel(ch, cfg));
    }
    size_t delivered = 0;
    core::SampleBatch last;
    dev.set_data_callback([&](const auto& batch) {
        ++delivered; last = batch;
        if (delivered == 2) (void)dev.stop_acquisition();
    });
    TEST_ASSERT(dev.configure_sample_rate(rate) && dev.open());
    TEST_ASSERT(dev.configure_trigger({.pre_trigger_percent = 25}));
    const auto invalid_position = dev.start_acquisition(core::AcquisitionMode::Triggered);
    TEST_ASSERT(!invalid_position && invalid_position.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(dev.configure_trigger({}));
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered));
    wait_for_worker_exit(dev);
    auto stopped = dev.stop_acquisition();
    TEST_ASSERT(stopped && dev.discarded_windows() == 1);
    TEST_ASSERT(dev.discarded_since(1) && !dev.discarded_since(2));
    TEST_ASSERT(delivered == 2 && last.sequence_id == 2);
    TEST_ASSERT(last.trailing_adc_words == std::vector<core::RawSample>{4095});
    TEST_ASSERT(dev.unpublished_stream_bytes() == 0);
    dev.close();
    TEST_ASSERT(dev.open());
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_auto_trigger_deadline() {
    for (bool automatic : {false, true}) {
        auto replay = std::make_unique<protocol::CaptureReplayTransport>();
        auto& tr = *replay;
        queue_standard_handshake(tr);
        tr.add_transaction(0, {0xAC, 7, 0xD0, 0, 0x27, 0x11, 0, 0x27, 0x11}, {0xAC});
        tr.add_transaction(0, {0xC1, 0, 0}, {0xC1});
        tr.add_transaction(0, {0xAB, 8, 0}, {0xAB});
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction({.expected_tx = {0xA5, 0x5A}, .response_rx = {0xA5, 0},
                            .description = "Pending at host deadline",
                            .response_delay = std::chrono::milliseconds(500)});
        if (automatic) tr.add_transaction(0, {0xC2}, {0xC2});
        tr.add_transaction(0, {0xF3}, {0xF3});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 1});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 3});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
        tr.add_transaction(0, {0xC6, 2}, {0, 0});
        tr.add_transaction(0, {0xC6, 3}, {0, 4});
        tr.add_transaction(0, {0xA6, 3}, {1, 0, 2, 0});
        tr.add_transaction(0, {0xF4}, {0xF4});
        backends::UsbDevice dev(std::move(replay));
        dev.set_data_callback([&](const auto&){ (void)dev.stop_acquisition(); });
        TEST_ASSERT(dev.configure_trigger({.auto_trigger = automatic}));
        TEST_ASSERT(dev.open() && dev.start_acquisition(core::AcquisitionMode::Triggered));
        wait_for_worker_exit(dev);
        TEST_ASSERT(dev.stop_acquisition());
        dev.close();
        TEST_ASSERT(tr.complete());
    }
}

void test_short_bank_fails_closed_and_reopens() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    auto open_and_arm = [&] {
        // Sparse CH1/CH8, CH1 at 2.5 V, falling trigger on CH8 at +1 V and 25% pre-trigger.
        tr.add_transaction(0, {0xB0}, {0xB0});
        tr.add_transaction(0, {0xF3}, {0xF3});
        tr.add_transaction(0, {0xA0, 2}, {0xA0});
        tr.add_transaction(0, {0xAA, 1,0,0,0,0,0,0,1}, {0xAA});
        tr.add_transaction(0, {0xA3, 0x13}, {0xA3});
        tr.add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
        tr.add_transaction(0, {0xAC, 3,0xE8,0,0x13,0x89,0,0x3A,0x99}, {0xAC});
        tr.add_transaction(0, {0xC1, 7,1}, {0xC1});
        tr.add_transaction(0, {0xAB, 8,100}, {0xAB});
        tr.add_transaction(0, {0xA4, 1}, {0xA4});
        tr.add_transaction(0, {0xC0}, {0xC0});
        tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    };
    open_and_arm();
    tr.add_transaction(10, {0xC6, 2}, {0, 64});
    tr.add_transaction(11, {0xA6, 2}, std::vector<uint8_t>(64));
    tr.add_transaction(12, {0xC6, 3}, {0, 64});
    tr.add_transaction(13, {0xA6, 3}, std::vector<uint8_t>(63));
    open_and_arm();
    tr.add_transaction(0, {0xC6, 2}, {0, 0});
    tr.add_transaction(0, {0xC6, 3}, {0, 4});
    tr.add_transaction(0, {0xA6, 3}, {0x11,0x08,0x22,0x08});
    tr.add_transaction(20, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.configure_channel(0, {.enabled = true, .range = core::VoltageRange::Range_2V5}));
    TEST_ASSERT(dev.configure_channel(1, {.enabled = false}));
    TEST_ASSERT(dev.configure_channel(7, {.enabled = true}));
    TEST_ASSERT(dev.configure_trigger({.channel = 7, .slope = core::TriggerSlope::Falling,
                                      .level_volts = 1.0f, .pre_trigger_percent = 25}));
    std::vector<core::SampleBatch> delivered;
    dev.set_data_callback([&](const auto& batch) { delivered.push_back(batch); (void)dev.stop_acquisition(); });
    TEST_ASSERT(dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered));
    wait_for_worker_exit(dev);
    auto failure = dev.stop_acquisition();
    TEST_ASSERT(!failure && failure.error() == core::DeviceError::CommunicationFailed);
    TEST_ASSERT(dev.unpublished_stream_bytes() == 127);
    const auto failed = dev.failed_usb_exchange();
    TEST_ASSERT(failed && failed->opcode == 0xA6 && failed->inbound);
    TEST_ASSERT(!dev.is_connected() && !dev.start_acquisition(core::AcquisitionMode::Triggered));
    TEST_ASSERT(delivered.empty());
    dev.close();
    TEST_ASSERT(dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered, 1));
    wait_for_worker_exit(dev);
    TEST_ASSERT(dev.stop_acquisition() && dev.stop_acquisition());
    TEST_ASSERT(!dev.failed_usb_exchange());
    TEST_ASSERT(delivered.size() == 1 && delivered.front().sequence_id == 1);
    TEST_ASSERT(delivered.front().raw_channels[0] == std::vector<core::RawSample>{0x811});
    TEST_ASSERT(delivered.front().raw_channels[7] == std::vector<core::RawSample>{0x822});
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_open_with_bad_ack_can_retry() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    tr.add_transaction(0, {0xB0}, {0xB0});
    tr.add_transaction(0, {0xF3}, {0xF3, 0});
    queue_standard_handshake(tr);
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    auto result = dev.open();
    TEST_ASSERT(!result && result.error() == core::DeviceError::CommunicationFailed);
    TEST_ASSERT(!dev.is_connected());
    TEST_ASSERT(dev.open());
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_host_delay_does_not_advance_trace() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    tr.add_transaction(0, {0xE9}, {1, 9});
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.open());
    const auto trace_time = tr.monotonic_now();
    std::this_thread::sleep_for(std::chrono::milliseconds(70));
    TEST_ASSERT(tr.monotonic_now() == trace_time);
    auto version = dev.read_arm_version();
    TEST_ASSERT(version && version->major == 1 && version->minor == 9);
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_idle_watchdog_error() {
    // This integration check exercises the live timer while no I/O advances a trace.
    struct LiveClockReplay : protocol::CaptureReplayTransport {
        Clock::time_point monotonic_now() const noexcept override { return Clock::now(); }
    };
    auto replay = std::make_unique<LiveClockReplay>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    tr.add_transaction(7, {0xF3}, {0xF3});
    tr.add_transaction(8, {0xF3}, {0xFF});
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.open());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (dev.is_connected() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    TEST_ASSERT(!dev.is_connected());
    TEST_ASSERT(dev.stop_acquisition().error() == core::DeviceError::CommunicationFailed);
    dev.close();
    TEST_ASSERT(tr.complete());
}

template<class Replay = protocol::CaptureReplayTransport>
class DelayedBankTransport : public Replay {
public:
    explicit DelayedBankTransport(uint8_t opcode = 0xA6) : delayed_opcode(opcode) {}
    const uint8_t delayed_opcode;
    std::promise<void> chunk_started;
    std::promise<void> release_chunk;

    std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command,
                                                     uint32_t timeout) override {
        auto result = Replay::write_bulk(command, timeout);
        if (result && command[0] == delayed_opcode && !std::exchange(delayed, true)) {
            chunk_started.set_value();
            if (release_chunk.get_future().wait_for(std::chrono::seconds(2)) != std::future_status::ready)
                return std::unexpected(core::DeviceError::Timeout);
        }
        return result;
    }
private:
    bool delayed{};
};

class RangeTimingReplay : public protocol::CaptureReplayTransport {
public:
    std::expected<void, core::DeviceError> write_bulk(std::span<const uint8_t> command,
                                                     uint32_t timeout) override {
        waiting_for_range_ack_ = command.front() == 0xA2;
        if (waiting_for_range_ack_) std::this_thread::sleep_for(std::chrono::milliseconds(3));
        return CaptureReplayTransport::write_bulk(command, timeout);
    }

    std::expected<size_t, core::DeviceError> read_bulk(std::span<uint8_t> buffer,
                                                      uint32_t timeout) override {
        if (std::exchange(waiting_for_range_ack_, false))
            std::this_thread::sleep_for(std::chrono::milliseconds(11));
        return CaptureReplayTransport::read_bulk(buffer, timeout);
    }
private:
    bool waiting_for_range_ack_{false};
};

void test_range_timing() {
    auto replay = std::make_unique<RangeTimingReplay>();
    auto& transport = *replay;
    queue_standard_handshake(*replay, 2, core::SampleRateCode::Rate_Roll);
    replay->add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
    replay->add_transaction(0, {0xA2, 2,2,3,3,3,3,3,3}, {0xA2});
    replay->add_transaction(0, {0xA0, 4}, {0xA0});
    replay->add_transaction(0, {0xAA, 1,1,1,0,0,0,0,0}, {0xAA});
    replay->add_transaction(0, {0xA2, 2,2,1,3,3,3,3,3}, {0xA2});
    replay->add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    dev.enable_usb_timing();
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll) && dev.open());
    const auto range = dev.range_usb_timing();
    TEST_ASSERT(range.attempts == 1 && range.max_out_ns >= 3'000'000 && range.max_in_ns >= 11'000'000);
    core::ChannelConfig channel{.enabled = true, .range = core::VoltageRange::Range_2V5};
    TEST_ASSERT(dev.configure_channel(0, channel));
    const auto changed = dev.range_usb_timing();
    TEST_ASSERT(changed.attempts == 2);
    channel.name = "CH1 relabeled";
    TEST_ASSERT(dev.configure_channel(0, channel));
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll));
    const auto unchanged = dev.range_usb_timing();
    TEST_ASSERT(unchanged.attempts == changed.attempts && unchanged.max_in_ns == changed.max_in_ns &&
                unchanged.max_out_ns == changed.max_out_ns);
    core::ChannelConfig inactive{.enabled = false, .range = core::VoltageRange::Range_400mV};
    TEST_ASSERT(dev.configure_channel(2, inactive));
    TEST_ASSERT(dev.range_usb_timing().attempts == 2);
    TEST_ASSERT(dev.configure_channel(1, channel));
    TEST_ASSERT(dev.range_usb_timing().attempts == 3);
    inactive.enabled = true;
    TEST_ASSERT(dev.configure_channel(2, inactive));
    TEST_ASSERT(dev.range_usb_timing().attempts == 4);
    dev.close();
    TEST_ASSERT(transport.complete());
}

void check_stop_during_roll_read(uint8_t available) {
    auto replay = std::make_unique<DelayedBankTransport<>>(0xC8);
    auto& tr = *replay;
    auto started = tr.chunk_started.get_future();
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 2}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xC7}, {0, available});
    tr.add_transaction(0, {0xC8}, std::vector<uint8_t>(64, 1));
    if (available > 64) tr.add_transaction(0, {0xC8}, std::vector<uint8_t>(64, 1));
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    dev.enable_usb_timing();
    core::SampleBatch final;
    dev.set_data_callback([&](const auto& batch){ final = batch; });
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll) && dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Roll));
    TEST_ASSERT(started.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
    auto stopped = std::async(std::launch::async, [&]{ return dev.stop_acquisition(); });
    wait_for_worker_exit(dev);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    tr.release_chunk.set_value();
    TEST_ASSERT(stopped.get());
    const std::vector<core::RawSample> expected(available / 6, 0x101);
    TEST_ASSERT(final.raw_channels[0] == expected && final.raw_channels[1] == expected);
    TEST_ASSERT(dev.unpublished_stream_bytes() == available % 6);
    const auto timing = dev.continuous_usb_timing();
    TEST_ASSERT(timing.queries == 1);
    TEST_ASSERT(timing.drains == (available > 64 ? 2 : 1));
    TEST_ASSERT(timing.max_query_ns > 0);
    TEST_ASSERT(timing.max_drain_ns >= 5'000'000);
    // The in-memory replay answers SetChannelVolt within one steady_clock tick on Windows
    // (QPC ~100 ns), so OUT/IN durations may be zero here. test_range_timing checks the
    // durations with injected delays; this test only checks that one range exchange ran.
    const auto range = dev.range_usb_timing();
    TEST_ASSERT(range.attempts == 1);
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_stop_during_roll_read() {
    check_stop_during_roll_read(64);
    check_stop_during_roll_read(72);
}

void test_stop_during_scan_read() {
    auto replay = std::make_unique<DelayedBankTransport<ScanWarmupReplay>>(0xCA);
    auto& tr = *replay;
    auto started = tr.chunk_started.get_future();
    queue_standard_handshake(tr, 2, core::SampleRateCode::Rate_Roll);
    tr.add_transaction(0, {0xAC, 0,0,0,0,1,0,0,1}, {0xAC});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA4, 1}, {0xA4});
    tr.add_transaction(0, {0xE4, 1}, {0xE4});
    tr.add_transaction(0, {0xE6, 1}, std::vector<uint8_t>(10));
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xC2}, {0xC2});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    tr.add_transaction(0, {0xC9}, {0, 62});
    tr.add_transaction(0, {0xCA}, std::vector<uint8_t>(64, 1));
    tr.add_transaction(0, {0xF4}, {0xF4});

    backends::UsbDevice dev(std::move(replay));
    core::SampleBatch final;
    dev.set_data_callback([&](const auto& batch){ final = batch; });
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_Roll) && dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Scan));
    TEST_ASSERT(started.wait_for(std::chrono::seconds(4)) == std::future_status::ready);
    auto stopped = std::async(std::launch::async, [&]{ return dev.stop_acquisition(); });
    wait_for_worker_exit(dev);
    tr.release_chunk.set_value();
    TEST_ASSERT(stopped.get());
    const std::vector<core::RawSample> expected(15, 0x101);
    TEST_ASSERT(final.raw_channels[0] == expected && final.raw_channels[1] == expected);
    TEST_ASSERT(dev.unpublished_stream_bytes() == 2);
    dev.close();
    TEST_ASSERT(tr.complete());
}

void check_stop_during_bank_transfer(bool final_packet) {
    auto replay = std::make_unique<DelayedBankTransport<>>();
    auto& tr = *replay;
    auto started = tr.chunk_started.get_future();
    queue_standard_handshake(tr);
    queue_ready_trigger(tr);
    // A fully drained empty window is followed by a stop during the next bank.
    tr.add_transaction(0, {0xC6, 2}, {0, 0});
    tr.add_transaction(0, {0xC6, 3}, {0, 0});
    tr.add_transaction(0, {0xA4, 1}, {0xA4});
    tr.add_transaction(0, {0xC0}, {0xC0});
    tr.add_transaction(0, {0xA5, 0x5A}, {0xA5, 2});
    if (final_packet) {
        tr.add_transaction(9, {0xC6, 2}, {0, 0});
        tr.add_transaction(10, {0xC6, 3}, {0, 64});
        tr.add_transaction(11, {0xA6, 3}, std::vector<uint8_t>(64));
    } else {
        tr.add_transaction(10, {0xC6, 2}, {0, 128});
        tr.add_transaction(11, {0xA6, 2}, std::vector<uint8_t>(64));
    }
    tr.add_transaction(12, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    std::atomic<size_t> callbacks{0};
    dev.set_data_callback([&](const auto& batch){
        TEST_ASSERT(batch.sequence_id == 42 && batch.raw_channels[0].size() == 16);
        ++callbacks;
    });
    TEST_ASSERT(dev.open());
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Scan).error() == core::DeviceError::NotSupported);
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered, 41));
    TEST_ASSERT(started.wait_for(std::chrono::seconds(1)) == std::future_status::ready);
    TEST_ASSERT(dev.start_acquisition(core::AcquisitionMode::Triggered).error() == core::DeviceError::DeviceBusy);
    auto stopped = std::async(std::launch::async, [&]{ return dev.stop_acquisition(); });
    wait_for_worker_exit(dev);
    tr.release_chunk.set_value();
    TEST_ASSERT(stopped.get() && dev.stop_acquisition());
    TEST_ASSERT(dev.discarded_windows() == 1 && dev.discarded_since(41) && !dev.discarded_since(42));
    TEST_ASSERT(dev.cancelled_window_bytes() == (final_packet ? 0u : 64u) && dev.unpublished_stream_bytes() == 0);
    dev.close();
    TEST_ASSERT(callbacks == (final_packet ? 1u : 0u) && tr.complete());
}

void test_stop_during_bank_transfer() {
    check_stop_during_bank_transfer(false);
    check_stop_during_bank_transfer(true);
}

void test_configuration_deltas() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    tr.add_transaction(0, {0xA0, 4}, {0xA0});
    tr.add_transaction(0, {0xAA, 1,1,1,0,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xAA, 1,1,1,1,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
    tr.add_transaction(0, {0xA3, 0x11}, {0xA3});
    tr.add_transaction(0, {0xF4}, {0xF4});
    tr.add_transaction(0, {0xB0}, {0xB0});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA0, 4}, {0xA0});
    tr.add_transaction(0, {0xAA, 1,1,1,1,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xA3, 0x11}, {0xA3});
    tr.add_transaction(0, {0xA2, 2,3,3,3,3,3,3,3}, {0xA2});
    tr.add_transaction(0, {0xF4}, {0xF4});
    backends::UsbDevice dev(std::move(replay));
    TEST_ASSERT(dev.open());
    core::ChannelConfig channel{};
    channel.enabled = true;
    channel.range = static_cast<core::VoltageRange>(0xff);
    const auto invalid_range = dev.configure_channel(0, channel);
    const auto invalid_rate = dev.configure_sample_rate(static_cast<core::SampleRateCode>(0x10));
    TEST_ASSERT(!invalid_range && invalid_range.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(!invalid_rate && invalid_rate.error() == core::DeviceError::InvalidParameter);
    channel.range = core::VoltageRange::Range_20V;
    channel.name = "calibration";
    channel.offset_volts = 0.25;
    TEST_ASSERT(dev.configure_channel(0, channel));
    TEST_ASSERT(dev.configure_channel(2, channel));
    TEST_ASSERT(dev.configure_channel(3, channel));
    channel.range = core::VoltageRange::Range_2V5;
    TEST_ASSERT(dev.configure_channel(0, channel));
    TEST_ASSERT(dev.configure_channel(0, channel));
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa));
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa));
    dev.close();
    TEST_ASSERT(dev.open());
    TEST_ASSERT(dev.configure_channel(0, channel));
    TEST_ASSERT(dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa));
    dev.close();
    TEST_ASSERT(tr.complete());
}

void test_failed_range_ack_requires_reopen() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>();
    auto& tr = *replay;
    queue_standard_handshake(tr);
    const std::vector<uint8_t> ranges{0xA2, 2,3,3,3,3,3,3,3};
    tr.add_transaction(0, ranges, {0xA3});
    tr.add_transaction(0, {0xB0}, {0xB0});
    tr.add_transaction(0, {0xF3}, {0xF3});
    tr.add_transaction(0, {0xA0, 2}, {0xA0});
    tr.add_transaction(0, {0xAA, 1,1,0,0,0,0,0,0}, {0xAA});
    tr.add_transaction(0, {0xA3, 0x13}, {0xA3});
    tr.add_transaction(0, ranges, {0xA2});
    tr.add_transaction(0, {0xF4}, {0xF4});

    backends::UsbDevice dev(std::move(replay));
    const core::ChannelConfig config{.enabled = true, .range = core::VoltageRange::Range_2V5};
    TEST_ASSERT(dev.open());
    const auto failed = dev.configure_channel(0, config);
    TEST_ASSERT(!failed && failed.error() == core::DeviceError::CommunicationFailed);
    TEST_ASSERT(!dev.is_connected());
    TEST_ASSERT(dev.configure_channel(0, config) == failed);
    dev.close();
    TEST_ASSERT(dev.open() && dev.configure_channel(0, config));
    dev.close();
    TEST_ASSERT(tr.complete());
}

int main() {
    std::cout << "=== LibreScope1008C - USB Capture Replay & Trace Verification Tests ===\n";

    run_test("Transmit only changed configuration packets", test_configuration_deltas);
    run_test("Wrong range ACK requires a new USB session", test_failed_range_ack_requires_reopen);
    run_test("Strict Handshake and Configuration Replay", test_strict_handshake_and_config);
    run_test("Hardware Diagnostics Replay (ARM Version & Temp)", test_temperature_and_version_replay);
    run_test("Short factory calibration reply rejects the entire read", test_short_factory_calibration_reply);
    run_test("Batch 47 Real 1.0kHz Waveform Deinterleaving & Verification", test_batch47_triggered_waveform_replay);
    run_test("Transport Error Handling (Simulated Timeout & Disconnect)", test_simulated_errors);
    run_test("Strict Protocol Divergence Detection", test_strict_tx_divergence_detection);

    run_test("Strict Roll and Scan protocol and row framing", test_continuous_modes);
    run_test("Partial continuous input remains accounted after error", test_roll_unpublished_partial_row_on_error);
    run_test("Failed drain preserves earlier complete rows", test_preserves_rows_before_failed_drain);
    run_test("Roll query write timeout identifies outbound opcode", test_reports_roll_query_write_timeout);
    run_test("Five and six channel sweeps retain the partial final scan", test_six_lane_partial_final_scan);
    run_test("Full windows at 0x12 and 0x13 drop the stale final scans", test_stale_final_scans);
    run_test("Auto trigger falls back once and normal trigger waits", test_auto_trigger_deadline);
    run_test("Send only changed trigger source, slope and level", test_trigger_configuration_deltas);
    run_test("Short bank reply stops capture and allows reopen", test_short_bank_fails_closed_and_reopens);
    run_test("Peak-rate six-lane capture rejects non-ADC words before masking", test_peak_rate_invalid_adc_window);
    run_test("Failed partial open can retry", test_open_with_bad_ack_can_retry);
    run_test("Host preemption does not inject commands into a frozen trace", test_host_delay_does_not_advance_trace);
    run_test("Idle watchdog ACK failure is observable", test_idle_watchdog_error);
    run_test("Cancellation drains the in-flight response without a partial batch", test_stop_during_bank_transfer);
    run_test("A2 timing separates USB OUT and IN", test_range_timing);
    run_test("Roll stop publishes complete rows from an in-flight read", test_stop_during_roll_read);
    run_test("Scan stop publishes complete rows from an in-flight read", test_stop_during_scan_read);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All USB replay tests passed successfully!\n";
    return 0;
}
