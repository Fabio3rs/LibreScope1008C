#include <iostream>
#include <vector>
#include <string>
#include <cmath>
#include <stdexcept>
#include <cassert>
#include <bit>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/protocol/calibration.hpp"
#include "hantek/protocol/packets.hpp"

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
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + \
                                     " (got " + std::to_string(a) + " vs " + std::to_string(b) + ") at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

// 1. Catálogo e especificações completas de pontas e transdutores
void test_probe_catalog_and_specs() {
    using namespace hantek::calibration;
    using namespace hantek::core;

    const auto& catalog = standard_probes();
    TEST_ASSERT(catalog.size() >= 10);

    // 1X
    auto p1x = get_standard_probe(ProbeType::Voltage1X);
    TEST_ASSERT(p1x.scale_factor == 1.0f);
    TEST_ASSERT(p1x.unit == PhysicalUnit::Volts);
    TEST_ASSERT(!p1x.is_current_clamp);
    TEST_ASSERT(!p1x.is_high_voltage);

    // 10X
    auto p10x = get_standard_probe(ProbeType::Voltage10X);
    TEST_ASSERT(p10x.scale_factor == 10.0f);
    TEST_ASSERT(p10x.unit == PhysicalUnit::Volts);

    // 20:1 HT-201 (Atenuador automotivo essencial para primário de ignição e bicos)
    auto p20x = get_standard_probe(ProbeType::Voltage20X);
    TEST_ASSERT(p20x.scale_factor == 20.0f);
    TEST_ASSERT(p20x.unit == PhysicalUnit::Volts);
    TEST_ASSERT(p20x.max_physical_range == 400.0f);

    // Pinça CC-65 (escala 10 mA/mV = 100 mV/A -> 10 A/V)
    auto cc65_10 = get_standard_probe(ProbeType::CurrentClamp_CC65_10mA);
    TEST_ASSERT(cc65_10.scale_factor == 10.0f);
    TEST_ASSERT(cc65_10.unit == PhysicalUnit::Amperes);
    TEST_ASSERT(cc65_10.is_current_clamp);

    // Pinça CC-65 (escala 100 mA/mV = 10 mV/A -> 100 A/V)
    auto cc65_100 = get_standard_probe(ProbeType::CurrentClamp_CC65_100mA);
    TEST_ASSERT(cc65_100.scale_factor == 100.0f);
    TEST_ASSERT(cc65_100.unit == PhysicalUnit::Amperes);
    TEST_ASSERT(cc65_100.is_current_clamp);

    // Pinça CC-650 (1 A/mV -> 1000 A/V)
    auto cc650_1a = get_standard_probe(ProbeType::CurrentClamp_CC650_1A);
    TEST_ASSERT(cc650_1a.scale_factor == 1000.0f);
    TEST_ASSERT(cc650_1a.unit == PhysicalUnit::Amperes);
    TEST_ASSERT(cc650_1a.is_current_clamp);

    // Secundária HT-25 (10.000:1 -> kV)
    auto ht25 = get_standard_probe(ProbeType::SecondaryIgnition_HT25);
    TEST_ASSERT(ht25.scale_factor == 10000.0f);
    TEST_ASSERT(ht25.unit == PhysicalUnit::Kilovolts);
    TEST_ASSERT(ht25.is_high_voltage);

    // Mapeamento de strings
    TEST_ASSERT(probe_type_from_string("1X") == ProbeType::Voltage1X);
    TEST_ASSERT(probe_type_from_string("10X") == ProbeType::Voltage10X);
    TEST_ASSERT(probe_type_from_string("20:1") == ProbeType::Voltage20X);
    TEST_ASSERT(probe_type_from_string("cc65-100") == ProbeType::CurrentClamp_CC65_100mA);
    TEST_ASSERT(probe_type_from_string("ht25") == ProbeType::SecondaryIgnition_HT25);
}

// 2. Transformação física direta estrita (ADC raw -> grandeza física)
void test_direct_physical_transform_pipeline() {
    using namespace hantek::calibration;
    using namespace hantek::core;

    // Caso A: Ponta 1X nominal em Range_20V (v_per_lsb = 0.010 V/LSB, zero 2048)
    auto prof_1x = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    TEST_ASSERT_NEAR(prof_1x.raw_to_physical(2048), 0.0f, 1e-4f);
    TEST_ASSERT_NEAR(prof_1x.raw_to_physical(2548), 5.0f, 1e-4f);   // +500 counts * 0.010 = +5.0 V
    TEST_ASSERT_NEAR(prof_1x.raw_to_physical(1548), -5.0f, 1e-4f);  // -500 counts * 0.010 = -5.0 V

    // Caso B: Ponta 10X nominal em Range_20V
    auto prof_10x = CalibrationProfile::make_nominal(1, VoltageRange::Range_20V, ProbeType::Voltage10X);
    TEST_ASSERT_NEAR(prof_10x.raw_to_physical(2048), 0.0f, 1e-4f);
    TEST_ASSERT_NEAR(prof_10x.raw_to_physical(2548), 50.0f, 1e-3f);  // +5.0 V * 10 = +50.0 V

    // Caso C: Atenuador automotivo 20:1 (HT-201) em Range_20V
    // Monitoramento de primário de ignição: pico de indução de 300 V
    auto prof_20x = CalibrationProfile::make_nominal(2, VoltageRange::Range_20V, ProbeType::Voltage20X);
    TEST_ASSERT_NEAR(prof_20x.raw_to_physical(2548), 100.0f, 1e-3f); // +5.0 V * 20 = +100.0 V
    // 300 V / 20 = 15 V na entrada BNC -> 15 V / 0.010 = 1500 contagens acima de 2048 -> raw 3548
    TEST_ASSERT_NEAR(prof_20x.raw_to_physical(3548), 300.0f, 1e-3f);

    // Caso D: Canal invertido
    auto prof_inv = CalibrationProfile::make_nominal(3, VoltageRange::Range_20V, ProbeType::Voltage1X, /*inverted=*/true);
    TEST_ASSERT_NEAR(prof_inv.raw_to_physical(2548), -5.0f, 1e-4f);  // Inverte sinal para -5.0 V
    TEST_ASSERT_NEAR(prof_inv.raw_to_physical(1548), 5.0f, 1e-4f);   // Inverte sinal para +5.0 V

    // Caso E: Pinça de corrente CC-65 (100 mA/mV = 100 A/V) em Range_400mV (v_per_lsb = 0.0002 V/LSB)
    auto prof_clamp = CalibrationProfile::make_nominal(4, VoltageRange::Range_400mV, ProbeType::CurrentClamp_CC65_100mA);
    // +250 counts * 0.0002 V = 0.050 V no BNC * 100 A/V = +5.0 A
    TEST_ASSERT_NEAR(prof_clamp.raw_to_physical(2048 + 250), 5.0f, 1e-3f);

    // Caso F: Pinça de corrente com tara do usuário (user_zero_offset = -0.30 A)
    prof_clamp.user_zero_offset = -0.30f;
    TEST_ASSERT_NEAR(prof_clamp.raw_to_physical(2048 + 250), 4.70f, 1e-3f);
    TEST_ASSERT_NEAR(prof_clamp.raw_to_physical(2048), -0.30f, 1e-3f);

    // Caso G: Sonda de ignição secundária HT-25 (10.000:1) em Range_2V5 (v_per_lsb = 0.00125 V/LSB)
    auto prof_sec = CalibrationProfile::make_nominal(5, VoltageRange::Range_2V5, ProbeType::SecondaryIgnition_HT25);
    // Disparo de faísca de 15 kV: 15.000 V / 10.000 = 1.5 V no BNC -> 1.5 / 0.00125 = 1200 contagens acima de 2048
    TEST_ASSERT_NEAR(prof_sec.raw_to_physical(2048 + 1200), 15000.0f, 1e-1f);
}

// 3. Conversão inversa e mapeamento físico de trigger (físico -> ADC / DAC 0xAB)
void test_inverse_transform_and_trigger_mapping() {
    using namespace hantek::calibration;
    using namespace hantek::core;

    // Caso A: Disparo de tensão direta 1X a +5.0 V em Range_20V, borda Rising
    auto prof_1x = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    auto trig_res1 = prof_1x.transform_trigger(5.0f, TriggerSlope::Rising);
    TEST_ASSERT(trig_res1.adc_code == 2548);
    TEST_ASSERT(trig_res1.effective_slope == TriggerSlope::Rising);
    TEST_ASSERT(!trig_res1.clamped);
    TEST_ASSERT_NEAR(trig_res1.effective_physical_level, 5.0f, 0.01f);

    // Caso B: Canal invertido com disparo solicitado em +5.0 V, borda Rising
    // Na tela o usuário quer borda de subida passando em +5 V.
    // Como o sinal está invertido, o conversor A/D precisa detectar borda de descida (Falling) em -5 V!
    auto prof_inv = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X, /*inverted=*/true);
    auto trig_res2 = prof_inv.transform_trigger(5.0f, TriggerSlope::Rising);
    TEST_ASSERT(trig_res2.adc_code == 1548); // 2048 - 500 = 1548 (-5.0 V no hardware)
    TEST_ASSERT(trig_res2.effective_slope == TriggerSlope::Falling); // Inverte inclinação!
    TEST_ASSERT(!trig_res2.clamped);
    TEST_ASSERT_NEAR(trig_res2.effective_physical_level, 5.0f, 0.01f);

    // Caso C: Atenuador 20:1 automotivo com disparo em +60.0 V (abertura de bico injetor)
    auto prof_20x = CalibrationProfile::make_nominal(1, VoltageRange::Range_20V, ProbeType::Voltage20X);
    auto trig_res3 = prof_20x.transform_trigger(60.0f, TriggerSlope::Rising);
    // 60 V / 20 = 3.0 V no BNC -> 3.0 / 0.010 = 300 contagens -> 2048 + 300 = 2348
    TEST_ASSERT(trig_res3.adc_code == 2348);
    TEST_ASSERT(trig_res3.effective_slope == TriggerSlope::Rising);
    TEST_ASSERT(!trig_res3.clamped);
    TEST_ASSERT_NEAR(trig_res3.effective_physical_level, 60.0f, 0.1f);

    // Caso D: Pinça CC-65 com disparo em +12.0 A em Range_400mV
    auto prof_clamp = CalibrationProfile::make_nominal(2, VoltageRange::Range_400mV, ProbeType::CurrentClamp_CC65_100mA);
    auto trig_res4 = prof_clamp.transform_trigger(12.0f, TriggerSlope::Rising);
    // 12 A / 100 A/V = 0.120 V no BNC -> 0.120 / 0.0002 = 600 contagens -> 2048 + 600 = 2648
    TEST_ASSERT(trig_res4.adc_code == 2648);
    TEST_ASSERT(!trig_res4.clamped);
    TEST_ASSERT_NEAR(trig_res4.effective_physical_level, 12.0f, 0.05f);

    // Caso E: Saturação / Clamping superior: trigger solicitado acima do range dinâmico
    // Solicita trigger em +35.0 V na faixa de +-20 V (máximo ~20.47 V)
    auto trig_clamp_hi = prof_1x.transform_trigger(35.0f, TriggerSlope::Rising);
    TEST_ASSERT(trig_clamp_hi.clamped);
    TEST_ASSERT(trig_clamp_hi.adc_code == 4095); // Limitado ao topo do ADC
    TEST_ASSERT_NEAR(trig_clamp_hi.effective_physical_level, 20.47f, 0.02f);

    // Caso F: Saturação / Clamping inferior: trigger solicitado abaixo de -20 V
    auto trig_clamp_lo = prof_1x.transform_trigger(-50.0f, TriggerSlope::Falling);
    TEST_ASSERT(trig_clamp_lo.clamped);
    TEST_ASSERT(trig_clamp_lo.adc_code == 0); // Limitado à base do ADC
    TEST_ASSERT_NEAR(trig_clamp_lo.effective_physical_level, -20.48f, 0.02f);

    // Caso G: Integração com protocolo packets.hpp
    auto tf = prof_1x.to_transform();
    auto code_opt = hantek::protocol::trigger_level_code(tf, 5.0f);
    TEST_ASSERT(code_opt.has_value());
    TEST_ASSERT(*code_opt == 2548);
    auto eff_slope = hantek::protocol::effective_trigger_slope(tf, TriggerSlope::Rising);
    TEST_ASSERT(eff_slope == TriggerSlope::Rising);

    auto tf_inv = prof_inv.to_transform();
    auto eff_slope_inv = hantek::protocol::effective_trigger_slope(tf_inv, TriggerSlope::Rising);
    TEST_ASSERT(eff_slope_inv == TriggerSlope::Falling);
}

// 4. Perfil de fábrica da EEPROM vs Perfil nominal e rastreabilidade
void test_factory_eeprom_vs_nominal_profiles() {
    using namespace hantek::calibration;
    using namespace hantek::core;
    using namespace hantek::protocol;

    ParsedCalibration cal{};
    // Hardware físico real: canal 0, range 3 (20V) possui zero_offset = 1980 e divisor calibrado = 505 (gain = 513/505 = 1.01584)
    cal.zero_table.words[24] = 1980; // grupo 3 (offsets 20V)
    cal.zero_table.words[56] = 505;  // grupo 7 (divisores 20V)

    auto fact_prof = CalibrationProfile::make_factory(cal, 0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    TEST_ASSERT(fact_prof.source == CalibrationSource::FactoryEeprom);
    TEST_ASSERT(fact_prof.zero_offset_adc == 1980.0f);
    TEST_ASSERT_NEAR(fact_prof.gain_correction, 513.0f / 505.0f, 1e-4f);

    // No ponto de zero real (1980 contagens), a leitura física é exatamente 0.0 V
    TEST_ASSERT_NEAR(fact_prof.raw_to_physical(1980), 0.0f, 1e-5f);
    // Em 2048 contagens nominais, a leitura física reflete o offset real do hardware
    TEST_ASSERT(fact_prof.raw_to_physical(2048) > 0.0f);

    // Comparação com perfil nominal
    auto nom_prof = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    TEST_ASSERT(nom_prof.source == CalibrationSource::Nominal);
    TEST_ASSERT(nom_prof.zero_offset_adc == 2048.0f);
    TEST_ASSERT(nom_prof.gain_correction == 1.0f);
}

// 5. Serialização, persistência e reprodução exata de metadados de sessão
void test_profile_serialization_and_session_reproduction() {
    using namespace hantek::calibration;
    using namespace hantek::core;

    auto original_prof = CalibrationProfile::make_user_custom(
        "automotive_starter_current_v2",
        1,
        VoltageRange::Range_400mV,
        get_standard_probe(ProbeType::CurrentClamp_CC650_100mA),
        2012.0f, // Zero fino ajustado
        1.025f,  // Ganho fino ajustado
        -0.45f,  // Tara física da pinça (-0.45 A)
        false    // Não invertido
    );

    // Serializa para JSON
    auto json_val = original_prof.to_json();
    std::string json_dump = json_val.dump();
    TEST_ASSERT(!json_dump.empty());

    // Desserializa a partir do JSON gravado na sessão
    std::string err;
    auto parsed_json = json11::Json::parse(json_dump, err);
    TEST_ASSERT(err.empty());
    auto restored_prof_res = CalibrationProfile::from_json(parsed_json);
    TEST_ASSERT(restored_prof_res.has_value());
    const auto& restored = *restored_prof_res;

    // Validação estrita de todos os coeficientes
    TEST_ASSERT(restored.profile_id == "automotive_starter_current_v2");
    TEST_ASSERT(restored.source == CalibrationSource::UserCustom);
    TEST_ASSERT(restored.channel == 1);
    TEST_ASSERT(restored.range == VoltageRange::Range_400mV);
    TEST_ASSERT(restored.probe.type == ProbeType::CurrentClamp_CC650_100mA);
    TEST_ASSERT(restored.probe.unit == PhysicalUnit::Amperes);
    TEST_ASSERT(restored.zero_offset_adc == 2012.0f);
    // Compare stored float bits so x87 excess precision cannot change the result.
    TEST_ASSERT(std::bit_cast<uint32_t>(restored.gain_correction) ==
                std::bit_cast<uint32_t>(original_prof.gain_correction));
    TEST_ASSERT(std::bit_cast<uint32_t>(restored.user_zero_offset) ==
                std::bit_cast<uint32_t>(original_prof.user_zero_offset));

    // Amostra de teste produz exatamente o mesmo resultado antes e depois da serialização
    RawSample sample = 2300;
    float phys_orig = original_prof.raw_to_physical(sample);
    float phys_restored = restored.raw_to_physical(sample);
    TEST_ASSERT_NEAR(phys_orig, phys_restored, 1e-6f);
}

// 6. Reprocessamento explícito não-destrutivo preservando dados brutos originais
void test_non_destructive_reprocessing() {
    using namespace hantek::calibration;
    using namespace hantek::core;

    SampleBatch original_batch{};
    original_batch.sequence_id = 42;
    original_batch.sample_rate_hz = 200000.0;
    original_batch.raw_channels[0] = {2048, 2248, 2548, 3048, 1548};
    auto prof_1x = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage1X);
    original_batch.transforms[0] = prof_1x.to_transform();
    original_batch.channels[0].resize(original_batch.raw_channels[0].size());
    for (size_t i = 0; i < original_batch.raw_channels[0].size(); ++i) {
        original_batch.channels[0][i] = prof_1x.raw_to_physical(original_batch.raw_channels[0][i]);
    }

    // Perfil novo: ponta 20:1 automotiva com inversão
    auto prof_20x_inv = CalibrationProfile::make_nominal(0, VoltageRange::Range_20V, ProbeType::Voltage20X, /*inverted=*/true);

    // Reprocessamento explícito
    auto reprocessed = reprocess_batch_with_profile(original_batch, 0, prof_20x_inv);

    // 1. Dados brutos (ADC) permanecem idênticos e inalterados
    TEST_ASSERT(original_batch.raw_channels[0] == reprocessed.raw_channels[0]);
    TEST_ASSERT(original_batch.raw_channels[0].size() == 5);

    // 2. Lote original preserva seus valores de 1X
    TEST_ASSERT_NEAR(original_batch.channels[0][2], 5.0f, 1e-4f); // 2548 -> +5.0 V

    // 3. Lote reprocessado reflete o novo perfil físico (20:1 invertido: 5.0 V * 20 * (-1) = -100.0 V)
    TEST_ASSERT_NEAR(reprocessed.channels[0][2], -100.0f, 1e-3f);
    TEST_ASSERT(reprocessed.transforms[0].probe_attenuation == 20.0f);
    TEST_ASSERT(reprocessed.transforms[0].inverted);
}

int main() {
    std::cout << "=== TestProbeAndCalibrationProfiles (G13) ===\n";
    run_test("test_probe_catalog_and_specs", test_probe_catalog_and_specs);
    run_test("test_direct_physical_transform_pipeline", test_direct_physical_transform_pipeline);
    run_test("test_inverse_transform_and_trigger_mapping", test_inverse_transform_and_trigger_mapping);
    run_test("test_factory_eeprom_vs_nominal_profiles", test_factory_eeprom_vs_nominal_profiles);
    run_test("test_profile_serialization_and_session_reproduction", test_profile_serialization_and_session_reproduction);
    run_test("test_non_destructive_reprocessing", test_non_destructive_reprocessing);

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
