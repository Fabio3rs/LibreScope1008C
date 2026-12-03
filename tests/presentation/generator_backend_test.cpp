#include <gtest/gtest.h>
#include <cassert>
#include <iostream>
#include <vector>
#include <array>
#include <string>
#include <stdexcept>
#include <chrono>

#include "hantek/core/errors.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/transport.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"
#include "hantek/service/socket_name.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include "hantek/presentation/acquisition_client.hpp"
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>


namespace {
namespace {

constexpr int CONDITION_TIMEOUT_MS = 6000;

void require(bool condition, const std::string& msg) {
    if (!condition) {
        std::cerr << "Assertion failed: " << msg << std::endl;
        throw std::runtime_error(msg);
    }
}

template<typename Fn>
bool poll_condition(Fn check, int ms = CONDITION_TIMEOUT_MS) {
    constexpr int CONDITION_POLL_INTERVAL_MS = 20;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents();
        if (check()) {
            return true;
        }
        QThread::msleep(CONDITION_POLL_INTERVAL_MS);
    }
    return false;
}

void setup_mock_open(hantek::protocol::MockTransport* mock_ptr) {
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::Init)});
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::StartWatch)});
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::SetChannelCount)});
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::SetChannelOpen)});
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::SetSampleRate)});
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::SetChannelVolt)});
}

// 1. Teste de codificação e sequência USB para upload de padrão (BF/B8/B9)
void test_usb_generator_protocol_exchange() {
    constexpr int TWO_CHUNK_PATTERN_POINTS = 63;
    constexpr int INITIAL_PERIOD_US = 50;
    constexpr int UPDATED_PERIOD_US = 100;
    auto mock = std::make_unique<hantek::protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    setup_mock_open(mock_ptr);

    hantek::backends::UsbDevice dev(std::move(mock));
    auto open_res = dev.open();
    require(open_res.has_value(), "UsbDevice::open() failed");

    // Limpa gravações do handshake
    mock_ptr->recorded_writes.clear();

    // Cria um padrão de 63 pontos (requer 2 blocos B8: bloco 1 com 62 pts, bloco 2 com 1 pt + 61 zeros)
    std::vector<uint8_t> pattern(TWO_CHUNK_PATTERN_POINTS);
    for (size_t i = 0; i < pattern.size(); ++i) {
        pattern[i] = static_cast<uint8_t>(i & 0xFF);
    }

    // Configura respostas para a sequência de upload:
    // Slot 0 (0xB7) -> eco [0xB7]
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::SetGeneratorOut)});
    // Comprimento 63 (0xBF) -> eco [0xBF]
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::DigitalPatternLength)});
    // Bloco 1 (0xB8) -> eco [0xB8]
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::DigitalPatternChunk)});
    // Bloco 2 (0xB8) -> eco [0xB8]
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::DigitalPatternChunk)});
    // Timing 50 us (0xB9) -> eco [0xB9]
    mock_ptr->queue_response({static_cast<uint8_t>(hantek::protocol::CommandOpcode::SetGeneratorTimeUS)});

    auto cfg_res = dev.configure_generator(INITIAL_PERIOD_US, pattern);
    require(cfg_res.has_value(), "UsbDevice::configure_generator failed");

    // Verifica que 5 comandos foram enviados
    require(mock_ptr->recorded_writes.size() == 5, "Expected 5 USB OUT commands for 63-point configure");

    // 1: Slot 0: [0xB7, 0x00]
    const auto& w0 = mock_ptr->recorded_writes[0];
    require(w0.size() == 2 && w0[0] == 0xB7 && w0[1] == 0x00, "Command 0 must be slot 0 [B7, 00]");

    // 2: Length: [0xBF, 63, 0]
    const auto& w1 = mock_ptr->recorded_writes[1];
    require(w1.size() == 3 && w1[0] == 0xBF && w1[1] == 63 && w1[2] == 0, "Command 1 must be length [BF, 3F, 00]");

    // 3: Chunk 1: [0xB8, 1, 62 bytes...]
    const auto& w2 = mock_ptr->recorded_writes[2];
    require(w2.size() == 64 && w2[0] == 0xB8 && w2[1] == 1, "Command 2 must be chunk 1 [B8, 01, ...]");
    require(w2[2] == pattern[0] && w2[63] == pattern[61], "Chunk 1 payload mismatch");

    // 4: Chunk 2: [0xB8, 2, pattern[62], 61 zeros]
    const auto& w3 = mock_ptr->recorded_writes[3];
    require(w3.size() == 64 && w3[0] == 0xB8 && w3[1] == 2, "Command 3 must be chunk 2 [B8, 02, ...]");
    require(w3[2] == pattern[62], "Chunk 2 first byte mismatch");
    require(w3[3] == 0 && w3[63] == 0, "Chunk 2 padding must be zero");

    // 5: Timing: [0xB9, 1, 1200 LE32] (50 us >= 20 us -> mode 1, 24 * 50 = 1200 ticks = 0x04B0)
    const auto& w4 = mock_ptr->recorded_writes[4];
    require(w4.size() == 6 && w4[0] == 0xB9 && w4[1] == 1, "Command 4 must be timing mode 1 [B9, 01]");
    uint32_t ticks = w4[2] | (w4[3] << 8) | (w4[4] << 16) | (w4[5] << 24);
    require(ticks == 1200, "Timing count for 50 us must be 1200");
    require(dev.configure_generator(INITIAL_PERIOD_US, pattern).has_value() && mock_ptr->recorded_writes.size() == 5,
            "confirmed identical pattern was sent to USB again");
    mock_ptr->queue_response({0xB9});
    require(dev.configure_generator(UPDATED_PERIOD_US, pattern).has_value() && mock_ptr->recorded_writes.size() == 6 &&
            mock_ptr->recorded_writes.back() == std::vector<uint8_t>({0xB9, 1, 0x60, 0x09, 0, 0}),
            "timing change did not match the vendor B9-only exchange");
    require(dev.configure_generator(UPDATED_PERIOD_US, pattern).has_value() && mock_ptr->recorded_writes.size() == 6,
            "confirmed timing was sent again");

    auto changed = pattern;
    changed[0] ^= 1;
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response({0xBF});
    mock_ptr->queue_response({0x00});
    require(!dev.configure_generator(UPDATED_PERIOD_US, changed) && mock_ptr->recorded_writes.size() == 9,
            "partial upload did not fail at the first chunk");
    require(!dev.configure_generator(UPDATED_PERIOD_US, pattern),
            "previous configuration appeared confirmed after a partial upload");

    dev.close();
    setup_mock_open(mock_ptr);
    require(dev.open().has_value(), "could not reopen after a failed generator upload");
    mock_ptr->recorded_writes.clear();
    for (uint8_t ack : {0xB7, 0xBF, 0xB8, 0xB8, 0xB9}) {
        mock_ptr->queue_response({ack});
    }
    require(dev.configure_generator(INITIAL_PERIOD_US, pattern).has_value() && mock_ptr->recorded_writes.size() == 5,
            "reopened device did not resend the full configuration");

    mock_ptr->queue_response({0x00});
    const auto timing_failure = dev.configure_generator(UPDATED_PERIOD_US, pattern);
    require(!timing_failure && mock_ptr->recorded_writes.size() == 6 &&
            mock_ptr->recorded_writes.back().front() == 0xB9,
            "invalid timing ACK did not fail the B9-only update");
    require(!dev.configure_generator(INITIAL_PERIOD_US, pattern) && !dev.configure_generator(UPDATED_PERIOD_US, pattern) &&
            mock_ptr->recorded_writes.size() == 6,
            "an unconfirmed timing update was reused or retried on the failed session");

    require(!dev.is_generator_running(), "Generator must not be running yet");
    std::cout << "[PASS] test_usb_generator_protocol_exchange" << std::endl;
}

// 2. Teste de início e parada do gerador USB (0xB7, 0xBB)
void test_usb_generator_start_stop() {
    auto mock = std::make_unique<hantek::protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    setup_mock_open(mock_ptr);

    hantek::backends::UsbDevice dev(std::move(mock));
    require(dev.open().has_value(), "open failed");
    mock_ptr->recorded_writes.clear();

    // Start generator:
    // Slot 0 (0xB7) -> eco [0xB7]
    mock_ptr->queue_response({0xB7});
    // Enable 8 tracks: [0xBB, 8, 1] -> eco [0xBB]
    mock_ptr->queue_response({0xBB});

    auto start_res = dev.start_generator();
    require(start_res.has_value(), "start_generator failed");
    require(dev.is_generator_running(), "generator should be running");

    require(mock_ptr->recorded_writes.size() == 2, "Expected 2 OUT writes for start");
    require(mock_ptr->recorded_writes[0] == std::vector<uint8_t>({0xB7, 0x00}), "Slot select 0 mismatch");
    require(mock_ptr->recorded_writes[1] == std::vector<uint8_t>({0xBB, 0x08, 0x01}), "Output enable mismatch");

    mock_ptr->recorded_writes.clear();

    // Stop generator:
    // Slot 0 (0xB7) -> eco [0xB7]
    mock_ptr->queue_response({0xB7});
    // Disable 8 tracks: [0xBB, 8, 0] -> eco [0xBB]
    mock_ptr->queue_response({0xBB});

    auto stop_res = dev.stop_generator();
    require(stop_res.has_value(), "stop_generator failed");
    require(!dev.is_generator_running(), "generator should not be running");

    require(mock_ptr->recorded_writes.size() == 2, "Expected 2 OUT writes for stop");
    require(mock_ptr->recorded_writes[0] == std::vector<uint8_t>({0xB7, 0x00}), "Slot select 0 mismatch");
    require(mock_ptr->recorded_writes[1] == std::vector<uint8_t>({0xBB, 0x08, 0x00}), "Output disable mismatch");

    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response({0xBB});
    require(dev.start_generator().has_value(), "generator restart failed");
    mock_ptr->queue_response({0xB7});
    const auto failed_stop = dev.stop_generator();
    require(!failed_stop && dev.is_generator_running(),
            "a missing output-disable ACK cleared the last running state");
    const auto poisoned_stop = dev.stop_generator();
    require(!poisoned_stop && poisoned_stop.error() == failed_stop.error() && dev.is_generator_running(),
            "a poisoned session falsely acknowledged stop");

    std::cout << "[PASS] test_usb_generator_start_stop" << std::endl;
}

// 3. Teste de leitura reversa (readback 0xBA)
void test_usb_generator_readback() {
    // Independent wire dimensions for the synthetic BA replies.
    constexpr int REPLY_PACKET_BYTES = 64;
    constexpr int SINGLE_PACKET_PATTERN_POINTS = 40;
    constexpr int PATTERN_COUNT_BYTES = 2;
    constexpr int FIRST_PACKET_PATTERN_POINTS = 62;
    constexpr int MULTI_PACKET_PATTERN_POINTS = 127;
    constexpr int SHORT_CONTINUATION_BYTES = 63;
    constexpr int CACHE_PRIME_PERIOD_US = 50;
    auto mock = std::make_unique<hantek::protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    setup_mock_open(mock_ptr);

    hantek::backends::UsbDevice dev(std::move(mock));
    require(dev.open().has_value(), "open failed");
    mock_ptr->recorded_writes.clear();

    // Readback:
    // 1: Slot 0 (0xB7) -> eco [0xB7]
    mock_ptr->queue_response({0xB7});

    // 2: Query 0xBA -> resposta de 64 bytes:
    // Bytes 0..1: contagem N = 40 (0x28, 0x00)
    // Bytes 2..41: padrão de teste
    // Bytes 42..63: padding
    std::vector<uint8_t> readback_packet(REPLY_PACKET_BYTES, 0);
    readback_packet[0] = SINGLE_PACKET_PATTERN_POINTS;
    readback_packet[1] = 0;
    for (size_t i = 0; i < SINGLE_PACKET_PATTERN_POINTS; ++i) {
        readback_packet[PATTERN_COUNT_BYTES + i] = static_cast<uint8_t>((i * 3) & 0xFF);
    }
    mock_ptr->queue_response(readback_packet);

    auto rb_res = dev.readback_generator_pattern();
    require(rb_res.has_value(), "readback_generator_pattern failed");
    require(rb_res->size() == 40, "Readback size must be 40");
    for (size_t i = 0; i < SINGLE_PACKET_PATTERN_POINTS; ++i) {
        require((*rb_res)[i] == static_cast<uint8_t>((i * 3) & 0xFF), "Readback byte mismatch at index " + std::to_string(i));
    }

    require(mock_ptr->recorded_writes.size() == 2, "Expected 2 OUT writes for readback");
    require(mock_ptr->recorded_writes[0] == std::vector<uint8_t>({0xB7, 0x00}), "Slot select 0 mismatch");
    require(mock_ptr->recorded_writes[1] == std::vector<uint8_t>({0xBA}), "Query 0xBA mismatch");
    const std::vector<uint8_t> cached_pattern(SINGLE_PACKET_PATTERN_POINTS, 0xff);
    for (uint8_t ack : {0xB7, 0xBF, 0xB8, 0xB9}) {
        mock_ptr->queue_response({ack});
    }
    require(dev.configure_generator(CACHE_PRIME_PERIOD_US, cached_pattern).has_value(), "could not prime generator cache");
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response(readback_packet);
    require(dev.readback_generator_pattern().has_value(), "could not read divergent pattern");
    mock_ptr->recorded_writes.clear();
    for (uint8_t ack : {0xB7, 0xBF, 0xB8, 0xB9}) {
        mock_ptr->queue_response({ack});
    }
    require(dev.configure_generator(CACHE_PRIME_PERIOD_US, cached_pattern).has_value() && mock_ptr->recorded_writes.size() == 4,
            "divergent readback did not invalidate generator cache");

    std::vector<uint8_t> first_packet(REPLY_PACKET_BYTES, 0x11);
    first_packet[0] = MULTI_PACKET_PATTERN_POINTS;
    first_packet[1] = 0;
    const std::vector<uint8_t> continuation(REPLY_PACKET_BYTES, 0x22);
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response(first_packet);
    mock_ptr->queue_response(continuation);
    mock_ptr->queue_response({0x33});
    const auto multiple_packets = dev.readback_generator_pattern();
    std::vector<uint8_t> expected(FIRST_PACKET_PATTERN_POINTS, 0x11);
    expected.insert(expected.end(), continuation.begin(), continuation.end());
    expected.push_back(0x33);
    require(multiple_packets && *multiple_packets == expected,
            "readback did not preserve the packet boundaries and final byte");

    mock_ptr->recorded_writes.clear();
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response(first_packet);
    mock_ptr->queue_response({});
    mock_ptr->queue_response(continuation);
    mock_ptr->queue_response({0x33});
    const auto requested_packets = dev.readback_generator_pattern();
    require(requested_packets && *requested_packets == expected,
            "requested continuation changed the readback bytes");
    require(mock_ptr->recorded_writes == std::vector<std::vector<uint8_t>>{
                {0xB7, 0x00}, {0xBA}, {0xBA}, {0xBA}},
            "readback did not request all continuations after an empty passive read");

    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response(first_packet);
    mock_ptr->queue_response(std::vector<uint8_t>(SHORT_CONTINUATION_BYTES, 0x22));
    require(!dev.readback_generator_pattern(), "short continuation was interpreted as a valid pattern");

    dev.close();
    setup_mock_open(mock_ptr);
    require(dev.open().has_value(), "could not reopen after truncated continuation");
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response({40, 0, 0xaa});
    require(!dev.readback_generator_pattern(), "truncated readback was interpreted as a valid pattern");

    std::cout << "[PASS] test_usb_generator_readback" << std::endl;
}

// 4. Teste de tratamento de erros e invalidação de estado
void test_usb_generator_error_handling() {
    auto mock = std::make_unique<hantek::protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    setup_mock_open(mock_ptr);

    hantek::backends::UsbDevice dev(std::move(mock));
    require(dev.open().has_value(), "open failed");

    // Parâmetros inválidos
    std::vector<uint8_t> empty_pat;
    auto err1 = dev.configure_generator(50, empty_pat);
    require(!err1.has_value() && err1.error() == hantek::core::DeviceError::InvalidParameter, "Empty pattern must fail");

    std::vector<uint8_t> valid_pat(40, 0xAA);
    auto err2 = dev.configure_generator(0, valid_pat);
    require(!err2.has_value() && err2.error() == hantek::core::DeviceError::InvalidParameter, "Period 0 must fail");

    std::vector<uint8_t> oversize_pat(1441, 0xAA);
    auto err3 = dev.configure_generator(50, oversize_pat);
    require(!err3.has_value() && err3.error() == hantek::core::DeviceError::InvalidParameter, "Oversize pattern must fail");

    // Falha de comunicação (timeout / sem resposta ao slot 0)
    // mock_ptr->response_queue está vazia!
    auto err4 = dev.configure_generator(50, valid_pat);
    require(!err4.has_value(), "Missing response must fail");

    // Fechamento invalida estado de execução
    dev.close();
    require(!dev.is_generator_running(), "Closed device must not report running");

    auto err5 = dev.start_generator();
    require(!err5.has_value() && err5.error() == hantek::core::DeviceError::InvalidState, "Closed device start must fail");

    const auto closed_stop = dev.stop_generator();
    require(!closed_stop && closed_stop.error() == hantek::core::DeviceError::InvalidState,
            "a closed device falsely acknowledged stop");

    std::cout << "[PASS] test_usb_generator_error_handling" << std::endl;
}

// 5. Teste do backend simulado (SimulatedDevice)
void test_simulated_device_generator() {
    hantek::backends::SimulatedDevice sim;

    // Antes de abrir, deve rejeitar
    std::vector<uint8_t> pat(40, 0x55);
    require(!sim.configure_generator(50, pat).has_value(), "Configuring disconnected sim must fail");
    require(!sim.start_generator().has_value(), "Starting disconnected sim must fail");

    require(sim.open().has_value(), "SimulatedDevice open failed");
    require(sim.is_connected(), "SimulatedDevice must be connected");

    require(sim.configure_generator(50, pat).has_value(), "Configuring sim device failed");
    require(!sim.is_generator_running(), "Sim device generator should not be running yet");

    require(sim.start_generator().has_value(), "Starting sim device generator failed");
    require(sim.is_generator_running(), "Sim device generator should be running");

    auto rb = sim.readback_generator_pattern();
    require(rb.has_value() && rb->size() == 40 && (*rb)[0] == 0x55, "Sim device readback mismatch");

    require(sim.stop_generator().has_value(), "Stopping sim device generator failed");
    require(!sim.is_generator_running(), "Sim device generator should be stopped");

    sim.close();
    require(!sim.is_generator_running(), "Closed sim must reset generator running");

    std::cout << "[PASS] test_simulated_device_generator" << std::endl;
}

// 6. Teste de integração do OscilloscopeController no modo de simulação
void test_controller_generator_simulation() {
    hantek::presentation::OscilloscopeController ctrl;
    hantek::presentation::GeneratorController editor(ctrl);

    // Configura padrão
    require(editor.setPointCount(50), "setGeneratorPointCount failed");
    require(editor.setStepUs(25.0), "setGeneratorStepUs failed");
    require(editor.point_count() == 50, "point count mismatch");

    // Upload para backend
    require(ctrl.generator_output().upload(), "uploadGeneratorPattern failed");
    require(ctrl.generator_output().configured(), "generatorConfigured must be true");
    require(editor.setStepUs(75.0) && ctrl.generator_output().backend_step_us() == 25.0 &&
            ctrl.generator_output().backend_points() == 50, "local edit changed the configured backend summary");
    require(ctrl.generator_output().state_origin() == "inferred_confirmed", "generatorStateOrigin must be inferred_confirmed");

    // Início
    require(ctrl.generator_output().start(), "startGenerator failed");
    require(ctrl.generator_output().running(), "generatorRunning must be true");

    // Parada
    require(ctrl.generator_output().stop(), "stopGenerator failed");
    require(!ctrl.generator_output().running(), "generatorRunning must be false");

    // Readback
    require(ctrl.generator_output().readback(), "readbackGeneratorPattern failed");
    require(ctrl.generator_output().state_origin() == "device_reported", "generatorStateOrigin must be device_reported");

    std::cout << "[PASS] test_controller_generator_simulation" << std::endl;
}

// 7. Teste de operações IPC do daemon local de aquisição
void test_local_service_ipc_generator(const QString& daemon_path) {
    if (daemon_path.isEmpty() || !QFile::exists(daemon_path)) {
        std::cout << "[SKIP] test_local_service_ipc_generator (daemon binary not available)" << std::endl;
        return;
    }

    QTemporaryDir dir;
    require(dir.isValid(), "could not create generator test directory");
#ifndef Q_OS_WIN
    QTemporaryDir runtime("/tmp/ls-gen-runtime-XXXXXX");
    require(runtime.isValid() && qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path())),
            "could not create a private socket directory");
#endif
    const auto name = "ls-gen-test-" + QUuid::createUuid().toString(QUuid::WithoutBraces);

    QProcess daemon;
    daemon.setProcessChannelMode(QProcess::MergedChannels);
    const auto output = dir.filePath("sessions");
    QDir().mkpath(output);

    daemon.start(daemon_path, {"--serve", name, output});
    hantek::presentation::AcquisitionClient client;
    namespace api = hantek::service::api;
    using hantek::rpc::Empty;

    try {
        require(daemon.waitForStarted(5000), "daemon startup failed");
        require(poll_condition([&] {
                    if (!client.is_connected()) {
                        client.connect_to(hantek::service::socket_name(name));
                    }
                    return client.is_connected() || client.wait_connected(100);
                }),
                "daemon unavailable");

        const auto status = [&] {
            auto reply = client.call_sync<api::GetStatus>({});
            require(reply.has_value(), "status failed");
            return *reply;
        };
        const auto configure = [&](std::uint32_t period, std::vector<std::uint8_t> pattern) {
            return client.call_sync<api::ConfigureGenerator>(api::GeneratorConfig{period, std::move(pattern)});
        };

        // 1. Status inicial
        const auto st0 = status();
        require(!st0.generator.running, "Generator initially not running");
        require(!st0.generator.configured, "Generator initially not configured");
        require(st0.generator.origin == api::GeneratorOrigin::Unknown, "Origin initially unknown");
        // Fractional or out-of-range periods cannot be encoded; zero and empty remain invalid.
        require(!configure(0, {255}) && !configure(40, {}), "invalid generator configuration was accepted");

        hantek::presentation::OscilloscopeController viewer;
        viewer.set_service_endpoint(name);
        viewer.set_mode(2);
        require(poll_condition([&] { return viewer.service_ready(); }), "controller is offline");
        require(viewer.generator_output().readback() && viewer.generator_output().request_pending(),
                "unconfigured readback was not dispatched");
        require(poll_condition([&] {
            return !viewer.generator_output().request_pending() && !viewer.generator_output().last_error().isEmpty();
        }) && viewer.generator_output().state_origin() == "unknown",
                "controller did not publish the readback rejection");

        const auto long_interval = configure(3'000'000'000U, {255});
        require(long_interval &&
                    long_interval->generator.period_us == 3'000'000'000U,
                "daemon did not preserve an unsigned generator interval");

        // 2. Configura gerador via IPC
        std::vector<std::uint8_t> pattern;
        for (int i = 0; i < 40; ++i) {
            pattern.push_back((i % 2 == 0) ? 0xFF : 0x00);
        }
        const auto cfg_reply = configure(40, pattern);
        require(cfg_reply.has_value(), "generator configure failed");
        require(cfg_reply->generator.configured, "generator must be configured");
        require(cfg_reply->generator.points == 40, "generator points mismatch");
        require(cfg_reply->generator.period_us == 40, "generator period mismatch");
        require(cfg_reply->generator.origin == api::GeneratorOrigin::InferredConfirmed, "State origin mismatch");

        // 3. Inicia gerador via IPC
        const auto start_reply = client.call_sync<api::StartGenerator>({});
        require(start_reply && start_reply->generator.running, "generator start failed");
        require(start_reply->generator.origin == api::GeneratorOrigin::InferredConfirmed, "State origin mismatch");

        api::StartRequest preview_only;
        preview_only.record = false;
        require(!client.call_sync<api::Start>(preview_only),
                "acquisition discarded a device with an active generator");

        // 4. Consulta status e verifica persistência do estado
        const auto st1 = status();
        require(st1.generator.running && st1.generator.configured, "status must report the configured generator");

        require(poll_condition([&] { return viewer.service_ready() && viewer.generator_output().running(); }),
                "controller did not observe the active generator");
        require(viewer.generator_output().backend_points() == 40 && viewer.generator_output().backend_step_us() == 40.0,
                "controller did not expose the daemon's configured timing");
        const auto savedSession = dir.filePath("generator-session.json");
        require(viewer.saveSession(savedSession), "could not save generator session");
        require(!viewer.restoreSession(savedSession).value("success").toBool(),
                "controller restored a session over active generator output");
        viewer.resetToDefaults();
        require(viewer.current_session_file() == savedSession && viewer.generator_output().running() &&
                !viewer.session_warnings().isEmpty(),
                "reset changed the session or hid the active generator");
        require(status().generator.running, "blocked restoration changed the daemon output");

        // 5. Readback via IPC
        const auto rb_reply = client.call_sync<api::ReadGenerator>({});
        require(rb_reply && rb_reply->supported, "generator readback failed");
        require(rb_reply->pattern.size() == 40, "readback size mismatch");
        require(rb_reply->status.generator.origin == api::GeneratorOrigin::DeviceReported, "Origin must be device_reported");
        require(rb_reply->pattern[0] == 0xFF && rb_reply->pattern[1] == 0x00, "Readback byte contents mismatch");

        // A preview observer reads the model synchronously on notification.
        bool observer_received_pattern = false;
        QObject::connect(&viewer, &hantek::presentation::OscilloscopeController::generatorPatternChanged,
                         &viewer, [&] {
            const auto snapshot = viewer.generator_pattern_snapshot();
            observer_received_pattern = snapshot.point_count() == 40 &&
                snapshot.get_point_mask(0) == 0xFF && snapshot.get_point_mask(1) == 0x00;
        });
        require(viewer.generator_output().readback() && viewer.generator_output().request_pending(),
                "controller readback was not marked pending");
        require(!viewer.generator_output().stop() && viewer.generator_output().running(),
                "a second operation was accepted during readback");
        require(poll_condition([&] {
            return observer_received_pattern && !viewer.generator_output().request_pending();
        }),
                "readback did not update the preview observer");

        // 6. Para gerador via IPC
        const auto stop_reply = client.call_sync<api::StopGenerator>({});
        require(stop_reply && !stop_reply->generator.running, "generator stop failed");
        require(poll_condition([&] { return !viewer.generator_output().running(); }) &&
                viewer.restoreSession(savedSession).value("success").toBool(),
                "controller could not restore after generator stop");

        require(!viewer.generator_output().request_pending(),
                "session restore queued a generator operation");
        const auto after_restore = client.call_sync<api::ReadGenerator>({});
        require(after_restore && after_restore->pattern == pattern,
                "session restore replaced the remote generator pattern");

        viewer.resetToDefaults();
        require(viewer.generator_output().configured() && !viewer.generator_output().request_pending(),
                "local reset changed the known remote generator state");

        // 7. Reconnect invalida inferências para "unknown"
        const auto rec_reply = client.call_sync<api::Reconnect>({});
        require(rec_reply.has_value(), "reconnect failed");
        require(rec_reply->generator.origin == api::GeneratorOrigin::Unknown,
                "Reconnect must invalidate state origin to unknown");
        require(!rec_reply->generator.configured && rec_reply->generator.points == 0 &&
                rec_reply->generator.period_us == 0,
                "reconnect retained configuration from the old device handle");
        require(!client.call_sync<api::StartGenerator>({}),
                "reconnect allowed activation without fresh configuration");
        require(configure(40, pattern).has_value(), "fresh generator configuration failed");
        require(client.call_sync<api::Start>(preview_only).has_value(),
                "could not start the simulated acquisition");
        require(!client.call_sync<api::ReadGenerator>({}),
                "readback acquired a second device during acquisition");
        require(!configure(40, pattern), "upload acquired a second device during acquisition");
        require(client.call_sync<api::Stop>({}).has_value(), "could not stop the simulated acquisition");

        client.abort();
        daemon.kill();
        require(daemon.waitForFinished(3000), "test daemon did not exit");
        require(poll_condition([&] { return !viewer.service_ready(); }),
                "viewer did not observe daemon disconnect");
        require(!viewer.generator_output().start() && !viewer.generator_output().request_pending() &&
                    !viewer.generator_output().last_error().isEmpty(),
                "disconnected controller accepted an operation");
        std::cout << "[PASS] test_local_service_ipc_generator" << std::endl;
    } catch (...) {
        daemon.kill();
        daemon.waitForFinished(1000);
        throw;
    }
}

} // namespace

} // namespace

TEST(GeneratorBackendTest, UsbGeneratorProtocolExchange) {
    test_usb_generator_protocol_exchange();
}

TEST(GeneratorBackendTest, UsbGeneratorStartStop) {
    test_usb_generator_start_stop();
}

TEST(GeneratorBackendTest, UsbGeneratorReadback) {
    test_usb_generator_readback();
}

TEST(GeneratorBackendTest, UsbGeneratorErrorHandling) {
    test_usb_generator_error_handling();
}

TEST(GeneratorBackendTest, SimulatedDeviceGenerator) {
    test_simulated_device_generator();
}

TEST(GeneratorBackendTest, ControllerGeneratorSimulation) {
    test_controller_generator_simulation();
}

TEST(GeneratorBackendTest, LocalServiceIpcGenerator) {
    test_local_service_ipc_generator(QString::fromUtf8(LIBRESCOPE_TEST_ACQD_PATH));
}
