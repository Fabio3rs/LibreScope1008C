#include <iostream>
#include <bit>
#include <vector>
#include <fstream>
#include <filesystem>
#include <cstdint>
#include <utility>
#include <sstream>
#include <cmath>
#include <stdexcept>
#include <cstring>
#include "hantek/storage/squ_format.hpp"
#include "hantek/generator/digital_pattern_model.hpp"
#include "hantek/storage/rfc_format.hpp"
#include "hantek/storage/legacy_tsv_export.hpp"
#include "hantek/storage/scope_csv.hpp"
#include "hantek/storage/scope_drc.hpp"
#include "hantek/storage/scope_set.hpp"
#include "hantek/storage/session_document.hpp"
#include "temp_directory.hpp"

using namespace hantek::storage;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[LEGACY_FORMATS] " << name << " ... ";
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
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " (" + std::to_string(a) + ") - " + \
                                     #b + " (" + std::to_string(b) + ")| <= " + std::to_string(eps) + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

// 1. Leitura de arquivos SQU originais do repositório
void test_read_existing_squ_files() {
    const std::filesystem::path fixtures =
        "docs/reverse-engineering/evidence/generator/patterns";
    const std::pair<const char*, std::uint32_t> squ_files[] = {
        {"scope-default-40-positions.squ", 40},
        {"scope-edited-100-positions.squ", 100},
        {"scope-edited-300-positions.squ", 300}
    };

    for (const auto& [filename, expected_points] : squ_files) {
        const auto path = fixtures / filename;
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            throw std::runtime_error("Could not open SQU fixture: " + path.string());
        }

        auto result = SquFormat::read(file);
        TEST_ASSERT(result.has_value());
        const auto& pat = result.value();

        TEST_ASSERT(pat.num_tracks == 8);
        TEST_ASSERT(pat.num_points == expected_points);
        TEST_ASSERT(pat.speed_us > 0.0);
    }
}

// 2. Round-trip completo de escrita e leitura de SQU
void test_squ_round_trip() {
    SquPattern original{};
    original.speed_us = 125.5;
    original.num_tracks = 8;
    original.num_points = 60; // Padrão 60 dentes de virabrequim
    original.initial_levels = {0, 1, 0x1234, 0x8000, 0xffff, 0, 0, 0};

    // Configura dentes: dente 58 e 59 faltantes
    for (size_t i = 0; i < original.num_points; ++i) {
        if (i < 58) {
            original.set_bit(i, 0, (i % 2 == 0)); // D0 = CKP alternado
        } else {
            original.set_bit(i, 0, false);        // Dentes faltantes
        }
        // D1 = Sinal de fase CMP (nível alto nos primeiros 30 dentes)
        original.set_bit(i, 1, i < 30);
    }

    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    auto write_res = SquFormat::write(ss, original);
    TEST_ASSERT(write_res.has_value());

    // Tamanho deve ser exatamente 2926 bytes
    std::string data = ss.str();
    TEST_ASSERT(data.size() == SquPattern::kTotalFileSize);
    TEST_ASSERT(static_cast<uint8_t>(data[34]) == 0x34 && static_cast<uint8_t>(data[35]) == 0x12);
    ss << "suffix";

    // Lê de volta
    ss.seekg(0);
    auto read_res = SquFormat::read(ss);
    TEST_ASSERT(read_res.has_value());
    TEST_ASSERT(ss.peek() == 's');

    const auto& parsed = read_res.value();
    TEST_ASSERT_NEAR(parsed.speed_us, 125.5, 1e-9);
    TEST_ASSERT(parsed.num_tracks == 8);
    TEST_ASSERT(parsed.num_points == 60);
    TEST_ASSERT(parsed.initial_levels == original.initial_levels);
    const auto model = hantek::generator::DigitalPatternModel::from_squ_pattern(parsed);
    TEST_ASSERT(model.to_squ_pattern().initial_levels == original.initial_levels);
    auto zero_levels = parsed;
    zero_levels.initial_levels.fill(0);
    TEST_ASSERT(model.to_protocol_bytes() ==
                hantek::generator::DigitalPatternModel::from_squ_pattern(zero_levels).to_protocol_bytes());

    for (size_t i = 0; i < original.num_points; ++i) {
        TEST_ASSERT(parsed.get_bit(i, 0) == original.get_bit(i, 0));
        TEST_ASSERT(parsed.get_bit(i, 1) == original.get_bit(i, 1));
        TEST_ASSERT(parsed.get_bit(i, 2) == false);
    }
}

// 3. Tratamento de erros e corrupção em SQU
void test_squ_error_handling() {
    // 1. Buffer muito pequeno
    {
        std::stringstream ss("curto");
        auto res = SquFormat::read(ss);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == SquError::InvalidSize);
    }

    // 2. Mágica inválida
    {
        std::vector<char> corrupt(SquPattern::kTotalFileSize, 0);
        std::stringstream ss(std::string(corrupt.begin(), corrupt.end()));
        auto res = SquFormat::read(ss);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == SquError::InvalidMagic);
    }

    // 3. Pontos excedendo limite
    {
        SquPattern invalid{};
        invalid.num_points = 2000;
        std::stringstream ss;
        auto res = SquFormat::write(ss, invalid);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == SquError::TooManyPoints);
    }
}

// 4. Round-trip completo de escrita e leitura de RFC
void test_rfc_round_trip() {
    RfcWaveform original{};
    original.num_points = 512;
    original.volt_div = 3;   // Código V/div
    original.zero_pos = 2048; // Centro ADC
    original.samples.resize(512);

    for (size_t i = 0; i < original.num_points; ++i) {
        double rad = (2.0 * 3.141592653589793 * static_cast<double>(i)) / 64.0;
        original.samples[i] = static_cast<int16_t>(2048 + 500 * std::sin(rad));
    }

    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    auto write_res = RfcFormat::write(ss, original);
    TEST_ASSERT(write_res.has_value());

    TEST_ASSERT(ss.str().size() == original.expected_file_size());
    TEST_ASSERT(ss.str().size() == 8 + (512 * 2));
    TEST_ASSERT(ss.str().substr(0, 8) == std::string("\x00\x02\x00\x00\x03\x00\x00\x08", 8));
    std::istringstream extra(ss.str() + "x");
    const auto oversized = RfcFormat::read(extra);
    TEST_ASSERT(!oversized && oversized.error() == RfcError::InvalidSize);

    ss.seekg(0);
    auto read_res = RfcFormat::read(ss);
    TEST_ASSERT(read_res.has_value());

    const auto& parsed = read_res.value();
    TEST_ASSERT(parsed.num_points == original.num_points);
    TEST_ASSERT(parsed.volt_div == original.volt_div);
    TEST_ASSERT(parsed.zero_pos == original.zero_pos);
    TEST_ASSERT(parsed.samples.size() == original.samples.size());

    for (size_t i = 0; i < original.num_points; ++i) {
        TEST_ASSERT(parsed.samples[i] == original.samples[i]);
    }
}

// 5. Tratamento de erros e corrupção em RFC
void test_rfc_error_handling() {
    // 1. Arquivo menor que o cabeçalho de 8 bytes
    {
        std::stringstream ss("1234");
        auto res = RfcFormat::read(ss);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == RfcError::InvalidSize);
    }

    // 2. Cabeçalho indica 100 pontos, mas só fornece 10 bytes de dados
    {
        std::vector<uint8_t> truncated(8 + 10, 0);
        uint32_t pts = 100;
        std::memcpy(truncated.data(), &pts, sizeof(uint32_t));
        std::stringstream ss(std::string(reinterpret_cast<const char*>(truncated.data()), truncated.size()));
        auto res = RfcFormat::read(ss);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == RfcError::InvalidSize);
    }

    // 3. 0 pontos
    {
        RfcWaveform invalid{};
        invalid.num_points = 0;
        std::stringstream ss;
        auto res = RfcFormat::write(ss, invalid);
        TEST_ASSERT(!res.has_value());
        TEST_ASSERT(res.error() == RfcError::TooFewPoints);
    }
}

// 6. Teste de compatibilidade de exportação TSV / CSV
void test_legacy_tsv_export() {
    ChannelExportData ch1{};
    ch1.channel_id = 1;
    ch1.clock_interval_s = 1e-6;
    ch1.probe_attenuation = 10;
    ch1.volt_div = 2.0;
    ch1.unit = "V";
    ch1.samples = { 0.12345, 1.23456, -0.98765 };

    // Exportação de canal individual com cabeçalhos de metadados
    {
        std::stringstream ss;
        LegacyTsvExporter::export_single_channel(ss, ch1, ExportFormat::Txt);
        std::string out = ss.str();

        TEST_ASSERT(out.find("#CHANNEL:CH1\n") != std::string::npos);
        TEST_ASSERT(out.find("#CLOCK=0.000001000\n") != std::string::npos);
        TEST_ASSERT(out.find("#SIZE=3\n") != std::string::npos);
        TEST_ASSERT(out.find("#PROBE=10\n") != std::string::npos);
        TEST_ASSERT(out.find("#VOLTDIV=2.0000\n") != std::string::npos);
        TEST_ASSERT(out.find("#UNITS:V\n\n") != std::string::npos);
        TEST_ASSERT(out.find("0.1235\n") != std::string::npos);
        TEST_ASSERT(out.find("1.2346\n") != std::string::npos);
        TEST_ASSERT(out.find("-0.9877\n") != std::string::npos);
    }

    // Exportação multicanal CSV
    {
        ChannelExportData ch2 = ch1;
        ch2.channel_id = 2;
        ch2.samples = { 3.33333, 4.44444 };

        std::vector<ChannelExportData> channels = { ch1, ch2 };
        std::stringstream ss;
        LegacyTsvExporter::export_multi_channel(ss, channels, ExportFormat::Csv);
        std::string out = ss.str();

        TEST_ASSERT(out.find("CH1,CH2\n") != std::string::npos);
        TEST_ASSERT(out.find("0.1235,3.3333\n") != std::string::npos);
        TEST_ASSERT(out.find("1.2346,4.4444\n") != std::string::npos);
        TEST_ASSERT(out.find("-0.9877,0.0000\n") != std::string::npos);
    }
}

void test_scope_csv_import() {
    // Float32 results observed in the original Scope export routine.
    constexpr std::array<std::int16_t, 8> raw{20, 32, 45, 60, 72, 85, 100, 112};
    constexpr std::array<std::uint32_t, 8> physical{
        0x3d2349b6, 0x3d816f81, 0x3db535b4, 0x3df0f303,
        0x3e105ed4, 0x3e2a41ee, 0x3e482096, 0x3e6005e8,
    };
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const auto value = scope_export_raw_to_physical(raw[i], 0, 6);
        TEST_ASSERT(value && std::bit_cast<std::uint32_t>(*value) == physical[i]);
    }
    TEST_ASSERT(!scope_export_raw_to_physical(20, 99, 6));
    TEST_ASSERT(!scope_export_raw_to_physical(20, 0, 9));

    const auto path = test::temp_directory() / "scope.csv";
    const auto write = [&](std::string_view contents) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << contents;
        TEST_ASSERT(output.good());
    };
    write("#CLOCK=0.000500000\r\n#SIZE=2\r\n#PROBE=0\r\n#VOLTDIV=6\r\n0.039865,0,0\r\n-0.063201,0,0");
    const auto capture = read_scope_csv(path);
    TEST_ASSERT(capture && capture->samples == (std::vector<float>{0.039865f, -0.063201f}));
    TEST_ASSERT_NEAR(capture->clock_setting_seconds, 0.0005, 1e-12);
    TEST_ASSERT(capture->probe_index == 0 && capture->volt_div_index == 6);

    write("#CLOCK=0.000500000\n#SIZE=2\n#PROBE=0\n#VOLTDIV=6\n0.039865,0,0\n");
    const auto truncated = read_scope_csv(path);
    TEST_ASSERT(!truncated && truncated.error() == ScopeCsvError::SampleCountMismatch);
    write("#CLOCK=0.000500000\n#SIZE=1\n#PROBE=0\n#VOLTDIV=6\nnan,0,0\n");
    const auto invalid = read_scope_csv(path);
    TEST_ASSERT(!invalid && invalid.error() == ScopeCsvError::InvalidSample);
}

void test_scope_set_channels() {
    using hantek::core::PhysicalUnit;
    constexpr char signature[] = "H\0T\0K\0-\0D\0S\0O\0";
    std::string fixture(signature, sizeof(signature) - 1);
    fixture.resize(0x24 + 2 * 30 + 6 * 4, '\0');
    fixture[0x22] = 1;
    fixture[0x24] = 1;
    fixture[0x28] = 8;
    fixture[0x2a] = 2;
    fixture[0x2c] = 11;
    fixture[0x2e] = 1;
    fixture[0x32] = 1;
    fixture[0x42] = 1;
    fixture[0x46] = 6;
    fixture[0x4a] = 1;
    std::istringstream input(fixture + "tail");
    const auto result = read_scope_set_channels(input);
    TEST_ASSERT(result && result->channel_reference == 1);
    TEST_ASSERT(result->channels[0] && result->channels[1] && !result->channels[2]);
    const auto& first = *result->channels[0];
    const auto& second = *result->channels[1];
    TEST_ASSERT(first.input_volts_per_division() == 5.0);
    TEST_ASSERT(first.coupling() == ScopeSetCoupling::Ground);
    TEST_ASSERT(first.bandwidth_limit_flag == 1 && first.invert_flag == 1);
    TEST_ASSERT(second.bandwidth_limit_flag == 0 && second.invert_flag == 0);
    TEST_ASSERT(second.coupling() == ScopeSetCoupling::Dc);
    TEST_ASSERT(first.probe() && first.probe()->unit == PhysicalUnit::Amperes &&
                first.probe()->factor == 1000);
    TEST_ASSERT(second.input_volts_per_division() == 1.0);
    TEST_ASSERT(second.probe() && second.probe()->unit == PhysicalUnit::Volts &&
                second.probe()->factor == 10);
    TEST_ASSERT(input.peek() == 't');

    auto session = SessionDocument::create_default();
    session.channels[0].profile.gain_correction = 1.25f;
    session.channels[0].profile.user_zero_offset = 2.0f;
    session.channels[0].offset_volts = 3.0;
    session.channels[2].volt_div = 0.25;
    session.trigger.level_volts = 4.0;
    const auto imported = apply_scope_set_vertical(*result, session);
    TEST_ASSERT(imported && imported->coupling_omitted && imported->bandwidth_limit_omitted);
    const auto [restored, restore_result] =
        SessionDocument::from_json_string(session.to_json_string(false));
    TEST_ASSERT(restored && restore_result.success);
    const auto& ch1 = restored->channels[0];
    TEST_ASSERT(ch1.volt_div == 5000.0 && ch1.profile.probe.unit == PhysicalUnit::Amperes);
    TEST_ASSERT(ch1.inverted && ch1.profile.inverted && !restored->channels[1].inverted);
    TEST_ASSERT(ch1.profile.probe.scale_factor == 1000.0f && ch1.probe.name == "CC1100(1100A)");
    TEST_ASSERT(ch1.profile.gain_correction == 1.25f && ch1.profile.user_zero_offset == 0.0f);
    TEST_ASSERT(ch1.offset_volts == 0.0 && restored->trigger.level_volts == 0.0);
    TEST_ASSERT(restored->channels[1].volt_div == 10.0 && restored->channels[2].volt_div == 0.25);
    TEST_ASSERT(restored->channels[0].active && restored->channels[1].active &&
                !restored->channels[2].active);

    fixture[0x2d] = 1;
    fixture[0x2b] = 1;
    std::istringstream unknown_index(fixture);
    const auto unknown = read_scope_set_channels(unknown_index);
    TEST_ASSERT(unknown && unknown->channels[0]->probe_index == 267 &&
                !unknown->channels[0]->probe());
    TEST_ASSERT(unknown->channels[0]->coupling_index == 258 && !unknown->channels[0]->coupling());
    auto partial_failure = *result;
    partial_failure.channels[0]->scale_index = 0;
    partial_failure.channels[1]->probe_index = 267;
    const auto before = session.to_json_string(false);
    TEST_ASSERT(!apply_scope_set_vertical(partial_failure, session));
    TEST_ASSERT(session.to_json_string(false) == before);

    std::istringstream truncated(fixture.substr(0, 0x42 - 1));
    const auto missing = read_scope_set_channels(truncated);
    TEST_ASSERT(!missing && missing.error() == ScopeSetError::TruncatedChannelTable);
    fixture[0] = '?';
    std::istringstream bad_header(fixture);
    const auto invalid = read_scope_set_channels(bad_header);
    TEST_ASSERT(!invalid && invalid.error() == ScopeSetError::InvalidHeader);
}

void test_scope_drc_acquisition_variants() {
    const auto path = test::temp_directory() / "trigger-fft.drc";
    for (unsigned mode : {0u, 1u, 2u, 3u}) {
        for (bool fft : {false, true}) {
            std::string data(0x14 + 30 + 7 * 4, '\0');
            data[0x14] = 1;
            data.push_back(static_cast<char>(mode));
            data.append(5, '\0');
            if (mode == 3) {
                data.append(2, '\0');
                for (unsigned channel = 0; channel < 8; ++channel) {
                    const auto channel_mode = channel % 3;
                    data.push_back(static_cast<char>(channel_mode));
                    data.append(channel_mode == 0 ? 17 : 21, '\0');
                }
            } else {
                data.append(mode == 0 ? 24 : 28, '\0');
            }
            data.push_back(fft ? 1 : 0);
            data.append(3 + (fft ? 28 : 0) + 2934, '\0');
            const char frame[]{2, 0, 0, 0, 4, 0, 21, 0, 42, 0, '\xff', '\xff'};
            data.append(frame, sizeof(frame));

            std::istringstream input(data);
            const auto check_frame = [](const ScopeDrcWaveform& waveform) {
                TEST_ASSERT(waveform.channel == 1 && waveform.frame == 0);
                TEST_ASSERT(waveform.samples.size() == 2 && waveform.samples[0] == 42 &&
                            waveform.samples[1] == -1);
                return true;
            };
            const auto count = read_scope_drc(input, check_frame);
            TEST_ASSERT(count && *count == 1);

            {
                std::ofstream output(path, std::ios::binary);
                TEST_ASSERT(output.write(data.data(), data.size()));
            }
            {
                auto index = IndexedScopeDrc::open(path);
                TEST_ASSERT(index && index->frame_count() == 1 && index->read_frame(0, check_frame));
            }
            // Truncate the metadata tail one byte before the frame.
            std::filesystem::resize_file(path, data.size() - sizeof(frame) - 1);
            const auto truncated = IndexedScopeDrc::open(path);
            TEST_ASSERT(!truncated && truncated.error() == ScopeDrcError::Truncated);
        }
    }
}

void test_scope_drc_stream() {
    std::string data(0x14 + 30 + 6 * 4 + 30 + 2968, '\0');
    data[0x14] = 1;
    data[0x14 + 30 + 6 * 4] = 1;
    data[0x14 + 8] = 1;
    const char first_header[]{0x01, 0x20, 0, 0, 6, 0, 17, 0};
    data.append(first_header, sizeof(first_header)); // 8193 samples
    data.append(8192 * 2, '\0');
    data.append("\xff\xff", 2);
    const char last_record[]{1, 0, 0, 0, 4, 0, 21, 0, 42, 0};
    data.append(last_record, sizeof(last_record));

    std::istringstream input(data);
    unsigned callbacks = 0;
    const auto frames = read_scope_drc(input, [&](const ScopeDrcWaveform& waveform) {
        TEST_ASSERT(waveform.frame == 0);
        if (callbacks < 2) {
            TEST_ASSERT(waveform.channel == 1 && waveform.probe_index == 1);
            TEST_ASSERT(waveform.vertical_scale_index == 6 && waveform.timebase_index == 17);
            TEST_ASSERT(waveform.sample_count == 8193 && waveform.sample_offset == callbacks * 8192);
            TEST_ASSERT(waveform.samples.back() == (callbacks == 0 ? 0 : -1));
        } else {
            TEST_ASSERT(waveform.channel == 8 && waveform.samples.size() == 1 &&
                        waveform.samples[0] == 42 && waveform.timebase_index == 21);
        }
        ++callbacks;
        return true;
    });
    TEST_ASSERT(frames && *frames == 1 && callbacks == 3);
    std::istringstream truncated(data.substr(0, data.size() - 1));
    const auto broken = read_scope_drc(truncated, [](const ScopeDrcWaveform&) { return true; });
    TEST_ASSERT(!broken && broken.error() == ScopeDrcError::Truncated);
    std::istringstream cancel(data);
    const auto stopped = read_scope_drc(cancel, [](const ScopeDrcWaveform&) { return false; });
    TEST_ASSERT(!stopped && stopped.error() == ScopeDrcError::Cancelled);

    const auto path = test::temp_directory() / "sparse.drc";
    data.append(last_record, sizeof(last_record));
    data.append(last_record, sizeof(last_record));
    {
        std::ofstream output(path, std::ios::binary);
        output.write(data.data(), data.size());
        TEST_ASSERT(output.good());
    }
    auto index = IndexedScopeDrc::open(path);
    TEST_ASSERT(index && index->frame_count() == 2);
    const auto check_second = [](const ScopeDrcWaveform& waveform) {
        TEST_ASSERT(waveform.frame == 1 && waveform.samples.size() == 1 && waveform.samples[0] == 42);
        return true;
    };
    TEST_ASSERT(index->read_frame(1, check_second));
    const auto display = index->read_display_frame(0, 8194);
    TEST_ASSERT(display && display->source == hantek::core::SignalSource::RecordingReplay &&
                !display->is_sample_rate_valid() && display->sequence_id == 1);
    TEST_ASSERT(display->channels[0].size() == 8193 && display->channels[7].size() == 1);
    TEST_ASSERT(display->channels[0].back() == *scope_export_raw_to_physical(-1, 1, 6));
    TEST_ASSERT(display->channels[7][0] == *scope_export_raw_to_physical(42, 0, 4));
    const auto limited = index->read_display_frame(0, 8193);
    TEST_ASSERT(!limited && limited.error() == ScopeDrcError::SampleLimitExceeded);
    const auto cancelled = index->read_frame(0, [](const ScopeDrcWaveform&) { return false; });
    TEST_ASSERT(!cancelled && cancelled.error() == ScopeDrcError::Cancelled);
    TEST_ASSERT(index->read_frame(1, check_second));
    const auto outside = index->read_frame(2, check_second);
    TEST_ASSERT(!outside && outside.error() == ScopeDrcError::FrameOutOfRange);
    const auto broken_path = path.parent_path() / "truncated.drc";
    {
        std::ofstream output(broken_path, std::ios::binary);
        output.write(data.data(), data.size() - 1);
        TEST_ASSERT(output.good());
    }
    const auto incomplete = IndexedScopeDrc::open(broken_path);
    TEST_ASSERT(!incomplete && incomplete.error() == ScopeDrcError::Truncated);

    const auto segment0 = path.parent_path() / "series.0.drc";
    const auto segment2 = path.parent_path() / "series.2.drc";
    const auto segment10 = path.parent_path() / "series.10.drc";
    std::filesystem::copy_file(path, segment0);
    std::filesystem::copy_file(path, segment2);
#ifndef _WIN32
    std::filesystem::create_symlink("missing-target.drc", path.parent_path() / "series.1.drc");
#endif
    {
        std::ofstream output(segment10, std::ios::binary);
        data[data.size() - 2] = 43;
        output.write(data.data(), data.size());
        TEST_ASSERT(output.good());
    }
    auto series = IndexedScopeDrcSession::open(segment2);
    TEST_ASSERT(series && series->frame_count() == 6);
    const auto dfr_alias = IndexedScopeDrcSession::open(path.parent_path() / "series.DFR");
    TEST_ASSERT(dfr_alias && dfr_alias->frame_count() == series->frame_count());
#ifdef _WIN32
    std::error_code case_error;
    const auto case_variant = path.parent_path() / "SERIES.2.DRC";
    if (std::filesystem::equivalent(segment2, case_variant, case_error)) {
        const auto mixed_case_segment = IndexedScopeDrcSession::open(case_variant);
        const auto mixed_case_alias = IndexedScopeDrcSession::open(path.parent_path() / "SERIES.DFR");
        TEST_ASSERT(mixed_case_segment && mixed_case_segment->frame_count() == series->frame_count());
        TEST_ASSERT(mixed_case_alias && mixed_case_alias->frame_count() == series->frame_count());
    }
#endif
    const auto nonexistent_alias = IndexedScopeDrcSession::open(path.parent_path() / "unrelated.dfr");
    TEST_ASSERT(!nonexistent_alias && nonexistent_alias.error() == ScopeDrcError::OpenFailed);
    const auto absent_segment = IndexedScopeDrcSession::open(path.parent_path() / "series.9.drc");
    TEST_ASSERT(!absent_segment && absent_segment.error() == ScopeDrcError::OpenFailed);
    std::filesystem::copy_file(path, path.parent_path() / "series.02.drc");
    const auto canonical_series = IndexedScopeDrcSession::open(path.parent_path() / "series.dfr");
    TEST_ASSERT(canonical_series && canonical_series->frame_count() == series->frame_count());
    const auto first_in_series = series->read_display_frame(0, 8194);
    const auto after_missing = series->read_display_frame(2, 8194);
    const auto inside_segment = series->read_display_frame(3, 8194);
    const auto last = series->read_display_frame(5, 8194);
    TEST_ASSERT(first_in_series && !first_in_series->has_gap_before());
    TEST_ASSERT(after_missing && after_missing->sequence_id == 3 && after_missing->has_gap_before());
    TEST_ASSERT(inside_segment && inside_segment->sequence_id == 4 && !inside_segment->has_gap_before());
    TEST_ASSERT(last && last->channels[7][0] == *scope_export_raw_to_physical(43, 0, 4));
#ifndef _WIN32
    std::filesystem::create_symlink("missing-target.drc", path.parent_path() / "series.11.drc");
    const auto missing_tail = IndexedScopeDrcSession::open(path.parent_path() / "series.dfr");
    TEST_ASSERT(missing_tail && missing_tail->frame_count() == 6 &&
                missing_tail->damaged_segment_count() == 2 && missing_tail->has_terminal_gap());
    std::filesystem::copy_file(path, path.parent_path() / "series.2.DRC");
    const auto duplicate_segment = IndexedScopeDrcSession::open(path.parent_path() / "series.dfr");
    TEST_ASSERT(!duplicate_segment && duplicate_segment.error() == ScopeDrcError::InvalidRecord);
#endif

    for (const auto* name : {"recover.0.drc", "recover.3.drc"})
        std::filesystem::copy_file(path, path.parent_path() / name);
    for (const auto* name : {"recover.1.drc", "recover.4.drc"})
        std::filesystem::copy_file(broken_path, path.parent_path() / name);
    const auto unreadable = path.parent_path() / "recover.2.drc";
    { std::ofstream output(unreadable, std::ios::binary); output << "short"; }
    auto recovered = IndexedScopeDrcSession::open(unreadable);
    TEST_ASSERT(recovered && recovered->frame_count() == 6 &&
                recovered->damaged_segment_count() == 3 && recovered->has_terminal_gap());
    const auto before_damage = recovered->read_display_frame(2, 8194);
    const auto resumed = recovered->read_display_frame(3, 8194);
    const auto last_complete = recovered->read_display_frame(5, 8194);
    TEST_ASSERT(before_damage && !before_damage->has_gap_before());
    TEST_ASSERT(resumed && resumed->has_gap_before() && resumed->gap_duration_ns == 0);
    TEST_ASSERT(last_complete && !last_complete->has_gap_before());
    std::array<unsigned, 6> visited{};
    TEST_ASSERT(recovered->visit_frames([&](const ScopeDrcWaveform& waveform, bool gap, bool terminal) {
        TEST_ASSERT(waveform.frame < visited.size());
        TEST_ASSERT(gap == (waveform.frame == 3) && terminal == (waveform.frame == 5));
        ++visited[waveform.frame];
        return true;
    }));
    TEST_ASSERT((visited == std::array<unsigned, 6>{3, 2, 3, 3, 2, 3}));

    const auto csv = path.parent_path() / "recover.csv";
    const auto exported = export_scope_drc_csv(unreadable, csv, true);
    TEST_ASSERT(exported && exported->frames == 6 && exported->damaged_segments == 3 && exported->gaps == 2);
    const auto size = std::filesystem::file_size(csv);
    const auto duplicate = export_scope_drc_csv(unreadable, csv, true);
    TEST_ASSERT(!duplicate && duplicate.error() == ScopeDrcError::OutputFailed);
    TEST_ASSERT(std::filesystem::file_size(csv) == size);

    const auto new_csv = path.parent_path() / "not-published.csv";
    std::atomic<bool> cancel_export{true};
    const auto cancelled_export = export_scope_drc_csv(unreadable, new_csv, true, &cancel_export);
    TEST_ASSERT(!cancelled_export && cancelled_export.error() == ScopeDrcError::Cancelled);
    cancel_export = false;
    std::vector<std::size_t> progress;
    const auto mid_export = export_scope_drc_csv(unreadable, new_csv, true, &cancel_export,
        [&](std::size_t written, std::size_t total) {
            TEST_ASSERT(total == 6);
            progress.push_back(written);
            if (written == 1) cancel_export = true;
        });
    TEST_ASSERT(!mid_export && mid_export.error() == ScopeDrcError::Cancelled);
    TEST_ASSERT((progress == std::vector<std::size_t>{0, 1}));
    const auto truncated_export = export_scope_drc_csv(broken_path, new_csv, false);
    TEST_ASSERT(!truncated_export && truncated_export.error() == ScopeDrcError::Truncated);
    TEST_ASSERT(!std::filesystem::exists(new_csv));
    for (const auto& entry : std::filesystem::directory_iterator(path.parent_path()))
        TEST_ASSERT(!entry.path().filename().string().starts_with(".librescope-output-"));
}

int main() {
    std::cout << "=== Teste de Formatos Legados (G06) ===\n";

    run_test("Leitura de Arquivos SQU Originais", test_read_existing_squ_files);
    run_test("Round-Trip de SQU", test_squ_round_trip);
    run_test("Tratamento de Erros de SQU", test_squ_error_handling);
    run_test("Round-Trip de RFC", test_rfc_round_trip);
    run_test("Tratamento de Erros de RFC", test_rfc_error_handling);
    run_test("Exportação Legada TSV / CSV / TXT", test_legacy_tsv_export);
    run_test("Leitura de CSV nativo Scope.exe", test_scope_csv_import);
    run_test("Leitura dos canais SET do Scope.exe", test_scope_set_channels);
    run_test("Variantes DRC de trigger e FFT", test_scope_drc_acquisition_variants);
    run_test("Leitura em blocos das amostras DRC", test_scope_drc_stream);

    std::cout << "=======================================\n";
    std::cout << "Resultado: " << passed_tests << "/" << total_tests << " testes passaram.\n";

    return (passed_tests == total_tests) ? 0 : 1;
}
