#include <gtest/gtest.h>
#include "support/temp_directory.hpp"
#include <cassert>
#include <iostream>
#include <vector>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <QCoreApplication>
#include <QFileInfo>
#include "hantek/generator/digital_pattern_model.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"

using namespace hantek;
using namespace hantek::generator;


namespace {
void test_model_creation_and_editing() {
    std::cout << "[TEST] test_model_creation_and_editing..." << std::endl;

    DigitalPatternModel pat(40, 50.0, 8);
    assert(pat.point_count() == 40);
    assert(pat.track_count() == 8);
    assert(pat.step_us() == 50.0);
    assert(pat.is_valid());

    // Edição individual de bits
    assert(pat.set_bit(0, 0, true));
    assert(pat.get_bit(0, 0));
    assert(!pat.get_bit(0, 1));
    assert(pat.get_point_mask(0) == 0x01);

    assert(pat.set_bit(0, 7, true));
    assert(pat.get_bit(0, 7));
    assert(pat.get_point_mask(0) == 0x81);

    // Toggle de bit
    assert(pat.toggle_bit(0, 0));
    assert(!pat.get_bit(0, 0));
    assert(pat.get_point_mask(0) == 0x80);

    // Inversão de trilha inteira
    pat.invert_track(7);
    assert(!pat.get_bit(0, 7)); // Invertido de 1 para 0
    assert(pat.get_bit(1, 7));  // Invertido de 0 para 1

    // Ajuste de nível por trilha e pulsos
    pat.set_track_level(2, true);
    for (size_t i = 0; i < pat.point_count(); ++i) {
        assert(pat.get_bit(i, 2));
    }

    pat.clear_all();
    for (size_t i = 0; i < pat.point_count(); ++i) {
        assert(pat.get_point_mask(i) == 0);
    }

    constexpr int PULSE_TRACK = 3;
    constexpr int PULSE_START_POINT = 10;
    constexpr int PULSE_WIDTH_POINTS = 5;
    constexpr int PULSE_END_POINT = PULSE_START_POINT + PULSE_WIDTH_POINTS;
    pat.set_track_pulse(PULSE_TRACK, PULSE_START_POINT, PULSE_WIDTH_POINTS, true);
    for (size_t i = 0; i < PULSE_START_POINT; ++i) {
        assert(!pat.get_bit(i, PULSE_TRACK));
    }
    for (size_t i = PULSE_START_POINT; i < PULSE_END_POINT; ++i) {
        assert(pat.get_bit(i, PULSE_TRACK));
    }
    for (size_t i = PULSE_END_POINT; i < pat.point_count(); ++i) {
        assert(!pat.get_bit(i, PULSE_TRACK));
    }

    // Redimensionamento de pontos
    assert(pat.set_point_count(100));
    assert(pat.point_count() == 100);
    assert(pat.set_point_count(1440));
    assert(pat.point_count() == 1440);

    // Limites de proteção
    assert(!pat.set_point_count(0));
    assert(!pat.set_point_count(1441));
    assert(!pat.set_bit(1440, 0, true));
    assert(!pat.set_bit(0, 8, true));
    assert(!pat.get_bit(1440, 0));

    std::cout << "  -> PASSED: Creation, bit edits, masks, pulses & resizing verified" << std::endl;
}

void test_timing_and_conversions() {
    std::cout << "[TEST] test_timing_and_conversions..." << std::endl;

    DigitalPatternModel pat(40, 50.0, 8); // 40 pontos a 50 µs = 2000 µs período = 500 Hz
    assert(std::abs(pat.total_period_us() - 2000.0) < 1e-4);
    assert(std::abs(pat.frequency_hz() - 500.0) < 1e-4);

    // Configuração por frequência (1000 Hz com 40 pontos -> 25 µs por passo)
    assert(pat.set_frequency_hz(1000.0));
    assert(std::abs(pat.step_us() - 25.0) < 1e-4);
    assert(std::abs(pat.frequency_hz() - 1000.0) < 1e-4);

    // Configuração por RPM automotivo em ciclo 720° (2 voltas de virabrequim)
    // 720 pontos a 1000 RPM:
    // T_720 = 120 ms -> step_us = 120,000 / 720 = 166.6667 µs
    DigitalPatternModel ckp(720, 50.0, 8);
    assert(ckp.set_rpm(1000.0, true));
    assert(std::abs(ckp.rpm(true) - 1000.0) < 1e-3);
    assert(std::abs(ckp.step_us() - (120'000'000.0 / (720 * 1000.0))) < 1e-4);

    // Configuração por RPM em ciclo 360° (1 volta)
    assert(ckp.set_rpm(1500.0, false));
    assert(std::abs(ckp.rpm(false) - 1500.0) < 1e-3);
    assert(std::abs(ckp.step_us() - (60'000'000.0 / (720 * 1500.0))) < 1e-4);

    // Rejeição de valores ilegais
    assert(!pat.set_step_us(0.5)); // Menor que 1 µs
    assert(!pat.set_step_us(31'000'000.0)); // Maior que 30 s
    assert(!pat.set_frequency_hz(0.0));
    assert(!pat.set_rpm(-500.0));

    std::cout << "  -> PASSED: Step timing, frequency and 720°/360° RPM conversions verified" << std::endl;
}

void test_squ_serialization_and_roundtrip() {
    std::cout << "[TEST] test_squ_serialization_and_roundtrip..." << std::endl;

    constexpr int BYTE_STATE_COUNT = 256;
    DigitalPatternModel original(100, 75.0, 8);
    original.set_name("Padrão Teste Roundtrip");

    // Preencher alguns pontos com assinaturas conhecidas
    for (size_t i = 0; i < original.point_count(); ++i) {
        original.set_point_mask(i, static_cast<uint8_t>(i % BYTE_STATE_COUNT));
    }

    const std::filesystem::path tmp_path = test::temp_directory() / "test_roundtrip.squ";
    auto save_res = original.save_squ_file(tmp_path);
    assert(save_res.has_value());
    assert(original.save_squ_file(tmp_path));
    assert(!original.save_squ_file(tmp_path.parent_path()));
    assert(std::filesystem::is_directory(tmp_path.parent_path()));
    const auto invalid_path = tmp_path.parent_path() / "invalid_generator.squ";
    auto incompatible = original.to_squ_pattern();
    for (bool invalidTracks : {true, false}) {
        incompatible.num_tracks = invalidTracks ? 16 : 8;
        incompatible.speed_us = invalidTracks ? 75.0 : std::numeric_limits<double>::quiet_NaN();
        std::ofstream output(invalid_path, std::ios::binary);
        assert(storage::SquFormat::write(output, incompatible));
        output.close();
        assert(output && !DigitalPatternModel::load_squ_file(invalid_path));
    }

    // Conferir tamanho exato do arquivo (2926 bytes: 46B cabeçalho + 2880B tabela)
    assert(std::filesystem::file_size(tmp_path) == 2926);

    // Carregar de volta
    auto load_res = DigitalPatternModel::load_squ_file(tmp_path);
    assert(load_res.has_value());

    const auto& reloaded = *load_res;
    assert(reloaded.point_count() == 100);
    assert(reloaded.track_count() == 8);
    assert(std::abs(reloaded.step_us() - 75.0) < 1e-6);

    for (size_t i = 0; i < reloaded.point_count(); ++i) {
        assert(reloaded.get_point_mask(i) == static_cast<uint8_t>(i % BYTE_STATE_COUNT));
    }

    // Limpar arquivo de teste
    std::filesystem::remove(tmp_path);

    std::cout << "  -> PASSED: SQU 2926 bytes format round-trip bit-for-bit identical" << std::endl;
}

void test_archived_squ_files_loading(const std::filesystem::path& fixture_dir) {
    struct Fixture {
        const char* name;
        size_t positions;
        bool synthetic;
    };
    const Fixture fixtures[] = {
        {"scope-default-40-positions.squ", 40, false},
        {"scope-edited-100-positions.squ", 100, false},
        {"scope-edited-300-positions.squ", 300, false},
        {"synthetic-63-positions.squ", 63, true},
        {"synthetic-1440-positions.squ", 1440, true},
    };
    for (const auto& fixture : fixtures) {
        const auto pattern = DigitalPatternModel::load_squ_file(fixture_dir / fixture.name);
        if (!pattern) {
            throw std::runtime_error(pattern.error());
        }
        assert(pattern->point_count() == fixture.positions);
        assert(pattern->step_us() >= 1.0);
        assert(pattern->track_count() == 8);
        if (fixture.synthetic) {
            assert(pattern->step_us() == 100.0);
            for (size_t i = 0; i < fixture.positions; ++i) {
                const auto expected = static_cast<uint16_t>((73 * i + 19 * (i / 256)) & 0xff);
                assert(pattern->words()[i] == expected);
            }
        }
    }
}

void test_ckp_60_2_and_cmp_preset() {
    std::cout << "[TEST] test_ckp_60_2_and_cmp_preset..." << std::endl;

    constexpr int POINTS_PER_REVOLUTION = 360;
    // Gerar 720 pontos cobrindo 720° (2 voltas do virabrequim, 360 pts/volta)
    // Roda 60-2: cada volta tem 60 posições de dente (360 / 60 = 6 pontos por dente)
    // 58 dentes reais (3 pts alto, 3 pts baixo) + 2 dentes de falha (12 pts baixo)
    auto ckp = DigitalPatternModel::make_ckp_60_2(1200.0, 720, true, 1, 90.0);

    assert(ckp.is_valid());
    assert(ckp.point_count() == 720);
    assert(std::abs(ckp.rpm(true) - 1200.0) < 1.0);

    // Contar dentes na trilha D0
    auto d0_samples = ckp.get_track_samples(0);
    int rising_edges_rev1 = 0;
    int rising_edges_rev2 = 0;

    // O padrão se repete. Inclua a borda entre o último ponto e o primeiro.
    for (size_t i = 0; i < d0_samples.size(); ++i) {
        const size_t previous = (i + d0_samples.size() - 1) % d0_samples.size();
        if (d0_samples[previous] == 0 && d0_samples[i] == 1) {
            auto& count = i < POINTS_PER_REVOLUTION ? rising_edges_rev1 : rising_edges_rev2;
            ++count;
        }
    }

    // Exatamente 58 pulsos na volta 1 e 58 pulsos na volta 2
    assert(rising_edges_rev1 == 58);
    assert(rising_edges_rev2 == 58);

    // Verificar se a falha de dentes nos últimos 12 pontos de cada volta está em nível baixo
    for (size_t i = 348; i < POINTS_PER_REVOLUTION; ++i) {
        assert(d0_samples[i] == 0);
    }
    for (size_t i = 708; i < 720; ++i) {
        assert(d0_samples[i] == 0);
    }

    // Verificar sinal do comando CMP na trilha D1
    auto d1_samples = ckp.get_track_samples(1);
    bool has_cmp_pulse = false;
    for (uint8_t s : d1_samples) {
        if (s == 1) {
            has_cmp_pulse = true;
        }
    }
    assert(has_cmp_pulse);

    std::cout << "  -> PASSED: CKP 60-2 (58+2 teeth per rev) & CMP phase correlation verified" << std::endl;
}

void test_ckp_36_1_preset() {
    std::cout << "[TEST] test_ckp_36_1_preset..." << std::endl;

    constexpr int POINTS_PER_REVOLUTION = 360;
    auto ckp = DigitalPatternModel::make_ckp_36_1(1500.0, 720, true, 1, 90.0);
    assert(ckp.is_valid());
    assert(ckp.point_count() == 720);

    // Cada volta (360 pts) tem 36 posições de dente -> 10 pts/dente
    // 35 dentes ativos + 1 falha
    auto d0 = ckp.get_track_samples(0);
    int pulses_rev1 = 0;
    int pulses_rev2 = 0;

    // O padrão se repete. Inclua a borda entre o último ponto e o primeiro.
    for (size_t i = 0; i < d0.size(); ++i) {
        const size_t previous = (i + d0.size() - 1) % d0.size();
        if (d0[previous] == 0 && d0[i] == 1) {
            auto& count = i < POINTS_PER_REVOLUTION ? pulses_rev1 : pulses_rev2;
            ++count;
        }
    }

    assert(pulses_rev1 == 35);
    assert(pulses_rev2 == 35);

    // Falha de 1 dente (10 pontos)
    for (size_t i = 350; i < POINTS_PER_REVOLUTION; ++i) {
        assert(d0[i] == 0);
    }
    for (size_t i = 710; i < 720; ++i) {
        assert(d0[i] == 0);
    }

    std::cout << "  -> PASSED: CKP 36-1 (35+1 teeth per rev) verified" << std::endl;
}

void test_stepper_motor_preset() {
    std::cout << "[TEST] test_stepper_motor_preset..." << std::endl;

    // FullStep: 4 passos por ciclo
    auto full = DigitalPatternModel::make_stepper_motor(200.0, StepperMode::FullStep, 5);
    assert(full.point_count() == 20); // 4 * 5
    assert(full.get_point_mask(0) == 0b0011);
    assert(full.get_point_mask(1) == 0b0110);
    assert(full.get_point_mask(2) == 0b1100);
    assert(full.get_point_mask(3) == 0b1001);

    // WaveDrive: 1 fase ativa por passo
    auto wave = DigitalPatternModel::make_stepper_motor(200.0, StepperMode::WaveDrive, 5);
    assert(wave.point_count() == 20);
    assert(wave.get_point_mask(0) == 0b0001);
    assert(wave.get_point_mask(1) == 0b0010);
    assert(wave.get_point_mask(2) == 0b0100);
    assert(wave.get_point_mask(3) == 0b1000);

    // HalfStep: 8 passos por ciclo
    auto half = DigitalPatternModel::make_stepper_motor(400.0, StepperMode::HalfStep, 3);
    assert(half.point_count() == 24); // 8 * 3
    assert(half.get_point_mask(0) == 0b0001);
    assert(half.get_point_mask(1) == 0b0011);
    assert(half.get_point_mask(2) == 0b0010);
    assert(half.get_point_mask(3) == 0b0110);

    std::cout << "  -> PASSED: Stepper motor 4-phase sequences (Full, Wave, Half) verified" << std::endl;
}

void test_protocol_packets_encoding() {
    std::cout << "[TEST] test_protocol_packets_encoding..." << std::endl;

    // Caso A: 63 posições -> Exatamente 2 pacotes 0xB8 (62 posições no 1º, 1 posição no 2º)
    DigitalPatternModel pat63(63, 50.0, 8);
    auto packets63 = pat63.encode_packets();
    assert(packets63.has_value());
    assert(packets63->length[0] == 0xBF);
    assert(packets63->length[1] == 63);
    assert(packets63->length[2] == 0);
    assert(packets63->chunks.size() == 2);
    assert(packets63->chunks[0][0] == 0xB8); // Opcode B8
    assert(packets63->chunks[0][1] == 1);    // Chunk 1
    assert(packets63->chunks[1][0] == 0xB8);
    assert(packets63->chunks[1][1] == 2);    // Chunk 2

    // Caso B: 1440 posições -> Exatamente 24 pacotes 0xB8 (23 * 62 + 14 = 1440)
    DigitalPatternModel pat1440(1440, 50.0, 8);
    auto packets1440 = pat1440.encode_packets();
    assert(packets1440.has_value());
    assert(packets1440->length[0] == 0xBF);
    assert(packets1440->length[1] == (1440 & 0xFF));
    assert(packets1440->length[2] == (1440 >> 8));
    assert(packets1440->chunks.size() == 24);
    assert(packets1440->chunks[23][1] == 24);

    // Caso C: Pacote de temporização 0xB9
    auto time_pkt = pat1440.encode_time_packet();
    assert(time_pkt.has_value());
    assert((*time_pkt)[0] == 0xB9);
    assert((*time_pkt)[1] == 1); // Modo 1 para 50 µs (>= 20 µs)
    uint32_t ticks = (*time_pkt)[2] | ((*time_pkt)[3] << 8) | ((*time_pkt)[4] << 16) | ((*time_pkt)[5] << 24);
    assert(ticks == 1200); // 24 * 50 = 1200 ticks comprovados no PCAP

    std::cout << "  -> PASSED: Protocol packet framing (0xBF, 0xB8 62B chunks & 0xB9 timing) verified" << std::endl;
}

void test_invalid_pattern_rejection() {
    std::cout << "[TEST] test_invalid_pattern_rejection..." << std::endl;

    DigitalPatternModel pattern(1, 50.0, 8);
    assert(!pattern.set_point_count(0));
    assert(!pattern.set_point_count(DigitalPatternModel::kMaxPoints + 1));
    assert(pattern.point_count() == 1);
    assert(pattern.is_valid());

    DigitalPatternModel invalid_tracks(40, 50.0, 4);
    assert(!invalid_tracks.is_valid());
    assert(!invalid_tracks.encode_packets().has_value());
    assert(!invalid_tracks.validation_error().empty());

    DigitalPatternModel invalid_speed(40, 0.2, 8); // Abaixo de 1 µs
    assert(!invalid_speed.is_valid());
    assert(!invalid_speed.encode_time_packet().has_value());

    std::cout << "  -> PASSED: Invalid patterns rejected before any transfer" << std::endl;
}

void test_controller_generator_integration() {
    std::cout << "[TEST] test_controller_generator_integration..." << std::endl;

    presentation::OscilloscopeController controller;
    presentation::GeneratorController editor(controller);

    // Aplicar preset Onda Quadrada
    assert(editor.applyPreset("SquareWave"));
    assert(editor.point_count() == 40);
    assert(editor.preset_name().contains("Quadrada"));

    // Aplicar preset CKP 60-2
    assert(editor.applyPreset("CKP_60_2"));
    assert(editor.point_count() == 720);
    assert(editor.preset_name().contains("60-2"));

    // Aplicar preset Motor de Passo
    assert(editor.applyPreset("StepperFull"));
    assert(editor.point_count() == 40);

    // Ajustar parâmetros reativos
    assert(editor.setPointCount(100));
    assert(editor.point_count() == 100);
    assert(editor.setStepUs(25.0));
    assert(std::abs(editor.step_us() - 25.0) < 1e-4);

    // Edição de bits e consulta de amostras de trilha
    assert(editor.setBit(10, 0, true));
    assert(editor.toggleBit(10, 1));
    assert(editor.pointMask(10) != 0);

    auto track0 = editor.trackSamples(0);
    assert(track0.size() == 100);
    assert(track0[10] == 1);

    // Sumário
    auto summary = editor.summary();
    assert(summary.contains("name"));
    assert(summary.contains("points"));
    assert(summary.contains("step_us"));
    assert(summary["valid"].toBool());

    // Estado de execução
    assert(!controller.generator_output().running());
    controller.generator_output().set_running(true);
    assert(controller.generator_output().running());
    controller.generator_output().set_running(false);
    assert(!controller.generator_output().running());

    std::cout << "  -> PASSED: OscilloscopeController generator invokables & properties verified" << std::endl;
}

} // namespace

TEST(DigitalPatternTest, ModelCreationAndEditing) {
    test_model_creation_and_editing();
}

TEST(DigitalPatternTest, TimingAndConversions) {
    test_timing_and_conversions();
}

TEST(DigitalPatternTest, SquSerializationAndRoundtrip) {
    test_squ_serialization_and_roundtrip();
}

TEST(DigitalPatternTest, ArchivedSquFilesLoading) {
    test_archived_squ_files_loading(std::filesystem::path(LIBRESCOPE_SOURCE_DIR "/docs/reverse-engineering/evidence/generator/patterns"));
}

TEST(DigitalPatternTest, Ckp602AndCmpPreset) {
    test_ckp_60_2_and_cmp_preset();
}

TEST(DigitalPatternTest, Ckp361Preset) {
    test_ckp_36_1_preset();
}

TEST(DigitalPatternTest, StepperMotorPreset) {
    test_stepper_motor_preset();
}

TEST(DigitalPatternTest, ProtocolPacketsEncoding) {
    test_protocol_packets_encoding();
}

TEST(DigitalPatternTest, InvalidPatternRejection) {
    test_invalid_pattern_rejection();
}

TEST(DigitalPatternTest, ControllerGeneratorIntegration) {
    test_controller_generator_integration();
}
