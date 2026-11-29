#include <gtest/gtest.h>

#if defined(__linux__) && defined(LIBRESCOPE_TEST_DOCTOR_MOCK_PATH)

#include "support/process_runner.hpp"
#include "vendor/json11/json11.hpp"

#include <optional>
#include <string>
#include <vector>

namespace {

struct DoctorScenario {
    const char* scenario;
    const char* mode;
    const char* layer;
    const char* status;
    std::optional<int> code;
    const char* detail_substr;
};

TEST(DoctorUsbStagesTest, AllMockedStages) {
    const std::vector<DoctorScenario> scenarios = {
        {"init", "--protocol", "USB Subsystem", "FAIL", -1, "inicializar"},
        {"enumeration", "--protocol", "USB Enumeration", "FAIL", -1, "enumerar"},
        {"absent", "--protocol", "Hardware Detection", "FAIL", std::nullopt, "Nenhum"},
        {"absent", nullptr, "Hardware Detection", "WARN", std::nullopt, "Nenhum"},
        {"missing-endpoint", nullptr, "USB Descriptors", "WARN", std::nullopt, "bulk 0x81"},
        {"missing-endpoint", "--protocol", "USB Descriptors", "FAIL", std::nullopt, "bulk 0x81"},
        {"first-missing-endpoint", "--protocol", "USB Descriptors", "FAIL", std::nullopt, "bulk 0x81"},
        {"access", "--protocol", "USB Permissions & Driver", "FAIL", -3, "Permissao"},
        {"unplug", "--protocol", "Device Open", "FAIL", -4, "NO_DEVICE"},
        {"unsupported", "--protocol", "USB Driver Configuration", "FAIL", -12, "NOT_SUPPORTED"},
        {"claim", "--protocol", "Interface Claim", "FAIL", -6, "BUSY"},
        {"short-write", "--protocol", "ARM Version", "FAIL", std::nullopt, "Envio E9 incompleto"},
        {"timeout", "--protocol", "ARM Version", "FAIL", -7, "Recepcao E9"},
        {"short-reply", "--protocol", "ARM Version", "FAIL", std::nullopt, "tamanho inesperado"},
        {"timeout", "--claim", "Interface Claim", "OK", std::nullopt, "reivindicada"},
        {"success", "--protocol", "ARM Version", "OK", std::nullopt, "1.9"},
        {"descriptor-unavailable", "--protocol", "ARM Version", "OK", std::nullopt, "1.9"},
        {"second-missing-endpoint", "--protocol", "ARM Version", "OK", std::nullopt, "1.9"},
    };

    for (const auto& s : scenarios) {
        hantek::test::ProcessOptions opts;
        opts.args = {LIBRESCOPE_TEST_DOCTOR_PATH, "--json"};
        if (s.mode != nullptr) {
            opts.args.emplace_back(s.mode);
        }
        opts.env = {
            {"LD_PRELOAD", LIBRESCOPE_TEST_DOCTOR_MOCK_PATH},
            {"LIBRESCOPE_DOCTOR_MOCK", s.scenario},
        };
        const auto res = hantek::test::run_process(opts);
        ASSERT_FALSE(res.timed_out) << s.scenario;

        std::string err;
        const auto report = json11::Json::parse(res.stdout_bytes, err);
        ASSERT_TRUE(err.empty()) << s.scenario << ": " << err << "\n" << res.stdout_bytes;

        const auto& checks = report["checks"].array_items();
        const json11::Json* matched = nullptr;
        for (const auto& item : checks) {
            if (item["layer"].string_value() == s.layer) {
                matched = &item;
                break;
            }
        }
        ASSERT_NE(matched, nullptr) << s.scenario << " missing layer " << s.layer;
        EXPECT_EQ((*matched)["status"].string_value(), s.status) << s.scenario;
        if (s.code.has_value()) {
            EXPECT_FALSE((*matched)["libusb_code"].is_null()) << s.scenario;
            EXPECT_EQ((*matched)["libusb_code"].int_value(), *s.code) << s.scenario;
        } else {
            EXPECT_TRUE((*matched)["libusb_code"].is_null()) << s.scenario;
        }
        EXPECT_NE((*matched)["detail"].string_value().find(s.detail_substr), std::string::npos)
            << s.scenario << ": " << (*matched)["detail"].string_value();

        if (std::string_view(s.scenario) == "unsupported") {
            const auto& rec = (*matched)["recommendation"].string_value();
            EXPECT_NE(rec.find("WSL"), std::string::npos);
            EXPECT_EQ(rec.find("Zadig"), std::string::npos);
        }
        if (std::string_view(s.scenario) == "missing-endpoint" ||
            std::string_view(s.scenario) == "first-missing-endpoint") {
            for (const auto& item : checks) {
                EXPECT_NE(item["layer"].string_value(), "Interface Claim") << s.scenario;
            }
        }
        if (std::string_view(s.scenario) == "descriptor-unavailable" ||
            std::string_view(s.scenario) == "second-missing-endpoint") {
            const json11::Json* warn_item = nullptr;
            for (const auto& item : checks) {
                if (item["layer"].string_value() == "USB Descriptors" &&
                    item["status"].string_value() == "WARN") {
                    warn_item = &item;
                    break;
                }
            }
            ASSERT_NE(warn_item, nullptr) << s.scenario;
            if (std::string_view(s.scenario) == "descriptor-unavailable") {
                EXPECT_EQ((*warn_item)["libusb_code"].int_value(), -3);
                EXPECT_EQ(report["warnings"].int_value(), 1);
            } else {
                EXPECT_TRUE((*warn_item)["libusb_code"].is_null());
                EXPECT_EQ(report["warnings"].int_value(), 2);
            }
        }

        const int expected_errors = (std::string_view(s.status) == "FAIL") ? 1 : 0;
        EXPECT_EQ(res.exit_code, expected_errors) << s.scenario;
        EXPECT_EQ(report["errors"].int_value(), expected_errors) << s.scenario;

        if (std::string_view(s.layer) != "ARM Version") {
            for (const auto& item : checks) {
                EXPECT_NE(item["layer"].string_value(), "ARM Version") << s.scenario;
            }
        }
    }
}

} // namespace

#endif
