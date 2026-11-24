#include <iostream>
#include <vector>
#include <array>
#include <cassert>
#include <cmath>
#include <string>
#include "hantek/protocol/calibration.hpp"
#include "hantek/protocol/packets.hpp"

using namespace hantek;
using namespace hantek::protocol;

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

#define TEST_ASSERT_NEAR(val, exp, tol) \
    do { \
        if (std::abs((val) - (exp)) > (tol)) { \
            throw std::runtime_error(std::string("Assertion near failed: ") + #val + " (" + std::to_string(val) + ") != " + #exp + " (" + std::to_string(exp) + ") at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

// Dados reais capturados do hardware físico Hantek 1008C (.work/driver-backup/diagnostic-reads.json)
constexpr const char* REAL_B5_HEX = "000800080008000800080008000800087507660766077407830769078a077f0793078f078b079b07a2078f07a807a307d507db07cb07da07de07d107d907de07";
constexpr const char* REAL_B6_HEX = "04040404040404040404040404040404b800aa00af00ae00ba00ab00b600b2008b008f00900094009000900093009300f901f901f901fb01fa01fb01f801f901";
constexpr const char* REAL_F7_HEX = "28fdcafbddfa75f968006000640063006a0061006700650098017c01870184019c017f0194018b01cd02a302b402af02d602a802ca02bb02a3ffacffa8ffaaff";
constexpr const char* REAL_F8_HEX = "a2ffabffa4ffa6fffafe14ff09ff0cfff6fe11fffdfe04ff98febcfeacfeb2fe92feb8fe9cfea7fe84ff80ff7dff79ff7eff7cff7aff7bffc3feb5feadfea2fe";
constexpr const char* REAL_FA_HEX = "affeaffea2fea3fe71017b017e0186017e017e01830184016f027b0281028b0280028002880288021ffe04fef5fde1fdf9fdfbfde2fde3fd";

std::vector<uint8_t> hex_to_bytes(std::string_view hex) {
    std::vector<uint8_t> bytes;
    bytes.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        uint8_t byte = static_cast<uint8_t>(
            std::stoi(std::string(hex.substr(i, 2)), nullptr, 16)
        );
        bytes.push_back(byte);
    }
    return bytes;
}

} // namespace

void test_default_nominal_calibration() {
    ZeroCalibrationTable default_zero;
    for (uint8_t ch = 0; ch < 8; ++ch) {
        // Sem calibração, offset padrão é sempre 2048
        TEST_ASSERT(default_zero.zero_offset(ch, core::VoltageRange::Range_400mV) == 2048);
        TEST_ASSERT(default_zero.zero_offset(ch, core::VoltageRange::Range_2V5) == 2048);
        TEST_ASSERT(default_zero.zero_offset(ch, core::VoltageRange::Range_20V) == 2048);

        // Ganho nominal de Range 3 (513 / 513 = 1.0)
        TEST_ASSERT_NEAR(default_zero.gain_correction(ch, core::VoltageRange::Range_20V), 1.0f, 1e-4f);
    }
}

void test_real_hardware_zero_calibration() {
    auto b5 = hex_to_bytes(REAL_B5_HEX);
    auto b6 = hex_to_bytes(REAL_B6_HEX);
    TEST_ASSERT(b5.size() == 64 && b6.size() == 64);

    std::array<uint8_t, 128> offset_bytes{};
    std::copy(b5.begin(), b5.end(), offset_bytes.begin());
    std::copy(b6.begin(), b6.end(), offset_bytes.begin() + 64);

    ZeroCalibrationTable zero_table = decode_zero_calibration(offset_bytes);

    // Grupo 0: GND (palavras 0..7) = 0x0800 = 2048
    for (uint8_t ch = 0; ch < 8; ++ch) {
        TEST_ASSERT(zero_table.words[ch] == 2048);
    }

    // Grupo 1: Range 1 (+/- 400 mV, palavras 8..15)
    // CH1..CH8: 1909, 1894, 1894, 1908, 1923, 1897, 1930, 1919
    constexpr std::array<uint16_t, 8> exp_r1 = {1909, 1894, 1894, 1908, 1923, 1897, 1930, 1919};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        TEST_ASSERT(zero_table.zero_offset(ch, core::VoltageRange::Range_400mV) == exp_r1[ch]);
        TEST_ASSERT(zero_table.is_valid_zero(ch, core::VoltageRange::Range_400mV));
    }

    // Grupo 2: Range 2 (+/- 2.5 V, palavras 16..23)
    // CH1..CH8: 1939, 1935, 1931, 1947, 1954, 1935, 1960, 1955
    constexpr std::array<uint16_t, 8> exp_r2 = {1939, 1935, 1931, 1947, 1954, 1935, 1960, 1955};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        TEST_ASSERT(zero_table.zero_offset(ch, core::VoltageRange::Range_2V5) == exp_r2[ch]);
        TEST_ASSERT(zero_table.is_valid_zero(ch, core::VoltageRange::Range_2V5));
    }

    // Grupo 3: Range 3 (+/- 20 V, palavras 24..31)
    // CH1..CH8: 2005, 2011, 1995, 2010, 2014, 2001, 2009, 2014
    constexpr std::array<uint16_t, 8> exp_r3 = {2005, 2011, 1995, 2010, 2014, 2001, 2009, 2014};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        TEST_ASSERT(zero_table.zero_offset(ch, core::VoltageRange::Range_20V) == exp_r3[ch]);
        TEST_ASSERT(zero_table.is_valid_zero(ch, core::VoltageRange::Range_20V));
    }

    // Grupo 7: Divisor de escala para Range 3 (palavras 56..63)
    // CH1..CH8: 505, 505, 505, 507, 506, 507, 504, 505
    // Ganhos: 513 / divisor -> entre 1.0118 e 1.0178
    constexpr std::array<uint16_t, 8> exp_div_r3 = {505, 505, 505, 507, 506, 507, 504, 505};
    for (uint8_t ch = 0; ch < 8; ++ch) {
        TEST_ASSERT(zero_table.scale_divisor(ch, core::VoltageRange::Range_20V) == exp_div_r3[ch]);
        const float expected_gain = 513.0f / static_cast<float>(exp_div_r3[ch]);
        TEST_ASSERT_NEAR(zero_table.gain_correction(ch, core::VoltageRange::Range_20V), expected_gain, 1e-4f);
    }
}

void test_corrupted_zero_protection() {
    ZeroCalibrationTable bad_table;
    // Simula EEPROM corrompida com zeros ou 0xFFFF
    bad_table.words[8] = 0;      // CH1 Range 1 = 0
    bad_table.words[9] = 0xFFFF; // CH2 Range 1 = 65535
    bad_table.words[10] = 500;   // CH3 Range 1 = 500 (muito baixo)

    TEST_ASSERT(!bad_table.is_valid_zero(0, core::VoltageRange::Range_400mV));
    TEST_ASSERT(bad_table.zero_offset(0, core::VoltageRange::Range_400mV) == 2048);

    TEST_ASSERT(!bad_table.is_valid_zero(1, core::VoltageRange::Range_400mV));
    TEST_ASSERT(bad_table.zero_offset(1, core::VoltageRange::Range_400mV) == 2048);

    TEST_ASSERT(!bad_table.is_valid_zero(2, core::VoltageRange::Range_400mV));
    TEST_ASSERT(bad_table.zero_offset(2, core::VoltageRange::Range_400mV) == 2048);
}

void test_real_hardware_amplitude_calibration() {
    auto f7 = hex_to_bytes(REAL_F7_HEX);
    auto f8 = hex_to_bytes(REAL_F8_HEX);
    auto fa = hex_to_bytes(REAL_FA_HEX);
    TEST_ASSERT(f7.size() == 64 && f8.size() == 64 && fa.size() == 56);

    std::array<uint8_t, 184> amp_bytes{};
    std::copy(f7.begin(), f7.end(), amp_bytes.begin());
    std::copy(f8.begin(), f8.end(), amp_bytes.begin() + 64);
    std::copy(fa.begin(), fa.end(), amp_bytes.begin() + 128);

    AmplitudeCalibrationTable amp_table = decode_amplitude_calibration(amp_bytes);
    TEST_ASSERT(amp_table.words.size() == 92);

    // Testa dsoGetAmpCalData formula para Group 0 CH1..CH4
    // CH1: low=0xfd28 (64808), high=0xffa2 (65442), delta=634, gain = 1028.0 / 634 = 1.62145
    float gain_ch1 = amp_table.amplitude_gain(0, 0);
    TEST_ASSERT_NEAR(gain_ch1, 1028.0f / 634.0f, 1e-3f);

    // Se delta == 0, deve retornar 1.0f
    AmplitudeCalibrationTable zero_delta_table{};
    TEST_ASSERT(zero_delta_table.amplitude_gain(0, 0) == 1.0f);
}

void test_calibrated_volts_physical_conversion() {
    auto b5 = hex_to_bytes(REAL_B5_HEX);
    auto b6 = hex_to_bytes(REAL_B6_HEX);
    auto f7 = hex_to_bytes(REAL_F7_HEX);
    auto f8 = hex_to_bytes(REAL_F8_HEX);
    auto fa = hex_to_bytes(REAL_FA_HEX);

    std::array<uint8_t, 128> offset_bytes{};
    std::copy(b5.begin(), b5.end(), offset_bytes.begin());
    std::copy(b6.begin(), b6.end(), offset_bytes.begin() + 64);

    std::array<uint8_t, 184> amp_bytes{};
    std::copy(f7.begin(), f7.end(), amp_bytes.begin());
    std::copy(f8.begin(), f8.end(), amp_bytes.begin() + 64);
    std::copy(fa.begin(), fa.end(), amp_bytes.begin() + 128);

    ParsedCalibration cal = parse_factory_calibration(offset_bytes, amp_bytes);

    // No CH1 em Range 3 (+/- 20V):
    // Offset calibrado é 2005 contagens
    // Fator de ganho é 513 / 505 = 1.01584
    // LSB nominal é 0.01 V/count
    // Amostra igual ao offset exato deve dar 0.0 V:
    double v_zero = cal.calibrated_volts(2005, 0, core::VoltageRange::Range_20V);
    TEST_ASSERT_NEAR(v_zero, 0.0, 1e-9);

    // Amostra de 2005 + 100 contagens = 100 * 0.01 * (513/505) = 1.01584 V:
    double v_100 = cal.calibrated_volts(2005 + 100, 0, core::VoltageRange::Range_20V);
    TEST_ASSERT_NEAR(v_100, 1.01584, 1e-4);

    // Com ponta 10X (atenuação = 10.0):
    double v_10x = cal.calibrated_volts(2005 + 100, 0, core::VoltageRange::Range_20V, 10.0);
    TEST_ASSERT_NEAR(v_10x, 10.1584, 1e-3);
}

void test_temperature_and_arm_version() {
    // Resposta real capturada de E6 01: "bf06bb06ba06bb06bb06"
    std::vector<uint8_t> e6_resp = hex_to_bytes("bf06bb06ba06bb06bb06");
    auto temp = decode_temperature_response(e6_resp);
    TEST_ASSERT(temp.has_value());
    // Palavras: 1727, 1723, 1722, 1723, 1723 -> soma = 8618, média inteira = 1723
    // V_sense = (1723 * 3.3) / 4095 = 1.388498 V
    // T = (1.42 - 1.388498) / 0.00435 + 15.0 = 22.2418 °C
    TEST_ASSERT_NEAR(*temp, 22.2418, 0.01);

    // Resposta truncada (< 10 bytes) deve falhar graciosamente
    std::array<uint8_t, 8> short_e6{};
    TEST_ASSERT(!decode_temperature_response(short_e6).has_value());

    // Resposta real de E9 (ARM Version 1.9)
    std::array<uint8_t, 2> arm_resp = {1, 9};
    auto arm = decode_arm_version_response(arm_resp);
    TEST_ASSERT(arm.has_value() && arm->major == 1 && arm->minor == 9);
    TEST_ASSERT(!decode_arm_version_response(std::array<uint8_t, 1>{1}));
    TEST_ASSERT(!decode_arm_version_response(std::array<uint8_t, 3>{1, 9, 0}));

    // Resposta real de E5 (Calibration Temperature Word 1764 = 0x06E4)
    std::array<uint8_t, 2> cal_temp_resp = {0xE4, 0x06};
    TEST_ASSERT(decode_cal_temperature_response(cal_temp_resp) == 1764);
}

void test_write_calibration_encoders() {
    std::array<uint8_t, 32> chunk{};
    for (size_t i = 0; i < 32; ++i) chunk[i] = static_cast<uint8_t>(i + 1);

    // 0xB1, 0xB2, 0xB3, 0xB4
    auto b1 = encode_write_zero_cal_chunk(0, chunk);
    TEST_ASSERT(b1.size() == 33 && b1[0] == 0xB1 && b1[1] == 1 && b1[32] == 32);

    auto b2 = encode_write_zero_cal_chunk(1, chunk);
    TEST_ASSERT(b2[0] == 0xB2);

    auto b3 = encode_write_zero_cal_chunk(2, chunk);
    TEST_ASSERT(b3[0] == 0xB3);

    auto b4 = encode_write_zero_cal_chunk(3, chunk);
    TEST_ASSERT(b4[0] == 0xB4);

    // Amplitude Write Encoders
    std::array<uint8_t, 63> amp63{};
    amp63[0] = 0xAA;
    amp63[62] = 0x55;

    auto f1 = encode_write_amp_cal_chunk_1(amp63);
    TEST_ASSERT(f1.size() == 64 && f1[0] == 0xF1 && f1[1] == 0xAA && f1[63] == 0x55);

    auto f2 = encode_write_amp_cal_chunk_2(amp63);
    TEST_ASSERT(f2.size() == 64 && f2[0] == 0xF2);

    std::array<uint8_t, 58> amp58{};
    amp58[0] = 0x12;
    amp58[57] = 0x34;

    auto f9 = encode_write_amp_cal_chunk_3(amp58);
    TEST_ASSERT(f9.size() == 59 && f9[0] == 0xF9 && f9[1] == 0x12 && f9[58] == 0x34);
}

int main() {
    std::cout << "=== Hantek 1008C - Calibration Protocol & Decoding Tests ===\n";

    run_test("Default Nominal Calibration Fallback", test_default_nominal_calibration);
    run_test("Real Hardware Zero Calibration (0xB5/0xB6)", test_real_hardware_zero_calibration);
    run_test("Corrupted Zero Calibration Safeguard", test_corrupted_zero_protection);
    run_test("Real Hardware Amplitude Calibration (0xF7/0xF8/0xFA)", test_real_hardware_amplitude_calibration);
    run_test("Calibrated Volts Physical Conversion", test_calibrated_volts_physical_conversion);
    run_test("Internal Thermistor & ARM Version Decoders", test_temperature_and_arm_version);
    run_test("Write Calibration Command Encoders (B1..B4, F1, F2, F9)", test_write_calibration_encoders);

    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    if (passed_tests != total_tests) {
        return 1;
    }
    std::cout << "All Calibration tests passed successfully!\n";
    return 0;
}
