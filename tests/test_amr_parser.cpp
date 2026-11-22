#include <iostream>
#include <vector>
#include <cmath>
#include <cassert>
#include <cstring>
#include <filesystem>
#include "hantek/core/amr_parser.hpp"
#include "hantek/core/amr_writer.hpp"

using namespace hantek::core;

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

#define TEST_ASSERT_NEAR(a, b, eps) \
    do { \
        if (std::abs((a) - (b)) > (eps)) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

void test_real_1ch_file() {
    const char* path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    if (!std::filesystem::exists(path)) {
        std::cout << "[SKIPPED: proprietary AMR file not present] ";
        return;
    }
    auto res = AmrParser::parse_file(path);
    TEST_ASSERT(res.has_value());
    const auto& doc = *res;
    TEST_ASSERT(doc.format_type == AmrFormatType::StandardFloat);
    TEST_ASSERT(doc.channel_count == 1);
    TEST_ASSERT(doc.points_per_channel == 1467);
    TEST_ASSERT(doc.channels.size() == 1);
    TEST_ASSERT(doc.channels[0].samples.size() == 1467);
    TEST_ASSERT(doc.channels[0].calibration.max_voltage != 0.0);
    TEST_ASSERT(doc.duration_seconds(10000.0) > 0.0);
}

void test_real_2ch_file() {
    const char* path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_IP_IVC.amr";
    if (!std::filesystem::exists(path)) {
        std::cout << "[SKIPPED: proprietary AMR file not present] ";
        return;
    }
    auto res = AmrParser::parse_file(path);
    TEST_ASSERT(res.has_value());
    const auto& doc = *res;
    TEST_ASSERT(doc.format_type == AmrFormatType::StandardFloat);
    TEST_ASSERT(doc.channel_count == 2);
    TEST_ASSERT(doc.points_per_channel == 50006);
    TEST_ASSERT(doc.channels.size() == 2);
    TEST_ASSERT(doc.channels[0].samples.size() == 50006);
    TEST_ASSERT(doc.channels[1].samples.size() == 50006);
}

void test_real_4ch_file() {
    const char* path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ID_CRD.amr";
    if (!std::filesystem::exists(path)) {
        std::cout << "[SKIPPED: proprietary AMR file not present] ";
        return;
    }
    auto res = AmrParser::parse_file(path);
    TEST_ASSERT(res.has_value());
    const auto& doc = *res;
    TEST_ASSERT(doc.format_type == AmrFormatType::StandardFloat);
    TEST_ASSERT(doc.channel_count == 4);
    TEST_ASSERT(doc.points_per_channel == 62502);
    TEST_ASSERT(doc.channels.size() == 4);
    for (size_t ch = 0; ch < 4; ++ch) {
        TEST_ASSERT(doc.channels[ch].samples.size() == 62502);
    }
}

void test_file_not_found() {
    auto res = AmrParser::parse_file("non_existent_file_xyz123.amr");
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ParseError::FileNotFound);
}

void test_file_too_small() {
    std::vector<uint8_t> short_buf(20, 0x41);
    auto res = AmrParser::parse_bytes(short_buf);
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ParseError::FileTooSmall);
}

void test_invalid_magic() {
    std::vector<uint8_t> bad_buf(30, 0x00);
    std::memcpy(bad_buf.data(), "CORRUPT_MAGIC_HEADER", 20);
    auto res = AmrParser::parse_bytes(bad_buf);
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ParseError::InvalidMagic);
}

void test_zero_channels() {
    // 20 bytes magic + 2 bytes ch (0) + 4 bytes pts (100)
    std::vector<uint8_t> buf = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0,
        0, 0, // ch = 0
        100, 0, 0, 0 // pts = 100
    };
    auto res = AmrParser::parse_bytes(buf);
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ParseError::CorruptedHeader);
}

void test_zero_points() {
    std::vector<uint8_t> buf = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0,
        1, 0, // ch = 1
        0, 0, 0, 0 // pts = 0
    };
    auto res = AmrParser::parse_bytes(buf);
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ParseError::CorruptedHeader);
}

void test_truncated_payload() {
    // ch = 1, pts = 10. Expected: 26 + 16 (calib) + 10 * 4 (data) = 82 bytes.
    // Give only 35 bytes.
    std::vector<uint8_t> buf(35, 0);
    const uint8_t magic[20] = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0
    };
    std::memcpy(buf.data(), magic, 20);
    uint16_t ch = 1;
    uint32_t pts = 10;
    std::memcpy(buf.data() + 20, &ch, 2);
    std::memcpy(buf.data() + 22, &pts, 4);

    auto res = AmrParser::parse_bytes(buf);
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ParseError::PayloadTruncated);
}

void test_synthetic_standard_float() {
    // 2 channels, 3 points per channel
    uint16_t ch = 2;
    uint32_t pts = 3;
    size_t total_size = 26 + (2 * 16) + (2 * 3 * 4); // 26 + 32 + 24 = 82 bytes
    std::vector<uint8_t> buf(total_size, 0);

    const uint8_t magic[20] = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'D', 0, 'S', 0, 'O', 0, '-', 0, 'A', 0, 'M', 0
    };
    std::memcpy(buf.data(), magic, 20);
    std::memcpy(buf.data() + 20, &ch, 2);
    std::memcpy(buf.data() + 22, &pts, 4);

    // Ch 0 calib: max = 15.0, min = -5.0
    double ch0_max = 15.0, ch0_min = -5.0;
    std::memcpy(buf.data() + 26, &ch0_max, 8);
    std::memcpy(buf.data() + 34, &ch0_min, 8);

    // Ch 1 calib: max = 3.3, min = 0.0
    double ch1_max = 3.3, ch1_min = 0.0;
    std::memcpy(buf.data() + 42, &ch1_max, 8);
    std::memcpy(buf.data() + 50, &ch1_min, 8);

    // Ch 0 samples: 1.0f, 2.0f, 3.0f
    float ch0_samples[3] = {1.0f, 2.0f, 3.0f};
    std::memcpy(buf.data() + 58, ch0_samples, 12);

    // Ch 1 samples: 0.5f, 1.5f, 2.5f
    float ch1_samples[3] = {0.5f, 1.5f, 2.5f};
    std::memcpy(buf.data() + 70, ch1_samples, 12);

    auto res = AmrParser::parse_bytes(buf);
    TEST_ASSERT(res.has_value());
    const auto& doc = *res;
    TEST_ASSERT(doc.format_type == AmrFormatType::StandardFloat);
    TEST_ASSERT(doc.channel_count == 2);
    TEST_ASSERT(doc.points_per_channel == 3);

    TEST_ASSERT_NEAR(doc.channels[0].calibration.max_voltage, 15.0, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[0].calibration.min_voltage, -5.0, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[0].samples[0], 1.0f, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[0].samples[1], 2.0f, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[0].samples[2], 3.0f, 1e-6);

    TEST_ASSERT_NEAR(doc.channels[1].calibration.max_voltage, 3.3, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[1].calibration.min_voltage, 0.0, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[1].samples[0], 0.5f, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[1].samples[1], 1.5f, 1e-6);
    TEST_ASSERT_NEAR(doc.channels[1].samples[2], 2.5f, 1e-6);
}

void test_synthetic_raw_adc() {
    // 1 channel, 3 points. RawAdc ("HTK-NEW-AM")
    uint16_t ch = 1;
    uint32_t pts = 3;
    size_t total_size = 26 + (1 * 16) + (1 * 3 * 2); // 26 + 16 + 6 = 48 bytes
    std::vector<uint8_t> buf(total_size, 0);

    const uint8_t magic_new[20] = {
        'H', 0, 'T', 0, 'K', 0, '-', 0, 'N', 0, 'E', 0, 'W', 0, '-', 0, 'A', 0, 'M', 0
    };
    std::memcpy(buf.data(), magic_new, 20);
    std::memcpy(buf.data() + 20, &ch, 2);
    std::memcpy(buf.data() + 22, &pts, 4);

    // Ch 0 calib: min = 0.0, max = 10.0 (span = 10.0)
    double ch0_max = 10.0, ch0_min = 0.0;
    std::memcpy(buf.data() + 26, &ch0_max, 8);
    std::memcpy(buf.data() + 34, &ch0_min, 8);

    // Raw samples: 0, 2047, 4095
    uint16_t raw_samples[3] = {0, 2047, 4095};
    std::memcpy(buf.data() + 42, raw_samples, 6);

    auto res = AmrParser::parse_bytes(buf);
    TEST_ASSERT(res.has_value());
    const auto& doc = *res;
    TEST_ASSERT(doc.format_type == AmrFormatType::RawAdc);
    TEST_ASSERT(doc.channel_count == 1);
    TEST_ASSERT(doc.points_per_channel == 3);

    // Raw 0 -> 0.0 V
    TEST_ASSERT_NEAR(doc.channels[0].samples[0], 0.0f, 1e-3);
    // Raw 2047 -> ~5.0 V (2047 / 4095 * 10 = ~4.9987 V)
    TEST_ASSERT_NEAR(doc.channels[0].samples[1], 4.9987f, 1e-2);
    // Raw 4095 -> 10.0 V
    TEST_ASSERT_NEAR(doc.channels[0].samples[2], 10.0f, 1e-3);
}

void test_synthetic_roundtrip_serialization() {
    // Cria um documento sintético completo para teste de roundtrip 100% reproduzível e independente
    AmrDocument orig_doc{};
    orig_doc.format_type = AmrFormatType::StandardFloat;
    orig_doc.channel_count = 2;
    orig_doc.points_per_channel = 1000;

    for (size_t ch = 0; ch < 2; ++ch) {
        AmrChannel channel{};
        channel.calibration.max_voltage = 10.0 * (ch + 1);
        channel.calibration.min_voltage = -10.0 * (ch + 1);
        channel.samples.resize(1000);
        for (size_t i = 0; i < 1000; ++i) {
            float phase = static_cast<float>(i) * 0.05f;
            channel.samples[i] = (ch == 0) ? std::sin(phase) * 5.0f : std::cos(phase) * 3.0f;
        }
        orig_doc.channels.push_back(channel);
    }

    // 1. Serializa para buffer binário
    auto bytes = AmrWriter::serialize(orig_doc);
    TEST_ASSERT(!bytes.empty());

    // 2. Lê de volta a partir dos bytes serializados
    auto roundtrip_res = AmrParser::parse_bytes(bytes);
    TEST_ASSERT(roundtrip_res.has_value());
    const auto& rt_doc = *roundtrip_res;

    // 3. Compara integridade exata
    TEST_ASSERT(rt_doc.channel_count == orig_doc.channel_count);
    TEST_ASSERT(rt_doc.points_per_channel == orig_doc.points_per_channel);
    for (size_t ch = 0; ch < orig_doc.channel_count; ++ch) {
        TEST_ASSERT_NEAR(rt_doc.channels[ch].calibration.max_voltage, orig_doc.channels[ch].calibration.max_voltage, 1e-9);
        TEST_ASSERT_NEAR(rt_doc.channels[ch].calibration.min_voltage, orig_doc.channels[ch].calibration.min_voltage, 1e-9);
        TEST_ASSERT(rt_doc.channels[ch].samples.size() == orig_doc.channels[ch].samples.size());
        for (size_t i = 0; i < orig_doc.points_per_channel; ++i) {
            TEST_ASSERT_NEAR(rt_doc.channels[ch].samples[i], orig_doc.channels[ch].samples[i], 1e-6f);
        }
    }

    // 4. Gravação em disco e re-leitura
    std::filesystem::path temp_file = "temp_synthetic_roundtrip.amr";
    auto write_res = AmrWriter::write_file(temp_file, orig_doc);
    TEST_ASSERT(write_res.has_value());

    auto file_read_res = AmrParser::parse_file(temp_file);
    std::filesystem::remove(temp_file);
    TEST_ASSERT(file_read_res.has_value());
    TEST_ASSERT(file_read_res->points_per_channel == orig_doc.points_per_channel);
}

void test_proprietary_roundtrip_serialization() {
    const char* path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr";
    if (!std::filesystem::exists(path)) {
        std::cout << "[SKIPPED: proprietary AMR file not present] ";
        return;
    }

    auto orig_res = AmrParser::parse_file(path);
    TEST_ASSERT(orig_res.has_value());
    const auto& orig_doc = *orig_res;

    auto bytes = AmrWriter::serialize(orig_doc);
    TEST_ASSERT(!bytes.empty());

    auto roundtrip_res = AmrParser::parse_bytes(bytes);
    TEST_ASSERT(roundtrip_res.has_value());
    const auto& rt_doc = *roundtrip_res;

    TEST_ASSERT(rt_doc.channel_count == orig_doc.channel_count);
    TEST_ASSERT(rt_doc.points_per_channel == orig_doc.points_per_channel);
    for (size_t ch = 0; ch < orig_doc.channel_count; ++ch) {
        TEST_ASSERT_NEAR(rt_doc.channels[ch].calibration.max_voltage, orig_doc.channels[ch].calibration.max_voltage, 1e-9);
        TEST_ASSERT_NEAR(rt_doc.channels[ch].calibration.min_voltage, orig_doc.channels[ch].calibration.min_voltage, 1e-9);
        for (size_t i = 0; i < orig_doc.points_per_channel; ++i) {
            TEST_ASSERT_NEAR(rt_doc.channels[ch].samples[i], orig_doc.channels[ch].samples[i], 1e-6f);
        }
    }
}

int main() {
    std::cout << "=== Hantek 1008C - AMR Parser Unit Tests ===\n";

    run_test("Real 1-Channel File (AM_ACTUATORS_CCSV.amr)", test_real_1ch_file);
    run_test("Real 2-Channel File (AM_ACTUATORS_IP_IVC.amr)", test_real_2ch_file);
    run_test("Real 4-Channel File (AM_ACTUATORS_ID_CRD.amr)", test_real_4ch_file);
    run_test("Non-Existent File Handling", test_file_not_found);
    run_test("Truncated Header (< 26 bytes)", test_file_too_small);
    run_test("Corrupted Magic Signature", test_invalid_magic);
    run_test("Corrupted Zero Channel Count", test_zero_channels);
    run_test("Corrupted Zero Points Count", test_zero_points);
    run_test("Truncated Data Payload", test_truncated_payload);
    run_test("Synthetic Standard Float Parsing", test_synthetic_standard_float);
    run_test("Synthetic Raw ADC Conversion", test_synthetic_raw_adc);
    run_test("Synthetic Round-Trip Serialization & File Writing", test_synthetic_roundtrip_serialization);
    run_test("Proprietary Round-Trip Serialization", test_proprietary_roundtrip_serialization);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All AMR Parser tests passed successfully!\n";
    return 0;
}
