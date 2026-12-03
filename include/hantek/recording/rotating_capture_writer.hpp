#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <atomic>
#include <optional>
#include <string>
#include <vector>
#include <expected>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"

namespace hantek::recording {

/// Política de particionamento e orçamento de espaço em disco para gravações longas
struct RotationPolicy {
    static constexpr int DEFAULT_DISK_RESERVE_BYTES = 100 * 1024 * 1024;


    std::optional<uint64_t> max_segment_bytes = std::nullopt;            ///< Tamanho máximo de cada segmento em bytes
    std::optional<std::chrono::seconds> max_segment_duration = std::nullopt; ///< Duração máxima de cada segmento em segundos
    uint64_t min_disk_free_bytes = DEFAULT_DISK_RESERVE_BYTES;                    ///< Limite mínimo de segurança de espaço livre (100 MiB)
    bool enable_completion_trailer = true;                               ///< Emite trailer LSEND01 em todos os segmentos
    bool sync_segments = false;                                          ///< Solicita sincronização do arquivo ao fechar cada segmento
    /// Com sync_segments, a rotação entrega o fsync do segmento fechado e do manifesto a uma
    /// thread própria, e a gravação segue no segmento novo. O manifesto só é publicado depois
    /// que os segmentos que ele lista foram sincronizados. false mantém o fsync na thread de escrita.
    bool background_sync = true;
};

/// Metadados registrados por segmento fechado
struct SegmentRecord {
    size_t index{0};
    std::filesystem::path file_path;
    std::string file_name;
    uint64_t file_size_bytes{0};
    uint32_t file_crc32{0};
    uint64_t first_sequence{0};
    uint64_t last_sequence{0};
    uint64_t total_blocks{0};
    uint64_t gaps{0};
    uint64_t total_samples_per_channel{0};
    uint64_t start_timestamp_ns{0};
    uint64_t end_timestamp_ns{0};
    ClosureReason closure_reason{ClosureReason::Normal};
};

/// Gravador de sessões particionadas em múltiplos segmentos contínuos com manifesto de sessão
class RotatingCaptureWriter {
public:
    using DiskSpaceProvider = std::function<std::optional<uint64_t>(const std::filesystem::path&)>;

    RotatingCaptureWriter();
    ~RotatingCaptureWriter();

    // Proíbe cópia
    RotatingCaptureWriter(const RotatingCaptureWriter&) = delete;
    RotatingCaptureWriter& operator=(const RotatingCaptureWriter&) = delete;

    // Permite movimento
    RotatingCaptureWriter(RotatingCaptureWriter&&) noexcept;
    RotatingCaptureWriter& operator=(RotatingCaptureWriter&&) noexcept;

    /**
     * @brief Inicializa a sessão com rotação e orçamento de disco
     */
    [[nodiscard]] std::expected<void, core::DeviceError> open(
        const std::filesystem::path& base_path,
        double sample_rate,
        uint8_t channel_mask,
        SampleStorageFormat format = SampleStorageFormat::Float32_Volts,
        double channel_rate_hz = 0,
        std::optional<uint64_t> first_sequence = std::nullopt,
        CaptureCreation creation = CaptureCreation::Replace,
        std::optional<ChannelRanges> ranges = std::nullopt,
        RotationPolicy policy = {},
        std::optional<CaptureTransformExtension> transforms = std::nullopt
    );

    /// Escreve um lote de amostras; rotaciona automaticamente se atingir limite de tamanho/tempo
    [[nodiscard]] std::expected<void, core::DeviceError> write_batch(
        const core::SampleBatch& batch,
        uint8_t extra_flags = Flag_Normal
    );

    /// Força descarga no disco
    std::expected<void, core::DeviceError> flush();

    /// Encerra a sessão e publica o manifesto da sessão
    std::expected<void, core::DeviceError> close(ClosureReason reason = ClosureReason::Normal,
        bool terminal_gap = false, bool complete = true);
    [[nodiscard]] uint64_t flushed_blocks() const;
    [[nodiscard]] const SessionTelemetry& telemetry() const noexcept { return telemetry_; }

    /// Verifica se a sessão está aberta
    [[nodiscard]] bool is_open() const noexcept;

    /// Lista de registros dos segmentos já finalizados
    [[nodiscard]] std::vector<SegmentRecord> segments() const;

    /// Caminho do manifesto de sessão
    [[nodiscard]] std::filesystem::path manifest_path() const;

    /// Total acumulado de blocos em todos os segmentos
    [[nodiscard]] uint64_t total_blocks() const noexcept;

    /// Total acumulado de amostras por canal em todos os segmentos
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept;

    /// Índice do segmento atualmente ativo (1-based)
    [[nodiscard]] size_t current_segment_index() const noexcept;
    [[nodiscard]] uint64_t max_rotation_ns() const noexcept {
        return max_rotation_ns_.load(std::memory_order_relaxed);
    }
    /// Maior tempo de fsync de um segmento fechado mais o checkpoint do manifesto (0 sem sync_segments)
    [[nodiscard]] uint64_t max_segment_sync_ns() const noexcept;

    /// Injeta provedor customizado de espaço em disco para testes
    void set_disk_space_provider(DiskSpaceProvider provider) {
        disk_space_provider_ = std::move(provider);
    }

    /// Para testes: substitui o fsync de segmento feito em segundo plano. Vale a partir do próximo open().
    using SegmentSyncFunction = std::function<bool(const std::filesystem::path&)>;
    void set_background_sync_function(SegmentSyncFunction sync) {
        background_sync_function_ = std::move(sync);
    }

    // For tests: overrides the sync after a manifest has been published.
    using ManifestDirectorySyncFunction = std::function<bool(const std::filesystem::path&)>;
    void set_manifest_directory_sync_function(ManifestDirectorySyncFunction sync) {
        manifest_directory_sync_function_ = std::move(sync);
    }

private:
    class DurabilityWorker;

    [[nodiscard]] std::filesystem::path make_segment_path(size_t index) const;
    [[nodiscard]] std::expected<void, core::DeviceError> start_new_segment(uint64_t next_seq);
    [[nodiscard]] std::expected<void, core::DeviceError> close_current_segment(ClosureReason reason,
        bool terminal_gap = false, bool complete = true, bool defer_sync = false);
    std::expected<void, core::DeviceError> close_locked(ClosureReason reason, bool terminal_gap, bool complete);
    [[nodiscard]] std::expected<void, core::DeviceError> check_disk_reserve() const;
    [[nodiscard]] std::expected<void, core::DeviceError> write_manifest(ClosureReason reason, bool final);
    // With confirmed, only that many leading segments are listed in "segments";
    // the rest go to "unconfirmed_segments".
    [[nodiscard]] std::string manifest_json(ClosureReason reason, bool final,
                                            std::optional<size_t> confirmed = std::nullopt) const;
    // Waits for background segment syncs and reports the first failure.
    [[nodiscard]] std::expected<void, core::DeviceError> drain_background_sync();
    bool manifest_published_{false}; // Published in line; background publishes are tracked by the worker.

    std::filesystem::path base_path_;
    std::filesystem::path manifest_path_;
    double sample_rate_{0.0};
    double channel_rate_hz_{0.0};
    uint8_t channel_mask_{0};
    SampleStorageFormat format_{SampleStorageFormat::Float32_Volts};
    CaptureCreation creation_{CaptureCreation::Replace};
    std::optional<ChannelRanges> ranges_;
    std::optional<CaptureTransformExtension> transforms_;
    RotationPolicy policy_;

    CaptureWriter current_writer_;
    std::filesystem::path current_segment_path_;
    size_t current_segment_index_{0};
    std::array<uint8_t, CAPTURE_SESSION_UUID_BYTES> session_uuid_{};
    std::atomic_uint64_t max_rotation_ns_{0};
    uint64_t current_segment_first_seq_{0};
    uint64_t current_segment_last_seq_{0};
    uint64_t current_segment_start_ns_{0};
    uint64_t current_segment_end_ns_{0};
    uint64_t current_segment_blocks_{0};
    uint64_t current_segment_samples_{0};
    std::chrono::steady_clock::time_point current_segment_open_time_{};

    SessionTelemetry telemetry_;
    uint64_t expected_sequence_{0};
    uint64_t global_total_blocks_{0};
    uint64_t global_total_samples_per_channel_{0};
    std::vector<SegmentRecord> completed_segments_;

    mutable std::mutex mutex_;
    bool is_open_{false};
    DiskSpaceProvider disk_space_provider_;
    SegmentSyncFunction background_sync_function_;
    ManifestDirectorySyncFunction manifest_directory_sync_function_;
    std::unique_ptr<DurabilityWorker> durability_;
};

} // namespace hantek::recording
