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
#include "hantek/service/socket_name.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>

namespace {

void require(bool condition, const std::string& msg) {
    if (!condition) {
        std::cerr << "Assertion failed: " << msg << std::endl;
        throw std::runtime_error(msg);
    }
}

template<typename Fn>
bool poll_condition(Fn check, int ms = 6000) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents();
        if (check()) return true;
        QThread::msleep(20);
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
    auto mock = std::make_unique<hantek::protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    setup_mock_open(mock_ptr);

    hantek::backends::UsbDevice dev(std::move(mock));
    auto open_res = dev.open();
    require(open_res.has_value(), "UsbDevice::open() failed");

    // Limpa gravações do handshake
    mock_ptr->recorded_writes.clear();

    // Cria um padrão de 63 pontos (requer 2 blocos B8: bloco 1 com 62 pts, bloco 2 com 1 pt + 61 zeros)
    std::vector<uint8_t> pattern(63);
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

    auto cfg_res = dev.configure_generator(50, pattern);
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
    require(dev.configure_generator(50, pattern).has_value() && mock_ptr->recorded_writes.size() == 5,
            "confirmed identical pattern was sent to USB again");
    mock_ptr->queue_response({0xB9});
    require(dev.configure_generator(100, pattern).has_value() && mock_ptr->recorded_writes.size() == 6 &&
            mock_ptr->recorded_writes.back() == std::vector<uint8_t>({0xB9, 1, 0x60, 0x09, 0, 0}),
            "timing change did not match the vendor B9-only exchange");
    require(dev.configure_generator(100, pattern).has_value() && mock_ptr->recorded_writes.size() == 6,
            "confirmed timing was sent again");

    auto changed = pattern;
    changed[0] ^= 1;
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response({0xBF});
    mock_ptr->queue_response({0x00});
    require(!dev.configure_generator(100, changed) && mock_ptr->recorded_writes.size() == 9,
            "partial upload did not fail at the first chunk");
    require(!dev.configure_generator(100, pattern),
            "previous configuration appeared confirmed after a partial upload");

    dev.close();
    setup_mock_open(mock_ptr);
    require(dev.open().has_value(), "could not reopen after a failed generator upload");
    mock_ptr->recorded_writes.clear();
    for (uint8_t ack : {0xB7, 0xBF, 0xB8, 0xB8, 0xB9})
        mock_ptr->queue_response({ack});
    require(dev.configure_generator(50, pattern).has_value() && mock_ptr->recorded_writes.size() == 5,
            "reopened device did not resend the full configuration");

    mock_ptr->queue_response({0x00});
    const auto timing_failure = dev.configure_generator(100, pattern);
    require(!timing_failure && mock_ptr->recorded_writes.size() == 6 &&
            mock_ptr->recorded_writes.back().front() == 0xB9,
            "invalid timing ACK did not fail the B9-only update");
    require(!dev.configure_generator(50, pattern) && !dev.configure_generator(100, pattern) &&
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
    std::vector<uint8_t> readback_packet(64, 0);
    readback_packet[0] = 40;
    readback_packet[1] = 0;
    for (size_t i = 0; i < 40; ++i) {
        readback_packet[2 + i] = static_cast<uint8_t>((i * 3) & 0xFF);
    }
    mock_ptr->queue_response(readback_packet);

    auto rb_res = dev.readback_generator_pattern();
    require(rb_res.has_value(), "readback_generator_pattern failed");
    require(rb_res->size() == 40, "Readback size must be 40");
    for (size_t i = 0; i < 40; ++i) {
        require((*rb_res)[i] == static_cast<uint8_t>((i * 3) & 0xFF), "Readback byte mismatch at index " + std::to_string(i));
    }

    require(mock_ptr->recorded_writes.size() == 2, "Expected 2 OUT writes for readback");
    require(mock_ptr->recorded_writes[0] == std::vector<uint8_t>({0xB7, 0x00}), "Slot select 0 mismatch");
    require(mock_ptr->recorded_writes[1] == std::vector<uint8_t>({0xBA}), "Query 0xBA mismatch");
    const std::vector<uint8_t> cached_pattern(40, 0xff);
    for (uint8_t ack : {0xB7, 0xBF, 0xB8, 0xB9}) mock_ptr->queue_response({ack});
    require(dev.configure_generator(50, cached_pattern).has_value(), "could not prime generator cache");
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response(readback_packet);
    require(dev.readback_generator_pattern().has_value(), "could not read divergent pattern");
    mock_ptr->recorded_writes.clear();
    for (uint8_t ack : {0xB7, 0xBF, 0xB8, 0xB9}) mock_ptr->queue_response({ack});
    require(dev.configure_generator(50, cached_pattern).has_value() && mock_ptr->recorded_writes.size() == 4,
            "divergent readback did not invalidate generator cache");

    std::vector<uint8_t> first_packet(64, 0x11);
    first_packet[0] = 127;
    first_packet[1] = 0;
    const std::vector<uint8_t> continuation(64, 0x22);
    mock_ptr->queue_response({0xB7});
    mock_ptr->queue_response(first_packet);
    mock_ptr->queue_response(continuation);
    mock_ptr->queue_response({0x33});
    const auto multiple_packets = dev.readback_generator_pattern();
    std::vector<uint8_t> expected(62, 0x11);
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
    mock_ptr->queue_response(std::vector<uint8_t>(63, 0x22));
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

    // Configura padrão
    require(ctrl.setGeneratorPointCount(50), "setGeneratorPointCount failed");
    require(ctrl.setGeneratorStepUs(25.0), "setGeneratorStepUs failed");
    require(ctrl.generator_point_count() == 50, "point count mismatch");

    // Upload para backend
    require(ctrl.uploadGeneratorPattern(), "uploadGeneratorPattern failed");
    require(ctrl.generator_configured(), "generatorConfigured must be true");
    require(ctrl.setGeneratorStepUs(75.0) && ctrl.generator_backend_step_us() == 25.0 &&
            ctrl.generator_backend_points() == 50, "local edit changed the configured backend summary");
    require(ctrl.generator_state_origin() == "inferred_confirmed", "generatorStateOrigin must be inferred_confirmed");

    // Início
    require(ctrl.startGenerator(), "startGenerator failed");
    require(ctrl.generator_running(), "generatorRunning must be true");

    // Parada
    require(ctrl.stopGenerator(), "stopGenerator failed");
    require(!ctrl.generator_running(), "generatorRunning must be false");

    // Readback
    require(ctrl.readbackGeneratorPattern(), "readbackGeneratorPattern failed");
    require(ctrl.generator_state_origin() == "device_reported", "generatorStateOrigin must be device_reported");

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
    qputenv("LIBRESCOPE_ENDPOINT", name.toLatin1());

    QProcess daemon;
    daemon.setProcessChannelMode(QProcess::MergedChannels);
    const auto output = dir.filePath("sessions");
    QDir().mkpath(output);

    daemon.start(daemon_path, {"--serve", name, output});
    QLocalSocket client;

    try {
        require(daemon.waitForStarted(5000), "daemon startup failed");
        require(poll_condition([&] {
            if (client.state() == QLocalSocket::UnconnectedState)
                client.connectToServer(hantek::service::socket_name(name));
            return client.state() == QLocalSocket::ConnectedState || client.waitForConnected(100);
        }), "daemon unavailable");

        auto request = [&](QJsonObject obj) -> QJsonObject {
            obj["v"] = 1;
            client.write(QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n');
            client.flush();
            require(poll_condition([&] { return client.canReadLine(); }), "missing service response");
            return QJsonDocument::fromJson(client.readLine()).object();
        };

        // 1. Status inicial
        auto st0 = request({{"op", "status"}});
        require(st0.value("ok").toBool(), "Initial status failed");
        require(!st0.value("generator_running").toBool(), "Generator initially not running");
        require(!st0.value("generator_configured").toBool(), "Generator initially not configured");
        require(st0.value("generator_state_origin").toString() == "unknown", "Origin initially unknown");
        for (double period : {0.5, 40.5, 4294967296.0, 1e100}) {
            require(!request({{"op", "generator_configure"}, {"period_us", period},
                              {"pattern", QJsonArray{255}}}).value("ok").toBool(),
                    "invalid generator period was accepted");
        }
        require(!request({{"op", "generator_configure"}, {"period_us", 40},
                          {"pattern", QJsonArray{1.5}}}).value("ok").toBool(),
                "fractional generator position was accepted");

        hantek::presentation::OscilloscopeController viewer;
        viewer.set_mode(2);
        require(poll_condition([&] { return viewer.service_ready(); }), "controller is offline");
        require(viewer.readbackGeneratorPattern() && viewer.generator_request_pending(),
                "unconfigured readback was not dispatched");
        require(poll_condition([&] {
            return !viewer.generator_request_pending() && !viewer.generator_last_error().isEmpty();
        }) && viewer.generator_state_origin() == "unknown",
                "controller did not publish the readback rejection");

        const auto long_interval = request({{"op", "generator_configure"}, {"period_us", 3'000'000'000.0},
                                            {"pattern", QJsonArray{255}}});
        require(long_interval.value("ok").toBool() &&
                    long_interval.value("generator_period_us").toDouble() == 3'000'000'000.0,
                "daemon did not preserve an unsigned generator interval");

        // 2. Configura gerador via IPC
        QJsonArray pat_arr;
        for (int i = 0; i < 40; ++i) pat_arr.append((i % 2 == 0) ? 0xFF : 0x00);
        auto cfg_reply = request({{"op", "generator_configure"}, {"period_us", 40}, {"pattern", pat_arr}});
        require(cfg_reply.value("ok").toBool(), "generator_configure failed");
        require(cfg_reply.value("generator_configured").toBool(), "generator_configured must be true");
        require(cfg_reply.value("generator_points").toInt() == 40, "generator_points mismatch");
        require(cfg_reply.value("generator_period_us").toInt() == 40, "generator_period_us mismatch");
        require(cfg_reply.value("generator_state_origin").toString() == "inferred_confirmed", "State origin mismatch");

        // 3. Inicia gerador via IPC
        auto start_reply = request({{"op", "generator_start"}});
        require(start_reply.value("ok").toBool(), "generator_start failed");
        require(start_reply.value("generator_running").toBool(), "generator_running must be true");
        require(start_reply.value("generator_state_origin").toString() == "inferred_confirmed", "State origin mismatch");

        require(!request({{"op", "start"}, {"record", false}}).value("ok").toBool(),
                "acquisition discarded a device with an active generator");

        // 4. Consulta status e verifica persistência do estado
        auto st1 = request({{"op", "status"}});
        require(st1.value("generator_running").toBool(), "status must report generator running");
        require(st1.value("generator_configured").toBool(), "status must report generator configured");

        require(poll_condition([&] { return viewer.service_ready() && viewer.generator_running(); }),
                "controller did not observe the active generator");
        require(viewer.generator_backend_points() == 40 && viewer.generator_backend_step_us() == 40.0,
                "controller did not expose the daemon's configured timing");
        const auto savedSession = dir.filePath("generator-session.json");
        require(viewer.saveSession(savedSession), "could not save generator session");
        require(!viewer.restoreSession(savedSession).value("success").toBool(),
                "controller restored a session over active generator output");
        viewer.resetToDefaults();
        require(viewer.current_session_file() == savedSession && viewer.generator_running() &&
                !viewer.session_warnings().isEmpty(),
                "reset changed the session or hid the active generator");
        require(request({{"op", "status"}}).value("generator_running").toBool(),
                "blocked restoration changed the daemon output");

        // 5. Readback via IPC
        auto rb_reply = request({{"op", "generator_readback"}});
        require(rb_reply.value("ok").toBool(), "generator_readback failed");
        require(rb_reply.value("readback_points").toInt() == 40, "readback_points mismatch");
        require(rb_reply.value("generator_state_origin").toString() == "device_reported", "Origin must be device_reported");
        auto rb_arr = rb_reply.value("readback_pattern").toArray();
        require(rb_arr.size() == 40, "Readback array size mismatch");
        require(rb_arr[0].toInt() == 0xFF && rb_arr[1].toInt() == 0x00, "Readback byte contents mismatch");

        // A preview observer reads the model synchronously on notification.
        bool observer_received_pattern = false;
        QObject::connect(&viewer, &hantek::presentation::OscilloscopeController::generatorPatternChanged,
                         &viewer, [&] {
            const auto snapshot = viewer.generator_pattern_snapshot();
            observer_received_pattern = snapshot.point_count() == 40 &&
                snapshot.get_point_mask(0) == 0xFF && snapshot.get_point_mask(1) == 0x00;
        });
        require(viewer.readbackGeneratorPattern() && viewer.generator_request_pending(),
                "controller readback was not marked pending");
        require(!viewer.stopGenerator() && viewer.generator_running(),
                "a second operation was accepted during readback");
        require(poll_condition([&] {
            return observer_received_pattern && !viewer.generator_request_pending();
        }),
                "readback did not update the preview observer");

        // 6. Para gerador via IPC
        auto stop_reply = request({{"op", "generator_stop"}});
        require(stop_reply.value("ok").toBool(), "generator_stop failed");
        require(!stop_reply.value("generator_running").toBool(), "generator_running must be false");
        require(poll_condition([&] { return !viewer.generator_running(); }) &&
                viewer.restoreSession(savedSession).value("success").toBool(),
                "controller could not restore after generator stop");

        require(!viewer.generator_request_pending(),
                "session restore queued a generator operation");
        require(request({{"op", "generator_readback"}}).value("readback_pattern").toArray() == pat_arr,
                "session restore replaced the remote generator pattern");

        viewer.resetToDefaults();
        require(viewer.generator_configured() && !viewer.generator_request_pending(),
                "local reset changed the known remote generator state");

        // 7. Reconnect invalida inferências para "unknown"
        auto rec_reply = request({{"op", "reconnect"}});
        require(rec_reply.value("ok").toBool(), "reconnect failed");
        require(rec_reply.value("generator_state_origin").toString() == "unknown", "Reconnect must invalidate state origin to unknown");
        require(!rec_reply.value("generator_configured").toBool() &&
                rec_reply.value("generator_points").toInt() == 0 &&
                rec_reply.value("generator_period_us").toInt() == 0,
                "reconnect retained configuration from the old device handle");
        require(!request({{"op", "generator_start"}}).value("ok").toBool(),
                "reconnect allowed activation without fresh configuration");
        const auto restarted = request({{"op", "generator_configure"}, {"period_us", 40}, {"pattern", pat_arr}});
        require(restarted.value("ok").toBool(), "fresh generator configuration failed");
        require(request({{"op", "start"}, {"record", false}}).value("ok").toBool(),
                "could not start the simulated acquisition");
        require(!request({{"op", "generator_readback"}}).value("ok").toBool(),
                "readback acquired a second device during acquisition");
        require(!request({{"op", "generator_configure"}, {"period_us", 40}, {"pattern", pat_arr}})
                    .value("ok").toBool(), "upload acquired a second device during acquisition");
        require(request({{"op", "stop"}}).value("ok").toBool(), "could not stop the simulated acquisition");


        client.disconnectFromServer();
        daemon.kill();
        require(daemon.waitForFinished(3000), "test daemon did not exit");
        require(poll_condition([&] { return !viewer.service_ready(); }),
                "viewer did not observe daemon disconnect");
        require(!viewer.startGenerator() && !viewer.generator_request_pending() &&
                    !viewer.generator_last_error().isEmpty(),
                "disconnected controller accepted an operation");
        std::cout << "[PASS] test_local_service_ipc_generator" << std::endl;
    } catch (...) {
        daemon.kill();
        daemon.waitForFinished(1000);
        throw;
    }
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    std::cout << "=== Test Generator Backend & Service (G30) ===" << std::endl;

    try {
        test_usb_generator_protocol_exchange();
        test_usb_generator_start_stop();
        test_usb_generator_readback();
        test_usb_generator_error_handling();
        test_simulated_device_generator();
        test_controller_generator_simulation();

        QString daemon_path;
        if (argc >= 2) daemon_path = QString::fromLocal8Bit(argv[1]);
        test_local_service_ipc_generator(daemon_path);

        std::cout << "=== All Generator Backend Tests Passed! ===" << std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Test failed with exception: " << e.what() << std::endl;
        return 1;
    }
}
