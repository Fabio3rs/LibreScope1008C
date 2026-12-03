#include <gtest/gtest.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <cmath>
#include <vector>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QUrl>
#include "hantek/storage/session_document.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/presentation/generator_controller.hpp"
#include "qml/interface_preferences.hpp"

using namespace hantek;

namespace {
constexpr std::array<uint16_t, 8> session_test_initial_levels{1, 0, 0x1234, 0xffff, 0, 0, 0, 0};

void test_default_session() {
    std::cout << "[TEST] test_default_session..." << std::endl;

    auto doc = storage::SessionDocument::create_default();
    assert(doc.schema_version == storage::SessionDocument::kCurrentSchemaVersion);
    assert(!doc.app_version.empty());
    assert(!doc.timestamp.empty());

    // Aquisição padrão
    assert(doc.acquisition.device == "sim");
    assert(doc.acquisition.mode == "triggered");
    assert(doc.acquisition.timebase_index == 3); // 200 kSa/s
    assert(doc.acquisition.channel_mask == 0x0F); // CH1..CH4

    // Trigger padrão
    assert(doc.trigger.channel == 0);
    assert(doc.trigger.slope == 0); // Rising
    assert(doc.trigger.level_volts == 0.0);
    assert(doc.trigger.pre_trigger_percent == 50);

    // Canais padrão
    for (size_t i = 0; i < 8; ++i) {
        assert(doc.channels[i].active == (i < 4));
        assert(doc.channels[i].volt_div == 1.0);
        assert(doc.channels[i].offset_volts == 0.0);
        assert(!doc.channels[i].inverted);
        assert(doc.channels[i].range == core::VoltageRange::Range_20V);
        assert(doc.channels[i].probe.scale_factor == 1.0F);
        assert(!doc.channel_measurements[i].empty());
    }

    // Ferramentas analíticas e REF desativadas
    assert(!doc.fft.enabled);
    assert(!doc.math.enabled);
    assert(!doc.xy.enabled);
    assert(doc.cursors.mode == 0);
    assert(!doc.reference.enabled);

    // Gerador padrão (parado e seguro)
    assert(!doc.generator.configured);
    assert(!doc.generator.running); // Invariante de segurança
    assert(doc.generator.point_count == 40);
    assert(doc.generator.step_us == 50.0);

    // Preferências padrão
    assert(doc.preferences.theme == "dark");
    assert(doc.preferences.grid_style == "full");
    assert(doc.preferences.grid_intensity == 0.3);
    assert(doc.preferences.show_grid);
    assert(doc.preferences.show_sidebar);
    assert(doc.preferences.language == "pt-BR");

    std::cout << " -> OK" << std::endl;
}

void test_roundtrip_serialization() {
    std::cout << "[TEST] test_roundtrip_serialization..." << std::endl;

    constexpr int REFERENCE_GAP_SAMPLE_INDEX = 2;
    constexpr double REFERENCE_SAMPLE_RATE_HZ = 123456.0;
    constexpr int LONG_REFERENCE_SAMPLES = 40'000;
    constexpr int CKP_PATTERN_POINTS = 720;
    constexpr double GENERATOR_STEP_US = 55.55;
    auto doc = storage::SessionDocument::create_default();
    doc.session_name = "Diagnóstico Injeção e Ignição 4 Cil";
    doc.notes = "Gravação com sensor de rotação CKP e primário de bobina";
    constexpr char escapedNotes[] = " | A\tB\n\"C\"\\D\0E\xe2\x80\xa8" "F\xe2\x80\xa9" "G";
    doc.notes.append(escapedNotes, sizeof(escapedNotes) - 1);

    // Personalizar aquisição
    doc.acquisition.device = "usb";
    doc.acquisition.mode = "triggered";
    doc.acquisition.sample_rate_code = 0x11; // 800 kSa/s
    doc.acquisition.timebase_index = 5;
    doc.acquisition.channel_mask = 0x03; // CH1 e CH2

    // Personalizar trigger
    doc.trigger.channel = 1; // CH2
    doc.trigger.slope = 1; // Falling
    doc.trigger.level_volts = 2.5;
    doc.trigger.pre_trigger_percent = 25;
    doc.trigger.auto_trigger = false;

    // Personalizar canais
    doc.channels[0].volt_div = 5.0;
    doc.channels[0].offset_volts = -2.0;
    doc.channels[0].inverted = true;
    doc.channels[0].probe = calibration::get_standard_probe(calibration::ProbeType::Voltage20X);

    doc.channels[1].volt_div = 0.5;
    doc.channels[1].offset_volts = 1.0;
    doc.channels[1].probe = calibration::get_standard_probe(calibration::ProbeType::CurrentClamp_CC65_10mA);

    // Personalizar FFT
    doc.fft.enabled = true;
    doc.fft.channel = 0;
    doc.fft.window = 2; // Hamming
    doc.fft.scale = 0;  // Linear
    doc.fft.size = 2048;

    // Personalizar Math
    doc.math.enabled = true;
    doc.math.op = 1; // Subtract (A - B)
    doc.math.channel_a = 0;
    doc.math.channel_b = 1;

    // Personalizar XY
    doc.xy.enabled = true;
    doc.xy.channel_x = 0;
    doc.xy.channel_y = 1;
    doc.xy.deskew_seconds = 1.5e-6;

    // Personalizar Cursores
    doc.cursors.mode = 3; // Crosshair
    doc.cursors.source = 1;
    doc.cursors.cursor1_time = 0.002;
    doc.cursors.cursor2_time = 0.008;
    doc.cursors.cursor1_voltage = -1.5;
    doc.cursors.cursor2_voltage = 3.5;

    // Personalizar REF
    doc.reference.enabled = true;
    doc.reference.name = "CURVA_PADRAO_CKP";
    doc.reference.source_description = "CKP Sensor Hall 60-2 Dente Falhado";
    doc.reference.volt_div = 2.0;
    doc.reference.offset_volts = 0.0;
    doc.reference.samples = {0.0F, 1.0F, 2.0F, 3.0F, 4.0F, 5.0F, 0.0F};
    doc.reference.samples[REFERENCE_GAP_SAMPLE_INDEX] = std::numeric_limits<float>::quiet_NaN();
    doc.reference.sample_rate_hz = REFERENCE_SAMPLE_RATE_HZ;
    doc.reference.unit = "kV";
    doc.reference.nominal_range = 2;
    doc.reference.probe_attenuation = 20.0;

    // Personalizar Gerador
    doc.generator.configured = true;
    doc.generator.running = false;
    doc.generator.preset_name = "CKP 60-2 1500 RPM";
    doc.generator.point_count = CKP_PATTERN_POINTS;
    doc.generator.step_us = GENERATOR_STEP_US;
    doc.generator.track_count = 8;
    doc.generator.pattern_bytes.resize(CKP_PATTERN_POINTS, 0x01);
    doc.generator.initial_levels = session_test_initial_levels;

    // Personalizar Preferências
    doc.preferences.theme = "light";
    doc.preferences.grid_style = "cross";
    doc.preferences.grid_intensity = 0.65;
    doc.preferences.show_grid = true;
    doc.preferences.show_sidebar = false;
    doc.preferences.show_measurements = true;
    doc.preferences.language = "en-US";
    doc.preferences.window_width = 1600;
    doc.preferences.window_height = 900;

    // Serializar para JSON
    std::string json_str = doc.to_json_string(true);
    assert(!json_str.empty());
    assert(json_str.find(" | A\\tB\\n\\\"C\\\"\\\\D\\u0000E\\u2028F\\u2029G") != std::string::npos);

    // Desserializar
    auto [opt_restored, res] = storage::SessionDocument::from_json_string(json_str);
    assert(opt_restored.has_value());
    assert(res.success);
    assert(res.error.empty());

    const auto& restored = *opt_restored;
    assert(restored.session_name == doc.session_name);
    assert(restored.notes == doc.notes);
    assert(restored.acquisition.device == "usb");
    assert(restored.acquisition.mode == "triggered");
    assert(restored.acquisition.timebase_index == 5);
    assert(restored.acquisition.channel_mask == 0x03);

    assert(restored.trigger.channel == 1);
    assert(restored.trigger.slope == 1);
    assert(std::abs(restored.trigger.level_volts - 2.5) < 1e-4);
    assert(restored.trigger.pre_trigger_percent == 25);
    assert(!restored.trigger.auto_trigger);

    assert(restored.channels[0].volt_div == 5.0);
    assert(restored.channels[0].offset_volts == -2.0);
    assert(restored.channels[0].inverted);
    assert(restored.channels[0].probe.type == calibration::ProbeType::Voltage20X);

    assert(restored.channels[1].volt_div == 0.5);
    assert(restored.channels[1].offset_volts == 1.0);
    assert(restored.channels[1].probe.type == calibration::ProbeType::CurrentClamp_CC65_10mA);

    assert(restored.fft.enabled);
    assert(restored.fft.window == 2);
    assert(restored.fft.scale == 0);
    assert(restored.fft.size == 2048);

    assert(restored.math.enabled);
    assert(restored.math.op == 1);
    assert(restored.math.channel_a == 0);
    assert(restored.math.channel_b == 1);

    assert(restored.xy.enabled);
    assert(std::abs(restored.xy.deskew_seconds - 1.5e-6) < 1e-9);

    assert(restored.cursors.mode == 3);
    assert(restored.cursors.cursor1_time == 0.002);
    assert(restored.cursors.cursor2_voltage == 3.5);

    assert(restored.reference.enabled);
    assert(restored.reference.name == "CURVA_PADRAO_CKP");
    assert(restored.reference.samples.size() == 7);
    assert(restored.reference.samples[3] == 3.0F);
    if (restored.reference.sample_rate_hz != 123456.0 ||
        restored.reference.samples.size() != 7 ||
        restored.reference.unit != "kV" ||
        restored.reference.nominal_range != 2 ||
        restored.reference.probe_attenuation != 20.0 ||
        !std::isnan(restored.reference.samples[2]) ||
        restored.reference.samples[3] != 3.0F) {
        throw std::runtime_error(
            "Reference session lost its sample grid or gap");
    }
    doc.reference.samples.resize(LONG_REFERENCE_SAMPLES, 1.0F);
    doc.reference.samples.back() = 5.0F;
    const auto [large, large_result] = storage::SessionDocument::from_json_string(doc.to_json_string(false));
    if (!large || large->reference.samples.size() != 40'000 ||
        large->reference.samples.back() != 5.0F) {
        throw std::runtime_error(
            "Reference session truncated the end of the trace");
    }

    assert(restored.generator.configured);
    assert(!restored.generator.running); // Garantido desligado
    assert(restored.generator.preset_name == "CKP 60-2 1500 RPM");
    assert(restored.generator.point_count == 720);
    assert(restored.generator.initial_levels == doc.generator.initial_levels);

    assert(restored.preferences.theme == "light");
    assert(restored.preferences.grid_style == "cross");
    assert(std::abs(restored.preferences.grid_intensity - 0.65) < 1e-4);
    assert(restored.preferences.language == "en-US");
    assert(restored.preferences.window_width == 1600);

    std::cout << " -> OK" << std::endl;
}

void test_generator_safety_never_auto_starts() {
    std::cout << "[TEST] test_generator_safety_never_auto_starts..." << std::endl;

    // Criar um documento JSON malicioso ou simulando que o gerador estava ligado
    std::string malicious_json = R"({
        "schema_version": 1,
        "session_name": "Sessao com Gerador Ligado",
        "generator": {
            "configured": true,
            "running": true,
            "preset_name": "Sinal Perigoso Alta Frequencia",
            "step_us": 10.0,
            "point_count": 100,
            "track_count": 8,
            "pattern_bytes": [1, 2, 3, 4]
        }
    })";

    auto [opt_doc, res] = storage::SessionDocument::from_json_string(malicious_json);
    assert(opt_doc.has_value());
    assert(res.success);

    const auto& doc = *opt_doc;
    assert(doc.generator.configured);
    // REGRA DE SEGURANÇA G32: O gerador DEVE estar desligado!
    assert(!doc.generator.running);

    // Verificar se foi gerado o aviso de segurança no resultado
    bool found_safety_warning = false;
    for (const auto& w : res.warnings) {
        if (w.find("Segurança") != std::string::npos || w.find("gerador") != std::string::npos) {
            found_safety_warning = true;
            break;
        }
    }
    assert(found_safety_warning);
    std::cout << " -> OK (Aviso registrado e saída conservada desligada)" << std::endl;
}

void test_schema_migration_and_compatibility() {
    std::cout << "[TEST] test_schema_migration_and_compatibility..." << std::endl;

    // Caso 1: Documento antigo sem schema_version (legado)
    std::string legacy_json = R"({
        "session_name": "Configuração Legada",
        "acquisition": {
            "device": "sim",
            "timebase_index": 4
        },
        "trigger": {
            "channel": 2,
            "slope": 1,
            "level_volts": 1.25
        }
    })";

    auto [opt_leg, res_leg] = storage::SessionDocument::from_json_string(legacy_json);
    assert(opt_leg.has_value());
    assert(res_leg.success);
    assert(opt_leg->schema_version == 1); // Migrado para versão 1
    assert(opt_leg->acquisition.timebase_index == 4);
    assert(opt_leg->trigger.channel == 2);
    assert(opt_leg->trigger.level_volts == 1.25);
    // Campos ausentes devem ter recebido padrões
    assert(opt_leg->channels[0].volt_div == 1.0);
    assert(!opt_leg->fft.enabled);

    // Caso 2: Documento com schema_version futuro
    std::string future_json = R"({
        "schema_version": 99,
        "app_version": "9.9.0",
        "session_name": "Configuração do Futuro",
        "trigger": {
            "channel": 3,
            "level_volts": 3.3
        },
        "future_field_xyz": 12345
    })";

    auto [opt_fut, res_fut] = storage::SessionDocument::from_json_string(future_json);
    assert(opt_fut.has_value());
    assert(res_fut.success);
    assert(opt_fut->schema_version == 99);
    assert(opt_fut->trigger.channel == 3);
    assert(opt_fut->trigger.level_volts == 3.3);
    assert(!res_fut.warnings.empty()); // Aviso de versão futura emitido

    std::cout << " -> OK" << std::endl;
}

void test_missing_and_partial_sections() {
    std::cout << "[TEST] test_missing_and_partial_sections..." << std::endl;

    // Documento com apenas preferências e dados inválidos para clamping
    std::string partial_json = R"({
        "schema_version": 1,
        "channels": [
            { "volt_div": -5.0, "range": 99 },
            { "active": false }
        ],
        "trigger": {
            "channel": 15,
            "pre_trigger_percent": 150
        },
        "preferences": {
            "theme": "light",
            "grid_intensity": -0.8
        }
    })";

    auto [opt_part, res_part] = storage::SessionDocument::from_json_string(partial_json);
    assert(opt_part.has_value());
    assert(res_part.success);

    const auto& doc = *opt_part;
    // volt_div negativo corrigido para 1.0
    assert(doc.channels[0].volt_div == 1.0);
    // range 99 corrigido para Range_20V
    assert(doc.channels[0].range == core::VoltageRange::Range_20V);
    // CH2 inativo preservado
    assert(!doc.channels[1].active);
    // Canais 3..8 ausentes preenchidos com padrões
    assert(doc.channels[2].volt_div == 1.0);

    // Trigger channel 15 corrigido para 0 (CH1)
    assert(doc.trigger.channel == 0);
    // pre_trigger_percent 150 clampado para 100
    assert(doc.trigger.pre_trigger_percent == 100);

    // Preferences grid_intensity clampado para 0.05
    assert(doc.preferences.grid_intensity == 0.05);
    assert(doc.preferences.theme == "light");

    // Warnings devem listar as correções realizadas
    assert(!res_part.warnings.empty());

    std::cout << " -> OK" << std::endl;
}

void test_corrupted_json_handling() {
    std::cout << "[TEST] test_corrupted_json_handling..." << std::endl;

    // Sintaxe quebrada
    std::string bad_syntax = R"({ "schema_version": 1, "session_name": )";
    auto [opt1, res1] = storage::SessionDocument::from_json_string(bad_syntax);
    assert(!opt1.has_value());
    assert(!res1.success);
    assert(!res1.error.empty());

    // Raiz não é objeto
    std::string not_object = R"([1, 2, 3, 4, 5])";
    auto [opt2, res2] = storage::SessionDocument::from_json_string(not_object);
    assert(!opt2.has_value());
    assert(!res2.success);
    assert(!res2.error.empty());

    // Arquivo inexistente
    auto [opt3, res3] = storage::SessionDocument::load_from_file("caminho_inexistente_12345.json");
    assert(!opt3.has_value());
    assert(!res3.success);
    assert(!res3.error.empty());

    std::cout << " -> OK" << std::endl;
}

void test_file_io_atomic_persistence() {
    std::cout << "[TEST] test_file_io_atomic_persistence..." << std::endl;

    std::string test_dir = "test_session_io_temp";
    std::filesystem::create_directories(test_dir);
    std::string file_path = test_dir + "/sample_session.json";

    auto doc = storage::SessionDocument::create_default();
    doc.session_name = "Arquivo em Disco Teste";
    doc.channels[0].volt_div = 2.0;
    doc.channels[1].volt_div = 0.2;
    doc.preferences.theme = "dark";

    auto save_res = doc.save_to_file(file_path);
    assert(save_res.has_value());
    assert(std::filesystem::exists(file_path));

    auto [opt_loaded, res] = storage::SessionDocument::load_from_file(file_path);
    assert(opt_loaded.has_value());
    assert(res.success);
    assert(opt_loaded->session_name == "Arquivo em Disco Teste");
    assert(opt_loaded->channels[0].volt_div == 2.0);
    assert(opt_loaded->channels[1].volt_div == 0.2);

    // Limpeza
    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK" << std::endl;
}

void test_controller_session_integration() {
    std::cout << "[TEST] test_controller_session_integration..." << std::endl;

    constexpr int SESSION_READER_START_TIMEOUT_MS = 3000;
    constexpr int SESSION_READER_FINISH_TIMEOUT_MS = 8000;
    constexpr double SAVED_GENERATOR_STEP_US = 60.0;
    constexpr auto REFERENCE_HOST_TIMESTAMP_NS = 9'007'199'254'740'993ULL;
    constexpr auto REFERENCE_GAP_DURATION_NS = 123'456ULL;
    (void)0;
    presentation::OscilloscopeController ctrl;
    presentation::GeneratorController ctrl_editor(ctrl);
    QTemporaryDir preferences_dir;
    assert(preferences_dir.isValid());
    const auto preferences_path = preferences_dir.filePath("preferences.ini");

    // 1. Modificar configurações do controlador
    ctrl.setChannelVoltDiv(0, 5.0);
    ctrl.setChannelOffset(0, -1.5);
    ctrl.setChannelInverted(0, true);
    ctrl.setChannelVoltDiv(1, 0.2);
    ctrl.setChannelOffset(1, 0.5);

    ctrl.set_timebase_index(5);
    ctrl.set_trigger_channel(1);
    ctrl.set_trigger_level(2.2);
    ctrl.set_trigger_slope(1); // Falling

    ctrl.spectrum().set_enabled(true);
    ctrl.spectrum().set_channel(1);
    ctrl.spectrum().set_window(2);
    ctrl.math().set_enabled(true);
    ctrl.math().set_operator(1); // Subtract
    ctrl.xy().set_enabled(true);
    ctrl.cursors().set_mode(3); // Crosshair

    ctrl.preferences().set_theme("light");
    ctrl.preferences().set_grid_style("cross");
    ctrl.preferences().set_grid_intensity(0.5);
    ctrl.preferences().set_language("en-US");
    {
        QSettings preferences(preferences_path, QSettings::IniFormat);
        qml::bind_interface_preferences(ctrl, preferences);
        ctrl.preferences().set_show_grid(false);
        preferences.sync();
        assert(preferences.status() == QSettings::NoError);
    }
    {
        presentation::OscilloscopeController fresh;
        presentation::GeneratorController fresh_editor(fresh);
        QSettings preferences(preferences_path, QSettings::IniFormat);
        qml::bind_interface_preferences(fresh, preferences);
        assert(fresh.preferences().theme() == "light");
        assert(fresh.preferences().language() == "en-US");
        assert(!fresh.preferences().show_grid());
    }

    // Configurar gerador e iniciar temporariamente
    QTemporaryDir test_dir;
    assert(test_dir.isValid());
    const auto squ_path = test_dir.filePath("input.squ");
    {
        auto pattern = generator::DigitalPatternModel::make_ckp_60_2().to_squ_pattern();
        pattern.initial_levels = session_test_initial_levels;
        std::ofstream output(QFileInfo(squ_path).filesystemFilePath(), std::ios::binary);
        assert(storage::SquFormat::write(output, pattern));
    }
    const auto beforeImportPoints = ctrl_editor.point_count();
    assert(!ctrl_editor.loadSqu(test_dir.filePath("missing.squ")));
    assert(!ctrl.generator_output().last_error().isEmpty() && ctrl_editor.point_count() == beforeImportPoints);
    assert(ctrl_editor.loadSqu(squ_path));
    assert(ctrl.generator_output().last_error().isEmpty());
    ctrl_editor.setStepUs(SAVED_GENERATOR_STEP_US);
    ctrl.generator_output().set_running(true);
    assert(ctrl.generator_output().running());

    // 2. Salvar sessão em arquivo
    const auto session_path = test_dir.filePath(QStringLiteral("sessão 測試 #%25.json"));
    const auto session_url = QUrl::fromLocalFile(session_path).toString(QUrl::FullyEncoded);

    bool saved = ctrl.saveSession(session_url);
    assert(saved);
    assert(ctrl.saveSession(session_url)); // Replace an existing session atomically.
    assert(!ctrl.saveSession(test_dir.path())); // A directory cannot be replaced by a session.
    assert(ctrl.current_session_file() == session_path);

    // 3. Alterar ou resetar o controlador para padrões
    ctrl.resetToDefaults();
    assert(ctrl.current_session_file().isEmpty());
    assert(ctrl.getChannelVoltDiv(0) == 1.0);
    assert(!ctrl.isChannelInverted(0));
    assert(ctrl.timebase_index() == 3);
    assert(ctrl.trigger_channel() == 0);
    assert(ctrl.trigger_slope() == 0);
    assert(!ctrl.spectrum().enabled());
    assert(!ctrl.math().enabled());
    assert(!ctrl.xy().enabled());
    assert(ctrl.cursors().mode() == 0);
    assert(ctrl.preferences().theme() == "dark");
    assert(ctrl.preferences().grid_style() == "full");
    assert(ctrl.preferences().language() == "pt-BR");
    assert(!ctrl.generator_output().running());

    // 4. Restaurar a sessão salva
    ctrl_editor.applyPreset("ckp60_2");
    assert(ctrl.generator_output().start() && ctrl.generator_output().running());
    QVariantMap restore_res = ctrl.restoreSession(session_url);
    assert(restore_res.value("success").toBool());

    // Verificar restauração fiel de todos os componentes
    assert(ctrl.current_session_file() == session_path);
    assert(ctrl.getChannelVoltDiv(0) == 5.0);
    assert(ctrl.getChannelOffset(0) == -1.5);
    assert(ctrl.isChannelInverted(0));
    assert(ctrl.getChannelVoltDiv(1) == 0.2);
    assert(ctrl.getChannelOffset(1) == 0.5);

    assert(ctrl.timebase_index() == 5);
    assert(ctrl.trigger_channel() == 1);
    assert(ctrl.trigger_slope() == 1);
    assert(std::abs(ctrl.trigger_level() - 2.2) < 1e-4);

    assert(ctrl.spectrum().enabled());
    assert(ctrl.spectrum().channel() == 1);
    assert(ctrl.spectrum().window() == 2);
    assert(ctrl.math().enabled());
    assert(ctrl.math().op() == 1);
    assert(ctrl.xy().enabled());
    assert(ctrl.cursors().mode() == 3);

    assert(ctrl.preferences().theme() == "light");
    assert(ctrl.preferences().grid_style() == "cross");
    assert(std::abs(ctrl.preferences().grid_intensity() - 0.5) < 1e-4);
    assert(ctrl.preferences().language() == "en-US");

    // REGRA DE SEGURANÇA G32: O gerador recupera parâmetros mas FICA DESLIGADO!
    assert(ctrl.generator_output().configured());
    assert(ctrl_editor.step_us() == 60.0);
    assert(!ctrl.generator_output().running());

    // 5. Testar restauração de arquivo inexistente (deve preservar estado utilizável)
    QVariantMap fail_res = ctrl.restoreSession("arquivo_inexistente_9999.json");
    assert(!fail_res.value("success").toBool());
    // O estado do controlador não pode ser destruído por falha de carregamento
    assert(ctrl.getChannelVoltDiv(0) == 5.0);
    assert(ctrl.preferences().theme() == "light");

    // 6. Testar resumo da sessão (getSessionSummary)
    QVariantMap summary = ctrl.getSessionSummary();
    assert(summary.value("sessionFile").toString() == session_path);
    assert(summary.value("theme").toString() == "light");
    assert(summary.value("language").toString() == "en-US");
    assert(summary.value("fftEnabled").toBool());
    assert(summary.value("channels").toList().size() == 8);

    auto reference_session = storage::SessionDocument::create_default();
    reference_session.reference.enabled = true;
    reference_session.reference.sample_rate_hz = 2000.0;
    reference_session.reference.unit = "bar";
    reference_session.reference.timing = dsp::ReferenceTiming{
        core::TimeQuality::InterpolatedOrInferred, REFERENCE_HOST_TIMESTAMP_NS, true, REFERENCE_GAP_DURATION_NS
    };
    reference_session.reference.acquisition =
        dsp::ReferenceAcquisition{1.25F, 2044.0F, 0.01F, -0.5F, true, 800.0};
    reference_session.reference.samples = {
        0.0F, 1.0F, 2.0F, std::numeric_limits<float>::quiet_NaN(), 4.0F};
    reference_session.cursors.mode = 4;
    reference_session.cursors.source = 9;
    reference_session.cursors.cursor1_time = 0.001;
    const auto reference_path = test_dir.filePath(QStringLiteral("referência 測試 #%.json"));
    assert(reference_session.save_to_file(QFileInfo(reference_path).filesystemFilePath()));

    QProcess reader;
    reader.setProcessChannelMode(QProcess::ForwardedChannels);
    reader.start(QCoreApplication::applicationFilePath(), {
        "--verify-restored-session", session_url,
        QUrl::fromLocalFile(reference_path).toString(QUrl::FullyEncoded)
    });
    assert(reader.waitForStarted(SESSION_READER_START_TIMEOUT_MS));
    assert(reader.waitForFinished(SESSION_READER_FINISH_TIMEOUT_MS));
    assert(reader.exitStatus() == QProcess::NormalExit);
    assert(reader.exitCode() == 0);

    std::cout << " -> OK" << std::endl;
}

void verify_restored_session(const QString& session_url, const QString& reference_url) {
    presentation::OscilloscopeController fresh;
    presentation::GeneratorController fresh_editor(fresh);
    fresh.stop();
    assert(fresh.restoreSession(session_url).value("success").toBool());
    assert(fresh.current_session_file() == QUrl(session_url).toLocalFile());
    assert(fresh.getChannelVoltDiv(0) == 5.0);
    assert(fresh.isChannelInverted(0));
    assert(fresh.timebase_index() == 5);
    assert(fresh.spectrum().enabled());
    assert(fresh.preferences().grid_style() == "cross");
    assert(fresh.preferences().language() == "en-US");
    assert(fresh.generator_output().configured());
    assert(fresh_editor.step_us() == 60.0);
    assert(!fresh.generator_output().running());
    {
        const QTemporaryDir directory;
        assert(directory.isValid());
        const auto path = directory.filePath("restored.squ");
        assert(fresh_editor.saveSqu(path));
        std::ifstream input(QFileInfo(path).filesystemFilePath(), std::ios::binary);
        const auto pattern = storage::SquFormat::read(input);
        assert(pattern && pattern->initial_levels == session_test_initial_levels);
    }

    assert(fresh.restoreSession(reference_url).value("success").toBool());
    assert(fresh.current_session_file() == QUrl(reference_url).toLocalFile());
    assert(fresh.reference().sample_rate() == 2000.0);
    assert(fresh.reference().unit() == "bar");
    assert(fresh.cursors().volt1_readout().contains("2.000 bar"));
    fresh.cursors().setPosition(1, 0.0015, 0.0);
    assert(fresh.cursors().volt1_readout() == "---");

    const QTemporaryDir saved_dir;
    assert(saved_dir.isValid());
    const auto saved_path = saved_dir.filePath("restored-reference.json");
    assert(fresh.saveSession(saved_path));
    const auto [saved, result] = storage::SessionDocument::load_from_file(
        QFileInfo(saved_path).filesystemFilePath());
    assert(result.success && saved && saved->reference.acquisition);
    assert(saved->reference.unit == "bar");
    assert(saved->reference.timing);
    assert(saved->reference.timing->quality == core::TimeQuality::InterpolatedOrInferred);
    assert(saved->reference.timing->host_timestamp_ns == 9'007'199'254'740'993ULL);
    assert(saved->reference.timing->gap_before && saved->reference.timing->gap_duration_ns == 123'456ULL);
    const auto& metadata = *saved->reference.acquisition;
    assert(metadata.cal_gain == 1.25F);
    assert(metadata.cal_zero == 2044.0F);
    assert(metadata.v_per_lsb == 0.01F);
    assert(metadata.cal_offset == -0.5F);
    assert(metadata.inverted);
    assert(metadata.channel_skew_ns == 800.0);
}

void test_fft_size_validation() {
    for (double size : {255.0, 256.5, 4097.0, 65537.0, 1e100}) {
        std::vector<std::string> warnings;
        const auto restored = storage::FftSessionConfig::from_json(
            json11::Json::object{{"size", size}}, warnings);
        assert(restored.size == 1024 && warnings.size() == 1);
    }
    for (int size : {256, 65536}) {
        std::vector<std::string> warnings;
        const auto restored = storage::FftSessionConfig::from_json(
            json11::Json::object{{"size", size}}, warnings);
        assert(restored.size == size && warnings.empty());
    }
}

void test_generator_session_geometry() {
    for (int points : {1, 2, 3}) {
        std::vector<std::string> warnings;
        const auto restored = storage::GeneratorSessionConfig::from_json(
            json11::Json::object{{"point_count", points}, {"track_count", 5}}, warnings);
        assert(restored.point_count == points && restored.track_count == 5 && warnings.empty());
    }
    std::vector<std::string> warnings;
    const auto restored = storage::GeneratorSessionConfig::from_json(
        json11::Json::object{{"point_count", 1e100}, {"track_count", 4}}, warnings);
    assert(restored.point_count == 1440 && restored.track_count == 8 && warnings.size() == 1);

    warnings.clear();
    const auto repaired = storage::GeneratorSessionConfig::from_json(json11::Json::object{
        {"point_count", 7},
        {"pattern_bytes", json11::Json::array{1, "invalid", 4, 1e100, 0.5, 255}}
    }, warnings);
    assert((repaired.pattern_bytes == std::vector<uint8_t>{1, 0, 4, 0, 0, 255, 0}));
    assert(warnings.size() == 1);
}

} // namespace

namespace hantek::test {
void verify_restored_session(const QString& session_url, const QString& report_path) {
    ::verify_restored_session(session_url, report_path);
}
}

TEST(SessionDocumentTest, DefaultSession) {
    test_default_session();
}

TEST(SessionDocumentTest, RoundtripSerialization) {
    test_roundtrip_serialization();
}

TEST(SessionDocumentTest, FftSizeValidation) {
    test_fft_size_validation();
}

TEST(SessionDocumentTest, GeneratorSessionGeometry) {
    test_generator_session_geometry();
}

TEST(SessionDocumentTest, GeneratorSafetyNeverAutoStarts) {
    test_generator_safety_never_auto_starts();
}

TEST(SessionDocumentTest, SchemaMigrationAndCompatibility) {
    test_schema_migration_and_compatibility();
}

TEST(SessionDocumentTest, MissingAndPartialSections) {
    test_missing_and_partial_sections();
}

TEST(SessionDocumentTest, CorruptedJsonHandling) {
    test_corrupted_json_handling();
}

TEST(SessionDocumentTest, FileIoAtomicPersistence) {
    test_file_io_atomic_persistence();
}

TEST(SessionDocumentTest, ControllerSessionIntegration) {
    test_controller_session_integration();
}
