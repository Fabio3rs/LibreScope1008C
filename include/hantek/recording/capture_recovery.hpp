#pragma once

#include <filesystem>
#include <string>
#include <cstdint>
#include <expected>
#include "hantek/core/errors.hpp"
#include "hantek/recording/capture_format.hpp"

namespace hantek::recording {

struct CaptureRecoveryReport {
    bool success{false};
    uint64_t valid_blocks_recovered{0};
    uint64_t corrupted_blocks_discarded{0};
    uint64_t gaps_detected{0};
    uint64_t total_samples_per_channel{0};
    uint64_t start_timestamp_ns{0};
    uint64_t end_timestamp_ns{0};
    double time_span_seconds{0.0};
    CaptureIntegrityStatus original_status{CaptureIntegrityStatus::Corrupted};
    std::filesystem::path input_path;
    std::filesystem::path output_path;
    std::string message;
};

/**
 * @brief Recupera um arquivo LSREC interrompido ou parcialmente corrompido (G14).
 * 
 * Abre o arquivo de origem exclusivamente para leitura (preservando o original de forma nao-destrutiva),
 * extrai todos os blocos com estrutura e CRC32 integros, e grava em um arquivo de saida separado.
 * O arquivo recuperado e finalizado com um trailer formal de conclusao (ClosureReason::Recovered).
 * 
 * @param input_path Caminho do arquivo original (nao e modificado)
 * @param output_path Caminho do novo arquivo recuperado a ser criado
 * @return CaptureRecoveryReport ou DeviceError se falhar na abertura/escrita
 */
[[nodiscard]] std::expected<CaptureRecoveryReport, core::DeviceError> recover_capture(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path
);

} // namespace hantek::recording
