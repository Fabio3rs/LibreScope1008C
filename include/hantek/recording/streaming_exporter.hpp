#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <filesystem>
#include <functional>
#include <atomic>
#include <expected>
#include <optional>

#include "hantek/core/errors.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"

namespace hantek::recording {

/// Formatos de arquivo de exportação suportados
enum class ExportFileFormat {
    Csv,            ///< CSV RFC 4180 padrão científico (Time_s, CH1_V, ...)
    LegacyTsv,      ///< Formato de texto tabular (.tsv/.txt) compatível com Scope.exe
    Amr,            ///< Formato binário proprietário Hantek HTK-DSO-AM
    ScopeCsv        ///< Layout de compatibilidade para o importador Scope.exe 1.0.30
};

struct ScopeCsvSettings {
    double seconds_per_division{};
    unsigned probe_index{};
    unsigned volt_div_index{};
};

/// Referência temporal para as colunas de tempo no arquivo exportado
enum class TimeReference {
    RelativeSeconds,    ///< 0.000000000 a partir da primeira amostra exportada
    AbsoluteTimestamp,  ///< Timestamp absoluto do host/hardware em segundos (double)
    SampleIndex         ///< Índice sequencial de amostra inteiro (0, 1, 2, ...)
};

/// Configurações e opções da exportação
struct ExportOptions {
    static constexpr int DEFAULT_CHUNK_SAMPLES = 4096;
    static constexpr int DEFAULT_VOLTAGE_DECIMALS = 5;

    ExportFileFormat format{ExportFileFormat::Csv};
    TimeReference time_reference{TimeReference::RelativeSeconds};
    uint8_t channel_mask{ALL_CAPTURE_CHANNELS_MASK}; ///< Máscara de canais a exportar (bit 0 = CH1, ..., bit 7 = CH8)
    std::optional<uint64_t> start_sample;   ///< Amostra inicial (std::nullopt = início da gravação)
    std::optional<uint64_t> sample_count;   ///< Quantidade de amostras (std::nullopt = até o fim da gravação)
    bool include_gap_column{true};          ///< Usa a coluna Gap no CSV. Sem ela, escreve comentários de lacuna.
    bool keep_partial_on_error{false};      ///< Se falso, remove arquivo parcial em caso de erro ou cancelamento
    size_t chunk_samples{DEFAULT_CHUNK_SAMPLES};             ///< Tamanho do lote de processamento em memória (streaming O(1))
    int float_precision{DEFAULT_VOLTAGE_DECIMALS};                 ///< Dígitos de precisão fracionária para tensões
    std::optional<ScopeCsvSettings> scope_csv_settings;
};

/// Informações periódicas de progresso da exportação
struct ExportProgress {
    uint64_t samples_written{0};            ///< Amostras por canal já escritas
    uint64_t total_samples{0};              ///< Amostras totais por canal a escrever
    double progress_fraction{0.0};          ///< Fração de conclusão entre 0.0 e 1.0
};

/// Resumo quantitativo pós-exportação
struct ExportSummary {
    uint64_t samples_written_per_channel{0};
    size_t active_channels_count{0};
    uint64_t bytes_written{0};
    double duration_seconds{0.0}; ///< Sum of sample spans excluding gaps, or zero if timing is unknown.
    size_t gaps_recorded{0};
    std::filesystem::path output_path;
    uint64_t host_time_regressions{0}; ///< Backward steps between adjacent estimated CSV host times.
};

/// Callback periódico de progresso. Retornar false solicita cancelamento cooperativo.
using ProgressCallback = std::function<bool(const ExportProgress& progress)>;

/// Exportador de sessões e regiões por streaming com consumo de memória estritamente limitado
class StreamingExporter {
public:
    StreamingExporter();
    ~StreamingExporter();

    // Proíbe cópia
    StreamingExporter(const StreamingExporter&) = delete;
    StreamingExporter& operator=(const StreamingExporter&) = delete;

    // Permite movimento
    StreamingExporter(StreamingExporter&&) noexcept = default;
    StreamingExporter& operator=(StreamingExporter&&) noexcept = default;

    /**
     * @brief Exporta dados de um IndexedCaptureReader para disco em streaming
     * @param reader Leitor indexado já inicializado e aberto
     * @param output_path Caminho do arquivo a ser gravado (suporta caminhos Unicode e espaços)
     * @param options Configurações de formatação, região e canais
     * @param progress_cb Callback de progresso (opcional). Se retornar false, a exportação cancela cooperativamente.
     * @param cancel_flag Flag atômica de cancelamento externo (opcional)
     * @return ExportSummary em caso de sucesso, ou core::DeviceError em falha
     */
    [[nodiscard]] std::expected<ExportSummary, core::DeviceError> export_to_file(
        IndexedCaptureReader& reader,
        const std::filesystem::path& output_path,
        const ExportOptions& options = {},
        ProgressCallback progress_cb = nullptr,
        const std::atomic<bool>* cancel_flag = nullptr
    );

private:
    [[nodiscard]] std::expected<ExportSummary, core::DeviceError> export_scope_csv(
        IndexedCaptureReader& reader, const std::filesystem::path& output_path,
        const ExportOptions& options, uint64_t start_sample, uint64_t total_samples,
        uint8_t effective_mask, ProgressCallback progress_cb, const std::atomic<bool>* cancel_flag);

    [[nodiscard]] std::expected<ExportSummary, core::DeviceError> export_csv(
        IndexedCaptureReader& reader,
        const std::filesystem::path& output_path,
        const ExportOptions& options,
        uint64_t start_sample,
        uint64_t total_samples,
        uint8_t effective_mask,
        const std::array<core::PhysicalUnit, CAPTURE_CHANNEL_SLOTS>& units,
        ProgressCallback progress_cb,
        const std::atomic<bool>* cancel_flag
    );

    [[nodiscard]] std::expected<ExportSummary, core::DeviceError> export_tsv(
        IndexedCaptureReader& reader,
        const std::filesystem::path& output_path,
        const ExportOptions& options,
        uint64_t start_sample,
        uint64_t total_samples,
        uint8_t effective_mask,
        ProgressCallback progress_cb,
        const std::atomic<bool>* cancel_flag
    );

    [[nodiscard]] std::expected<ExportSummary, core::DeviceError> export_amr(
        IndexedCaptureReader& reader,
        const std::filesystem::path& output_path,
        const ExportOptions& options,
        uint64_t start_sample,
        uint64_t total_samples,
        uint8_t effective_mask,
        ProgressCallback progress_cb,
        const std::atomic<bool>* cancel_flag
    );
};

} // namespace hantek::recording
