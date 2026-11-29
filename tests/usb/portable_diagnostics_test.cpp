#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "hantek/backends/usb_transport.hpp"
#include "support/test_paths.hpp"

TEST(PortableDiagnosticsTest, PortablePathResolution) {
    const auto root = test::source_dir();
    EXPECT_TRUE(std::filesystem::exists(root / "CMakeLists.txt"));
    EXPECT_TRUE(std::filesystem::exists(root / "udev/99-hantek1008c.rules"));
    EXPECT_TRUE(std::filesystem::exists(root / "installer/windows/hantek1008c_winusb.inf"));
}

TEST(PortableDiagnosticsTest, UsbIdentityConstants) {
    EXPECT_EQ(hantek::backends::UsbTransport::VENDOR_ID, 0x0783);
    EXPECT_EQ(hantek::backends::UsbTransport::PRODUCT_ID, 0x5725);
    EXPECT_EQ(hantek::backends::UsbTransport::EP_BULK_IN, 0x81);
    EXPECT_EQ(hantek::backends::UsbTransport::EP_BULK_OUT, 0x02);
    EXPECT_EQ(hantek::backends::UsbTransport::INTERFACE_NUMBER, 0);
}

TEST(PortableDiagnosticsTest, UdevRuleContent) {
    std::ifstream udev_file(test::source_dir() / "udev/99-hantek1008c.rules");
    ASSERT_TRUE(udev_file.is_open());

    std::string content((std::istreambuf_iterator<char>(udev_file)),
                         std::istreambuf_iterator<char>());

    EXPECT_NE(content.find("0783"), std::string::npos);
    EXPECT_NE(content.find("5725"), std::string::npos);
    EXPECT_NE(content.find("1008"), std::string::npos);
    EXPECT_NE(content.find("MODE=\"0660\", GROUP=\"plugdev\""), std::string::npos);
    EXPECT_EQ(content.find("0666"), std::string::npos);
}

TEST(PortableDiagnosticsTest, WinUsbInfContent) {
    std::ifstream inf_file(test::source_dir() / "installer/windows/hantek1008c_winusb.inf");
    ASSERT_TRUE(inf_file.is_open());

    std::string content((std::istreambuf_iterator<char>(inf_file)),
                         std::istreambuf_iterator<char>());

    EXPECT_NE(content.find("VID_0783&PID_5725"), std::string::npos);
    EXPECT_NE(content.find("VID_0783&PID_1008"), std::string::npos);
    EXPECT_NE(content.find("WinUSB"), std::string::npos);
    EXPECT_NE(content.find("ClassGUID"), std::string::npos);
}
