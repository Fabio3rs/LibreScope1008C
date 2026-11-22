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
    mock_ptr->queue_response({0xA2});
    mock_ptr->queue_response({0xA3});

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

    // Verifica que os comandos de handshake e configuração foram gravados
    TEST_ASSERT(mock_ptr->recorded_writes.size() >= 6);
    TEST_ASSERT(mock_ptr->recorded_writes[0][0] == 0xB0);
    TEST_ASSERT(mock_ptr->recorded_writes[1][0] == 0xF3);
    TEST_ASSERT(mock_ptr->recorded_writes[2][0] == 0xA0);
    TEST_ASSERT(mock_ptr->recorded_writes[3][0] == 0xAA);
    TEST_ASSERT(mock_ptr->recorded_writes[4][0] == 0xA2);
    TEST_ASSERT(mock_ptr->recorded_writes[5][0] == 0xA3);

    dev.close();
    TEST_ASSERT(!dev.is_connected());
}

int main() {
    std::cout << "=== Hantek 1008C - UsbDevice Mock Backend Tests ===\n";

    run_test("UsbDevice Mock Lifecycle and Protocol Handshake", test_usb_device_mock_lifecycle);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All UsbDevice mock tests passed successfully!\n";
    return 0;
}
