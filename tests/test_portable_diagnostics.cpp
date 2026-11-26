#include <iostream>
#include <vector>
#include <string>
#include <cassert>
#include <filesystem>
#include <cstdlib>
#include <fstream>

#include "hantek/core/types.hpp"
#include "hantek/backends/usb_transport.hpp"

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            std::cerr << "Assertion failed at " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::exit(1); \
        } \
    } while (0)

namespace {

void test_portable_path_resolution() {
    // 1. Testa que caminhos de recursos não contenham prefixos hardcoded de usuário
    const std::filesystem::path current = std::filesystem::current_path();
    TEST_ASSERT(!current.empty());

    // Verifica que caminhos relativos de fixtures e documentação existem a partir da raiz
    TEST_ASSERT(std::filesystem::exists("CMakeLists.txt"));
    TEST_ASSERT(std::filesystem::exists("udev/99-hantek1008c.rules"));
    TEST_ASSERT(std::filesystem::exists("installer/windows/hantek1008c_winusb.inf"));
}

void test_usb_identity_constants() {
    // 2. Confirmação da identidade do dispositivo (G38)
    TEST_ASSERT(hantek::backends::UsbTransport::VENDOR_ID == 0x0783);
    TEST_ASSERT(hantek::backends::UsbTransport::PRODUCT_ID == 0x5725);
    TEST_ASSERT(hantek::backends::UsbTransport::EP_BULK_IN == 0x81);
    TEST_ASSERT(hantek::backends::UsbTransport::EP_BULK_OUT == 0x02);
    TEST_ASSERT(hantek::backends::UsbTransport::INTERFACE_NUMBER == 0);
}

void test_udev_rule_content() {
    // 3. Validação do arquivo de regras udev para Linux e Raspberry Pi
    std::ifstream udev_file("udev/99-hantek1008c.rules");
    TEST_ASSERT(udev_file.is_open());

    std::string content((std::istreambuf_iterator<char>(udev_file)),
                         std::istreambuf_iterator<char>());

    // Deve cobrir os dois PIDs conhecidos com tags de permissão adequadas
    TEST_ASSERT(content.find("0783") != std::string::npos);
    TEST_ASSERT(content.find("5725") != std::string::npos);
    TEST_ASSERT(content.find("1008") != std::string::npos);
    TEST_ASSERT(content.find("MODE=\"0660\", GROUP=\"plugdev\"") != std::string::npos);
    TEST_ASSERT(content.find("0666") == std::string::npos);
}

void test_winusb_inf_content() {
    // 4. Validação do arquivo INF WinUSB para Windows
    std::ifstream inf_file("installer/windows/hantek1008c_winusb.inf");
    TEST_ASSERT(inf_file.is_open());

    std::string content((std::istreambuf_iterator<char>(inf_file)),
                         std::istreambuf_iterator<char>());

    TEST_ASSERT(content.find("VID_0783&PID_5725") != std::string::npos);
    TEST_ASSERT(content.find("VID_0783&PID_1008") != std::string::npos);
    TEST_ASSERT(content.find("WinUSB") != std::string::npos);
    TEST_ASSERT(content.find("ClassGUID") != std::string::npos);
}

} // namespace

int main() {
    std::cout << "[RUN ] Portable Path Resolution ... " << std::flush;
    test_portable_path_resolution();
    std::cout << "OK\n";

    std::cout << "[RUN ] USB Identity Constants (VID: 0x0783, PID: 0x5725) ... " << std::flush;
    test_usb_identity_constants();
    std::cout << "OK\n";

    std::cout << "[RUN ] Linux & Raspberry Pi udev Rule Validation ... " << std::flush;
    test_udev_rule_content();
    std::cout << "OK\n";

    std::cout << "[RUN ] Windows WinUSB INF Driver Configuration Validation ... " << std::flush;
    test_winusb_inf_content();
    std::cout << "OK\n";

    std::cout << "\nAll portable USB & installation diagnostic tests passed!\n";
    return 0;
}
