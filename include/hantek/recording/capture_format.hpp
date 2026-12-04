#pragma once

#include <cstdint>
#include <algorithm>
#include <cstddef>
#include <array>
#include <string_view>
#include <string>
#include <optional>
#include <cstring>
#include <bit>
#include <limits>
#include <span>
#include <cmath>
#include "hantek/core/samples.hpp"

namespace hantek::recording {

inline constexpr int CAPTURE_SIGNATURE_BYTES = 8;
inline constexpr int CAPTURE_CHANNEL_SLOTS = 8;
inline constexpr uint8_t ALL_CAPTURE_CHANNELS_MASK = (1U << CAPTURE_CHANNEL_SLOTS) - 1U;

// Manifest segments serialize the CRC as a prefix and eight hexadecimal digits.
inline constexpr std::string_view MANIFEST_CRC32_PREFIX = "0x";
inline constexpr int MANIFEST_CRC32_HEX_DIGITS = 8;
inline constexpr int MANIFEST_CRC32_BASE = 16;

/// Magic de cabeçalho do arquivo de captura LibreScope (8 bytes com terminador nulo)
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_FILE_MAGIC = {
    'L', 'S', 'R', 'E', 'C', '0', '1', '\0'
};

/// Marcador de sincronização de cada bloco (0xAA55BEEF em little-endian)
inline constexpr uint32_t BLOCK_SYNC_MARKER = 0xAA55BEEF;

/// Versão do formato
inline constexpr uint32_t CAPTURE_FORMAT_VERSION = 1;

// Version 1 writers emitted floats even when the header selected raw ADC.
inline constexpr uint32_t CAPTURE_FORMAT_VERSION_2 = 2;
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_FILE_MAGIC_V2 = {
    'L', 'S', 'R', 'E', 'C', '0', '2', 0
};
inline constexpr uint32_t CAPTURE_FORMAT_VERSION_3 = 3;
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_FILE_MAGIC_V3 = {
    'L', 'S', 'R', 'E', 'C', '0', '3', '\0'
};
inline constexpr uint32_t CAPTURE_FORMAT_VERSION_4 = 4;
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_FILE_MAGIC_V4{'L','S','R','E','C','0','4',0};
inline constexpr uint32_t CAPTURE_FORMAT_VERSION_5 = 5;
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_FILE_MAGIC_V5{'L','S','R','E','C','0','5',0};

inline constexpr uint32_t CAPTURE_FORMAT_VERSION_6 = 6;
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_FILE_MAGIC_V6{'L','S','R','E','C','0','6',0};

constexpr bool has_extended_capture_header(uint32_t version) noexcept {
    return version >= CAPTURE_FORMAT_VERSION_2 && version <= CAPTURE_FORMAT_VERSION_6;
}

inline constexpr uint8_t HAS_CHANNEL_RATE = 1;
inline constexpr uint8_t HAS_FIRST_SEQUENCE = 2;
inline constexpr uint8_t HAS_CHANNEL_RANGES = 4;
inline constexpr uint8_t HAS_COMPLETION_TRAILER = 8;
// Optional V2 trailer at EOF. The first missing sequence follows the last block.
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> USB_GAP_TRAILER{'L','S','G','A','P','0','1',0};

/// Mágica de encerramento formal verificável do arquivo de captura (LSEND01\0)
inline constexpr std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> CAPTURE_TRAILER_MAGIC{'L','S','E','N','D','0','1',0};

/// Motivo formal de encerramento da gravação
enum class ClosureReason : uint32_t {
    Normal             = 0, ///< Encerramento voluntário normal pelo operador ou aplicação
    SingleCompleted    = 1, ///< Conclusão de disparo único (modo Single)
    MaxSamplesReached  = 2, ///< Limite configurado de amostras ou duração atingido
    DiskSpaceLow       = 3, ///< Encerramento preventivo por limite de orçamento ou espaço em disco
    DeviceDisconnected = 4, ///< Dispositivo desconectado pelo operador ou falha de barramento
    IoError            = 5, ///< Falha de escrita / I/O em disco
    Recovered          = 6, ///< Arquivo sintetizado por ferramenta de recuperação a partir de dados resgatados
    Interrupted        = 7  ///< Interrupção por sinal do SO (SIGINT/SIGTERM) ou cancelamento abrupto
};

constexpr std::string_view to_string(ClosureReason reason) noexcept {
    switch (reason) {
    case ClosureReason::Normal: return "Normal";
    case ClosureReason::SingleCompleted: return "SingleCompleted";
    case ClosureReason::MaxSamplesReached: return "MaxSamplesReached";
    case ClosureReason::DiskSpaceLow: return "DiskSpaceLow";
    case ClosureReason::DeviceDisconnected: return "DeviceDisconnected";
    case ClosureReason::IoError: return "IoError";
    case ClosureReason::Recovered: return "Recovered";
    case ClosureReason::Interrupted: return "Interrupted";
    }
    return "Unknown";
}

/// Classificação de integridade do arquivo LSREC
enum class CaptureIntegrityStatus {
    Complete,               ///< Íntegro com encerramento formal verificado
    InterruptedRecoverable, ///< Interrompido sem trailer de encerramento, mas com blocos íntegros recuperáveis
    Corrupted,              ///< Corrupção de CRC, truncamento de bloco no meio ou anomalia estrutural
    UnsupportedVersion,     ///< Mágica desconhecida ou versão superior não suportada
    RecordedGaps            ///< Blocos verificáveis com perdas sinalizadas na gravação
};

constexpr std::string_view to_string(CaptureIntegrityStatus status) noexcept {
    switch (status) {
    case CaptureIntegrityStatus::Complete: return "Complete";
    case CaptureIntegrityStatus::InterruptedRecoverable: return "InterruptedRecoverable";
    case CaptureIntegrityStatus::Corrupted: return "Corrupted";
    case CaptureIntegrityStatus::UnsupportedVersion: return "UnsupportedVersion";
    case CaptureIntegrityStatus::RecordedGaps: return "RecordedGaps";
    }
    return "Unknown";
}

using ChannelRanges = std::array<uint8_t, CAPTURE_CHANNEL_SLOTS>;

constexpr bool valid_channel_ranges(uint8_t mask, const ChannelRanges& ranges) {
    for (size_t ch = 0; ch < ranges.size(); ++ch) {
        if (mask & (1U << ch)) {
            if (ranges[ch] < 1 || ranges[ch] > 3) {
                return false;
            }
        } else if (ranges[ch] != 0) {
            return false;
        }
    }
    return true;
}
inline constexpr uint32_t MAX_BLOCK_PAYLOAD_BYTES = 50 * 1024 * 1024;
static_assert(std::endian::native == std::endian::little, "LSREC requires little-endian serialization");
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

/// Formato de representação das amostras no payload
enum class SampleStorageFormat : uint8_t {
    Float32_Volts = 0, ///< Amostras em ponto flutuante IEEE 754 (Volts calibrados)
    RawAdc12_Int16 = 1 ///< Amostras brutas em inteiros de 16 bits (0 a 4095)
};

/// Flags de anomalia / estado por bloco
enum BlockFlags : uint8_t {
    Flag_Normal         = 0x00,
    Flag_GapDetected    = 0x01, ///< Discontinuidade de sequência detectada no host
    Flag_BufferOverrun  = 0x02, ///< Ocorrência de overrun no backend USB/ADC
    Flag_Truncated      = 0x04, ///< Bloco recuperado de final de arquivo truncado
    Flag_HardwareError  = 0x08  ///< Falha de comunicação ou timeout no hardware
};

// Bits 4–6 of CRC-protected block flags. Zero identifies older files.
inline constexpr uint8_t BLOCK_TIME_QUALITY_MASK = 0x70;
namespace detail {
inline constexpr int BLOCK_TIME_HARDWARE_CLOCK = 0x10;
inline constexpr int BLOCK_TIME_HOST_MONOTONIC = 0x20;
inline constexpr int BLOCK_TIME_INTERPOLATED = 0x30;
inline constexpr int BLOCK_TIME_UNKNOWN = 0x40;
} // namespace detail

[[nodiscard]] constexpr uint8_t encode_block_time_quality(core::TimeQuality quality) noexcept {
    using core::TimeQuality;
    switch (quality) {
    case TimeQuality::HardwareClock: return detail::BLOCK_TIME_HARDWARE_CLOCK;
    case TimeQuality::HostMonotonic: return detail::BLOCK_TIME_HOST_MONOTONIC;
    case TimeQuality::InterpolatedOrInferred: return detail::BLOCK_TIME_INTERPOLATED;
    case TimeQuality::Unknown: return detail::BLOCK_TIME_UNKNOWN;
    }
    return detail::BLOCK_TIME_UNKNOWN;
}

[[nodiscard]] constexpr core::TimeQuality decode_block_time_quality(uint8_t flags) noexcept {
    using core::TimeQuality;
    switch (flags & BLOCK_TIME_QUALITY_MASK) {
    case detail::BLOCK_TIME_HARDWARE_CLOCK: return TimeQuality::HardwareClock;
    case detail::BLOCK_TIME_HOST_MONOTONIC: return TimeQuality::HostMonotonic;
    case 0:
    case detail::BLOCK_TIME_INTERPOLATED: return TimeQuality::InterpolatedOrInferred;
    default: return TimeQuality::Unknown;
    }
}

#pragma pack(push, 1)

/// Cabeçalho fixo do arquivo de captura (64 bytes exatos)
struct CaptureFileHeader {
    std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> magic;       ///< 'LSREC01\0' ou 'LSREC02\0'
    uint32_t version{CAPTURE_FORMAT_VERSION}; ///< Versão do formato
    uint32_t header_size{sizeof(CaptureFileHeader)}; ///< Tamanho do cabeçalho (64)
    uint64_t start_timestamp_ns{0};     ///< Timestamp Unix Epoch do início da captura (ns)
    double sample_rate_hz{0.0};         ///< Taxa agregada de amostragem em Hz
    uint8_t active_channels_mask{0};    ///< Máscara de bits dos canais ativos (bits 0..7)
    uint8_t sample_format{0};           ///< SampleStorageFormat
    uint8_t channel_count{0};           ///< Quantidade de canais ativos
    uint8_t reserved_flags{0};          ///< V2 usa HAS_CHANNEL_RATE
    double channel_rate_hz{};           ///< V2, valid when HAS_CHANNEL_RATE is set
    uint64_t first_sequence{};          ///< V2, valid when HAS_FIRST_SEQUENCE is set
    ChannelRanges channel_ranges{};    ///< V2 with HAS_CHANNEL_RANGES: A2 codes for CH1..CH8
    uint32_t header_crc32{0};           ///< CRC32 dos primeiros 60 bytes do cabeçalho
};
static_assert(sizeof(CaptureFileHeader) == 64, "CaptureFileHeader deve possuir exatamente 64 bytes");

struct CaptureChannelTransform {
    static constexpr float DEFAULT_VOLTS_PER_LSB = 0.010F;
    static constexpr float DEFAULT_ZERO_ADC_CODE = 2048.0F;

    float v_per_lsb{DEFAULT_VOLTS_PER_LSB};
    float cal_gain{1.0F};
    float cal_zero{DEFAULT_ZERO_ADC_CODE};
    float cal_offset{};
    float probe_attenuation{1.0F};
    uint8_t unit{};
    uint8_t inverted{};
    uint16_t reserved{};

    [[nodiscard]] constexpr core::ChannelTransform to_transform() const noexcept {
        return {.unit = static_cast<core::PhysicalUnit>(unit),
                .probe_attenuation = probe_attenuation, .cal_gain = cal_gain,
                .cal_zero = cal_zero, .v_per_lsb = v_per_lsb, .cal_offset = cal_offset,
                .inverted = inverted != 0};
    }
};
static_assert(sizeof(CaptureChannelTransform) == 24);

// V4 appends this extension to the fixed header. The CRC covers all eight
// channel records, in physical channel order.
#pragma pack(pop)

struct CaptureTransformExtension {
    std::array<CaptureChannelTransform, CAPTURE_CHANNEL_SLOTS> channels;
    uint32_t crc32{};
    std::array<core::VoltageCurve, CAPTURE_CHANNEL_SLOTS> curves{};
};
inline constexpr size_t CAPTURE_AFFINE_TRANSFORM_BYTES = offsetof(CaptureTransformExtension, curves);
static_assert(CAPTURE_AFFINE_TRANSFORM_BYTES == 196);
static_assert(sizeof(core::VoltageCurve) == 76);
using CaptureCurves = decltype(CaptureTransformExtension::curves);

inline bool valid_capture_curve(const core::VoltageCurve& curve) noexcept {
    return curve.valid() && (curve.size == 0 || (curve.complete() &&
        std::isfinite(curve.evaluate(-core::MAX_RAW_ADC_CODE)) &&
        std::isfinite(curve.evaluate(core::MAX_RAW_ADC_CODE))));
}

inline bool valid_capture_transform(const CaptureChannelTransform& channel) noexcept {
    if (!(std::isfinite(channel.v_per_lsb) && channel.v_per_lsb > 0 &&
          std::isfinite(channel.cal_gain) && channel.cal_gain > 0 &&
          std::isfinite(channel.cal_zero) &&
          std::isfinite(channel.cal_offset) &&
          std::isfinite(channel.probe_attenuation) &&
          channel.probe_attenuation > 0 &&
          channel.unit <=
              static_cast<uint8_t>(core::PhysicalUnit::VoltsSquared) &&
          channel.inverted <= 1 && !channel.reserved)) {
        return false;
    }
    // Coefficients can be individually finite and still overflow together.
    const auto transform = channel.to_transform();
    return std::isfinite(transform.raw_to_physical(0)) &&
           std::isfinite(transform.raw_to_physical(core::MAX_RAW_ADC_CODE));
}

#pragma pack(push, 1)

/// Cabeçalho de bloco append-only (36 bytes exatos)
struct BlockHeader {
    uint32_t sync_marker{BLOCK_SYNC_MARKER}; ///< 0xAA55BEEF
    uint64_t seq_id{0};                      ///< Número sequencial monotônico do bloco (0, 1, 2...)
    uint64_t timestamp_ns{0};               ///< Carimbo de host armazenado (ns), com domínio de relógio não codificado
    uint32_t points_per_channel{0};         ///< Quantidade de amostras por canal neste bloco
    uint32_t payload_bytes{0};              ///< Tamanho do payload de amostras em bytes
    uint8_t channel_mask{0};                ///< Máscara dos canais presentes neste payload
    uint8_t flags{0};                       ///< BlockFlags (Gap, Overrun, etc.)
    uint8_t trailing_adc_words{0};          ///< V2, contagem de palavras da varredura parcial
    uint8_t physical_scan_width{0};         ///< V2, largura da varredura parcial
    uint32_t block_crc32{0};                ///< CRC32 do payload (v1/v2), ou cabeçalho e payload (v3)
};
static_assert(sizeof(BlockHeader) == 36, "BlockHeader deve possuir exatamente 36 bytes");

/// Registro final verificável de encerramento de sessão / trailer (64 bytes exatos)
struct CaptureCompletionTrailer {
    std::array<uint8_t, CAPTURE_SIGNATURE_BYTES> magic{CAPTURE_TRAILER_MAGIC}; ///< 'LSEND01\0'
    uint32_t version{1};                                  ///< Versão do trailer (1)
    uint32_t trailer_size{sizeof(CaptureCompletionTrailer)}; ///< Tamanho (64 bytes)
    uint32_t closure_reason{0};                           ///< ClosureReason
    uint32_t gaps_count{0};                               ///< Contagem de gaps detectados
    uint64_t total_blocks{0};                             ///< Total de blocos de dados gravados no arquivo
    uint64_t total_samples_per_channel{0};                ///< Total acumulado de amostras por canal ativo
    uint64_t end_timestamp_ns{0};                         ///< Timestamp Unix de término da captura (ns)
    uint64_t first_sequence{0};                           ///< Número de sequência inicial
    uint32_t overruns_count{0};                           ///< Contagem de overruns de hardware
    uint32_t trailer_crc32{0};                            ///< CRC32 dos primeiros 60 bytes do trailer
};
static_assert(sizeof(CaptureCompletionTrailer) == 64, "CaptureCompletionTrailer deve possuir exatamente 64 bytes");

#pragma pack(pop)

// Tail words occupy the first lanes of an incomplete physical scan in wire order.
constexpr bool valid_scan_tail(uint8_t channels, size_t words, uint8_t width) noexcept {
    if (!words) {
        return width == 0;
    }
    return width >= channels && width <= CAPTURE_CHANNEL_SLOTS && words < width;
}

namespace detail {
inline constexpr int LSREC_BITS_PER_BYTE = 8;
inline constexpr int CRC32_TABLE_ENTRIES = 256;
inline constexpr int CRC32_SLICE_BYTES = 8;
} // namespace detail

/// Gerador de tabela CRC-32 (IEEE 802.3 padrão)
constexpr std::array<uint32_t, detail::CRC32_TABLE_ENTRIES> make_crc32_table() noexcept {
    std::array<uint32_t, detail::CRC32_TABLE_ENTRIES> t{};
    constexpr auto REFLECTED_IEEE_POLYNOMIAL = 0xEDB88320L;
    for (uint32_t i = 0; i < detail::CRC32_TABLE_ENTRIES; ++i) {
        uint32_t c = i;
        for (int k = 0; k < detail::LSREC_BITS_PER_BYTE; ++k) {
            c = (c & 1) ? (REFLECTED_IEEE_POLYNOMIAL ^ (c >> 1)) : (c >> 1);
        }
        t[i] = c;
    }
    return t;
}

/// Cálculo portátil e rápido de CRC32 (IEEE 802.3 padrão com lookup table)
inline constexpr auto make_crc32_slices() noexcept {
    std::array<std::array<uint32_t, detail::CRC32_TABLE_ENTRIES>, detail::CRC32_SLICE_BYTES> slices{};
    slices[0] = make_crc32_table();
    for (size_t slice = 1; slice < slices.size(); ++slice) {
        for (size_t byte = 0; byte < slices[slice].size(); ++byte) {
            const auto previous = slices[slice - 1][byte];
            slices[slice][byte] = (previous >> detail::LSREC_BITS_PER_BYTE) ^ slices[0][previous & 0xff];
        }
    }
    return slices;
}

class Crc32 {
public:
    static constexpr auto INITIAL_REMAINDER = 0xFFFFFFFFU;

    static uint32_t calculate(std::span<const uint8_t> data, uint32_t init_crc = INITIAL_REMAINDER) noexcept {
        uint32_t crc = init_crc;
        if constexpr (std::endian::native == std::endian::little) {
            while (data.size() >= detail::CRC32_SLICE_BYTES) {
                uint32_t head;
                std::memcpy(&head, data.data(), sizeof(head));
                head ^= crc;
                crc = TABLE[7][head & 0xff] ^ TABLE[6][(head >> 8) & 0xff] ^
                      TABLE[5][(head >> 16) & 0xff] ^ TABLE[4][head >> 24] ^
                      TABLE[3][data[4]] ^ TABLE[2][data[5]] ^ TABLE[1][data[6]] ^ TABLE[0][data[7]];
                data = data.subspan(detail::CRC32_SLICE_BYTES);
            }
        }
        for (uint8_t byte : data) {
            uint8_t table_idx = static_cast<uint8_t>((crc ^ byte) & 0xFF);
            crc = (crc >> detail::LSREC_BITS_PER_BYTE) ^ TABLE[0][table_idx];
        }
        return ~crc;
    }

private:
    static inline constexpr auto TABLE = make_crc32_slices();
};

inline constexpr int CAPTURE_SESSION_UUID_BYTES = 16;
inline constexpr int CAPTURE_SESSION_UUID_TEXT_LENGTH = 36;

namespace detail {
inline constexpr int SEGMENT_INDEX_OFFSET_BYTES = CAPTURE_SESSION_UUID_BYTES;
inline constexpr int SEGMENT_INDEX_BYTES = 4;
inline constexpr int SEGMENT_CRC_OFFSET_BYTES = SEGMENT_INDEX_OFFSET_BYTES + SEGMENT_INDEX_BYTES;
inline constexpr int SEGMENT_CRC_BYTES = 4;
} // namespace detail

struct CaptureSegmentIdentity {
    std::array<uint8_t, CAPTURE_SESSION_UUID_BYTES> session_uuid{};
    uint32_t index{};

    bool operator==(const CaptureSegmentIdentity&) const = default;
};

using CaptureSegmentExtension = std::array<uint8_t, detail::SEGMENT_CRC_OFFSET_BYTES + detail::SEGMENT_CRC_BYTES>;

inline std::string format_session_uuid(const std::array<uint8_t, CAPTURE_SESSION_UUID_BYTES>& uuid) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string result;
    result.reserve(CAPTURE_SESSION_UUID_TEXT_LENGTH);
    for (size_t i = 0; i < uuid.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            result.push_back('-');
        }
        result.push_back(digits[uuid[i] >> 4]);
        result.push_back(digits[uuid[i] & 15]);
    }
    return result;
}

inline bool valid_segment_identity(const CaptureSegmentIdentity& identity) noexcept {
    return identity.index != 0 &&
        std::ranges::any_of(identity.session_uuid, [](uint8_t byte) { return byte != 0; });
}

inline CaptureSegmentExtension encode_segment_identity(const CaptureSegmentIdentity& identity) noexcept {
    CaptureSegmentExtension extension{};
    std::ranges::copy(identity.session_uuid, extension.begin());
    for (size_t byte = 0; byte < detail::SEGMENT_INDEX_BYTES; ++byte) {
        extension[detail::SEGMENT_INDEX_OFFSET_BYTES + byte] =
            static_cast<uint8_t>(identity.index >> (detail::LSREC_BITS_PER_BYTE * byte));
    }
    const auto crc = Crc32::calculate(std::span(extension).first<detail::SEGMENT_CRC_OFFSET_BYTES>());
    for (size_t byte = 0; byte < detail::SEGMENT_CRC_BYTES; ++byte) {
        extension[detail::SEGMENT_CRC_OFFSET_BYTES + byte] =
            static_cast<uint8_t>(crc >> (detail::LSREC_BITS_PER_BYTE * byte));
    }
    return extension;
}

inline std::optional<CaptureSegmentIdentity> decode_segment_identity(
        const CaptureSegmentExtension& extension) noexcept {
    CaptureSegmentIdentity identity{};
    std::copy_n(extension.begin(), identity.session_uuid.size(), identity.session_uuid.begin());
    uint32_t crc{};
    static_assert(detail::SEGMENT_INDEX_BYTES == detail::SEGMENT_CRC_BYTES);
    for (size_t byte = 0; byte < detail::SEGMENT_INDEX_BYTES; ++byte) {
        const auto shift = detail::LSREC_BITS_PER_BYTE * byte;
        identity.index |= static_cast<uint32_t>(extension[detail::SEGMENT_INDEX_OFFSET_BYTES + byte]) << shift;
        crc |= static_cast<uint32_t>(extension[detail::SEGMENT_CRC_OFFSET_BYTES + byte]) << shift;
    }
    if (!valid_segment_identity(identity) ||
        crc != Crc32::calculate(std::span(extension).first<detail::SEGMENT_CRC_OFFSET_BYTES>())) {
        return std::nullopt;
    }
    return identity;
}

// Seed for the existing incremental IEEE CRC. V3 includes the first 32
// bytes of the packed little-endian block header, excluding its CRC field.
inline uint32_t block_crc_seed(uint32_t version, const BlockHeader& header) noexcept {
    static_assert(offsetof(BlockHeader, block_crc32) == 32);
    if (version < CAPTURE_FORMAT_VERSION_3 ||
        version > CAPTURE_FORMAT_VERSION_6) {
        return Crc32::INITIAL_REMAINDER;
    }
    return ~Crc32::calculate({reinterpret_cast<const uint8_t*>(&header),
                              offsetof(BlockHeader, block_crc32)});
}

inline uint32_t calculate_trailer_crc32(const CaptureCompletionTrailer& trailer) noexcept {
    auto span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(&trailer),
        sizeof(CaptureCompletionTrailer) - sizeof(uint32_t)
    );
    return Crc32::calculate(span);
}

inline bool is_valid_trailer(const CaptureCompletionTrailer& trailer) noexcept {
    if (trailer.magic != CAPTURE_TRAILER_MAGIC) {
        return false;
    }
    if (trailer.trailer_size != sizeof(CaptureCompletionTrailer)) {
        return false;
    }
    if (trailer.version != 1) {
        return false;
    }
    return trailer.trailer_crc32 == calculate_trailer_crc32(trailer);
}

/// Estimate a sample's position in the recorded host time domain.
[[nodiscard]] inline std::optional<uint64_t> estimate_block_host_time_ns(
    uint64_t block_stamp, long double sample_offset, double rate, core::TimeQuality quality) noexcept {
    if (sample_offset == 0) {
        return block_stamp;
    }
    if (quality == core::TimeQuality::Unknown || !std::isfinite(rate) ||
        rate <= 0) {
        return std::nullopt;
    }
    constexpr long double NANOSECONDS_PER_SECOND = 1'000'000'000.0L;
    constexpr long double UINT64_UPPER_BOUND_EXCLUSIVE = 0x1p64L;
    const auto delta = std::round(sample_offset * NANOSECONDS_PER_SECOND / rate);
    if (!(delta >= 0 && delta < UINT64_UPPER_BOUND_EXCLUSIVE)) {
        return std::nullopt;
    }
    const auto ns = static_cast<uint64_t>(delta);
    if (ns > std::numeric_limits<uint64_t>::max() - block_stamp) {
        return std::nullopt;
    }
    return block_stamp + ns;
}

/// Relatório estruturado de integridade de arquivo de captura LSREC
struct CaptureIntegrityReport {
    CaptureIntegrityStatus status{CaptureIntegrityStatus::Corrupted};
    uint64_t total_blocks_found{0};
    uint64_t total_samples_per_channel{0};
    uint64_t gaps_detected{0};
    uint64_t corrupted_blocks_count{0};
    bool is_truncated{false};
    bool has_completion_trailer{false};
    bool has_terminal_gap{false};
    std::optional<ClosureReason> closure_reason;
    std::optional<uint64_t> trailer_total_blocks;
    std::optional<uint32_t> trailer_overruns;
    std::optional<uint64_t> first_verified_sequence;
    std::optional<uint64_t> last_verified_sequence;
    std::optional<uint64_t> first_verified_timestamp_ns;
    std::optional<uint64_t> last_verified_timestamp_ns;
    uint64_t max_verified_block_interval_ns{0};
    std::optional<uint64_t> max_interval_end_sequence;
    std::optional<uint64_t> max_interval_end_timestamp_ns;
    uint64_t block_timestamp_regressions{0};
    uint64_t max_block_timestamp_regression_ns{0};
    uint64_t estimated_host_time_regressions{0};
    uint64_t max_estimated_host_time_regression_ns{0};
    std::optional<uint64_t> last_estimated_sample_host_time_ns;
    std::string diagnostic_message;
    std::string demonstrated_guarantees;
};

} // namespace hantek::recording
