#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <expected>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"

namespace hantek::recording {

class CaptureReader;

/// Entrada leve de índice para cada bloco gravado em disco
// A slice of one recorded block in an undecimated window. The block stamp
// belongs to the recorded host time domain, with no guaranteed UTC mapping.
struct CaptureWindowSpan {
    uint64_t window_offset{};
    uint64_t sample_count{};
    uint64_t block_offset{};
    uint64_t block_timestamp_ns{};
    size_t segment_index{};
    double sample_rate_hz{};
    uint8_t channel_mask{};
    bool gap_before{};
    core::TimeQuality time_quality{core::TimeQuality::InterpolatedOrInferred};

    [[nodiscard]] std::optional<uint64_t> estimated_host_time_ns(uint64_t offset) const noexcept;
};

struct BlockIndexMetadata {
    uint64_t file_offset{0};          ///< Deslocamento do bloco no arquivo em bytes
    uint64_t timestamp_ns{0};         ///< Timestamp do bloco em nanossegundos
    uint64_t global_sample_offset{0}; ///< Índice global acumulado da 1ª amostra do bloco no canal
    uint32_t segment_index{0};
    uint32_t points_per_channel{0};   ///< Amostras por canal neste bloco
    uint32_t block_crc32{};
    uint8_t trailing_adc_words{};
    uint8_t physical_scan_width{};
    bool gap_before{};
    uint8_t flags{0};                 ///< Flags de bloco (BlockFlags)
};

struct BlockEnvelope {
    std::array<float, CAPTURE_CHANNEL_SLOTS> min_volts{}; ///< Mipmap preliminar: mínimo por canal para zoom rápido
    std::array<float, CAPTURE_CHANNEL_SLOTS> max_volts{}; ///< Mipmap preliminar: máximo por canal para zoom rápido
};

struct BlockIndexEntry : BlockIndexMetadata, BlockEnvelope {
    uint64_t seq_id{0};               ///< Número de sequência do bloco
    uint32_t payload_bytes{};
    uint8_t channel_mask{};
};

/// Informações consolidadas de um segmento da sessão indexada
struct IndexedSegment {
    size_t index{0};
    std::filesystem::path path;
    CaptureFileHeader header{};
    uint32_t transform_crc32{};
    std::optional<CaptureSegmentIdentity> identity;
    std::array<core::PhysicalUnit, CAPTURE_CHANNEL_SLOTS> channel_units{};
    uint64_t start_global_sample{0};
    uint64_t total_samples_per_channel{0};
    size_t first_entry_idx{0};
    size_t entry_count{0};
    double elapsed_start_seconds{0.0};
    double elapsed_end_seconds{0.0};
    bool terminal_gap{false};
};

/// Leitor indexado de alto desempenho com seek O(log N), cache LRU e suporte a datasets > RAM
class IndexedCaptureReader {
public:
    static constexpr size_t default_cache_blocks = 32;          ///< ~32 blocos em cache
    static constexpr size_t default_cache_memory_bytes = 32 * 1024 * 1024; ///< Teto de 32 MB

    enum class EnvelopeMode { Build, Overview, Skip };
    explicit IndexedCaptureReader(EnvelopeMode mode = EnvelopeMode::Build);
    ~IndexedCaptureReader();

    // Proíbe cópia
    IndexedCaptureReader(const IndexedCaptureReader&) = delete;
    IndexedCaptureReader& operator=(const IndexedCaptureReader&) = delete;

    // Permite movimento
    IndexedCaptureReader(IndexedCaptureReader&&) noexcept;
    IndexedCaptureReader& operator=(IndexedCaptureReader&&) noexcept;

    /**
     * @brief Abre um único arquivo .lsrec e constrói o índice de blocos
     */
    [[nodiscard]] std::expected<void, core::DeviceError> open_file(
        const std::filesystem::path& file_path, const std::atomic<bool>* cancel = nullptr);

    /**
     * @brief Abre uma sessão multi-segmento a partir de um session_manifest.json (G16)
     */
    [[nodiscard]] std::expected<void, core::DeviceError> open_session(
        const std::filesystem::path& manifest_path, const std::atomic<bool>* cancel = nullptr);

    /// Fecha o arquivo e limpa índices e cache
    void close();

    /// Verifica se o leitor está aberto
    [[nodiscard]] bool is_open() const noexcept;

    /// Quantidade total de blocos indexados em todos os segmentos
    [[nodiscard]] size_t total_blocks() const noexcept;

    /// Quantidade total de amostras por canal em todos os segmentos
    [[nodiscard]] uint64_t total_samples_per_channel() const noexcept;

    /// Taxa agregada de amostragem em Hz
    // Nominal rate at the first stored sample, or zero for an empty capture.
    [[nodiscard]] double sample_rate_hz() const noexcept;
    /// Taxa declarada para o bloco da amostra selecionada, ou zero fora da captura.
    [[nodiscard]] double sample_rate_hz_at(uint64_t sample_index) const noexcept;

    /// Máscara de canais ativos
    // Union of channels with stored samples across the session.
    [[nodiscard]] uint8_t channel_mask() const noexcept;
    [[nodiscard]] uint8_t channel_mask(uint64_t start, uint64_t count) const noexcept;
    /// Returns no value if a selected channel changes unit within the range.
    [[nodiscard]] std::optional<std::array<core::PhysicalUnit, CAPTURE_CHANNEL_SLOTS>> channel_units(
        uint64_t start, uint64_t count, uint8_t mask) const noexcept;
    [[nodiscard]] std::vector<uint64_t> terminal_gap_offsets() const;
    [[nodiscard]] bool has_terminal_gap_at_end() const;

    /// Timestamp inicial da sessão (ns)
    [[nodiscard]] uint64_t start_timestamp_ns() const noexcept;

    /// Timestamp final da sessão (ns)
    [[nodiscard]] uint64_t end_timestamp_ns() const noexcept;

    /// Duração das amostras gravadas em segundos, excluindo lacunas.
    [[nodiscard]] double total_duration_seconds() const noexcept;

    /**
     * @brief Busca de bloco por timestamp em O(log N)
     * Retorna o índice do bloco que contém o timestamp solicitado.
     */
    [[nodiscard]] std::optional<size_t> seek_by_timestamp(uint64_t timestamp_ns) const;
    /// Busca pelo tempo acumulado das amostras gravadas, excluindo lacunas.
    [[nodiscard]] std::optional<size_t> seek_by_elapsed_seconds(double seconds) const;

    /**
     * @brief Busca de bloco por índice global de amostra em O(log N)
     * Retorna o índice do bloco que contém a amostra global solicitada.
     * Retorna nullopt quando o índice está fora da captura.
     */
    [[nodiscard]] std::optional<size_t> seek_by_sample_index(uint64_t sample_index) const;

    /**
     * @brief Lê o bloco decodificado por índice de bloco (usando cache LRU)
     */
    [[nodiscard]] std::expected<core::SampleBatch, core::DeviceError> read_block(size_t block_index);

    /**
     * @brief Lê uma janela contínua de amostras por fatia de amostras [start_sample, start_sample + count)
     * Monta o lote concatenando blocos necessários a partir do disco/cache com decimação opcional.
     * Solicite spans com max_display_points == 0 para obter as fronteiras.
     * A taxa do lote fica indisponível se a janela cruzar uma lacuna ou mudança de taxa.
     * Canais que faltam em parte da janela são preenchidos com NaN nessas posições.
     * Retorna NotSupported se a unidade física de um canal selecionado mudar na janela.
     */
    [[nodiscard]] std::expected<core::SampleBatch, core::DeviceError> read_window(
        uint64_t start_sample,
        uint64_t count,
        size_t max_display_points = 0,
        std::vector<CaptureWindowSpan>* spans = nullptr,
        uint8_t channel_mask = ALL_CAPTURE_CHANNELS_MASK
    );

    /// Obtém os metadados do índice de um bloco sem carregar amostras da memória
    [[nodiscard]] BlockIndexEntry index_entry(size_t block_index) const;

    /// Agrupa os extremos de blocos consecutivos, sem carregar amostras. Zero mantém um bin por bloco.
    void get_session_envelope(size_t channel, std::vector<float>& out_min, std::vector<float>& out_max,
                              size_t max_bins = 0, std::vector<bool>* gaps = nullptr,
                              std::vector<size_t>* seek_targets = nullptr) const;

    /// Define o teto de memória máxima do cache LRU (bytes)
    void set_cache_memory_limit(size_t max_bytes) noexcept;

    /// Retorna a quantidade de bytes atualmente ocupada pelo cache LRU
    [[nodiscard]] size_t cache_memory_bytes() const noexcept;

    /// Quantidade de acessos atendidos pelo cache (hits)
    [[nodiscard]] uint64_t cache_hits() const noexcept { return cache_hits_; }

    /// Quantidade de acessos que necessitaram leitura em disco (misses)
    [[nodiscard]] uint64_t cache_misses() const noexcept { return cache_misses_; }

private:
    [[nodiscard]] bool has_terminal_gap_at_end_locked() const noexcept;
    [[nodiscard]] std::expected<void, core::DeviceError> index_segment_file(
        CaptureReader& reader,
        const std::filesystem::path& path,
        size_t segment_idx,
        uint64_t& running_sample_offset,
        const std::atomic<bool>* cancel,
        bool gap_before_segment = false,
        bool pending_terminal_gap = false,
        std::optional<uint32_t> expected_crc = std::nullopt,
        std::optional<std::string_view> manifest_session = std::nullopt,
        uint32_t manifest_segment_index = 0
    );

    struct DiskCursor;
    struct BlockSlice {
        size_t begin;
        size_t end;
        uint8_t channel_mask;
    };
    [[nodiscard]] std::expected<core::SampleBatch, core::DeviceError> read_block_from_disk(
        size_t block_index, DiskCursor& cursor, std::optional<BlockSlice> slice = std::nullopt);
    [[nodiscard]] uint64_t sequence_at(size_t block_index) const;

    mutable std::recursive_mutex mutex_;
    bool is_open_{false};
    bool empty_session_terminal_gap_{false};
    std::vector<IndexedSegment> segments_;
    static constexpr int INDEX_WORD_BITS = std::numeric_limits<uint32_t>::digits;
    // Grow in chunks to avoid retaining two large index arrays during a scan.
    struct StoredBlock {
        uint32_t timestamp_low;
        uint32_t timestamp_high;
        uint32_t file_offset_low;
        uint32_t sample_offset_low;
        uint32_t block_crc32;

        [[nodiscard]] uint64_t timestamp_ns() const noexcept {
            return (static_cast<uint64_t>(timestamp_high) << INDEX_WORD_BITS) | timestamp_low;
        }
    };
    static_assert(sizeof(StoredBlock) == 20);
    struct OffsetRun {
        size_t first_block{};
        uint32_t file_high{};
        uint32_t sample_high{};
    };
    void append_offset_high(uint64_t file_offset, uint64_t sample_offset);
    [[nodiscard]] OffsetRun offset_high_at(size_t block) const;
    [[nodiscard]] uint64_t sample_offset_at(size_t block) const;
    [[nodiscard]] uint64_t sample_end_at(size_t block) const;
    struct BlockAttributes {
        uint8_t trailing_adc_words{};
        uint8_t physical_scan_width{};
        bool gap_before{};
        uint8_t flags{};
        bool operator==(const BlockAttributes&) const = default;
    };
    static_assert(sizeof(BlockAttributes) == 4);
    struct AttributeRun {
        size_t first_block;
        BlockAttributes attributes;
    };
    [[nodiscard]] size_t segment_at(size_t block) const;
    void append_attributes(BlockAttributes attributes);
    [[nodiscard]] BlockAttributes attributes_at(size_t block) const;
    [[nodiscard]] BlockIndexMetadata block_metadata(size_t block) const;
    std::deque<StoredBlock> entries_;
    bool elapsed_timing_known_{true};
    std::vector<OffsetRun> offset_runs_;
    std::vector<AttributeRun> attribute_runs_;
    std::deque<BlockAttributes> dense_attributes_;
    struct SequenceRun {
        size_t first_block;
        uint64_t first_sequence;
    };
    std::deque<SequenceRun> sequence_runs_;
    static constexpr size_t overview_envelope_limit = 512;
    size_t overview_blocks_per_envelope_ = 1;
    EnvelopeMode envelope_mode_ = EnvelopeMode::Build;
    std::deque<BlockEnvelope> envelopes_;
    // Only needed when host timestamps regress in file order.
    std::vector<size_t> timestamp_order_;
    void index_timestamp_order();

    // Estruturas do Cache LRU
    struct CacheNode {
        size_t block_index{0};
        core::SampleBatch batch;
        size_t approximate_bytes{0};
    };
    std::list<CacheNode> lru_list_;
    std::unordered_map<size_t, std::list<CacheNode>::iterator> lru_map_;
    struct PreviousWindow {
        size_t last_block;
        uint64_t end_sample;
    };
    std::optional<PreviousWindow> previous_window_;
    size_t cache_limit_bytes_{default_cache_memory_bytes};
    size_t current_cache_bytes_{0};
    mutable uint64_t cache_hits_{0};
    mutable uint64_t cache_misses_{0};
};

} // namespace hantek::recording
