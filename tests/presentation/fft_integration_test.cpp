#include <gtest/gtest.h>
#include <chrono>
#include <iostream>
#include <QFutureWatcher>
#include <vector>
#include <cmath>
#include <numbers>
#include <cassert>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include "hantek/core/samples.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "fixtures/pcap_batch47_fixture.hpp"

using namespace hantek;
using namespace hantek::dsp;
using namespace hantek::core;


namespace {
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
        const auto difference = std::abs((a) - (b)); \
        if (!(difference <= (eps))) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| = " + \
                                     std::to_string(difference) + " (tolerance " + std::to_string(eps) + ")" + \
                                     " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

} // namespace

// 1. Exatidão da frequência de pico em senoide analítica
void test_archived_ch1_frequency_axis() {
    constexpr size_t n = 256;
    constexpr double rate = 100'000.0;
    constexpr int CAPTURED_BANK_SCANS = 250;
    constexpr int CAPTURED_SCAN_BYTES = 16;
    std::vector<float> samples(n);
    for (size_t i = 0; i < n; ++i) {
        const auto& bank = i < CAPTURED_BANK_SCANS ? hantek::test::kBatch47Bank2 : hantek::test::kBatch47Bank3;
        const auto offset = (i % CAPTURED_BANK_SCANS) * CAPTURED_SCAN_BYTES;
        const int adc = (bank[offset] | (bank[offset + 1] << 8)) & 0x0FFF;
        samples[i] = (adc - 2048) / 2048.0F;
    }
    const auto result = FftProcessor::compute(samples, rate, FftWindowType::Rectangular,
                                              FftScaleType::Linear, n);
    TEST_ASSERT(result.valid && result.magnitudes.size() == n / 2 + 1);
    TEST_ASSERT_NEAR(result.frequency_step, rate / n, 1e-9);
    TEST_ASSERT_NEAR(result.nyquist_frequency, rate / 2, 1e-9);
    TEST_ASSERT_NEAR(result.peak_frequency, 3 * rate / n, 1e-9);
    // Direct DFT of the normalized ADC codes in the archived waveform corpus.
    TEST_ASSERT_NEAR(result.magnitudes[3], 0.03952334278078405, 1e-6);
}

void test_fft_sine_peak_frequency_accuracy() {
    constexpr double rate = 50'000.0;
    // 3125 Hz corresponde exatamente ao bin 128 (128 * 50000 / 2048 = 3125 Hz)
    constexpr double freq = 3125.0;
    constexpr size_t n = 2048;

    std::vector<float> sine(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        sine[i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * freq * t));
    }

    auto res = FftProcessor::compute(sine, rate, FftWindowType::Hanning, FftScaleType::Linear, n);
    TEST_ASSERT(res.valid);
    TEST_ASSERT(res.magnitudes.size() == 1025);
    TEST_ASSERT_NEAR(res.nyquist_frequency, 25'000.0, 1e-4);

    // Resolução por bin: 50000 / 2048 = 24.414 Hz
    TEST_ASSERT_NEAR(res.frequency_step, 50'000.0 / 2048.0, 1e-4);
    // Pico deve coincidir exatamente com 3125 Hz (dentro de 1 bin)
    TEST_ASSERT_NEAR(res.peak_frequency, 3125.0, res.frequency_step);
    // Em escala linear normalizada, magnitude do pico de senoide de 1Vpk em bin exato deve ser ~1.0
    TEST_ASSERT_NEAR(res.peak_magnitude, 1.0, 0.05);
}

// 2. Comparação de vazamento espectral entre janelas (Rectangular vs Hanning vs Blackman)
void test_fft_window_spectral_leakage_comparison() {
    constexpr double rate = 50'000.0;
    // Frequência não-múltipla exata do bin para forçar espalhamento espectral
    constexpr double freq = 1234.5;
    constexpr size_t n = 1024;

    std::vector<float> sine(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        sine[i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * freq * t));
    }

    auto res_rect = FftProcessor::compute(sine, rate, FftWindowType::Rectangular, FftScaleType::Decibels, n);
    auto res_hann = FftProcessor::compute(sine, rate, FftWindowType::Hanning, FftScaleType::Decibels, n);
    auto res_blackman = FftProcessor::compute(sine, rate, FftWindowType::Blackman, FftScaleType::Decibels, n);

    TEST_ASSERT(res_rect.valid && res_hann.valid && res_blackman.valid);

    // Ambas identificam o pico em torno de 1234.5 Hz
    TEST_ASSERT_NEAR(res_rect.peak_frequency, 1234.5, res_rect.frequency_step * 1.5);
    TEST_ASSERT_NEAR(res_hann.peak_frequency, 1234.5, res_hann.frequency_step * 1.5);
    TEST_ASSERT_NEAR(res_blackman.peak_frequency, 1234.5, res_blackman.frequency_step * 1.5);

    // Avalia o piso de ruído / vazamento 15 bins afastado do pico
    constexpr int LEAKAGE_BIN_OFFSET = 15;
    const size_t test_bin = res_hann.peak_bin_index + LEAKAGE_BIN_OFFSET;
    if (test_bin < res_hann.magnitudes.size()) {
        const double leak_rect = res_rect.magnitudes[test_bin];
        const double leak_hann = res_hann.magnitudes[test_bin];
        const double leak_blackman = res_blackman.magnitudes[test_bin];

        // Critério científico: janelas Hanning e Blackman atenuam os lóbulos laterais
        // muito mais profundamente que a janela Retangular (leak_hann < leak_rect)
        TEST_ASSERT(leak_hann < leak_rect);
        TEST_ASSERT(leak_blackman < leak_rect);
    }
}

// 3. Validação das escalas: Linear, Decibels (HTFFTDll) e DecibelsRms (dBV)
void test_fft_scales_linear_db_dbrms() {
    constexpr double rate = 100'000.0;
    constexpr double freq = 1000.0;
    constexpr size_t n = 1024;

    std::vector<float> sine(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        // Senoide pura com exatamente 1.0 V de pico (1.0 Vpk = 0.707 Vrms)
        sine[i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * freq * t));
    }

    auto res_lin = FftProcessor::compute(sine, rate, FftWindowType::Hanning, FftScaleType::Linear, n);
    auto res_db = FftProcessor::compute(sine, rate, FftWindowType::Hanning, FftScaleType::Decibels, n);
    auto res_dbv = FftProcessor::compute(sine, rate, FftWindowType::Hanning, FftScaleType::DecibelsRms, n);
    auto res_lin_rms = FftProcessor::compute(sine, rate, FftWindowType::Hanning, FftScaleType::LinearRms, n);

    // 1. Linear: Pico de ~1.0 V
    TEST_ASSERT_NEAR(res_lin.peak_magnitude, 1.0, 0.05);

    // 2. Decibels (HTFFTDll original: 20*log10(V_peak)): Senoide de 1Vpk = 0.0 dB
    TEST_ASSERT_NEAR(res_db.peak_magnitude, 0.0, 0.5);

    // 3. DecibelsRms (dBV padrão: 20*log10(V_rms)): Senoide de 1Vpk (0.707 Vrms) = -3.01 dBV
    TEST_ASSERT_NEAR(res_dbv.peak_magnitude, -3.01, 0.5);

    // 4. LinearRms (V RMS): Senoide de 1Vpk (0.7071 Vrms)
    TEST_ASSERT_NEAR(res_lin_rms.peak_magnitude, 1.0 / std::numbers::sqrt2, 0.05);
}

// 4. Detecção de harmônicos em onda quadrada (f0, 3*f0, 5*f0)
void test_fft_harmonics_detection_square_wave() {
    constexpr double rate = 100'000.0;
    constexpr double f0 = 1000.0;
    constexpr size_t n = 2048;

    std::vector<float> sq(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        // Onda quadrada 50% duty cycle: fundamental + harmônicos ímpares
        sq[i] =
            (std::sin(2.0 * std::numbers::pi * f0 * t) >= 0.0) ? 1.0F : -1.0F;
    }

    auto res = FftProcessor::compute(sq, rate, FftWindowType::Hanning, FftScaleType::Linear, n);
    TEST_ASSERT(res.valid);

    // Fundamental em 1000 Hz
    size_t bin_f0 = static_cast<size_t>(std::round(1000.0 / res.frequency_step));
    size_t bin_3f0 = static_cast<size_t>(std::round(3000.0 / res.frequency_step));
    size_t bin_5f0 = static_cast<size_t>(std::round(5000.0 / res.frequency_step));

    double mag_f0 = res.magnitudes[bin_f0];
    double mag_3f0 = res.magnitudes[bin_3f0];
    double mag_5f0 = res.magnitudes[bin_5f0];

    // Série de Fourier da onda quadrada: a3 = a1 / 3, a5 = a1 / 5
    TEST_ASSERT(mag_f0 > mag_3f0);
    TEST_ASSERT(mag_3f0 > mag_5f0);
    TEST_ASSERT_NEAR(mag_3f0, mag_f0 / 3.0, 0.1);
    TEST_ASSERT_NEAR(mag_5f0, mag_f0 / 5.0, 0.1);
}

// 5. Fase espectral: Comparação de defasagem de 90 graus entre Seno e Cosseno
void test_fft_phase_sine_vs_cosine() {
    constexpr double rate = 50'000.0;
    constexpr double freq = 1000.0;
    constexpr size_t n = 1024;

    std::vector<float> sine(n);
    std::vector<float> cosine(n);
    for (size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        sine[i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * freq * t));
        cosine[i] = static_cast<float>(std::cos(2.0 * std::numbers::pi * freq * t));
    }

    auto res_sin = FftProcessor::compute(sine, rate, FftWindowType::Rectangular, FftScaleType::Linear, n);
    auto res_cos = FftProcessor::compute(cosine, rate, FftWindowType::Rectangular, FftScaleType::Linear, n);

    TEST_ASSERT(res_sin.valid && res_cos.valid);
    TEST_ASSERT(res_sin.phases.size() == res_sin.magnitudes.size());

    const size_t pk_bin = res_sin.peak_bin_index;
    double phase_sin = res_sin.phases[pk_bin];
    double phase_cos = res_cos.phases[pk_bin];

    // Defasagem entre seno (-pi/2) e cosseno (0) no pico é de pi/2 (~1.5708 radianos = 90 graus)
    double diff = std::abs(phase_cos - phase_sin);
    if (diff > std::numbers::pi) {
        diff = 2.0 * std::numbers::pi - diff;
    }
    TEST_ASSERT_NEAR(diff, std::numbers::pi / 2.0, 0.15);
}

// 6. Seleção de região (start_offset e count)
void test_fft_region_selection() {
    constexpr double rate = 100'000.0;
    constexpr size_t total_n = 4000;
    constexpr int SIGNAL_START_SAMPLE = 1500;
    constexpr int SIGNAL_END_SAMPLE = 3000;
    constexpr int WINDOW_SAMPLES = 1024;
    constexpr double TONE_HZ = 4000.0;

    std::vector<float> signal(total_n, 0.0F);
    // Preenche intervalo [1500..3000] com senoide de 4000 Hz
    for (size_t i = SIGNAL_START_SAMPLE; i < SIGNAL_END_SAMPLE; ++i) {
        double t = static_cast<double>(i) / rate;
        signal[i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * TONE_HZ * t));
    }

    // Calcula FFT apenas na região selecionada [1500, 1500 + 1024)
    auto res_region = FftProcessor::compute(signal, rate, FftWindowType::Hanning, FftScaleType::Linear,
                                            WINDOW_SAMPLES, SIGNAL_START_SAMPLE, WINDOW_SAMPLES);
    TEST_ASSERT(res_region.valid);
    // Pico na região selecionada deve ser exatamente 4000 Hz
    TEST_ASSERT_NEAR(res_region.peak_frequency, 4000.0, res_region.frequency_step);
}

// 7. Amostras insuficientes ou taxa inválida
void test_fft_insufficient_samples_and_unknown_rate() {
    std::vector<float> few_samples = {1.0F, 2.0F, 3.0F};
    auto res_few = FftProcessor::compute(few_samples, 50'000.0);
    TEST_ASSERT(!res_few.valid);
    TEST_ASSERT(res_few.magnitudes.empty());

    std::vector<float> normal_samples(500, 1.0F);
    auto res_no_rate = FftProcessor::compute(normal_samples, 0.0);
    TEST_ASSERT(!res_no_rate.valid);
    TEST_ASSERT(res_no_rate.magnitudes.empty());
}

// 8. Integração Assíncrona com o OscilloscopeController (Qt Quick)
void test_oscilloscope_controller_async_fft_integration() {
    constexpr int FFT_SAMPLES = 1024;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 50'000.0;
    constexpr int FIXTURE_BLOCK_SAMPLES = 2000;
    constexpr int SCALE_CHANGE_COUNT = 64;
    constexpr int RESULT_TIMEOUT_MS = 1000;
    constexpr double COHERENT_TONE_BIN = 20.0;
    constexpr int ENVELOPE_COLUMNS = 16;
    constexpr int WIDER_ENVELOPE_COLUMNS = 32;
    presentation::OscilloscopeController controller;
    controller.stop(); // Interrompe aquisição simulada de fundo para isolar o lote injetado

    // Configura e habilita FFT
    controller.spectrum().set_channel(0);
    controller.spectrum().set_window(1); // Hanning
    controller.spectrum().set_scale(1);  // Decibels
    controller.spectrum().set_size(FFT_SAMPLES);
    controller.spectrum().set_enabled(true);

    TEST_ASSERT(controller.spectrum().enabled());
    TEST_ASSERT(controller.spectrum().channel() == 0);
    TEST_ASSERT(controller.spectrum().window() == 1);
    TEST_ASSERT(controller.spectrum().scale() == 1);
    TEST_ASSERT(controller.spectrum().size() == 1024);

    // Use a coherent tone so the RMS assertion does not include scalloping loss.
    constexpr double frequency = COHERENT_TONE_BIN * FIXTURE_SAMPLE_RATE_HZ / static_cast<double>(FFT_SAMPLES);
    SampleBatch batch;
    batch.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
    batch.time_quality = TimeQuality::HardwareClock;
    batch.channels[0].resize(FIXTURE_BLOCK_SAMPLES);
    for (size_t i = 0; i < batch.channels[0].size(); ++i) {
        batch.channels[0][i] = static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency * (i / FIXTURE_SAMPLE_RATE_HZ)));
    }

    bool fft_notified = false;
    QObject::connect(&controller.spectrum(), &hantek::presentation::SpectrumEngine::resultUpdated, [&]() {
        fft_notified = true;
    });

    controller.update_channel_measurements(batch);
    for (int i = 0; i < SCALE_CHANGE_COUNT; ++i) {
        controller.spectrum().set_scale(i % 2);
    }
    controller.spectrum().set_scale(2);
    TEST_ASSERT(controller.findChildren<QFutureWatcherBase*>().size() == 1);

    // Processa eventos Qt aguardando a conclusão do cálculo assíncrono em segundo plano
    QTimer timer;
    timer.setSingleShot(true);
    QEventLoop loop;
    QObject::connect(&controller.spectrum(), &hantek::presentation::SpectrumEngine::resultUpdated, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(RESULT_TIMEOUT_MS);
    loop.exec();

    TEST_ASSERT(fft_notified);
    TEST_ASSERT(controller.spectrum().valid());
    TEST_ASSERT_NEAR(controller.spectrum().peak_frequency(), frequency, 1e-6);
    TEST_ASSERT_NEAR(controller.spectrum().peak_magnitude(), -3.0103, 0.01);
    TEST_ASSERT_NEAR(controller.spectrum().nyquist_frequency(), 25'000.0, 1.0);

    auto mags = controller.spectrum().magnitudes();
    auto phases = controller.spectrum().phases();
    auto freqs = controller.spectrum().frequencies();

    TEST_ASSERT(!mags.isEmpty());
    TEST_ASSERT(!phases.isEmpty());
    TEST_ASSERT(!freqs.isEmpty());
    TEST_ASSERT(mags.size() == phases.size());
    TEST_ASSERT(mags.size() == freqs.size());
    const auto envelope = controller.spectrum().envelope(ENVELOPE_COLUMNS);
    TEST_ASSERT(envelope.size() <= 34);
    TEST_ASSERT(envelope.front().toPointF().x() == 0.0);
    TEST_ASSERT(envelope.back().toPointF().x() == 1.0);
    bool peak_found = false;
    double previous_x = -1;
    for (const auto& value : envelope) {
        const auto point = value.toPointF();
        TEST_ASSERT(point.x() > previous_x);
        previous_x = point.x();
        if (std::abs(point.x() * controller.spectrum().nyquist_frequency() -
                     frequency) < 1e-6 &&
            std::abs(point.y() - controller.spectrum().peak_magnitude()) <
                1e-6) {
            peak_found = true;
        }
    }
    TEST_ASSERT(peak_found);
    TEST_ASSERT(controller.spectrum().envelope(ENVELOPE_COLUMNS) == envelope);
    TEST_ASSERT(controller.spectrum().envelope(WIDER_ENVELOPE_COLUMNS) != envelope);
    TEST_ASSERT(controller.spectrum().envelope(ENVELOPE_COLUMNS) == envelope);

    std::vector<double> published;
    QObject::connect(
        &controller.spectrum(),
        &hantek::presentation::SpectrumEngine::resultUpdated, &loop, [&] {
            if (controller.spectrum().valid()) {
                published.push_back(controller.spectrum().peak_frequency());
            }
        });
    controller.update_channel_measurements(batch);
    for (size_t i = 0; i < batch.channels[0].size(); ++i) {
        batch.channels[0][i] = static_cast<float>(std::sin(
            2.0 * std::numbers::pi * 2.0 * frequency * (i / FIXTURE_SAMPLE_RATE_HZ)));
    }
    controller.update_channel_measurements(batch);
    for (int i = 0; i < 2 && published.size() < 2; ++i) {
        timer.start(RESULT_TIMEOUT_MS);
        loop.exec();
    }
    TEST_ASSERT(published.size() == 2);
    TEST_ASSERT_NEAR(published[0], frequency, 1e-6);
    TEST_ASSERT_NEAR(published[1], 2.0 * frequency, 1e-6);
    TEST_ASSERT(controller.spectrum().envelope(ENVELOPE_COLUMNS) != envelope);

    controller.spectrum().set_scale(0);
    TEST_ASSERT(!controller.spectrum().valid());
    TEST_ASSERT(controller.spectrum().magnitudes().isEmpty());
    timer.start(RESULT_TIMEOUT_MS);
    loop.exec();
    TEST_ASSERT(controller.spectrum().valid());
    TEST_ASSERT_NEAR(controller.spectrum().peak_magnitude(), 1.0, 0.001);

    controller.spectrum().set_enabled(false);
    TEST_ASSERT(!controller.spectrum().valid());
    TEST_ASSERT(controller.spectrum().magnitudes().isEmpty());
    TEST_ASSERT(controller.spectrum().envelope(ENVELOPE_COLUMNS).isEmpty());
}

void test_fft_unavailable_status() {
    hantek::presentation::OscilloscopeController controller;
    controller.stop();
    controller.spectrum().set_channel(0);
    controller.spectrum().set_enabled(true);
    hantek::core::SampleBatch batch;
    batch.channels[0] = {0.0F, 1.0F, -1.0F};
    batch.sample_rate_hz = 1000.0;
    controller.update_channel_measurements(batch);
    TEST_ASSERT(!controller.spectrum().valid());
    TEST_ASSERT(controller.spectrum().status_text().contains("Trecho atual: 3"));
    batch.sample_rate_hz = 0.0;
    controller.update_channel_measurements(batch);
    TEST_ASSERT(!controller.spectrum().valid());
    TEST_ASSERT(controller.spectrum().status_text().contains("Taxa de amostragem"));
}

// New samples that cannot be transformed must drop the shown spectrum even
// while a calculation for older samples is still running, and that older
// result must not be published afterwards. The calculation stays pending
// until its completion is delivered by the event loop, so the order of events
// here is fixed by the test, not by thread timing.
void test_fft_untransformable_samples_while_pending() {
    constexpr int TONE_WINDOW_SAMPLES = 1024;
    constexpr double PHASE_STEP_RAD_PER_SAMPLE = 0.1;
    hantek::presentation::SpectrumEngine engine;
    std::vector<float> sine(TONE_WINDOW_SAMPLES);
    for (std::size_t i = 0; i < sine.size(); ++i) {
        sine[i] = static_cast<float>(std::sin(PHASE_STEP_RAD_PER_SAMPLE * static_cast<double>(i)));
    }
    double rate = 10'000.0;
    engine.set_source(
        [&](int, std::size_t)
            -> std::expected<hantek::presentation::SpectrumEngine::Input,
                             QString> {
            if (rate <= 0.0) {
                return std::unexpected(
                    QStringLiteral("Taxa de amostragem indisponível"));
            }
            return hantek::presentation::SpectrumEngine::Input{sine, rate};
        });
    engine.set_enabled(true);
    // Delivers completions until no calculation is pending (bounded for a hang).
    const auto settle = [&] {
        constexpr int EVENT_PUMP_INTERVAL_MS = 20;
        constexpr auto COMPUTATION_TIMEOUT = std::chrono::seconds{10};
        const auto deadline = std::chrono::steady_clock::now() + COMPUTATION_TIMEOUT;
        while (engine.pending() &&
               std::chrono::steady_clock::now() < deadline) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, EVENT_PUMP_INTERVAL_MS);
        }
    };
    settle();
    TEST_ASSERT(engine.valid());

    engine.request(true); // newer samples: a calculation starts and stays pending
    TEST_ASSERT(engine.pending() && engine.valid());
    rate = 0.0;           // the next samples have no known sample rate
    engine.request(true);
    TEST_ASSERT(!engine.valid());
    settle();
    TEST_ASSERT(!engine.pending() && !engine.valid());
}

void test_fft_padding_nyquist_and_gaps() {
    constexpr int INPUT_WINDOW_SAMPLES = 256;
    constexpr int NYQUIST_FFT_SAMPLES = 512;
    constexpr int GAP_SAMPLE_INDEX = 128;
    constexpr double SAMPLE_RATE_HZ = 2000.0;
    std::vector<float> samples(INPUT_WINDOW_SAMPLES);
    for (size_t i = 0; i < samples.size(); ++i) {
        samples[i] = (i % 2 == 0) ? 1.0F : -1.0F;
    }
    const auto nyquist = FftProcessor::compute(samples, SAMPLE_RATE_HZ, FftWindowType::Rectangular,
        FftScaleType::DecibelsRms, NYQUIST_FFT_SAMPLES);
    TEST_ASSERT(nyquist.valid && nyquist.magnitudes.size() == 257);
    TEST_ASSERT_NEAR(nyquist.peak_frequency, 1000.0, 1e-9);
    TEST_ASSERT_NEAR(nyquist.magnitudes.back(), 0.0, 1e-9);
    TEST_ASSERT_NEAR(nyquist.frequency_step, 2000.0 / 512.0, 1e-9);
    TEST_ASSERT_NEAR(nyquist.window_duration, 256.0 / 2000.0, 1e-9);

    constexpr size_t start = 11, count = 257, impulse_index = 31, transform_size = 1024;
    std::vector<float> impulse(start + count + 1, 0.0F);
    impulse.front() = impulse.back() = 100.0F;
    impulse[start + impulse_index] = 1.0F;
    const auto padded = FftProcessor::compute(impulse, SAMPLE_RATE_HZ, FftWindowType::Hanning,
        FftScaleType::Linear, transform_size, start, count);
    TEST_ASSERT(padded.valid && padded.magnitudes.size() == transform_size / 2 + 1);
    const auto magnitude_only = FftProcessor::compute(impulse, SAMPLE_RATE_HZ, FftWindowType::Hanning,
        FftScaleType::Linear, transform_size, start, count, FftOutput::MagnitudeOnly);
    TEST_ASSERT(magnitude_only.valid && magnitude_only.phases.empty() &&
                magnitude_only.magnitudes == padded.magnitudes &&
                magnitude_only.peak_frequency == padded.peak_frequency &&
                magnitude_only.peak_magnitude == padded.peak_magnitude);
    TEST_ASSERT_NEAR(padded.window_duration, count / 2000.0, 1e-9);
    const auto angle = 2 * std::numbers::pi * impulse_index / (count - 1);
    const auto weighted_impulse = (1 - std::cos(angle)) / (count - 1);
    TEST_ASSERT_NEAR(padded.magnitudes.front(), weighted_impulse, 1e-9);
    TEST_ASSERT_NEAR(padded.magnitudes.back(), weighted_impulse, 1e-9);
    for (const size_t bin : {1, 23, 151, 511}) {
        TEST_ASSERT_NEAR(padded.magnitudes[bin], 2 * weighted_impulse, 1e-9);
        const auto expected_phase = -2 * std::numbers::pi * bin * impulse_index / transform_size;
        TEST_ASSERT_NEAR(std::remainder(padded.phases[bin] - expected_phase, 2 * std::numbers::pi), 0.0, 1e-9);
    }

    samples[GAP_SAMPLE_INDEX] = std::numeric_limits<float>::quiet_NaN();
    TEST_ASSERT(!FftProcessor::compute(samples, SAMPLE_RATE_HZ).valid);
    TEST_ASSERT(FftProcessor::compute(samples, SAMPLE_RATE_HZ, FftWindowType::Rectangular,
        FftScaleType::Linear, 128, 0, 128).valid);
    TEST_ASSERT(!FftProcessor::compute(samples, std::numeric_limits<double>::infinity()).valid);
    const std::vector<float> finite_samples(INPUT_WINDOW_SAMPLES, 1.0F);
    TEST_ASSERT(!FftProcessor::compute(finite_samples, std::numeric_limits<double>::denorm_min()).valid);
    TEST_ASSERT(!FftProcessor::compute(finite_samples, SAMPLE_RATE_HZ, FftWindowType::Rectangular,
        FftScaleType::Linear, 1024, finite_samples.size(), 16).valid);
}

void test_fft_large_sizes_and_twiddle_stability() {
    constexpr double rate = 200'000.0;
    constexpr double freq = 12500.0; // Coherent bin in powers of 2
    for (size_t sz : { 4096, 8192, 16384, 32768, 65536 }) {
        std::vector<float> sine(sz);
        for (size_t i = 0; i < sz; ++i) {
            const double t = static_cast<double>(i) / rate;
            sine[i] = static_cast<float>(2.0 * std::sin(2.0 * std::numbers::pi * freq * t));
        }
        auto res = FftProcessor::compute(sine, rate, FftWindowType::Rectangular, FftScaleType::Linear, sz);
        TEST_ASSERT(res.valid);
        TEST_ASSERT(res.magnitudes.size() == (sz / 2 + 1));
        TEST_ASSERT_NEAR(res.peak_frequency, freq, res.frequency_step);
        TEST_ASSERT_NEAR(res.peak_magnitude, 2.0, 0.001);
    }
}

void test_fft_plan_and_window_reconfiguration() {
    constexpr int INITIAL_FFT_SAMPLES = 1024;
    constexpr int SHORT_WINDOW_SAMPLES = 512;
    constexpr int PADDED_FFT_SAMPLES = 2048;
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 8192.0;
    constexpr double TONE_PERIOD_SAMPLES = 64.0;
    std::vector<float> samples(INITIAL_FFT_SAMPLES);
    for (size_t i = 0; i < samples.size(); ++i) {
        samples[i] =
            static_cast<float>(std::sin(2.0 * std::numbers::pi * i / TONE_PERIOD_SAMPLES));
    }
    const auto hanning = [&](size_t count) {
        return FftProcessor::compute(samples, FIXTURE_SAMPLE_RATE_HZ, FftWindowType::Hanning,
                                     FftScaleType::Linear, INITIAL_FFT_SAMPLES, 0, count);
    };
    const auto initial = hanning(INITIAL_FFT_SAMPLES);
    const auto shorter = hanning(SHORT_WINDOW_SAMPLES);
    const auto different_window = FftProcessor::compute(samples, FIXTURE_SAMPLE_RATE_HZ, FftWindowType::Rectangular,
                                                        FftScaleType::Linear, INITIAL_FFT_SAMPLES, 0, SHORT_WINDOW_SAMPLES);
    const auto different_size = FftProcessor::compute(samples, FIXTURE_SAMPLE_RATE_HZ, FftWindowType::Hanning,
                                                      FftScaleType::Linear, PADDED_FFT_SAMPLES);
    const auto restored = hanning(INITIAL_FFT_SAMPLES);
    TEST_ASSERT(initial.valid && shorter.valid && different_window.valid && different_size.valid && restored.valid);
    TEST_ASSERT(shorter.magnitudes != different_window.magnitudes && shorter.window_duration == 0.0625);
    TEST_ASSERT(different_size.magnitudes.size() == 1025);
    TEST_ASSERT(restored.magnitudes == initial.magnitudes && restored.phases == initial.phases);
}

} // namespace

TEST(FftIntegrationTest, FftSinePeakFrequencyAccuracy) {
    test_fft_sine_peak_frequency_accuracy();
}

TEST(FftIntegrationTest, ArchivedCh1FrequencyAxis) {
    test_archived_ch1_frequency_axis();
}

TEST(FftIntegrationTest, FftWindowSpectralLeakageComparison) {
    test_fft_window_spectral_leakage_comparison();
}

TEST(FftIntegrationTest, FftScalesLinearDbDbrms) {
    test_fft_scales_linear_db_dbrms();
}

TEST(FftIntegrationTest, FftHarmonicsDetectionSquareWave) {
    test_fft_harmonics_detection_square_wave();
}

TEST(FftIntegrationTest, FftPhaseSineVsCosine) {
    test_fft_phase_sine_vs_cosine();
}

TEST(FftIntegrationTest, FftRegionSelection) {
    test_fft_region_selection();
}

TEST(FftIntegrationTest, FftUnavailableStatus) {
    test_fft_unavailable_status();
}

TEST(FftIntegrationTest, FftPaddingNyquistAndGaps) {
    test_fft_padding_nyquist_and_gaps();
}

TEST(FftIntegrationTest, FftLargeSizesAndTwiddleStability) {
    test_fft_large_sizes_and_twiddle_stability();
}

TEST(FftIntegrationTest, FftPlanAndWindowReconfiguration) {
    test_fft_plan_and_window_reconfiguration();
}

TEST(FftIntegrationTest, FftInsufficientSamplesAndUnknownRate) {
    test_fft_insufficient_samples_and_unknown_rate();
}

TEST(FftIntegrationTest, OscilloscopeControllerAsyncFftIntegration) {
    test_oscilloscope_controller_async_fft_integration();
}

TEST(FftIntegrationTest, FftUntransformableSamplesWhilePending) {
    test_fft_untransformable_samples_while_pending();
}
