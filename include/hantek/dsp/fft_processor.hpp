#pragma once

#include <vector>
#include <span>
#include <complex>
#include <cstdint>

namespace hantek::dsp {

/// Tipos de janelas de ponderação espectral suportadas pelo HTFFTDll.dll
enum class FftWindowType {
    Rectangular = 0, ///< Janela retangular (sem atenuação nas bordas)
    Hanning     = 1, ///< Janela de Hanning (0.5 - 0.5 * cos)
    Hamming     = 2, ///< Janela de Hamming (0.54 - 0.46 * cos)
    Blackman    = 3, ///< Janela de Blackman (0.42 - 0.5 * cos + 0.08 * cos2)
    Bartlett    = 4, ///< Janela triangular / Bartlett
    Flattop     = 5  ///< Janela Flattop para medição precisa de amplitude
};

/// Escala de exibição do espectro
enum class FftScaleType {
    Linear      = 0, ///< Escala linear em Volts de pico (V_peak)
    Decibels    = 1, ///< Escala logarítmica original do HTFFTDll (20 * log10(V_peak); senoide 1 Vpk = 0.0 dB)
    DecibelsRms = 2, ///< Escala dBV padrão referenciada a 1 V RMS (20 * log10(V_rms); senoide 1 Vpk = -3.01 dBV)
    LinearRms   = 3  ///< Escala linear em Volts RMS (V_rms; senoide 1 Vpk = 0.7071 V RMS)
};

/// Resultado do cálculo da FFT
struct FftResult {
    std::vector<double> magnitudes; ///< Magnitudes espectrais dos bins positivos (0 até N/2)
    std::vector<double> phases;     ///< Fases espectrais dos bins positivos (-pi a +pi radianos)
    double frequency_step{0.0};     ///< Espaçamento entre bins (Hz)
    double window_duration{0.0};    ///< Duração das amostras reais (s), sem zero padding
    double nyquist_frequency{0.0};  ///< Frequência máxima de Nyquist (taxa / 2)
    size_t peak_bin_index{0};       ///< Índice do bin de maior energia
    double peak_frequency{0.0};     ///< Frequência correspondente ao pico máximo
    double peak_magnitude{0.0};     ///< Magnitude no pico máximo
    bool valid{false};              ///< Indica se o cálculo foi concluído com sucesso
};

enum class FftOutput { MagnitudeAndPhase, MagnitudeOnly };

/**
 * @brief Processador de Transformada Rápida de Fourier (FFT)
 * 
 * Reconstrução em C++23 do algoritmo Cooley-Tukey Radix-2 extraído de
 * HTFFTDll.dll: dsoHTFFT (0x10001350) e SetFFTWindow (0x100010C0).
 */
class FftProcessor {
public:
    static constexpr int MIN_INPUT_SAMPLES = 16;
    static constexpr int MIN_CONFIGURED_FFT_SAMPLES = 256;
    static constexpr int MAX_FFT_SAMPLES = 65536;
    static constexpr int DEFAULT_FFT_SAMPLES = 1024;

    [[nodiscard]] static constexpr bool valid_configured_size(int size) noexcept {
        return size >= MIN_CONFIGURED_FFT_SAMPLES && size <= MAX_FFT_SAMPLES && (size & (size - 1)) == 0;
    }

    /**
     * @brief Calcula a FFT para um conjunto de amostras
     * 
     * @param samples Amostras de sinal em ponto flutuante (Volts)
     * @param sample_rate Taxa de amostragem em Hz
     * @param window Janela de ponderação selecionada
     * @param scale Escala linear ou logarítmica (dBV)
     * @param target_size Tamanho da FFT (potência de 2: 512, 1024, 2048, 4096; 0 para auto)
     * @param start_offset Deslocamento inicial da região (0 para início)
     * @param count Quantidade de amostras da região (0 para até o fim)
     * @param output Use MagnitudeOnly para deixar o vetor de fases vazio
     * @return FftResult Estrutura com os bins e métricas de frequência
     */
    [[nodiscard]] static FftResult compute(
        std::span<const float> samples,
        double sample_rate,
        FftWindowType window = FftWindowType::Hanning,
        FftScaleType scale = FftScaleType::Decibels,
        size_t target_size = DEFAULT_FFT_SAMPLES,
        size_t start_offset = 0,
        size_t count = 0,
        FftOutput output = FftOutput::MagnitudeAndPhase
    );

    /// Gera os coeficientes da janela de ponderação selecionada
    [[nodiscard]] static std::vector<double> generate_window(size_t n, FftWindowType type);
};

} // namespace hantek::dsp
