#include <iostream>
#include <vector>
#include <cmath>
#include <string>
#include <algorithm>
#include <numeric>
#include <stdexcept>
#include "hantek/dsp/decimation.hpp"
#include "hantek/service/acquisition.hpp"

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

// 1. Pulso unitário (positivo e negativo) preservado em qualquer posição de um buffer de 4.000 pontos
void test_impulse_preservation_across_all_positions() {
    constexpr size_t buffer_size = 4000;
    constexpr size_t target_display_points = 512;
    const std::vector<size_t> test_indices = {
        0, 1, 15, 255, 511, 512, 1000, 1999, 2000, 2999, 3000, 3984, 3998, 3999
    };

    for (size_t idx : test_indices) {
        // Teste de pulso positivo (+8.5 V sobre linha de base 0.0 V)
        std::vector<float> buffer(buffer_size, 0.0f);
        buffer[idx] = 8.5f;

        std::vector<float> output;
        hantek::dsp::decimate_min_max_envelope(buffer, target_display_points, output);

        TEST_ASSERT(output.size() == target_display_points);
        const float max_val = *std::max_element(output.begin(), output.end());
        TEST_ASSERT_NEAR(max_val, 8.5f, 1e-5f);

        // Teste de pulso negativo (-4.2 V sobre linha de base 2.0 V)
        std::fill(buffer.begin(), buffer.end(), 2.0f);
        buffer[idx] = -4.2f;

        hantek::dsp::decimate_min_max_envelope(buffer, target_display_points, output);
        TEST_ASSERT(output.size() == target_display_points);
        const float min_val = *std::min_element(output.begin(), output.end());
        TEST_ASSERT_NEAR(min_val, -4.2f, 1e-5f);
    }
}

// 2. Preservação integral do span temporal configurado
void test_whole_window_time_span_preservation() {
    // 4000 pontos a 100 kHz -> span = 3999 / 100000 = 0.03999 s
    constexpr size_t n_orig = 4000;
    constexpr double rate_orig = 100000.0;
    const double span_orig = static_cast<double>(n_orig - 1) / rate_orig;

    constexpr size_t n_dec = 512;
    const double rate_dec = hantek::dsp::decimated_sample_rate(n_orig, rate_orig, n_dec);
    const double span_dec = static_cast<double>(n_dec - 1) / rate_dec;

    TEST_ASSERT_NEAR(span_orig, span_dec, 1e-12);

    // Variações de tamanho e taxa
    const std::vector<std::pair<size_t, double>> configs = {
        {1000, 1000.0},
        {4000, 2400000.0},
        {10000, 50000.0},
        {32000, 100000.0}
    };

    for (const auto& [n, rate] : configs) {
        const double original_span = static_cast<double>(n - 1) / rate;
        const double dec_rate = hantek::dsp::decimated_sample_rate(n, rate, n_dec);
        const double dec_span = static_cast<double>(n_dec - 1) / dec_rate;
        TEST_ASSERT_NEAR(original_span, dec_span, 1e-12);
    }
}

// 3. Ordem cronológica dentro de cada bucket (evita pulos de fase e zig-zags reversos)
void test_chronological_ordering_no_phase_jumps() {
    constexpr size_t n = 100;
    constexpr size_t target = 10; // 5 buckets, 20 amostras por bucket

    // Rampa estritamente crescente (0 a 99)
    std::vector<float> ramp_up(n);
    for (size_t i = 0; i < n; ++i) ramp_up[i] = static_cast<float>(i);

    std::vector<float> out_up;
    hantek::dsp::decimate_min_max_envelope(ramp_up, target, out_up);
    TEST_ASSERT(out_up.size() == target);
    for (size_t b = 0; b < target / 2; ++b) {
        // Min deve vir antes de Max na rampa crescente
        TEST_ASSERT(out_up[2 * b] < out_up[2 * b + 1]);
    }

    // Rampa estritamente decrescente (99 a 0)
    std::vector<float> ramp_down(n);
    for (size_t i = 0; i < n; ++i) ramp_down[i] = static_cast<float>(n - 1 - i);

    std::vector<float> out_down;
    hantek::dsp::decimate_min_max_envelope(ramp_down, target, out_down);
    TEST_ASSERT(out_down.size() == target);
    for (size_t b = 0; b < target / 2; ++b) {
        // Max deve vir antes de Min na rampa decrescente
        TEST_ASSERT(out_down[2 * b] > out_down[2 * b + 1]);
    }
}

// 4. Transição suave 1:1 quando janela <= target_points
void test_one_to_one_smooth_transition() {
    std::vector<float> small_buffer = {1.0f, 2.5f, -1.2f, 3.4f, 0.0f};
    std::vector<float> output;
    hantek::dsp::decimate_min_max_envelope(small_buffer, 512, output);

    TEST_ASSERT(output.size() == small_buffer.size());
    for (size_t i = 0; i < small_buffer.size(); ++i) {
        TEST_ASSERT_NEAR(output[i], small_buffer[i], 1e-6f);
    }

    // Exatamente igual a target_points
    std::vector<float> exact_buffer(512, 1.23f);
    hantek::dsp::decimate_min_max_envelope(exact_buffer, 512, output);
    TEST_ASSERT(output.size() == 512);
    TEST_ASSERT_NEAR(output[0], 1.23f, 1e-6f);
}

// 5. Integração com decimate_sample_batch e trigger_sample_index
void test_decimate_sample_batch() {
    hantek::core::SampleBatch batch{};
    batch.sample_rate_hz = 100000.0;
    batch.trigger_sample_index = 2000; // Trigger no meio do buffer de 4000
    batch.channels[0].assign(4000, 0.0f);
    batch.channels[0][3999] = 12.0f; // Pulso no último ponto
    batch.channels[1].assign(4000, 1.0f);

    auto decimated = hantek::dsp::decimate_sample_batch(batch, 512);

    TEST_ASSERT(decimated.channels[0].size() == 512);
    TEST_ASSERT(decimated.channels[1].size() == 512);
    // Pulso no último ponto foi preservado
    TEST_ASSERT_NEAR(*std::max_element(decimated.channels[0].begin(), decimated.channels[0].end()), 12.0f, 1e-5f);

    // Span do lote decimado corresponde exatamente ao lote original via taxa decimada
    const double orig_span = 3999.0 / batch.sample_rate_hz;
    const double dec_rate = hantek::dsp::decimated_sample_rate(4000, batch.sample_rate_hz, decimated.channels[0].size());
    const double dec_span = static_cast<double>(decimated.channels[0].size() - 1) / dec_rate;
    TEST_ASSERT_NEAR(orig_span, dec_span, 1e-12);

    // Trigger sample index escalado proporcionalmente (deve estar em ~256)
    TEST_ASSERT(decimated.trigger_sample_index.has_value());
    TEST_ASSERT_NEAR(static_cast<double>(*decimated.trigger_sample_index), 256.0, 1.0);
}

// 6. Integração com a classe Preview
void test_preview_class_whole_window() {
    hantek::service::Preview preview;
    hantek::core::SampleBatch batch{};
    batch.sequence_id = 42;
    batch.timestamp_seconds = 10.5;
    batch.sample_rate_hz = 50000.0;
    batch.channels[0].assign(4000, 0.0f);
    batch.channels[0][3999] = 7.7f; // Pulso no último ponto

    preview.publish(batch);

    // Leitura com limite de 512 pontos (display)
    auto [rev1, snap_display] = preview.read(512, "");
    TEST_ASSERT(snap_display.has_value());
    TEST_ASSERT(snap_display->channels[0].size() == 512);
    // Pulso unitário no final do buffer de 4000 pontos preservado no preview de 512 pontos!
    TEST_ASSERT_NEAR(*std::max_element(snap_display->channels[0].begin(), snap_display->channels[0].end()), 7.7f, 1e-5f);
    // Span preservado via taxa de decimação
    const double expected_span = 3999.0 / 50000.0;
    const double dec_rate = hantek::dsp::decimated_sample_rate(4000, 50000.0, snap_display->channels[0].size());
    const double actual_span = static_cast<double>(snap_display->channels[0].size() - 1) / dec_rate;
    TEST_ASSERT_NEAR(expected_span, actual_span, 1e-12);

    // Leitura sem limite (0) para medições
    auto [rev2, snap_full] = preview.read(0, "");
    TEST_ASSERT(snap_full.has_value());
    TEST_ASSERT(snap_full->channels[0].size() == 4000);
    TEST_ASSERT_NEAR(snap_full->channels[0][3999], 7.7f, 1e-5f);
    TEST_ASSERT_NEAR(snap_full->sample_rate_hz, 50000.0, 1e-9);

    hantek::service::Preview::GapStatus retained_gaps;
    const auto [shared_rev, retained] = preview.share("", &retained_gaps);
    TEST_ASSERT(retained && shared_rev == rev2);
    TEST_ASSERT(preview.share("").second == retained);
    TEST_ASSERT(!preview.share(shared_rev).second);
    batch.sequence_id = 43;
    batch.channels[0].assign(2, -1.0f);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    auto next = preview.share(shared_rev).second;
    while (!next && std::chrono::steady_clock::now() < deadline) {
        preview.publish(batch);
        next = preview.share(shared_rev).second;
        if (!next) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    TEST_ASSERT(next && next->sequence_id == 43 && next->channels[0] == batch.channels[0]);
    TEST_ASSERT(retained->sequence_id == 42 && retained->channels[0].size() == 4000);
    TEST_ASSERT_NEAR(retained->channels[0].back(), 7.7f, 1e-5f);
    preview.begin_usb_recovery(44);
    hantek::service::Preview::GapStatus pending_gaps;
    const auto [pending_rev, emptied] = preview.share("", &pending_gaps);
    TEST_ASSERT(emptied && !emptied->max_voltage_sample_count());
    TEST_ASSERT(!retained_gaps.pending && pending_gaps.pending == 44);
    TEST_ASSERT(!preview.share(pending_rev, &pending_gaps).second && pending_gaps.pending == 44);
    TEST_ASSERT(next->sequence_id == 43 && next->channels[0] == batch.channels[0]);
}

void test_missing_samples_break_reduced_trace() {
    std::vector<float> input(24, 1.0f);
    input[10] = std::numeric_limits<float>::quiet_NaN();
    input[17] = std::numeric_limits<float>::infinity();
    input[22] = 5.0f;
    std::vector<float> output;
    std::vector<size_t> positions;
    hantek::dsp::decimate_min_max_envelope(input, 8, output, &positions);

    TEST_ASSERT(output.size() == 8);
    TEST_ASSERT(positions.size() == output.size());
    TEST_ASSERT(output[0] == 1.0f && output[1] == 1.0f);
    for (size_t i = 2; i < 6; ++i)
        TEST_ASSERT(std::isnan(output[i]));
    TEST_ASSERT(positions[2] == 6 && positions[5] == 17);
    TEST_ASSERT(output[7] == 5.0f && positions[7] == 22);
}

void test_raw_preview_applies_inversion_after_conversion() {
    hantek::service::Preview preview;
    hantek::core::SampleBatch batch;
    batch.raw_channels[2] = {2048, 2548};
    batch.transforms[2].inverted = true;
    batch.transforms[2].unit = hantek::core::PhysicalUnit::Amperes;
    batch.transforms[2].v_per_lsb = 0.00125f;
    batch.transforms[2].cal_gain = 2.0f;
    batch.transforms[2].cal_zero = 2040.0f;
    batch.transforms[2].cal_offset = 0.5f;
    batch.transforms[2].probe_attenuation = 10.0f;
    preview.publish(batch);
    auto [revision, result] = preview.read(0, "");
    TEST_ASSERT(result && result->channels[2].size() == 2);
    TEST_ASSERT(result->transforms[2].unit == hantek::core::PhysicalUnit::Amperes);
    TEST_ASSERT_NEAR(result->channels[2][0], -0.7f, 1e-6f);
    TEST_ASSERT_NEAR(result->channels[2][1], -13.2f, 1e-6f);
    TEST_ASSERT(batch.raw_channels[2][1] == 2548);
}

int main() {
    std::cout << "=== TestPreviewEnvelope (G11) ===\n";
    run_test("test_impulse_preservation_across_all_positions", test_impulse_preservation_across_all_positions);
    run_test("test_whole_window_time_span_preservation", test_whole_window_time_span_preservation);
    run_test("test_chronological_ordering_no_phase_jumps", test_chronological_ordering_no_phase_jumps);
    run_test("test_one_to_one_smooth_transition", test_one_to_one_smooth_transition);
    run_test("test_decimate_sample_batch", test_decimate_sample_batch);
    run_test("test_preview_class_whole_window", test_preview_class_whole_window);
    run_test("test_missing_samples_break_reduced_trace", test_missing_samples_break_reduced_trace);
    run_test("test_raw_preview_applies_inversion_after_conversion", test_raw_preview_applies_inversion_after_conversion);

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
