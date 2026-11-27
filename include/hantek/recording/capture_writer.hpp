#pragma once

#include <optional>
#include <memory>

#include <filesystem>
#include <fstream>
#include <cstdio>
#include <mutex>
#include <expected>
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/session_telemetry.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/core/errors.hpp"

namespace hantek::recording {

enum class CaptureCreation { Replace, Exclusive };

/// Gravador append-only de captura contínua e streaming binário de alto desempenho
class CaptureWriter {
public:
    CaptureWriter();
    ~CaptureWriter();

    // Proíbe cópia
    CaptureWriter(const CaptureWriter&) = delete;
    CaptureWriter& operator=(const CaptureWriter&) = delete;

    // Permite movimento
    CaptureWriter(CaptureWriter&&) noexcept;
    CaptureWriter& operator=(CaptureWriter&&) noexcept;

    /**
     * @brief Inicializa e abre arquivo de gravação binária
     * 
     * @param file_path Caminho de saída (.lsrec)
     * @param sample_rate Taxa agregada de amostragem
     * @param channel_mask Máscara de canais ativos (bits 0..7)
     * @param format Formato de amostra (Float32_Volts ou RawAdc12_Int16)
     */
    [[nodiscard]] std::expected<void, core::DeviceError> open(
        const std::filesystem::path& file_path,
        double sample_rate,
        uint8_t channel_mask,
        SampleStorageFormat format = SampleStorageFormat::Float32_Volts,
        double channel_rate_hz = 0,
        std::optional<uint64_t> first_sequence = std::nullopt,
        CaptureCreation creation = CaptureCreation::Replace,
        std::optional<ChannelRanges> ranges = std::nullopt,
        bool track_file_checksum = false,
        std::optional<CaptureTransformExtension> transforms = std::nullopt,
        std::optional<CaptureSegmentIdentity> identity = std::nullopt
    );

    /// Habilita ou desabilita a emissao de trailer de conclusao ao fechar
    void enable_completion_trailer(bool enable = true) noexcept { enable_trailer_ = enable; }
    [[nodiscard]] bool is_completion_trailer_enabled() const noexcept { return enable_trailer_; }

    /// Fecha arquivo gravado e descarrega buffers pendentes
    std::expected<void, core::DeviceError> close(
        bool terminal_usb_gap = false,
        ClosureReason reason = ClosureReason::Normal,
        std::optional<bool> write_trailer = std::nullopt,
        bool sync_file = false
    );

    /// Verifica se o arquivo está aberto para escrita
    [[nodiscard]] bool is_open() const noexcept;

    /**
     * @brief Escreve um bloco de amostras no arquivo (thread-safe e append-only)
     * 
     * @param batch Lote de amostras recebido da aquisição
     * @param extra_flags Flags adicionais de hardware/disparo
     * @param written_timestamp_ns Recebe o timestamp do cabeçalho após uma escrita bem-sucedida
     */
    [[nodiscard]] std::expected<void, core::DeviceError> write_batch(
        const core::SampleBatch& batch,
        uint8_t extra_flags = Flag_Normal,
        uint64_t* written_timestamp_ns = nullptr
    );

    /// Força descarga no sistema operacional
    std::expected<void, core::DeviceError> flush();

    /// Complete blocks covered by a successful stream flush in this session.
    [[nodiscard]] uint64_t flushed_blocks() const;

    /// Acesso à telemetria da sessão
    [[nodiscard]] const SessionTelemetry& telemetry() const noexcept { return telemetry_; }
    [[nodiscard]] SessionTelemetry& telemetry() noexcept { return telemetry_; }

private:
    friend class RotatingCaptureWriter;
    bool write_bytes(const void* data, size_t size);
    static constexpr size_t stream_buffer_bytes = 256 * 1024;
    std::unique_ptr<char[]> stream_buffer_;
    std::FILE* file_{};
    bool track_file_checksum_ = false;
    uint32_t file_crc32_ = 0;
    uint64_t file_bytes_ = 0;
    CaptureFileHeader header_{};
    uint64_t expected_seq_{0};
    uint64_t initial_sequence_{0};
    uint64_t total_samples_per_channel_{0};
    uint64_t flushed_blocks_{0};
    bool is_open_{false};
    bool enable_trailer_{false};
    mutable std::mutex write_mutex_;
    SessionTelemetry telemetry_;
    std::vector<uint8_t> payload_buffer_;
};

} // namespace hantek::recording
