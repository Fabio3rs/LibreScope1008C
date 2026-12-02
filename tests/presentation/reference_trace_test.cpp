#include <gtest/gtest.h>
#include <cassert>
#include <iostream>
#include <cmath>
#include <vector>
#include <filesystem>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QUrl>
#include "hantek/dsp/reference_trace.hpp"
#include "hantek/dsp/cursor_system.hpp"
#include "hantek/storage/rfc_format.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;


namespace {
void test_capture_reference_from_channel() {
    std::cout << "[TEST] test_capture_reference_from_channel..." << std::endl;

    core::SampleBatch batch;
    batch.sample_rate_hz = 100'000.0;
    batch.source = core::SignalSource::RecordingReplay;
    batch.host_timestamp_ns = 9'007'199'254'740'993ULL;
    batch.has_discontinuity = true;
    batch.channels[0].resize(2000);

    // 1 kHz senoide, 4V peak-to-peak (amplitude 2V)
    for (size_t i = 0; i < 2000; ++i) {
        double t = static_cast<double>(i) / batch.sample_rate_hz;
        batch.channels[0][i] = static_cast<float>(2.0 * std::sin(2.0 * M_PI * 1000.0 * t));
    }

    core::ChannelTransform transform;
    transform.unit = core::PhysicalUnit::Volts;
    transform.probe_attenuation = 1.0f;

    auto ref = dsp::ReferenceManager::capture_from_channel(0, batch, transform, "REF_CH1");
    assert(ref.name == "REF_CH1");
    assert(ref.size() == 2000);
    assert(!ref.empty());
    assert(ref.sample_rate_hz == 100'000.0);
    assert(ref.unit == core::PhysicalUnit::Volts);
    assert(ref.timing && ref.timing->host_timestamp_ns == batch.host_timestamp_ns);
    assert(ref.timing->gap_before && !ref.timing->gap_duration_ns);
    if (ref.source_description != "Captura de CH1 (RecordingReplay)") {
        throw std::runtime_error("Reference lost replay provenance");
    }

    batch.has_discontinuity = false;
    batch.gap_duration_ns = 123'456;
    const auto timed_gap = dsp::ReferenceManager::capture_from_channel(0, batch, transform);
    assert(timed_gap.timing && timed_gap.timing->gap_before);
    assert(timed_gap.timing->gap_duration_ns == batch.gap_duration_ns);

    batch.time_quality = core::TimeQuality::Unknown;
    const auto untimed = dsp::ReferenceManager::capture_from_channel(0, batch, transform);
    if (untimed.sample_rate_hz != 0.0 || untimed.statistics.freq_valid ||
        untimed.size() != ref.size()) {
        throw std::runtime_error("Reference used an unverified sample clock");
    }

    // Conferir medidas automáticas calculadas na captura
    assert(std::abs(ref.statistics.vpp_volts - 4.0f) < 0.15f);
    assert(std::abs(ref.statistics.max_volts - 2.0f) < 0.15f);
    assert(std::abs(ref.statistics.min_volts - (-2.0f)) < 0.15f);
    assert(ref.statistics.freq_valid);
    assert(std::abs(ref.statistics.estimated_freq_hz - 1000.0f) < 20.0f);

    // Modificar o lote original: ref deve permanecer completamente independente
    batch.channels[0].clear();
    batch.sample_rate_hz = 50'000.0;

    assert(ref.size() == 2000);
    assert(ref.sample_rate_hz == 100'000.0);
    std::cout << "  -> PASSED" << std::endl;
}

void test_rfc_file_round_trip() {
    std::cout << "[TEST] test_rfc_file_round_trip..." << std::endl;

    const std::string tmp_file = "test_roundtrip.rfc";
    std::filesystem::remove(tmp_file);

    dsp::ReferenceTrace original;
    original.name = "CH1_REF";
    original.unit = core::PhysicalUnit::Volts;
    original.nominal_range = core::VoltageRange::Range_20V;
    original.probe_attenuation = 10.0f;
    original.sample_rate_hz = 100'000.0;
    original.samples.resize(1000);

    for (size_t i = 0; i < 1000; ++i) {
        // Sinal de 5V DC com rampa
        original.samples[i] = -5.0f + static_cast<float>(i) * (10.0f / 1000.0f);
    }

    auto save_res = dsp::ReferenceManager::save_rfc_file(original, tmp_file);
    assert(save_res.has_value());

    // Verificar tamanho do arquivo binário RFC: 8 bytes cabeçalho + 1000 * 2 bytes = 2008 bytes
    const auto file_size = std::filesystem::file_size(tmp_file);
    assert(file_size == 8 + 1000 * 2);
    (void)file_size;
    auto gapped = original;
    gapped.samples[17] = std::numeric_limits<float>::quiet_NaN();
    if (dsp::ReferenceManager::save_rfc_file(gapped, tmp_file) ||
        std::filesystem::file_size(tmp_file) != file_size) {
        throw std::runtime_error("RFC accepted a gap or overwrote the existing reference");
    }
    auto current = original;
    current.unit = core::PhysicalUnit::Amperes;
    if (dsp::ReferenceManager::save_rfc_file(current, tmp_file)) {
        throw std::runtime_error(
            "RFC accepted an unrepresentable current reference");
    }

    auto load_res = dsp::ReferenceManager::load_rfc_file(tmp_file, core::VoltageRange::Range_20V, 100'000.0);
    assert(load_res.has_value());

    const auto& loaded = *load_res;
    (void)loaded;
    assert(loaded.size() == 1000);
    assert(loaded.nominal_range == core::VoltageRange::Range_20V);
    assert(loaded.unit == core::PhysicalUnit::Volts);

    // Tolerância de quantização de 12 bits LSB: 20V / 2048 ~= 0.01V
    for (size_t i = 0; i < 1000; ++i) {
        assert(std::abs(loaded.samples[i] - original.samples[i]) < 0.03f);
    }
    if (std::abs(loaded.samples.front() - original.samples.front()) > 0.005f) {
        throw std::runtime_error(
            "RFC round trip changed physical voltage with an attenuated probe");
    }
    auto clipped = original;
    clipped.samples[0] = 100.0f;
    if (dsp::ReferenceManager::save_rfc_file(clipped, tmp_file)) {
        throw std::runtime_error("RFC silently clipped a reference");
    }
    const QTemporaryDir invalid_target;
    assert(invalid_target.isValid());
    if (dsp::ReferenceManager::save_rfc_file(
            original, invalid_target.path().toStdString())) {
        throw std::runtime_error(
            "RFC reported success when publishing to a directory");
    }

    std::filesystem::remove(tmp_file);
    std::cout << "  -> PASSED" << std::endl;
}

void test_rfc_error_handling() {
    std::cout << "[TEST] test_rfc_error_handling..." << std::endl;

    // Arquivo inexistente
    auto load_res = dsp::ReferenceManager::load_rfc_file("non_existent_file_12345.rfc");
    assert(!load_res.has_value());

    // Salvar curva vazia
    dsp::ReferenceTrace empty_ref;
    auto save_res = dsp::ReferenceManager::save_rfc_file(empty_ref, "empty.rfc");
    assert(!save_res.has_value());

    std::cout << "  -> PASSED" << std::endl;
}

void test_load_amr_as_reference() {
    std::cout << "[TEST] test_load_amr_as_reference..." << std::endl;

    const std::string amr_path = "tests/fixtures/triangle.amr";
    if (std::filesystem::exists(amr_path)) {
        auto res = dsp::ReferenceManager::load_from_amr_file(amr_path, 0, 100'000.0);
        assert(res.has_value());
        const auto& ref = *res;
        (void)ref;
        assert(!ref.empty());
        assert(ref.size() == 16); // triangle fixture tem 16 amostras
        assert(ref.statistics.vpp_volts > 0.0f);
        assert(ref.sample_rate_hz == 100'000.0);
        const auto untimed = dsp::ReferenceManager::load_from_amr_file(amr_path, 0);
        assert(untimed && untimed->sample_rate_hz == 0.0);
        assert(untimed->samples == ref.samples && !untimed->statistics.freq_valid);
    } else {
        std::cout << "  (Skipping triangle.amr: fixture not present at relative path)" << std::endl;
    }
    std::cout << "  -> PASSED" << std::endl;
}

void test_cursor_tracking_on_reference() {
    std::cout << "[TEST] test_cursor_tracking_on_reference..." << std::endl;

    // Criar uma curva REF senoidal
    std::vector<float> samples(1000);
    const double rate = 100'000.0;
    for (size_t i = 0; i < 1000; ++i) {
        double t = static_cast<double>(i) / rate;
        samples[i] = static_cast<float>(5.0 * std::sin(2.0 * M_PI * 1000.0 * t));
    }

    // Cursores operando sobre fonte 9 (REF)
    auto readout = dsp::CursorSystem::update(
        dsp::CursorMode::Tracking,
        9, // REF
        core::PhysicalUnit::Volts,
        0.00025, // t1 = 250 µs (pico do seno de 1kHz -> sin(pi/2) = 1.0 -> 5V)
        0.00075, // t2 = 750 µs (vale do seno de 1kHz -> sin(3pi/2) = -1.0 -> -5V)
        0.0, 0.0,
        samples,
        rate);

    assert(readout.mode == dsp::CursorMode::Tracking);
    assert(readout.source_channel == 9);
    assert(readout.dt_valid);
    assert(readout.v1_valid);
    assert(readout.v2_valid);
    assert(readout.dv_valid);

    assert(std::abs(readout.v1 - 5.0f) < 0.1f);
    assert(std::abs(readout.v2 - (-5.0f)) < 0.1f);
    assert(std::abs(readout.dv - (-10.0f)) < 0.2f);
    assert(std::abs(readout.dt_s - 0.0005) < 1e-6);

    std::cout << "  -> PASSED" << std::endl;
}

void test_oscilloscope_controller_reference_lifecycle() {
    std::cout << "[TEST] test_oscilloscope_controller_reference_lifecycle..." << std::endl;

    int argc = 1;
    char* argv[] = { (char*)"test_ref" };
    (void)0;

    presentation::OscilloscopeController controller;
    // The controller starts the simulator, whose thread replaces the displayed
    // batch; stop it so the injected batch below stays the one captured.
    controller.stop();

    // Inicialmente REF desligada e vazia
    assert(!controller.reference().enabled());
    assert(!controller.reference().valid());
    assert(controller.reference().sample_count() == 0);
    assert(controller.reference().measurement("vpp") == "---");

    // Lote de teste simulado em CH0
    core::SampleBatch batch;
    batch.sample_rate_hz = 100'000.0;
    batch.channels[0].resize(1000);
    for (size_t i = 0; i < 1000; ++i) {
        batch.channels[0][i] = 3.3f;
    }
    controller.update_channel_measurements(batch);

    // Capturar CH0 como referência
    controller.reference().capture(0);
    assert(controller.reference().enabled());
    assert(controller.reference().valid());
    assert(controller.reference().sample_count() == 1000);
    assert(controller.reference().name() == "REF");
    assert(controller.reference().measurement("vmean") == "3.30 V");
    controller.reference().capture(1);
    if (controller.reference().sample_count() != 1000 ||
        controller.reference().file_error().isEmpty()) {
        throw std::runtime_error("An empty capture replaced the existing reference or hid the error");
    }
    controller.reference().capture(0);
    if (!controller.reference().file_error().isEmpty()) {
        throw std::runtime_error("A successful capture kept an old error");
    }

    // Modificar volt_div e offset da REF de forma independente
    controller.reference().set_volt_div(2.5);
    controller.reference().set_offset_volts(-1.0);
    assert(std::abs(controller.reference().volt_div() - 2.5) < 1e-6);
    assert(std::abs(controller.reference().offset_volts() - (-1.0)) < 1e-6);

    // Salvar e recarregar via RFC
    const QTemporaryDir temporary;
    const auto rfc_url = QUrl::fromLocalFile(temporary.filePath(QStringLiteral("referência 測試 #%.rfc")));
    assert(!controller.reference().loadRfc(temporary.filePath("missing.rfc")));
    assert(!controller.reference().file_error().isEmpty());
    assert(controller.reference().valid());
    if (!temporary.isValid() ||
        !controller.reference().saveRfc(rfc_url.toString(QUrl::FullyEncoded))) {
        throw std::runtime_error(
            "Could not save RFC through an encoded Unicode URL");
    }
    assert(controller.reference().file_error().isEmpty());

    controller.reference().clear();
    assert(!controller.reference().enabled());
    assert(!controller.reference().valid());
    assert(controller.reference().sample_count() == 0);

    if (!controller.reference().loadRfc(rfc_url.toString(QUrl::FullyEncoded))) {
        throw std::runtime_error(
            "Could not load RFC through an encoded Unicode URL");
    }
    assert(controller.reference().enabled());
    assert(controller.reference().valid());
    assert(controller.reference().sample_count() == 1000);
    assert(controller.reference().measurement("vmean").contains("3.3"));

    // Conferir se cursores podem apontar para fonte 9
    controller.cursors().set_mode(4); // Tracking
    controller.cursors().set_source_index(9); // REF
    controller.cursors().setPosition(1, 0.005, 0.0);
    assert(controller.reference().sample_rate() == 0.0);
    assert(controller.cursors().volt1_readout() == "---");
    assert(controller.reference().loadRfc(rfc_url.toString(QUrl::FullyEncoded), 100'000.0));
    assert(controller.reference().sample_rate() == 100'000.0);
    assert(controller.cursors().volt1_readout().contains("3.3"));

    std::cout << "  -> PASSED" << std::endl;
}

} // namespace

TEST(ReferenceTraceTest, CaptureReferenceFromChannel) {
    test_capture_reference_from_channel();
}

TEST(ReferenceTraceTest, RfcFileRoundTrip) {
    test_rfc_file_round_trip();
}

TEST(ReferenceTraceTest, RfcErrorHandling) {
    test_rfc_error_handling();
}

TEST(ReferenceTraceTest, LoadAmrAsReference) {
    test_load_amr_as_reference();
}

TEST(ReferenceTraceTest, CursorTrackingOnReference) {
    test_cursor_tracking_on_reference();
}

TEST(ReferenceTraceTest, OscilloscopeControllerReferenceLifecycle) {
    test_oscilloscope_controller_reference_lifecycle();
}
