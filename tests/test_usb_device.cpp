#include <iostream>
#include <vector>
#include <memory>
#include <cassert>
#include <chrono>
#include <thread>
#include "hantek/backends/usb_device.hpp"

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

} // namespace

void test_usb_device_mock_lifecycle() {
    auto mock = std::make_unique<protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    // 1. Resposta ao 0xB0 (Handshake)
    mock_ptr->queue_response({0xB0});
    // 2. Resposta ao 0xF3 (Watchdog ping)
    mock_ptr->queue_response({0xF3});
    // 3. Respostas aos comandos de sync (0xA0, 0xAA, 0xA2, 0xA3)
    mock_ptr->queue_response({0xA0});
    mock_ptr->queue_response({0xAA});
    mock_ptr->queue_response({0xA3});
    mock_ptr->queue_response({0xA2});

    mock_ptr->queue_response({0xF4});
    backends::UsbDevice dev(std::move(mock));
    TEST_ASSERT(!dev.is_connected());

    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());
    TEST_ASSERT(dev.is_connected());

    auto info_res = dev.get_device_info();
    TEST_ASSERT(info_res.has_value());
    TEST_ASSERT(info_res->vid == 0x0783);
    TEST_ASSERT(info_res->pid == 0x5725);
    TEST_ASSERT(info_res->product == "1008C USB Automotive Oscilloscope");

    dev.close();
    // Verifica que os comandos de handshake e configuração foram gravados
    TEST_ASSERT(mock_ptr->recorded_writes.size() >= 6);
    TEST_ASSERT(mock_ptr->recorded_writes[0][0] == 0xB0);
    TEST_ASSERT(mock_ptr->recorded_writes[1][0] == 0xF3);
    TEST_ASSERT(mock_ptr->recorded_writes[2][0] == 0xA0);
    TEST_ASSERT(mock_ptr->recorded_writes[3][0] == 0xAA);
    TEST_ASSERT(mock_ptr->recorded_writes[4][0] == 0xA3);
    TEST_ASSERT(mock_ptr->recorded_writes[5][0] == 0xA2);

    TEST_ASSERT(!dev.is_connected());
}

void test_usb_device_mock_diagnostics() {
    auto mock = std::make_unique<protocol::MockTransport>();
    auto* mock_ptr = mock.get();

    // Handshake e sync
    mock_ptr->queue_response({0xB0});
    mock_ptr->queue_response({0xF3});
    mock_ptr->queue_response({0xA0});
    mock_ptr->queue_response({0xAA});
    mock_ptr->queue_response({0xA3});
    mock_ptr->queue_response({0xA2});

    // 1. Temperatura interna (0xE4 -> 0xE4, 0xE6 -> 10 bytes)
    mock_ptr->queue_response({0xE4});
    // 5 palavras de ADC: 1740 counts cada (0x06CC)
    std::vector<uint8_t> temp_bytes;
    for (int i = 0; i < 5; ++i) {
        temp_bytes.push_back(0xCC);
        temp_bytes.push_back(0x06);
    }
    mock_ptr->queue_response(temp_bytes);
    mock_ptr->queue_response({0x01, 0x09});
    mock_ptr->queue_response({0xE4, 0x06});
    mock_ptr->queue_response({0xF4});
    backends::UsbDevice dev(std::move(mock));
    auto open_res = dev.open();
    TEST_ASSERT(open_res.has_value());

    auto temp_res = dev.read_temperature();
    TEST_ASSERT(temp_res.has_value());
    TEST_ASSERT(*temp_res >= 15.0 && *temp_res <= 30.0);

    // 2. Versão do ARM (0xE9 -> 0x01, 0x09)
    auto arm_res = dev.read_arm_version();
    TEST_ASSERT(arm_res.has_value());
    TEST_ASSERT(arm_res->major == 0x01);
    TEST_ASSERT(arm_res->minor == 0x09);

    // 3. Temperatura de calibração de fábrica (0xE5 -> 0xE4, 0x06)
    auto cal_t_res = dev.read_cal_temperature();
    TEST_ASSERT(cal_t_res.has_value());
    TEST_ASSERT(*cal_t_res == 0x06E4);

    dev.close();
}

void test_arm_version_rejects_malformed_reply() {
    for (const auto& reply : {std::vector<uint8_t>{1}, std::vector<uint8_t>{1, 9, 0}}) {
        auto mock = std::make_unique<protocol::MockTransport>();
        auto* transport = mock.get();
        const auto queue_startup = [&] {
            for (const uint8_t ack : {0xB0, 0xF3, 0xA0, 0xAA, 0xA3, 0xA2})
                transport->queue_response({ack});
        };
        queue_startup();
        transport->queue_response(reply);

        backends::UsbDevice device(std::move(mock));
        TEST_ASSERT(device.open());
        const auto version = device.read_arm_version();
        TEST_ASSERT(!version && version.error() == core::DeviceError::CommunicationFailed);
        TEST_ASSERT(transport->recorded_writes.back() == std::vector<uint8_t>{0xE9});
        const auto writes = transport->recorded_writes.size();
        TEST_ASSERT(!device.is_connected());
        const auto next = device.read_cal_temperature();
        TEST_ASSERT(!next && next.error() == core::DeviceError::InvalidState);
        TEST_ASSERT(transport->recorded_writes.size() == writes);

        device.close();
        queue_startup();
        transport->queue_response({1, 9});
        transport->queue_response({0xF4});
        TEST_ASSERT(device.open());
        const auto recovered = device.read_arm_version();
        TEST_ASSERT(recovered && recovered->major == 1 && recovered->minor == 9);
        TEST_ASSERT(device.is_connected());
        device.close();
        TEST_ASSERT(transport->response_queue.empty());
    }
}

int main() {
    std::cout << "=== Hantek 1008C - UsbDevice Mock Backend Tests ===\n";
    run_test("ARM version rejects malformed replies", test_arm_version_rejects_malformed_reply);

    run_test("UsbDevice Mock Lifecycle and Protocol Handshake", test_usb_device_mock_lifecycle);
    run_test("UsbDevice Mock Diagnostics (Temperature and ARM Version)", test_usb_device_mock_diagnostics);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All UsbDevice mock tests passed successfully!\n";
    return 0;
}
