#pragma once

#include <filesystem>
#include <fstream>
#include <functional>
#include <stop_token>
#include <vector>
#include <expected>
#include <optional>
#include "hantek/recording/capture_format.hpp"
#include "hantek/core/samples.hpp"

namespace hantek::recording {

enum class ReadError {
    FileNotFound,
    FileTooSmall,
    InvalidMagic,
    CorruptedHeader,
    PayloadTruncated,
    ChecksumMismatch,
    InvalidBlock,
    ExtraData,
    SequenceGap,
    AcquisitionError,
    IoError,
    EndOfFile,
    Cancelled
};

std::string_view to_string(ReadError error) noexcept;

struct RecordedAcquisitionErrors {
    uint64_t overruns{};
    uint64_t truncated_blocks{};
    uint64_t hardware_errors{};
    std::optional<uint64_t> first_sequence;
};

struct CaptureGap {
    uint64_t begin_offset;
    uint64_t end_offset;
    std::optional<uint64_t> expected_sequence;
    std::optional<uint64_t> resumed_sequence;
    ReadError reason;
};

/// Leitor e validador de integridade de capturas binárias LibreScope (.lsrec)
class CaptureReader {
public:
    static constexpr size_t sequential_buffer_bytes = 256 * 1024;
    explicit CaptureReader(size_t read_buffer_bytes = 0);
    ~CaptureReader();

    // Proíbe cópia
    CaptureReader(const CaptureReader&) = delete;
    CaptureReader& operator=(const CaptureReader&) = delete;

    // Permite movimento
    CaptureReader(CaptureReader&&) noexcept;
    CaptureReader& operator=(CaptureReader&&) noexcept;

    /**
     * @brief Abre arquivo de captura e valida cabeçalho
     * 
     * @param file_path Caminho do arquivo .lsrec
     */
    [[nodiscard]] std::expected<void, ReadError> open(const std::filesystem::path& file_path);

    /// Fecha arquivo
    void close();

    /// Verifica se o arquivo está aberto
    [[nodiscard]] bool is_open() const noexcept;

    /// Obtém cabeçalho do arquivo validado
    [[nodiscard]] const CaptureFileHeader& header() const noexcept { return header_; }
    [[nodiscard]] const std::optional<CaptureTransformExtension>& transform_extension() const noexcept { return transform_extension_; }
    [[nodiscard]] const std::optional<CaptureSegmentIdentity>& segment_identity() const noexcept { return segment_identity_; }

    // The sequential and indexed readers use the same conversion for raw16.
    // Older captures fall back to nominal 20 V when they omit the range.
    [[nodiscard]] core::ChannelTransform raw_transform(size_t channel) const noexcept;

    /**
     * @brief Lê o próximo bloco de amostras do arquivo de forma resiliente
     * Uma falha de leitura, estrutura ou CRC permanece disponível até a próxima abertura.
     * 
     * @return SampleBatch contendo as amostras do bloco, ou ReadError no fim de arquivo / erro
     */
    [[nodiscard]] std::expected<core::SampleBatch, ReadError> read_next_block();
    // Reports missing regions before returning the next independently verified window.
    [[nodiscard]] std::expected<core::SampleBatch, ReadError> read_next_recovering(
        const std::function<void(const CaptureGap&)>& on_gap, std::stop_token stop = {}, bool include_samples = true);
    [[nodiscard]] std::expected<BlockHeader, ReadError> read_next_header_recovering(
        const std::function<void(const CaptureGap&)>& on_gap, std::stop_token stop = {});

    /**
     * @brief Lê e valida todos os blocos do arquivo
     * 
     * @return std::vector<core::SampleBatch> com todos os blocos válidos recuperados
     */
    [[nodiscard]] std::expected<std::vector<core::SampleBatch>, ReadError> read_all_batches();

    [[nodiscard]] std::expected<void, ReadError> verify_remaining();

    // Métricas de leitura e validação
    [[nodiscard]] uint64_t valid_blocks_read() const noexcept { return valid_blocks_read_; }
    [[nodiscard]] uint64_t corrupted_blocks_count() const noexcept { return corrupted_blocks_; }
    [[nodiscard]] uint64_t gaps_detected() const noexcept { return gaps_detected_; }
    [[nodiscard]] bool is_truncated() const noexcept { return is_truncated_; }
    [[nodiscard]] const RecordedAcquisitionErrors& acquisition_errors() const noexcept { return acquisition_errors_; }
    [[nodiscard]] bool has_completion_trailer() const noexcept { return trailer_.has_value(); }
    [[nodiscard]] const std::optional<CaptureCompletionTrailer>& completion_trailer() const noexcept { return trailer_; }
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept { return total_samples_per_channel_; }

    /**
     * @brief Realiza auditoria rigorosa de integridade e encerramento verificável (G14)
     * Classifica o arquivo em: Complete, InterruptedRecoverable, Corrupted ou UnsupportedVersion.
     */
    [[nodiscard]] CaptureIntegrityReport audit_integrity();

private:
    friend class IndexedCaptureReader;
    static constexpr size_t verification_chunk_bytes = size_t{64} * 1024;

    std::expected<void, ReadError> process_next_block(core::SampleBatch* output);
    std::expected<BlockHeader, ReadError> recover_next_block(
        const std::function<void(const CaptureGap&)>& on_gap, std::stop_token stop,
        core::SampleBatch* output, bool include_samples);
    using PayloadVisitor = std::function<void(const BlockHeader&, size_t, std::span<const uint8_t>)>;
    std::expected<void, ReadError> decode_next_block(core::SampleBatch* output, uint8_t* flags = nullptr, bool include_samples = true,
                                                    BlockHeader* decoded_header = nullptr, uint32_t* file_crc = nullptr,
                                                    const PayloadVisitor& visit_payload = {},
                                                    bool include_session_id = true,
                                                    bool recovering = false);
    bool find_next_marker(std::streamoff start, std::stop_token stop);
    std::vector<char> read_buffer_;
    std::ifstream file_;
    std::filesystem::path path_;
    CaptureFileHeader header_{};
    std::optional<CaptureTransformExtension> transform_extension_;
    std::optional<CaptureSegmentIdentity> segment_identity_;
    std::string session_id_;
    bool is_open_{false};
    uint64_t expected_seq_{0};
    uint64_t valid_blocks_read_{0};
    uint64_t corrupted_blocks_{0};
    uint64_t gaps_detected_{0};
    uint64_t total_samples_per_channel_{0};
    RecordedAcquisitionErrors acquisition_errors_;
    bool is_truncated_{false};
    std::optional<CaptureCompletionTrailer> trailer_;
    std::optional<ReadError> first_read_error_;
    std::vector<uint8_t> payload_buffer_;
};

} // namespace hantek::recording
