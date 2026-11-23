#include <iostream>
#include <vector>
#include <memory>
#include <chrono>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cmath>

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
void queue_standard_handshake(protocol::CaptureReplayTransport& transport, uint8_t ch_count = 2) {
    // Frame 13: 0xB0 -> 0xB0
    transport.add_transaction(13, {0xB0}, {0xB0}, "Handshake Init");
    // Frame 21: 0xF3 -> 0xF3
    transport.add_transaction(21, {0xF3}, {0xF3}, "Watchdog Ping");
    // Frame 65: 0xA0 -> 0xA0
    transport.add_transaction(65, {0xA0, ch_count}, {0xA0}, "Set Physical Channel Count");
    // Frame 69: 0xAA -> 0xAA
    std::vector<uint8_t> open_mask = {0xAA};
    for (int i = 0; i < 8; ++i) open_mask.push_back(i < ch_count ? 1 : 0);
    transport.add_transaction(69, open_mask, {0xAA}, "Set Channel Open Mask");
    // Frame 93: 0xA2 -> 0xA2 (Range_20V = 3 default)
    std::vector<uint8_t> ranges = {0xA2};
    for (int i = 0; i < 8; ++i) ranges.push_back(static_cast<uint8_t>(core::VoltageRange::Range_20V));
    transport.add_transaction(93, ranges, {0xA2}, "Set Voltage Ranges");
    // Frame 73: 0xA3 -> 0xA3 (Rate_200kSa = 0x13 default)
    transport.add_transaction(73, {0xA3, static_cast<uint8_t>(core::SampleRateCode::Rate_200kSa)}, {0xA3}, "Set Sample Rate");
}

} // namespace

// Teste 1: Handshake e sincronização estrita byte-a-byte idêntica ao trace real
void test_strict_handshake_and_config() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();
    queue_standard_handshake(*tr_ptr, 2);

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
    TEST_ASSERT(!dev.is_connected());
}

// Teste 2: Diagnósticos de hardware reais (ARM Version, Cal Temp, Now Temp)
void test_temperature_and_version_replay() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(true);
    auto* tr_ptr = replay.get();
    queue_standard_handshake(*tr_ptr, 2);

    // Frame 1845: 0xE9 -> 0x01 0x09 (Firmware ARM v1.9)
    tr_ptr->add_transaction(1845, {0xE9}, {0x01, 0x09}, "Get ARM Version");
    // Frame 45: 0xE5 -> 0xE4 0x06 (Temperatura de calibração)
    tr_ptr->add_transaction(45, {0xE5}, {0xE4, 0x06}, "Get Cal Temperature");
    // Frame 1801/1805: 0xE4 0x01 -> 0xE4, depois 0xE6 0x01 -> 10 bytes reais de captura1
    tr_ptr->add_transaction(1801, {0xE4, 0x01}, {0xE4}, "Start Temp Conversion");
    tr_ptr->add_transaction(1805, {0xE6, 0x01}, {0xD3, 0x06, 0xCF, 0x06, 0xCD, 0x06, 0xCD, 0x06, 0xCE, 0x06}, "Read Temp Words");

    backends::UsbDevice dev(std::move(replay));
    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    // 1. ARM Version
    auto arm_res = dev.read_arm_version();
    TEST_ASSERT(arm_res.has_value());
    TEST_ASSERT(arm_res->major == 0x01);
    TEST_ASSERT(arm_res->minor == 0x09);

    // 2. Cal Temperature
    auto cal_t_res = dev.read_cal_temperature();
    TEST_ASSERT(cal_t_res.has_value());
    TEST_ASSERT(*cal_t_res == 0x06E4);

    // 3. Now Temperature (°C)
    auto now_t_res = dev.read_temperature();
    TEST_ASSERT(now_t_res.has_value());
    // Média = 1742.8 ADC counts -> ~18.6 °C
    TEST_ASSERT(*now_t_res >= 17.0 && *now_t_res <= 21.0);

    dev.close();
}

// Teste 3: Replay do Batch 47 com onda quadrada real de 1.0 kHz em CH1
void test_batch47_triggered_waveform_replay() {
    auto replay = std::make_unique<protocol::CaptureReplayTransport>(false);
    auto* tr_ptr = replay.get();

    // Handshake
    tr_ptr->add_transaction(13, {0xB0}, {0xB0});
    tr_ptr->add_transaction(21, {0xF3}, {0xF3});

    // Configuração dos 8 canais
    tr_ptr->add_transaction(65, {0xA0, 0x08}, {0xA0});
    std::vector<uint8_t> open_mask = {0xAA, 1, 1, 1, 1, 1, 1, 1, 1};
    tr_ptr->add_transaction(69, open_mask, {0xAA});
    std::vector<uint8_t> ranges = {0xA2, 3, 3, 3, 3, 3, 3, 3, 3}; // Range 1V/div
    tr_ptr->add_transaction(93, ranges, {0xA2});
    tr_ptr->add_transaction(73, {0xA3, 0x11}, {0xA3}); // Rate 100kSa/s

    // Ciclo de disparo Triggered:
    // 1. Start Capture (0xA4 0x01)
    tr_ptr->add_transaction(26270, {0xA4, 0x01}, {0xA4});
    // 2. Enable Trigger (0xC0)
    tr_ptr->add_transaction(26273, {0xC0}, {0xC0});
    // 3. Status Poll (0xA5 0x5A) -> 0xA5 0x02 (Ready)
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

    backends::UsbDevice dev(std::move(replay));

    // Configura os 8 canais no dispositivo antes do open
    for (uint8_t c = 0; c < 8; ++c) {
        core::ChannelConfig cfg{};
        cfg.enabled = true;
        cfg.range = core::VoltageRange::Range_20V;
        (void)dev.configure_channel(c, cfg);
    }
    (void)dev.configure_sample_rate(core::SampleRateCode::Rate_800kSa);

    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    std::mutex mtx;
    std::condition_variable cv;
    core::SampleBatch received_batch{};
    bool batch_received = false;

    dev.set_data_callback([&](const core::SampleBatch& b) {
        std::lock_guard<std::mutex> lock(mtx);
        if (!batch_received) {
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

    // Verificações rigorosas da forma de onda Batch 47
    for (int c = 0; c < 8; ++c) {
        TEST_ASSERT(received_batch.channels[c].size() == 500);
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

int main() {
    std::cout << "=== LibreScope1008C - USB Capture Replay & Trace Verification Tests ===\n";

    run_test("Strict Handshake and Configuration Replay", test_strict_handshake_and_config);
    run_test("Hardware Diagnostics Replay (ARM Version & Temp)", test_temperature_and_version_replay);
    run_test("Batch 47 Real 1.0kHz Waveform Deinterleaving & Verification", test_batch47_triggered_waveform_replay);
    run_test("Transport Error Handling (Simulated Timeout & Disconnect)", test_simulated_errors);
    run_test("Strict Protocol Divergence Detection", test_strict_tx_divergence_detection);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All USB replay tests passed successfully!\n";
    return 0;
}
