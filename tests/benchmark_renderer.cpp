#include <iostream>
#include <vector>
#include <chrono>
#include <numeric>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numbers>
#include "hantek/core/types.hpp"
#include "hantek/dsp/measurements.hpp"

namespace {

constexpr float DEFAULT_SYNTHETIC_FREQUENCY_HZ = 1000.0F;
constexpr int DEFAULT_RENDER_ITERATIONS = 100;
constexpr float PLOT_CENTER_FRACTION = 0.5F;
constexpr float PLOT_VERTICAL_DIVISIONS = 8.0F;
constexpr float PLOT_VOLTS_PER_DIVISION = 1.0F;
constexpr int COORDINATES_PER_VERTEX = 2;
constexpr double P95_FRACTION = 0.95;
constexpr double P99_FRACTION = 0.99;
constexpr float OPTIMIZER_SENTINEL = 0.12345F;

} // namespace

// Simulação de caminho QPainter (Qt Widgets)
struct QPainterSimStats {
    double avg_time_us{0.0};
    double p95_time_us{0.0};
    double p99_time_us{0.0};
    size_t memory_bytes{0};
};

// Simulação de caminho QSGGeometry (Scene Graph)
struct SceneGraphSimStats {
    double avg_time_us{0.0};
    double p95_time_us{0.0};
    double p99_time_us{0.0};
    size_t vertex_count{0};
    size_t memory_bytes{0};
};

static std::vector<float> generate_synthetic_samples(size_t count,
                                                     float freq = DEFAULT_SYNTHETIC_FREQUENCY_HZ) {
    constexpr float SYNTHETIC_SAMPLE_RATE_HZ = 200000.0F;
    constexpr float SYNTHETIC_SINE_PEAK_V = 2.0F;
    constexpr int IGNITION_PULSE_PERIOD_SAMPLES = 2000;
    constexpr int IGNITION_PULSE_WIDTH_SAMPLES = 5;
    constexpr float IGNITION_PULSE_HEIGHT_V = 8.5F;
    std::vector<float> data(count);
    float dt = 1.0F / SYNTHETIC_SAMPLE_RATE_HZ;
    for (size_t i = 0; i < count; ++i) {
        float t = i * dt;
        // Senoide com transiente estreito de ignição periódica a cada 2000 amostras
        float val = SYNTHETIC_SINE_PEAK_V * std::sin(2.0F * std::numbers::pi_v<float> * freq * t);
        if (i % IGNITION_PULSE_PERIOD_SAMPLES < IGNITION_PULSE_WIDTH_SAMPLES) {
            val += IGNITION_PULSE_HEIGHT_V; // Pico estreito de centelha
        }
        data[i] = val;
    }
    return data;
}

// Testa caminho QPainter (itera todas as amostras e calcula coordenadas QPointF para polyline)
static QPainterSimStats benchmark_qpainter_path(const std::vector<float>& samples, size_t channels, float width,
                                              float height, int iterations = DEFAULT_RENDER_ITERATIONS) {
    std::vector<double> frame_times_us;
    frame_times_us.reserve(iterations);

    float y_mid = height * PLOT_CENTER_FRACTION;
    float pixels_per_volt = (height / PLOT_VERTICAL_DIVISIONS) / PLOT_VOLTS_PER_DIVISION;

    for (int it = 0; it < iterations; ++it) {
        auto t0 = std::chrono::high_resolution_clock::now();

        size_t total_points = 0;
        for (size_t ch = 0; ch < channels; ++ch) {
            // Em QPainter, traçar polylines de milhões de pontos gera objetos QPointF na heap/stack
            float dx = width / static_cast<float>(samples.size() > 1 ? samples.size() - 1 : 1);
            float accum = 0.0F;
            for (size_t i = 0; i < samples.size(); ++i) {
                float x = i * dx;
                float y = y_mid - samples[i] * pixels_per_volt;
                accum += x + y;
                total_points++;
            }
            if (accum == OPTIMIZER_SENTINEL) {
                std::cout << " "; // Evita eliminação por otimizador
            }
        }

        auto t1 = std::chrono::high_resolution_clock::now();
        double elapsed_us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        frame_times_us.push_back(elapsed_us);
    }

    std::ranges::sort(frame_times_us);
    double sum = std::accumulate(frame_times_us.begin(), frame_times_us.end(), 0.0);
    double avg = sum / frame_times_us.size();
    double p95 = frame_times_us[static_cast<size_t>(std::ceil(frame_times_us.size() * P95_FRACTION)) - 1];
    double p99 = frame_times_us[static_cast<size_t>(std::ceil(frame_times_us.size() * P99_FRACTION)) - 1];

    return QPainterSimStats{
        .avg_time_us = avg,
        .p95_time_us = p95,
        .p99_time_us = p99,
        .memory_bytes = channels * samples.size() * sizeof(float) * COORDINATES_PER_VERTEX
    };
}

// Testa caminho QSGGeometry Scene Graph (Decimação adaptativa Min/Max com limite no target_pixels da tela)
static SceneGraphSimStats benchmark_scenegraph_path(const std::vector<float>& samples, size_t channels, float width,
                                                   float height, int iterations = DEFAULT_RENDER_ITERATIONS) {
    std::vector<double> frame_times_us;
    frame_times_us.reserve(iterations);

    float y_mid = height * PLOT_CENTER_FRACTION;
    float pixels_per_volt = (height / PLOT_VERTICAL_DIVISIONS) / PLOT_VOLTS_PER_DIVISION;
    size_t target_pixels = static_cast<size_t>(width);

    size_t total_vertices_per_frame = 0;
    constexpr int MIN_MAX_VERTICES_PER_PIXEL = 2;

    for (int it = 0; it < iterations; ++it) {
        auto t0 = std::chrono::high_resolution_clock::now();

        total_vertices_per_frame = 0;
        for (size_t ch = 0; ch < channels; ++ch) {
            size_t n_samples = samples.size();

            if (n_samples > target_pixels * MIN_MAX_VERTICES_PER_PIXEL) {
                // Min/Max decimation
                double samples_per_pixel = static_cast<double>(n_samples) / static_cast<double>(target_pixels);
                float accum = 0.0F;

                for (size_t px = 0; px < target_pixels; ++px) {
                    size_t start_idx = static_cast<size_t>(px * samples_per_pixel);
                    size_t end_idx = std::min(n_samples, static_cast<size_t>((px + 1) * samples_per_pixel));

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

                    float x = static_cast<float>(px);
                    float y1 = y_mid - min_val * pixels_per_volt;
                    float y2 = y_mid - max_val * pixels_per_volt;
                    accum += x + y1 + y2;
                    total_vertices_per_frame += MIN_MAX_VERTICES_PER_PIXEL;
                }
                if (accum == OPTIMIZER_SENTINEL) {
                    std::cout << " ";
                }
            } else {
                total_vertices_per_frame += n_samples;
            }
        }

        auto t1 = std::chrono::high_resolution_clock::now();
        double elapsed_us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        frame_times_us.push_back(elapsed_us);
    }

    std::ranges::sort(frame_times_us);
    double sum = std::accumulate(frame_times_us.begin(), frame_times_us.end(), 0.0);
    double avg = sum / frame_times_us.size();
    double p95 = frame_times_us[static_cast<size_t>(std::ceil(frame_times_us.size() * P95_FRACTION)) - 1];
    double p99 = frame_times_us[static_cast<size_t>(std::ceil(frame_times_us.size() * P99_FRACTION)) - 1];

    return SceneGraphSimStats{
        .avg_time_us = avg,
        .p95_time_us = p95,
        .p99_time_us = p99,
        .vertex_count = total_vertices_per_frame,
        .memory_bytes = total_vertices_per_frame * sizeof(float) * COORDINATES_PER_VERTEX
    };
}

int main() {
    std::cout << "========================================================================================\n"
              << " Hantek 1008C Native - Renderer Benchmark: Qt Widgets (QPainter) vs. Qt Quick (Scene Graph)\n"
              << "========================================================================================\n"
              << " NOTA DE ARQUITETURA:\n"
              << " Este teste afere o tempo de construcao de geometria na CPU (decimacao Min/Max adaptativa\n"
              << " para alimentar nos QSGGeometry vs. caminho QPainter). No Scene Graph, o trabalho pesado de\n"
              << " rasterizacao e transferido via hardware para a GPU (OpenGL ES / Vulkan), mantendo a CPU\n"
              << " livre para o processamento de sinal em tempo real e a gravacao headless.\n"
              << "========================================================================================\n\n";

    constexpr int FRAMES_PER_RENDERER = 40;
    const float screen_width = 1920.0F; // 1080p
    const float screen_height = 1080.0F;
    constexpr double MICROSECONDS_PER_MILLISECOND = 1000.0;
    constexpr int CHANNEL_COLUMN_WIDTH = 10;
    constexpr int COUNT_COLUMN_WIDTH = 14;
    constexpr int TIMING_HEADER_WIDTH = 16;
    constexpr int TIMING_VALUE_WIDTH = 14;
    constexpr int SPEEDUP_HEADER_WIDTH = 12;
    constexpr int SPEEDUP_VALUE_WIDTH = 10;
    constexpr int SUMMARY_SEPARATOR_WIDTH = 104;
    constexpr int MILLISECOND_VALUE_CHARS = 5;
    constexpr int SPEEDUP_VALUE_CHARS = 4;

    std::vector<size_t> sample_sizes = {10'000, 100'000, 1'000'000};
    std::vector<size_t> channel_counts = {1, 4, 8};

    std::cout << std::left
              << std::setw(CHANNEL_COLUMN_WIDTH) << "Canais"
              << std::setw(COUNT_COLUMN_WIDTH) << "Amostras/Ch"
              << std::setw(TIMING_HEADER_WIDTH) << "QPainter Avg"
              << std::setw(TIMING_HEADER_WIDTH) << "QPainter P95"
              << std::setw(TIMING_HEADER_WIDTH) << "QSG Avg"
              << std::setw(TIMING_HEADER_WIDTH) << "QSG P95"
              << std::setw(COUNT_COLUMN_WIDTH) << "Vértices GPU"
              << std::setw(SPEEDUP_HEADER_WIDTH) << "Speedup"
              << "\n"
              << std::string(SUMMARY_SEPARATOR_WIDTH, '-') << "\n";

    for (size_t ch : channel_counts) {
        for (size_t n : sample_sizes) {
            auto samples = generate_synthetic_samples(n);

            auto widget_res = benchmark_qpainter_path(samples, ch, screen_width, screen_height, FRAMES_PER_RENDERER);
            auto qsg_res = benchmark_scenegraph_path(samples, ch, screen_width, screen_height, FRAMES_PER_RENDERER);

            double speedup = (qsg_res.avg_time_us > 0.0) ? (widget_res.avg_time_us / qsg_res.avg_time_us) : 1.0;

            std::cout << std::left
                      << std::setw(CHANNEL_COLUMN_WIDTH) << ch
                      << std::setw(COUNT_COLUMN_WIDTH) << n
                      << std::setw(TIMING_VALUE_WIDTH)
                      << (std::to_string(widget_res.avg_time_us / MICROSECONDS_PER_MILLISECOND)
                              .substr(0, MILLISECOND_VALUE_CHARS) + " ms")
                      << std::setw(TIMING_VALUE_WIDTH)
                      << (std::to_string(widget_res.p95_time_us / MICROSECONDS_PER_MILLISECOND)
                              .substr(0, MILLISECOND_VALUE_CHARS) + " ms")
                      << std::setw(TIMING_VALUE_WIDTH)
                      << (std::to_string(qsg_res.avg_time_us / MICROSECONDS_PER_MILLISECOND)
                              .substr(0, MILLISECOND_VALUE_CHARS) + " ms")
                      << std::setw(TIMING_VALUE_WIDTH)
                      << (std::to_string(qsg_res.p95_time_us / MICROSECONDS_PER_MILLISECOND)
                              .substr(0, MILLISECOND_VALUE_CHARS) + " ms")
                      << std::setw(COUNT_COLUMN_WIDTH) << qsg_res.vertex_count
                      << std::setw(SPEEDUP_VALUE_WIDTH) << (std::to_string(speedup).substr(0, SPEEDUP_VALUE_CHARS) + "x")
                      << "\n";
        }
        std::cout << std::string(SUMMARY_SEPARATOR_WIDTH, '-') << "\n";
    }

    std::cout << "\n[OK] Benchmark completed successfully.\n";
    return 0;
}
