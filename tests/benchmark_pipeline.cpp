#include <iostream>
#include <array>
#include <vector>
#include <chrono>
#include <charconv>
#include <ctime>
#include <numeric>
#include <numbers>
#include <iterator>
#include <limits>
#include <optional>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <fstream>
#include <filesystem>
#include <string>
#include <string_view>
#include <span>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#include <sys/resource.h>
#endif

#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/core/block_pool.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/dsp/math_channel.hpp"
#include "hantek/dsp/xy_plot.hpp"
#include "hantek/service/acquisition.hpp"
#include "tests/support/temp_directory.hpp"
#include "tools/benchmark_units.hpp"

namespace {

constexpr int FULL_CHANNEL_COUNT = static_cast<int>(hantek::core::SampleBatch::CHANNEL_SLOTS);
constexpr double DSP_SYNTHETIC_SAMPLE_RATE_HZ = 200000.0;
constexpr float DEFAULT_SYNTHETIC_FREQUENCY_HZ = 1000.0F;

constexpr std::string_view target_architecture() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#elif defined(__aarch64__) || defined(_M_ARM64)
    return "aarch64";
#elif defined(__arm__) || defined(_M_ARM)
    return "arm";
#else
    return LIBRESCOPE_BENCH_ARCH;
#endif
}

struct BenchmarkStats {
    std::string name;
    size_t count{0};
    size_t operations_per_timing{1};
    size_t measured_bytes{0};
    size_t measured_samples{0};
    double min_us{0.0};
    double median_us{0.0};
    double p95_us{0.0};
    double p99_us{0.0};
    double max_us{0.0};
    double mean_us{0.0};
    double stddev_us{0.0};
    double throughput_mbs{0.0};
    double rate_ksas{0.0};

    static BenchmarkStats compute(const std::string& name, std::vector<double>& times_us, size_t total_bytes = 0, size_t total_samples = 0,
                                  size_t operations_per_timing = 1) {
        if (times_us.empty()) {
            return BenchmarkStats{name};
        }

        std::ranges::sort(times_us);
        double sum = std::accumulate(times_us.begin(), times_us.end(), 0.0);
        double mean = sum / times_us.size();

        double sq_sum = 0.0;
        for (double t : times_us) {
            sq_sum += (t - mean) * (t - mean);
        }
        double stddev = std::sqrt(sq_sum / times_us.size());

        size_t n = times_us.size();
        double min_v = times_us.front();
        double max_v = times_us.back();
        double med_v = (n % 2 == 0) ? (times_us[n / 2 - 1] + times_us[n / 2]) * 0.5 : times_us[n / 2];
        constexpr double P95_FRACTION = 0.95;
        constexpr double P99_FRACTION = 0.99;
        double p95_v = times_us[static_cast<size_t>(std::ceil(n * P95_FRACTION)) - 1];
        double p99_v = times_us[static_cast<size_t>(std::ceil(n * P99_FRACTION)) - 1];

        constexpr double MICROSECONDS_PER_SECOND = 1'000'000.0;
        constexpr double SAMPLES_PER_KILOSAMPLE = 1000.0;
        double total_sec = sum * operations_per_timing / MICROSECONDS_PER_SECOND;
        double throughput_mbs = (total_sec > 0.0 && total_bytes > 0) ? (total_bytes / bench::BYTES_PER_MIB) / total_sec : 0.0;
        double rate_ksas = (total_sec > 0.0 && total_samples > 0) ? (total_samples / SAMPLES_PER_KILOSAMPLE) / total_sec : 0.0;

        return BenchmarkStats{
            .name = name,
            .count = n,
            .operations_per_timing = operations_per_timing,
            .measured_bytes = total_bytes,
            .measured_samples = total_samples,
            .min_us = min_v,
            .median_us = med_v,
            .p95_us = p95_v,
            .p99_us = p99_v,
            .max_us = max_v,
            .mean_us = mean,
            .stddev_us = stddev,
            .throughput_mbs = throughput_mbs,
            .rate_ksas = rate_ksas
        };
    }
};

size_t get_current_rss_bytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return pmc.WorkingSetSize;
    }
    return 0;
#else
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        return usage.ru_maxrss * 1024;
    }
    return 0;
#endif
}

std::vector<float> generate_synthetic_signal(size_t count, float freq = DEFAULT_SYNTHETIC_FREQUENCY_HZ,
                                             float rate_hz = static_cast<float>(DSP_SYNTHETIC_SAMPLE_RATE_HZ)) {
    constexpr float SYNTHETIC_SINE_PEAK_V = 2.5F;
    constexpr int TRANSIENT_PERIOD_SAMPLES = 500;
    constexpr int TRANSIENT_WIDTH_SAMPLES = 5;
    constexpr float TRANSIENT_HEIGHT_V = 3.0F;
    std::vector<float> data(count);
    float dt = 1.0F / rate_hz;
    for (size_t i = 0; i < count; ++i) {
        float t = i * dt;
        float v = SYNTHETIC_SINE_PEAK_V * std::sin(2.0F * std::numbers::pi_v<float> * freq * t);
        if (i % TRANSIENT_PERIOD_SAMPLES < TRANSIENT_WIDTH_SAMPLES) {
            v += TRANSIENT_HEIGHT_V;
        }
        data[i] = v;
    }
    return data;
}

} // namespace

int main(int argc, char** argv) {
    const char* json_path = nullptr;
    bool sync_on_close = false;
    unsigned channel_count = FULL_CHANNEL_COUNT;
    bool raw_samples = false;
    constexpr size_t mib = 1024 * 1024;
    std::optional<size_t> replay_cache_limit;
    constexpr int DEFAULT_HISTORY_BUDGET_MIB = 32;
    size_t history_budget_bytes = DEFAULT_HISTORY_BUDGET_MIB * mib;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--sync-on-close" && !sync_on_close) {
            sync_on_close = true;
        } else if (arg == "--json" && !json_path && i + 1 < argc &&
                   !std::string_view(argv[i + 1]).starts_with("--")) {
            json_path = argv[++i];
        } else if (arg == "--channels" && i + 1 < argc &&
                   (std::string_view(argv[i + 1]) == "1" || std::string_view(argv[i + 1]) == "8")) {
            channel_count = argv[++i][0] == '1' ? 1 : FULL_CHANNEL_COUNT;
        } else if (arg == "--raw16" && !raw_samples) {
            raw_samples = true;
        } else if (arg == "--no-replay-cache" && !replay_cache_limit) {
            replay_cache_limit = 0;
        } else if (arg == "--replay-cache-mib" && !replay_cache_limit && i + 1 < argc) {
            const std::string_view value = argv[++i];
            size_t count = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
            if (error != std::errc{} || end != value.data() + value.size() ||
                count > std::numeric_limits<size_t>::max() / mib) {
                std::cerr << "Limite do cache inválido: " << value << '\n';
                return 2;
            }
            replay_cache_limit = count * mib;
        } else if (arg == "--history-budget-mib" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            size_t count = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
            if (error != std::errc{} || end != value.data() + value.size() ||
                count > std::numeric_limits<size_t>::max() / mib) {
                std::cerr << "Orcamento de historico invalido: " << value << '\n';
                return 2;
            }
            history_budget_bytes = count * mib;
        } else {
            std::cerr << "Uso: benchmark_pipeline [--channels 1|8] [--raw16] [--sync-on-close] "
                         "[--replay-cache-mib N | --no-replay-cache] [--history-budget-mib N] [--json arquivo.json]\n";
            return 2;
        }
    }
    std::cout << "========================================================================================\n"
              << " Hantek 1008C Native - End-to-End Pipeline Performance Benchmark (G36/C19)\n"
              << "========================================================================================\n";

    const size_t initial_rss = get_current_rss_bytes();
    std::cout << " Baseline Process RSS Memory: " << (initial_rss / bench::BYTES_PER_MIB) << " MB\n"
              << " Synthetic and isolated stages: acquisition, recording, index, DSP and geometry\n"
              << "========================================================================================\n\n";

    std::vector<BenchmarkStats> results;
    const auto profile = std::to_string(channel_count) + "ch";
    const std::string sample_format = raw_samples ? "raw16" : "float32";
    uint64_t replay_cache_hits = 0;
    uint64_t replay_cache_misses = 0;
    size_t replay_cache_bytes = 0;
    hantek::service::AcquisitionHistory::Status history_final_status{};
    const size_t cache_limit = replay_cache_limit.value_or(
        hantek::recording::IndexedCaptureReader::default_cache_memory_bytes);

    // -------------------------------------------------------------------------
    // 1. Ingestão e Conversão de Pacotes (SimulatedDevice)
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 1/8] Ingestao de Lotes Simulados ... " << std::flush;
    {
        hantek::backends::SimulatedDevice sim;
        if (!sim.open().has_value()) {
            std::cerr << "FAIL: nao foi possivel abrir SimulatedDevice\n";
            return 1;
        }

        for (uint8_t ch = 0; ch < FULL_CHANNEL_COUNT; ++ch) {
            hantek::core::ChannelConfig cfg{};
            cfg.enabled = ch < channel_count;
            cfg.range = hantek::core::VoltageRange::Range_20V;
            cfg.probe_attenuation = 1.0F;
            if (!sim.configure_channel(ch, cfg)) {
                return 1;
            }
        }
        if (!sim.configure_sample_rate(
                hantek::core::SampleRateCode::Rate_200kSa)) {
            return 1;
        }

        std::mutex cb_mutex;
        std::vector<double> times_us;
        size_t total_samples = 0;
        std::optional<std::chrono::steady_clock::time_point> last_time;

        sim.set_data_callback([&](const hantek::core::SampleBatch& batch) {
            auto now = std::chrono::steady_clock::now();
            std::scoped_lock lock(cb_mutex);
            if (last_time) {
                times_us.push_back(std::chrono::duration<double, std::micro>(now - *last_time).count());
                for (const auto &channel : batch.channels) {
                    total_samples += channel.size();
                }
            }
            last_time = now;
        });

        if (!sim.start_acquisition(hantek::core::AcquisitionMode::Triggered)) {
            return 1;
        }
        constexpr std::chrono::milliseconds SIMULATOR_OBSERVATION_INTERVAL{300};
        std::this_thread::sleep_for(SIMULATOR_OBSERVATION_INTERVAL);
        if (!sim.stop_acquisition()) {
            return 1;
        }
        sim.close();

        if (times_us.empty() || total_samples == 0) {
            std::cerr << "A aquisição simulada não entregou intervalos suficientes.\n";
            return 1;
        }

        size_t total_bytes = total_samples * sizeof(float);
        auto stats = BenchmarkStats::compute("Simulator Triggered Callback Intervals (" + profile + ")", times_us, total_bytes, total_samples);
        results.push_back(stats);
        std::cout << "OK (Mediana intervalo: " << stats.median_us << " us, P95: " << stats.p95_us << " us, "
                  << stats.rate_ksas << " kSa/s)\n";
    }

    // -------------------------------------------------------------------------
    // 2. Gravação de sessão LSREC com CRC32.
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 2/8] Gravacao de segmento LSREC v5 (CaptureWriter) ... " << std::flush;
    const auto bench_lsrec = test::temp_directory() / "capture.lsrec";
    constexpr size_t num_blocks = 1000;
    constexpr size_t samples_per_channel = 500;
    constexpr double channel_rate = 200'000.0;
    std::array<std::vector<float>, FULL_CHANNEL_COUNT> expected_block;
    {
        hantek::recording::CaptureWriter writer;
        const auto channel_mask =
            static_cast<uint8_t>((1U << channel_count) - 1);
        const auto format = raw_samples ? hantek::recording::SampleStorageFormat::RawAdc12_Int16
                                        : hantek::recording::SampleStorageFormat::Float32_Volts;
        auto transforms = raw_samples
            ? std::optional(hantek::recording::CaptureTransformExtension{}) : std::nullopt;
        if (transforms) {
            constexpr int CALIBRATION_OFFSET_DIVISOR = 8;
            for (size_t ch = 0; ch < channel_count; ++ch) {
                transforms->channels[ch].cal_offset =
                    static_cast<float>(ch + 1) / CALIBRATION_OFFSET_DIVISOR;
            }
        }
        const hantek::recording::CaptureSegmentIdentity identity{.session_uuid = {1}, .index = 1};
        if (!writer.open(bench_lsrec, channel_rate * channel_count, channel_mask, format, channel_rate,
                         0, hantek::recording::CaptureCreation::Exclusive, std::nullopt, true, transforms, identity)) {
            std::cerr << "FAIL: nao foi possivel criar arquivo temporario LSREC\n";
            return 1;
        }

        writer.enable_completion_trailer();
        hantek::core::SampleBatch batch{};
        batch.sample_rate_hz = channel_rate;
        constexpr float FIRST_RECORDED_TONE_HZ = 1000.0F;
        constexpr float RECORDED_TONE_STEP_HZ = 100.0F;
        for (size_t ch = 0; ch < channel_count; ++ch) {
            auto signal = generate_synthetic_signal(samples_per_channel,
                FIRST_RECORDED_TONE_HZ + ch * RECORDED_TONE_STEP_HZ, static_cast<float>(channel_rate));
            if (raw_samples) {
                batch.transforms[ch] = transforms->channels[ch].to_transform();
                auto& raw = batch.raw_channels[ch];
                raw.reserve(samples_per_channel);
                expected_block[ch].reserve(samples_per_channel);
                for (const auto value : signal) {
                    const auto code = batch.transforms[ch].physical_to_raw(value);
                    raw.push_back(code);
                    expected_block[ch].push_back(batch.transforms[ch].raw_to_physical(code));
                }
            } else {
                batch.channels[ch] = std::move(signal);
                expected_block[ch] = batch.channels[ch];
            }
        }

        std::vector<double> times_us;
        times_us.reserve(num_blocks);
        size_t total_bytes_written = 0;

        constexpr auto FIRST_BLOCK_TIMESTAMP_NS = 1'000'000'000ULL;
        constexpr auto BLOCK_INTERVAL_NS = 2'500'000ULL;
        for (size_t i = 0; i < num_blocks; ++i) {
            batch.sequence_id = i;
            batch.host_timestamp_ns = FIRST_BLOCK_TIMESTAMP_NS + i * BLOCK_INTERVAL_NS;
            auto t0 = std::chrono::steady_clock::now();
            auto w_res = writer.write_batch(batch);
            auto t1 = std::chrono::steady_clock::now();
            if (!w_res) {
                std::cerr << "Falha ao gravar o bloco " << i << '\n';
                return 1;
            }
            double elapsed = std::chrono::duration<double, std::micro>(t1 - t0).count();
            times_us.push_back(elapsed);
            const auto sample_bytes = raw_samples ? sizeof(hantek::core::RawSample) : sizeof(float);
            total_bytes_written += sizeof(hantek::recording::BlockHeader) + channel_count * samples_per_channel * sample_bytes;
        }
        const auto close_start = std::chrono::steady_clock::now();
        const auto closed = writer.close(false, hantek::recording::ClosureReason::Normal,
                                         std::nullopt, sync_on_close);
        const auto close_end = std::chrono::steady_clock::now();
        if (!closed) {
            std::cerr << "Falha ao fechar a captura de benchmark\n";
            return 1;
        }

        auto stats = BenchmarkStats::compute("LSREC v5 Block Write (" + profile + " x 500 Sa, " + sample_format + ")",
                                             times_us, total_bytes_written, num_blocks * samples_per_channel * channel_count);
        results.push_back(stats);
        std::vector<double> close_us{std::chrono::duration<double, std::micro>(close_end - close_start).count()};
        results.push_back(BenchmarkStats::compute(
            sync_on_close ? "LSREC v5 Close (disk sync)" : "LSREC v5 Close (no disk sync)", close_us));
        std::cout << "OK (Mediana: " << stats.median_us << " us, P95: " << stats.p95_us << " us, Throughput: "
                  << stats.throughput_mbs << " MiB/s)\n";
    }

    // -------------------------------------------------------------------------
    // 3. Leitura Indexada e Acesso Aleatório (IndexedCaptureReader)
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 3/8] Leitura Indexada e Busca Aleatoria (IndexedCaptureReader) ... " << std::flush;
    {
        hantek::recording::IndexedCaptureReader reader;
        reader.set_cache_memory_limit(cache_limit);
        const auto index_start = std::chrono::steady_clock::now();
        const auto indexed = reader.open_file(bench_lsrec);
        const auto index_end = std::chrono::steady_clock::now();
        if (!indexed || reader.total_blocks() != num_blocks ||
            reader.total_samples_per_channel() != num_blocks * samples_per_channel) {
            std::cerr << "FAIL: nao foi possivel abrir o arquivo para leitura indexada\n";
            return 1;
        }
        std::vector<double> index_us{std::chrono::duration<double, std::micro>(index_end - index_start).count()};
        results.push_back(BenchmarkStats::compute("LSREC v5 Open & Index (1000 blocks)", index_us));

        const size_t total_samples = reader.total_samples_per_channel();
        const size_t seek_iterations = 500;
        constexpr int SEEK_PROBE_STRIDE_SAMPLES = 7919;
        constexpr int SEEK_END_RESERVE_SAMPLES = 2000;
        constexpr int SEEK_WINDOW_SAMPLES = 1000;
        constexpr int SEEK_DISPLAY_WIDTH_PX = 512;
        const size_t seek_span = total_samples > SEEK_END_RESERVE_SAMPLES
            ? total_samples - SEEK_END_RESERVE_SAMPLES : 1;
        std::vector<double> seek_times_us;
        seek_times_us.reserve(seek_iterations);

        for (const auto* pass : {"first pass", "repeat"}) {
            seek_times_us.clear();
            for (size_t i = 0; i < seek_iterations; ++i) {
                const size_t sample_offset = (i * SEEK_PROBE_STRIDE_SAMPLES) % seek_span;
                auto t0 = std::chrono::steady_clock::now();
                auto win = reader.read_window(sample_offset, SEEK_WINDOW_SAMPLES, SEEK_DISPLAY_WIDTH_PX);
                auto t1 = std::chrono::steady_clock::now();
                if (!win) {
                    std::cerr << "Falha ao ler a janela na amostra " << sample_offset << '\n';
                    return 1;
                }
                seek_times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
            }
            auto stats = BenchmarkStats::compute(
                std::string("Indexed Capture Random Seek & Window Read (512 px, ") + pass + ")", seek_times_us);
            results.push_back(stats);
            std::cout << pass << " (Mediana: " << stats.median_us << " us, P95: " << stats.p95_us << " us) ";
        }
        replay_cache_hits = reader.cache_hits();
        replay_cache_misses = reader.cache_misses();
        replay_cache_bytes = reader.cache_memory_bytes();
        constexpr size_t boundary = samples_per_channel - 1;
        const auto across_blocks = reader.read_window(boundary, 3);
        if (!across_blocks || across_blocks->has_gap_before() || across_blocks->sample_rate_hz != channel_rate) {
            std::cerr << "FAIL: janela de verificacao LSREC invalida\n";
            return 1;
        }
        for (size_t ch = 0; ch < channel_count; ++ch) {
            const auto& actual = across_blocks->channels[ch];
            const auto& expected = expected_block[ch];
            if (actual.size() != 3 || actual[0] != expected.back() ||
                actual[1] != expected[0] || actual[2] != expected[1]) {
                std::cerr << "FAIL: amostras divergentes no replay, CH" << ch + 1 << '\n';
                return 1;
            }
        }
        hantek::recording::CaptureReader audit;
        if (!audit.open(bench_lsrec) ||
            audit.audit_integrity().status != hantek::recording::CaptureIntegrityStatus::Complete) {
            std::cerr << "FAIL: arquivo LSREC de benchmark incompleto ou corrompido\n";
            return 1;
        }
        std::cout << '\n';
    }

    // -------------------------------------------------------------------------
    // 4. Medições Automáticas Completas (20 Medidas Simultâneas nos 8 Canais)
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 4/8] 20 Medidas Fisicas nos 8 Canais (SignalProcessor)\n" << std::flush;
    {
        const size_t window_sizes[] = {4000, 20000, 100000, 250000};
        for (size_t ws : window_sizes) {
            std::vector<std::vector<float>> channels(FULL_CHANNEL_COUNT);
            for (size_t ch = 0; ch < FULL_CHANNEL_COUNT; ++ch) {
                channels[ch] = generate_synthetic_signal(ws, 100.0F * (ch + 1));
            }

            constexpr int LARGE_MEASUREMENT_WINDOW_SAMPLES = 250000;
            constexpr int LARGE_WINDOW_ITERATIONS = 25;
            constexpr int STANDARD_WINDOW_ITERATIONS = 100;
            const size_t iterations = (ws >= LARGE_MEASUREMENT_WINDOW_SAMPLES)
                ? LARGE_WINDOW_ITERATIONS : STANDARD_WINDOW_ITERATIONS;
            std::vector<double> times_us;
            times_us.reserve(iterations);

            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                for (size_t ch = 0; ch < FULL_CHANNEL_COUNT; ++ch) {
                    auto stats = hantek::dsp::SignalProcessor::calculate_all_measurements(channels[ch], DSP_SYNTHETIC_SAMPLE_RATE_HZ);
                    if (stats.vpp_volts < 0.0F) {
                        std::cout << " ";
                    }
                }
                auto t1 = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double, std::micro>(t1 - t0).count();
                times_us.push_back(elapsed);
            }

            std::string name = "20 Automatic Measurements (8 channels x " + std::to_string(ws) + " Sa)";
            auto stats = BenchmarkStats::compute(name, times_us, 0, ws * FULL_CHANNEL_COUNT * iterations);
            results.push_back(stats);
            std::cout << "  OK (" << ws << " Sa: " << stats.median_us
                      << " us | P95: " << stats.p95_us << " us)" << std::endl;
        }
    }

    // -------------------------------------------------------------------------
    // 5. Transformada Rápida de Fourier (FftProcessor Cooley-Tukey Radix-2)
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 5/8] Espectro FFT Cooley-Tukey Radix-2 (FftProcessor) ... " << std::flush;
    {
        const size_t fft_sizes[] = {1024, 2048, 4096, 8192, 16384, 32768, 65536};
        constexpr float FFT_INPUT_FREQUENCY_HZ = 2500.0F;
        auto raw_signal = generate_synthetic_signal(fft_sizes[std::size(fft_sizes) - 1], FFT_INPUT_FREQUENCY_HZ);
        const auto first_fft_result = results.size();

        for (size_t n : fft_sizes) {
            constexpr int LARGE_FFT_SAMPLES = 32768;
            constexpr int MEDIUM_FFT_SAMPLES = 8192;
            constexpr int LARGE_FFT_ITERATIONS = 25;
            constexpr int MEDIUM_FFT_ITERATIONS = 50;
            constexpr int SMALL_FFT_ITERATIONS = 100;
            const size_t iterations = (n >= LARGE_FFT_SAMPLES) ? LARGE_FFT_ITERATIONS :
                ((n >= MEDIUM_FFT_SAMPLES) ? MEDIUM_FFT_ITERATIONS : SMALL_FFT_ITERATIONS);
            std::vector<double> times_us;
            times_us.reserve(iterations);

            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::FftProcessor::compute(
                    raw_signal, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::dsp::FftWindowType::Hanning,
                    hantek::dsp::FftScaleType::Decibels, n);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    double elapsed = std::chrono::duration<double, std::micro>(t1 - t0).count();
                    times_us.push_back(elapsed);
                }
            }

            std::string name = "FFT Radix-2 Hanning (" + std::to_string(n) + " points)";
            auto stats = BenchmarkStats::compute(name, times_us);
            results.push_back(stats);
        }

        // Teste de escala linear RMS (V RMS C11) em 16384 pontos
        {
            const size_t n = 16384;
            const size_t iterations = 50;
            std::vector<double> times_us;
            times_us.reserve(iterations);
            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::FftProcessor::compute(
                    raw_signal, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::dsp::FftWindowType::Hanning,
                    hantek::dsp::FftScaleType::LinearRms, n);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
            }
            results.push_back(BenchmarkStats::compute("FFT Radix-2 LinearRms (16384 points)", times_us));
        }

        std::cout << "OK (1024 pts: " << results[first_fft_result].median_us << " us, 65536 pts: "
                  << results[first_fft_result + std::size(fft_sizes) - 1].median_us << " us, 16k RMS: "
                  << results.back().median_us << " us)\n";
    }

    // -------------------------------------------------------------------------
    // 6. Canal Matemático e Curva Paramétrica X-Y (Lissajous)
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 6/8] Canal Matematico e Plano X-Y (Math & XyProcessor) ... " << std::flush;
    {
        constexpr int STANDARD_INPUT_SAMPLES = 50000;
        constexpr int DEEP_INPUT_SAMPLES = 250000;
        constexpr double XY_DESKEW_SECONDS = 0.00005;
        auto sig_a = generate_synthetic_signal(STANDARD_INPUT_SAMPLES);
        auto sig_b = generate_synthetic_signal(STANDARD_INPUT_SAMPLES);
        auto deep_a = generate_synthetic_signal(DEEP_INPUT_SAMPLES);
        auto deep_b = generate_synthetic_signal(DEEP_INPUT_SAMPLES);

        // Math A - B (50k Sa)
        const auto math_standard_result = results.size();
        {
            const size_t iterations = 100;
            std::vector<double> times_us;
            times_us.reserve(iterations);
            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::MathProcessor::compute(
                    hantek::dsp::MathOperator::Subtract,
                    sig_a, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    sig_b, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
            }
            results.push_back(BenchmarkStats::compute("Math Channel A - B (50k Sa)", times_us,
                (sig_a.size() + sig_b.size()) * sizeof(float) * times_us.size(), sig_a.size() * times_us.size()));
        }

        // Math A * B (50k Sa, VoltsSquared C11)
        {
            const size_t iterations = 100;
            std::vector<double> times_us;
            times_us.reserve(iterations);
            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::MathProcessor::compute(
                    hantek::dsp::MathOperator::Multiply,
                    sig_a, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    sig_b, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
            }
            results.push_back(BenchmarkStats::compute("Math Channel A * B (50k Sa)", times_us,
                (sig_a.size() + sig_b.size()) * sizeof(float) * times_us.size(), sig_a.size() * times_us.size()));
        }

        // Math A - B Deep Window (250k Sa)
        const auto math_deep_result = results.size();
        {
            const size_t iterations = 50;
            std::vector<double> times_us;
            times_us.reserve(iterations);
            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::MathProcessor::compute(
                    hantek::dsp::MathOperator::Subtract,
                    deep_a, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    deep_b, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
            }
            results.push_back(BenchmarkStats::compute("Math Channel A - B Deep Window (250k Sa)", times_us,
                (deep_a.size() + deep_b.size()) * sizeof(float) * times_us.size(), deep_a.size() * times_us.size()));
        }

        // X-Y Lissajous com Deskew Temporal (50k points)
        const auto xy_standard_result = results.size();
        {
            const size_t iterations = 100;
            std::vector<double> times_us;
            times_us.reserve(iterations);
            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::XyProcessor::compute(
                    sig_a, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    sig_b, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    XY_DESKEW_SECONDS);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
            }
            results.push_back(BenchmarkStats::compute("X-Y Lissajous with Deskew (50k points)", times_us));
        }

        // X-Y Lissajous Deep Window (250k points)
        {
            const size_t iterations = 25;
            std::vector<double> times_us;
            times_us.reserve(iterations);
            for (size_t it = 0; it < iterations; ++it) {
                auto t0 = std::chrono::steady_clock::now();
                auto res = hantek::dsp::XyProcessor::compute(
                    deep_a, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    deep_b, DSP_SYNTHETIC_SAMPLE_RATE_HZ, hantek::core::PhysicalUnit::Volts,
                    XY_DESKEW_SECONDS);
                auto t1 = std::chrono::steady_clock::now();
                if (res.valid) {
                    times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                }
            }
            results.push_back(BenchmarkStats::compute("X-Y Lissajous Deep Window (250k points)", times_us));
        }
        std::cout << "OK (Math 50k: " << results[math_standard_result].median_us
                  << " us, Math 250k: " << results[math_deep_result].median_us
                  << " us, X-Y 50k: " << results[xy_standard_result].median_us
                  << " us, X-Y 250k: " << results.back().median_us << " us)\n";
    }

    // -------------------------------------------------------------------------
    // 7. Decimação min/max em CPU (8 canais).
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 7/8] Decimacao min/max em CPU (8ch x 100k Sa) ... " << std::flush;
    {
        const size_t num_samples = 100000;
        const size_t target_pixels = 1920; // 1080p
        constexpr float DECIMATION_TONE_STEP_HZ = 200.0F;
        constexpr float OPTIMIZER_SENTINEL = 0.12345F;
        std::vector<std::vector<float>> channels(FULL_CHANNEL_COUNT);
        for (size_t ch = 0; ch < FULL_CHANNEL_COUNT; ++ch) {
            channels[ch] =
                generate_synthetic_signal(num_samples, DECIMATION_TONE_STEP_HZ * (ch + 1));
        }

        const size_t iterations = 100;
        std::vector<double> times_us;
        times_us.reserve(iterations);

        for (size_t it = 0; it < iterations; ++it) {
            auto t0 = std::chrono::steady_clock::now();
            float accum = 0.0F;

            for (size_t ch = 0; ch < FULL_CHANNEL_COUNT; ++ch) {
                const auto& samples = channels[ch];
                double samples_per_pixel = static_cast<double>(num_samples) / static_cast<double>(target_pixels);

                for (size_t px = 0; px < target_pixels; ++px) {
                    size_t start_idx = static_cast<size_t>(px * samples_per_pixel);
                    size_t end_idx = std::min(num_samples, static_cast<size_t>((px + 1) * samples_per_pixel));

                    float min_val = samples[start_idx];
                    float max_val = samples[start_idx];
                    for (size_t i = start_idx + 1; i < end_idx; ++i) {
                        if (samples[i] < min_val) {
                            min_val = samples[i];
                        }
                        if (samples[i] > max_val) {
                            max_val = samples[i];
                        }
                    }
                    accum += min_val + max_val;
                }
            }
            if (accum == OPTIMIZER_SENTINEL) {
                std::cout << " ";
            }
            auto t1 = std::chrono::steady_clock::now();
            times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }

        auto stats = BenchmarkStats::compute("CPU Min/Max Decimation (8ch x 100k Sa -> 1920 columns)", times_us);
        results.push_back(stats);
        std::cout << "OK (Mediana: " << stats.median_us << " us, P95: " << stats.p95_us << " us)\n";
    }

    // -------------------------------------------------------------------------
    // 8. Pool de Memória e Histórico Contínuo em RAM (SampleBatchPool & AcquisitionHistory)
    // -------------------------------------------------------------------------
    std::cout << "[BENCH 8/8] Pool de Memoria e Historico Continuo em RAM ... " << std::flush;
    {
        // 8.1 Benchmark de SampleBatchPool: 50.000 ciclos de acquire e recycle
        {
            constexpr int POOL_SLOTS = 256;
            constexpr int POOL_INITIAL_CHANNEL_CAPACITY_SAMPLES = 1000;
            constexpr int RECYCLED_CHANNELS = 2;
            constexpr int RECYCLED_SAMPLES_PER_CHANNEL = 500;
            constexpr size_t RECYCLED_BATCH_BYTES =
                RECYCLED_CHANNELS * RECYCLED_SAMPLES_PER_CHANNEL * sizeof(float);
            hantek::core::SampleBatchPool pool(POOL_SLOTS, POOL_INITIAL_CHANNEL_CAPACITY_SAMPLES);
            constexpr size_t iterations = 50000;
            constexpr size_t step = 50;
            std::vector<double> times_us;
            times_us.reserve(iterations / step);

            size_t total_recycled_bytes = 0;
            for (size_t i = 0; i < iterations; i += step) {
                auto t0 = std::chrono::steady_clock::now();
                for (size_t s = 0; s < step; ++s) {
                    auto batch = pool.acquire();
                    batch.sequence_id = i + s;
                    batch.channels[0].resize(RECYCLED_SAMPLES_PER_CHANNEL, 1.23F);
                    batch.channels[1].resize(RECYCLED_SAMPLES_PER_CHANNEL, -2.34F);
                    total_recycled_bytes += RECYCLED_BATCH_BYTES;
                    pool.recycle(std::move(batch));
                }
                auto t1 = std::chrono::steady_clock::now();
                times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count() / step);
            }
            auto stats = BenchmarkStats::compute("SampleBatchPool Acquire/Recycle (2ch x 500 Sa)", times_us, total_recycled_bytes, 0, step);
            results.push_back(stats);
        }

        // 8.2 Benchmark de Ingestão e Retenção no AcquisitionHistory (C06/C10)
        {
            hantek::service::AcquisitionHistory history(history_budget_bytes);
            const size_t num_batches = 3000;
            const size_t samples_per_ch = 500;
            std::vector<double> push_times_us;
            push_times_us.reserve(num_batches);
            size_t total_history_bytes = 0;

            hantek::core::SampleBatch sample_batch{};
            constexpr double HISTORY_SAMPLE_RATE_HZ = 200000.0;
            constexpr float FIRST_HISTORY_TONE_HZ = 500.0F;
            constexpr float HISTORY_TONE_STEP_HZ = 100.0F;
            sample_batch.sample_rate_hz = HISTORY_SAMPLE_RATE_HZ;
            for (size_t ch = 0; ch < sample_batch.channels.size(); ++ch) {
                sample_batch.channels[ch] = generate_synthetic_signal(
                    samples_per_ch, FIRST_HISTORY_TONE_HZ + ch * HISTORY_TONE_STEP_HZ,
                    static_cast<float>(HISTORY_SAMPLE_RATE_HZ));
            }

            const size_t samples_per_batch = sample_batch.channels.size() * samples_per_ch;
            for (size_t i = 0; i < num_batches; ++i) {
                sample_batch.sequence_id = i;
                sample_batch.timestamp_seconds = static_cast<double>(i) * (samples_per_ch / HISTORY_SAMPLE_RATE_HZ);
                auto t0 = std::chrono::steady_clock::now();
                history.publish(sample_batch);
                auto t1 = std::chrono::steady_clock::now();
                push_times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                total_history_bytes += samples_per_batch * sizeof(float);
            }

            auto stats = BenchmarkStats::compute("AcquisitionHistory Streaming Ingestion & Eviction (" +
                                                 std::to_string(history_budget_bytes / mib) + " MiB Budget)",
                                                 push_times_us, total_history_bytes, num_batches * samples_per_batch);
            results.push_back(stats);

            history_final_status = history.status();

            // 8.3 Benchmark de Leitura de Janela Contínua (Multi-Block Span Query)
            const size_t query_iterations = 500;
            const size_t span_blocks = 32; // 32 blocos = 16.000 amostras
            std::vector<double> query_times_us;
            query_times_us.reserve(query_iterations);
            size_t total_queried_samples = 0;

            const uint64_t gen = history.generation();
            const uint64_t first_seq = history_final_status.first.value_or(0);
            const uint64_t last_seq = history_final_status.last.value_or(0);
            const uint64_t valid_range = (last_seq > first_seq + span_blocks) ? (last_seq - first_seq - span_blocks) : 1;

            constexpr int HISTORY_QUERY_STRIDE = 37;
            for (size_t q = 0; q < query_iterations; ++q) {
                uint64_t query_first = first_seq + ((q * HISTORY_QUERY_STRIDE) % valid_range);
                bool is_continuous = false;
                auto t0 = std::chrono::steady_clock::now();
                auto span = history.read_continuous_channel_span(gen, query_first, span_blocks, 0, is_continuous);
                auto t1 = std::chrono::steady_clock::now();
                if (!span.empty() && is_continuous) {
                    query_times_us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
                    total_queried_samples += span.size();
                }
            }

            if (!query_times_us.empty()) {
                auto q_stats = BenchmarkStats::compute(
                    "AcquisitionHistory Multi-Block Span Query (32 blocks = 16k Sa)",
                    query_times_us, total_queried_samples * sizeof(float), total_queried_samples);
                results.push_back(q_stats);
            }
        }
        std::cout << "OK (Pool: " << results[results.size() - 3].median_us
                  << " us, History Push: " << results[results.size() - 2].median_us
                  << " us, Span Query: " << results.back().median_us << " us)\n";
    }

    const size_t final_rss = get_current_rss_bytes();
    std::cout << "\n Final Process RSS Memory: " << (final_rss / bench::BYTES_PER_MIB) << " MB "
              << "(Delta: " << ((static_cast<double>(final_rss) - initial_rss) / bench::BYTES_PER_MIB) << " MB)\n\n";

    // -------------------------------------------------------------------------
    // Tabela Sumária de Resultados
    // -------------------------------------------------------------------------
    constexpr int OPERATION_COLUMN_WIDTH = 72;
    constexpr int LATENCY_COLUMN_WIDTH = 12;
    constexpr int THROUGHPUT_COLUMN_WIDTH = 14;
    constexpr int SUMMARY_SEPARATOR_WIDTH = 124;
    constexpr int THROUGHPUT_TEXT_CHARS = 5;
    constexpr int SAMPLE_RATE_TEXT_CHARS = 6;
    constexpr int LATENCY_TEXT_CHARS = 6;
    constexpr int STDDEV_TEXT_CHARS = 5;
    std::cout << "========================================================================================================================\n"
              << std::left
              << std::setw(OPERATION_COLUMN_WIDTH) << "Operacao de Pipeline"
              << std::setw(LATENCY_COLUMN_WIDTH) << "Mediana"
              << std::setw(LATENCY_COLUMN_WIDTH) << "P95"
              << std::setw(LATENCY_COLUMN_WIDTH) << "P99"
              << std::setw(LATENCY_COLUMN_WIDTH) << "Desv. Pad."
              << std::setw(THROUGHPUT_COLUMN_WIDTH) << "Vazao"
              << "\n"
              << std::string(SUMMARY_SEPARATOR_WIDTH, '-') << "\n";

    for (const auto& s : results) {
        std::string rate_str = "-";
        if (s.throughput_mbs > 0.0) {
            rate_str = std::to_string(s.throughput_mbs).substr(0, THROUGHPUT_TEXT_CHARS) + " MiB/s";
        } else if (s.rate_ksas > 0.0) {
            rate_str = std::to_string(s.rate_ksas).substr(0, SAMPLE_RATE_TEXT_CHARS) + " kSa/s";
        }

        std::cout << std::left
                  << std::setw(OPERATION_COLUMN_WIDTH) << s.name
                  << std::setw(LATENCY_COLUMN_WIDTH) << (std::to_string(s.median_us).substr(0, LATENCY_TEXT_CHARS) + " us")
                  << std::setw(LATENCY_COLUMN_WIDTH) << (std::to_string(s.p95_us).substr(0, LATENCY_TEXT_CHARS) + " us")
                  << std::setw(LATENCY_COLUMN_WIDTH) << (std::to_string(s.p99_us).substr(0, LATENCY_TEXT_CHARS) + " us")
                  << std::setw(LATENCY_COLUMN_WIDTH) << (std::to_string(s.stddev_us).substr(0, STDDEV_TEXT_CHARS) + " us")
                  << std::setw(THROUGHPUT_COLUMN_WIDTH) << rate_str
                  << "\n";
    }
    std::cout << "========================================================================================================================\n\n";

    // -------------------------------------------------------------------------
    // Exportação opcional do relatório estruturado em JSON.
    // -------------------------------------------------------------------------
    if (json_path) {
        std::ofstream json_out(json_path);
        if (!json_out) {
            std::cerr << "Falha ao abrir relatório: " << json_path << '\n';
            return 1;
        }
        const auto now = std::time(nullptr);
        json_out << "{\n"
                 << "  \"timestamp\": \"" << std::put_time(std::gmtime(&now), "%Y-%m-%dT%H:%M:%SZ") << "\",\n"
                 << "  \"task\": \"G36/C19\",\n"
                 << "  \"sync_on_close\": " << (sync_on_close ? "true" : "false") << ",\n"
                 << "  \"capture_channels\": " << channel_count << ",\n"
                 << "  \"capture_format\": \"" << sample_format << "\",\n"
                 << "  \"capture_version\": 5,\n"
                 << "  \"replay_cache_enabled\": " << (cache_limit != 0 ? "true" : "false") << ",\n"
                 << "  \"replay_cache_limit_bytes\": " << cache_limit << ",\n"
                 << "  \"replay_cache_hits\": " << replay_cache_hits << ",\n"
                 << "  \"replay_cache_misses\": " << replay_cache_misses << ",\n"
                 << "  \"replay_cache_bytes\": " << replay_cache_bytes << ",\n"
                 << "  \"history_budget_bytes\": " << history_budget_bytes << ",\n"
                 << "  \"history_blocks_retained\": " << history_final_status.blocks << ",\n"
                 << "  \"history_evicted_blocks\": " << history_final_status.evicted << ",\n"
                 << "  \"history_duration_sec\": " << history_final_status.retained_duration_sec << ",\n"
                 << "  \"environment\": {\n"
                 << "    \"compiler\": \"" LIBRESCOPE_BENCH_COMPILER "\",\n"
                 << "    \"build_type\": \"" LIBRESCOPE_BENCH_CONFIG "\",\n"
                 << "    \"cxx_standard\": \"C++23\",\n"
                 << "    \"os\": \"" LIBRESCOPE_BENCH_OS "\",\n"
                 << "    \"architecture\": \"" << target_architecture() << "\",\n"
#ifdef _WIN32
                 << "    \"rss_measurement\": \"current_working_set\",\n"
#else
                 << "    \"rss_measurement\": \"peak_rss\",\n"
#endif
                 << "    \"initial_rss_mb\": " << (initial_rss / bench::BYTES_PER_MIB) << ",\n"
                 << "    \"final_rss_mb\": " << (final_rss / bench::BYTES_PER_MIB) << "\n"
                 << "  },\n"
                 << "  \"sla_targets\": {\n"
                 << "    \"desktop_frametime_p95_ms\": 10.0,\n"
                 << "    \"desktop_dsp_latency_p95_ms\": 5.0,\n"
                 << "    \"desktop_capture_write_throughput_min_mbs\": 20.0,\n"
                 << "    \"embedded_frametime_p95_ms\": 25.0,\n"
                 << "    \"embedded_dsp_latency_p95_ms\": 15.0\n"
                 << "  },\n"
                 << "  \"benchmarks\": [\n";

        for (size_t i = 0; i < results.size(); ++i) {
            const auto& s = results[i];
            json_out << "    {\n"
                     << "      \"name\": \"" << s.name << "\",\n"
                     << "      \"iterations\": " << s.count << ",\n"
                     << "      \"operations_per_timing\": " << s.operations_per_timing << ",\n"
                     << "      \"measured_bytes\": " << s.measured_bytes << ",\n"
                     << "      \"measured_samples\": " << s.measured_samples << ",\n"
                     << "      \"min_us\": " << s.min_us << ",\n"
                     << "      \"median_us\": " << s.median_us << ",\n"
                     << "      \"p95_us\": " << s.p95_us << ",\n"
                     << "      \"p99_us\": " << s.p99_us << ",\n"
                     << "      \"max_us\": " << s.max_us << ",\n"
                     << "      \"mean_us\": " << s.mean_us << ",\n"
                     << "      \"stddev_us\": " << s.stddev_us << ",\n"
                     << "      \"throughput_mbs\": " << s.throughput_mbs << ",\n"
                     << "      \"rate_ksas\": " << s.rate_ksas << "\n"
                     << "    }" << (i + 1 < results.size() ? "," : "") << "\n";
        }
        json_out << "  ]\n}\n";
        json_out.close();
        if (!json_out) {
            std::cerr << "Falha ao gravar relatório: " << json_path << '\n';
            return 1;
        }
    }

    std::cout << "\nAll G36/C19 performance benchmark pipelines executed successfully!\n";
    return 0;
}
