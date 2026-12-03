#include <gtest/gtest.h>
#include <cassert>
#include <iostream>
#include <vector>
#include <cmath>
#include <QCoreApplication>
#include "hantek/automotive/preset_database.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::automotive;


namespace {
void test_preset_database_completeness() {
    std::cout << "[TEST] test_preset_database_completeness..." << std::endl;

    const auto& presets = PresetDatabase::get_all_presets();
    assert(presets.size() == 15);

    for (const auto& p : presets) {
        (void)p;
        assert(!p.id.empty());
        assert(!p.name.empty());
        assert(!p.description.empty());
        assert(!p.help_procedure.empty());
        assert(!p.channel_configs.empty());
        assert(p.channel_configs.size() <= 8);
        assert(p.recommended_channels > 0);
        assert(p.channel_mask() > 0);
        assert(!p.recommended_measurements.empty());
    }

    std::cout << "  -> PASSED: All 15 presets complete and fully configured" << std::endl;
}

void test_preset_resource_path_resolution() {
    std::cout << "[TEST] test_preset_resource_path_resolution..." << std::endl;

    // Caminho vazio
    assert(!PresetDatabase::resolve_reference_path("").has_value());

    // Arquivo inexistente
    assert(!PresetDatabase::resolve_reference_path("arquivo_inexistente_98765.amr").has_value());

    // Se a pasta Hantek1008C/Auto/wfm existe, deve resolver o caminho
    auto res = PresetDatabase::resolve_reference_path("Hantek1008C/Auto/wfm/AM_IGNITION_P_PC.amr");
    if (std::filesystem::exists("Hantek1008C/Auto/wfm/AM_IGNITION_P_PC.amr")) {
        assert(res.has_value());
        assert(std::filesystem::exists(*res));
    }

    std::cout << "  -> PASSED" << std::endl;
}

void test_apply_all_15_presets_to_controller() {
    constexpr double TRIGGER_TOLERANCE_V = 1e-4;
    constexpr int CHANNELS_UNDER_TEST = 8;
    constexpr double SCALE_TOLERANCE_V_PER_DIV = 1e-5;
    constexpr double OFFSET_TOLERANCE_V = 1e-5;
    std::cout << "[TEST] test_apply_all_15_presets_to_controller..." << std::endl;

    int argc = 1;
    char* argv[] = { (char*)"test_preset_app" };
    (void)0;

    presentation::OscilloscopeController controller;

    const auto& presets = PresetDatabase::get_all_presets();

    for (const auto& p : presets) {
        bool ok = controller.applyPreset(QString::fromStdString(p.id));
        (void)ok;
        assert(ok);

        // Validar identificação
        assert(controller.current_preset_name() == QString::fromStdString(p.name));
        assert(controller.diagnostic_text().contains(QString::fromStdString(p.description)));
        assert(controller.diagnostic_text().contains(QString::fromStdString(p.help_procedure)));

        // Validar taxa de amostragem
        int expected_tb = 3;
        for (size_t tb = 0; tb < core::selectable_sample_rates.size(); ++tb) {
            if (core::selectable_sample_rates[tb] == p.sample_rate) {
                expected_tb = static_cast<int>(tb);
                break;
            }
        }
        (void)expected_tb;
        assert(controller.timebase_index() == expected_tb);

        // Validar trigger
        assert(controller.trigger_channel() == p.trigger.channel);
        assert(std::abs(controller.trigger_level() - p.trigger.level_volts) < TRIGGER_TOLERANCE_V);
        int expected_slope = (p.trigger.slope == core::TriggerSlope::Rising) ? 0 : 1;
        (void)expected_slope;
        assert(controller.trigger_slope() == expected_slope);

        // Validar canais
        for (size_t i = 0; i < CHANNELS_UNDER_TEST; ++i) {
            if (i < p.channel_configs.size()) {
                const auto& expected_cfg = p.channel_configs[i];
                (void)expected_cfg;
                assert(controller.isChannelActive(static_cast<int>(i)) == expected_cfg.enabled);
                assert(std::abs(controller.getChannelVoltDiv(static_cast<int>(i)) - expected_cfg.volt_div) <
                       SCALE_TOLERANCE_V_PER_DIV);
                assert(std::abs(controller.getChannelOffset(static_cast<int>(i)) - expected_cfg.offset_volts) <
                       OFFSET_TOLERANCE_V);
            } else {
                assert(!controller.isChannelActive(static_cast<int>(i)));
            }
        }
    }

    std::cout << "  -> PASSED: All 15 presets accurately applied to controller" << std::endl;
}

void test_preset_multi_channel_probe_assignment() {
    std::cout << "[TEST] test_preset_multi_channel_probe_assignment..." << std::endl;

    int argc = 1;
    char* argv[] = { (char*)"test_preset_app" };
    (void)0;

    presentation::OscilloscopeController controller;

    // 1. IGN_PRI_VOLT_CURR: CH1 Tensão (20:1), CH2 Corrente (CC-65)
    assert(controller.applyPreset("IGN_PRI_VOLT_CURR"));
    assert(controller.isChannelActive(0));
    assert(controller.isChannelActive(1));
    assert(!controller.isChannelActive(2));
    assert(controller.getChannelProbe(0).contains("20:1"));
    assert(controller.getChannelProbe(1).contains("CC-65"));

    // 2. ACT_INJECTOR_COMMON_RAIL: 4 canais ativos
    assert(controller.applyPreset("ACT_INJECTOR_COMMON_RAIL"));
    assert(controller.isChannelActive(0));
    assert(controller.isChannelActive(1));
    assert(controller.isChannelActive(2));
    assert(controller.isChannelActive(3));
    assert(!controller.isChannelActive(4));

    // 3. CS_CRANKING_CURR_VOLT: CH1 Tensão Bateria, CH2 Garra Alta Amperagem CC-650
    assert(controller.applyPreset("CS_CRANKING_CURR_VOLT"));
    assert(controller.isChannelActive(0));
    assert(controller.isChannelActive(1));
    assert(controller.getChannelProbe(0).contains("1X"));
    assert(controller.getChannelProbe(1).contains("CC-650"));

    // 4. IGN_SECONDARY_PL: CH1 Sonda HT-25 (kV)
    assert(controller.applyPreset("IGN_SECONDARY_PL"));
    assert(controller.isChannelActive(0));
    assert(!controller.isChannelActive(1));
    assert(controller.getChannelProbe(0).contains("HT-25"));

    std::cout << "  -> PASSED" << std::endl;
}

void test_preset_transactional_rollback() {
    constexpr int INITIAL_TIMEBASE_INDEX = 8; // 4 kSa/s
    constexpr double INITIAL_TRIGGER_LEVEL_V = 3.14;
    constexpr int INITIAL_ACTIVE_CHANNEL_INDEX = 6;
    std::cout << "[TEST] test_preset_transactional_rollback..." << std::endl;

    int argc = 1;
    char* argv[] = { (char*)"test_preset_app" };
    (void)0;

    presentation::OscilloscopeController controller;

    // Configurar estado prévio customizado
    controller.set_timebase_index(INITIAL_TIMEBASE_INDEX);
    controller.set_trigger_channel(2);
    controller.set_trigger_level(INITIAL_TRIGGER_LEVEL_V);
    controller.set_trigger_slope(1); // Falling
    controller.setChannelActive(INITIAL_ACTIVE_CHANNEL_INDEX, true);

    // Tentar aplicar preset inválido
    bool ok = controller.applyPreset("PRESET_INEXISTENTE_XYZ_999");
    (void)ok;
    assert(!ok);

    // Verificar que o estado anterior permaneceu intacto
    assert(controller.timebase_index() == 8);
    assert(controller.trigger_channel() == 2);
    assert(std::abs(controller.trigger_level() - 3.14) < 1e-5);
    assert(controller.trigger_slope() == 1);
    assert(controller.isChannelActive(6));

    std::cout << "  -> PASSED" << std::endl;
}

void test_preset_categories_api() {
    std::cout << "[TEST] test_preset_categories_api..." << std::endl;

    int argc = 1;
    char* argv[] = { (char*)"test_preset_app" };
    (void)0;

    presentation::OscilloscopeController controller;

    auto cats = controller.automotive().getPresetCategories();
    assert(cats.size() == 6);

    auto all_presets = controller.automotive().getPresetsForCategory(0);
    assert(all_presets.size() == 15);

    auto ign_presets = controller.automotive().getPresetsForCategory(1);
    assert(!ign_presets.empty());
    assert(ign_presets.size() == 4); // 4 presets de ignição

    // Verificar campos estruturados no QVariantMap
    auto first = ign_presets[0].toMap();
    assert(first.contains("id"));
    assert(first.contains("name"));
    assert(first.contains("description"));
    assert(first.contains("help_procedure"));
    assert(first.contains("channel_count"));
    assert(first.contains("recommended_measurements"));

    std::cout << "  -> PASSED" << std::endl;
}

} // namespace

TEST(PresetApplicationTest, PresetDatabaseCompleteness) {
    test_preset_database_completeness();
}

TEST(PresetApplicationTest, PresetResourcePathResolution) {
    test_preset_resource_path_resolution();
}

TEST(PresetApplicationTest, ApplyAll15PresetsToController) {
    test_apply_all_15_presets_to_controller();
}

TEST(PresetApplicationTest, PresetMultiChannelProbeAssignment) {
    test_preset_multi_channel_probe_assignment();
}

TEST(PresetApplicationTest, PresetTransactionalRollback) {
    test_preset_transactional_rollback();
}

TEST(PresetApplicationTest, PresetCategoriesApi) {
    test_preset_categories_api();
}
