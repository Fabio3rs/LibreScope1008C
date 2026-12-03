#pragma once
#include <filesystem>

#include <string>
#include <vector>
#include <array>
#include <optional>
#include <expected>
#include <cstdint>
#include <QImage>
#include <QString>
#include <QVariantMap>

#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/calibration/probe_profile.hpp"

namespace hantek::storage {

/// Opções de personalização e metadados para emissão de relatórios técnicos (G33)
struct ReportOptions {
    static constexpr int DEFAULT_CHART_WIDTH_PX = 1200;
    static constexpr int DEFAULT_CHART_HEIGHT_PX = 600;

    std::string title{"Relatório de Diagnóstico Osciloscópico"};
    std::string subtitle{"LibreScope 1008C - Diagnóstico de Sinais Automotivos e Industriais"};
    std::string vehicle_or_equipment{"Veículo de Teste / Bancada"};
    std::string technician_name{"Técnico Responsável"};
    std::string company_name{"LibreScope Diagnostic Systems"};
    std::string notes;
    std::string timestamp; ///< ISO ou texto formatado; se vazio, usa data e hora atuais

    // Opções de apresentação gráfica
    bool print_friendly{true};             ///< Fundo branco e traços contrastantes para economia de tinta
    bool include_waveform_image{true};     ///< Inclui o gráfico de formas de onda renderizado
    bool include_measurements_table{true}; ///< Inclui tabela detalhada das 20 medidas físicas
    bool include_channel_configs{true};    ///< Inclui tabela de configuração analógica (V/div, pontas, etc.)
    bool include_analysis_summary{true};   ///< Inclui sumário de FFT, Math, X-Y e Cursores se ativos
    bool include_generator_info{false};    ///< Inclui informações do gerador digital

    // Recorte de região temporal
    double start_time_s{0.0};
    double end_time_s{-1.0};               ///< Se <= 0 ou < start_time_s, exporta todo o sinal disponível

    // Dimensões do gráfico gerado para impressão/relatório
    int chart_width{DEFAULT_CHART_WIDTH_PX};
    int chart_height{DEFAULT_CHART_HEIGHT_PX};

    [[nodiscard]] static ReportOptions from_variant_map(const QVariantMap& map);
    [[nodiscard]] QVariantMap to_variant_map() const;
};

/// Dados e traços analógicos e digitais preparados para exportação
struct WaveformExportData {
    static constexpr double DEFAULT_SAMPLE_RATE_HZ = 100'000.0;
    static constexpr double DEFAULT_TIMEBASE_S_PER_DIVISION = 0.001;

    std::optional<core::SignalSource> source;
    std::optional<core::TimeQuality> time_quality;
    bool gap_before{false};
    uint64_t gap_duration_ns{0};
    double sample_rate_hz{DEFAULT_SAMPLE_RATE_HZ};
    double timebase_s_per_div{DEFAULT_TIMEBASE_S_PER_DIVISION};
    int timebase_index{3};
    std::string trigger_description{"CH1 Borda de Subida @ 0.00 V"};
    std::string acquisition_mode{"Triggered"};

    struct ChannelData {
        int channel_id{1};                 ///< 1..8
        bool active{true};
        std::string name{"CH1"};
        double volt_div{1.0};
        double offset_volts{0.0};
        bool inverted{false};
        std::string color{"#FFE600"};
        std::string probe_name{"1X (Direta)"};
        std::string unit{"V"};
        std::vector<float> samples;
        core::ChannelStatistics stats{};
    };

    std::array<ChannelData, core::SampleBatch::CHANNEL_SLOTS> channels{};
    std::optional<ChannelData> reference_trace;
    double reference_sample_rate_hz{0.0};
    std::optional<ChannelData> math_trace;
    std::optional<std::string> generator_summary;
};

/// Gerador e exportador unificado de relatórios técnicos, imagens e tabelas (G33)
class ReportGenerator {
public:
    /**
     * @brief Renderiza uma imagem em raster (QImage) do osciloscópio com reticulado, marcadores e badges
     */
    [[nodiscard]] static QImage render_waveform_image(
        const WaveformExportData& data,
        const ReportOptions& options);

    /**
     * @brief Exporta a imagem do gráfico para arquivo (.png, .jpg, .bmp)
     */
    [[nodiscard]] static std::expected<void, std::string> export_waveform_image_file(
        const std::filesystem::path& filepath,
        const WaveformExportData& data,
        const ReportOptions& options);

    /**
     * @brief Gera relatório técnico de diagnóstico em PDF formatado para impressão A4
     */
    [[nodiscard]] static std::expected<void, std::string> generate_pdf_report(
        const std::filesystem::path& filepath,
        const WaveformExportData& data,
        const ReportOptions& options);

    /**
     * @brief Gera relatório técnico em HTML5 auto-contido com gráfico em Base64
     */
    [[nodiscard]] static std::expected<void, std::string> generate_html_report(
        const std::filesystem::path& filepath,
        const WaveformExportData& data,
        const ReportOptions& options);

    /**
     * @brief Exporta tabela de dados numéricos (CSV científico ou formatos legados Scope.exe)
     * Formatos suportados: "csv", "txt", "tsv", "xls", "doc"
     */
    [[nodiscard]] static std::expected<void, std::string> export_data_table(
        const std::filesystem::path& filepath,
        const WaveformExportData& data,
        const std::string& format = "csv",
        double start_time_s = 0.0,
        double end_time_s = -1.0);
};

} // namespace hantek::storage
