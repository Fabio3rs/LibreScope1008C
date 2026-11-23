#pragma once

#include <cstdint>
#include <array>
#include <string_view>
#include <cstring>
#include <bit>
#include <limits>
#include <span>

namespace hantek::recording {

/// Magic de cabeçalho do arquivo de captura LibreScope (8 bytes com terminador nulo)
inline constexpr std::array<uint8_t, 8> CAPTURE_FILE_MAGIC = {
    'L', 'S', 'R', 'E', 'C', '0', '1', '\0'
};

/// Marcador de sincronização de cada bloco (0xAA55BEEF em little-endian)
inline constexpr uint32_t BLOCK_SYNC_MARKER = 0xAA55BEEF;

/// Versão do formato
inline constexpr uint32_t CAPTURE_FORMAT_VERSION = 1;

// Version 1 writers emitted floats even when the header selected raw ADC.
inline constexpr uint32_t CAPTURE_FORMAT_VERSION_2 = 2;
inline constexpr std::array<uint8_t, 8> CAPTURE_FILE_MAGIC_V2 = {
    'L', 'S', 'R', 'E', 'C', '0', '2', 0
};
inline constexpr uint8_t HAS_CHANNEL_RATE = 1;
inline constexpr uint8_t HAS_FIRST_SEQUENCE = 2;
inline constexpr uint8_t HAS_CHANNEL_RANGES = 4;
// Optional V2 trailer at EOF. The first missing sequence follows the last block.
inline constexpr std::array<uint8_t, 8> USB_GAP_TRAILER{'L','S','G','A','P','0','1',0};
using ChannelRanges = std::array<uint8_t, 8>;

constexpr bool valid_channel_ranges(uint8_t mask, const ChannelRanges& ranges) {
    for (size_t ch = 0; ch < ranges.size(); ++ch) {
        if (mask & (1u << ch)) {
            if (ranges[ch] < 1 || ranges[ch] > 3) return false;
        } else if (ranges[ch] != 0) return false;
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

#pragma pack(push, 1)

/// Cabeçalho fixo do arquivo de captura (64 bytes exatos)
struct CaptureFileHeader {
    std::array<uint8_t, 8> magic;       ///< 'LSREC01\0' ou 'LSREC02\0'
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

/// Cabeçalho de bloco append-only (36 bytes exatos)
struct BlockHeader {
    uint32_t sync_marker{BLOCK_SYNC_MARKER}; ///< 0xAA55BEEF
    uint64_t seq_id{0};                      ///< Número sequencial monotônico do bloco (0, 1, 2...)
    uint64_t timestamp_ns{0};               ///< Timestamp Unix do host na emissão do bloco (ns)
    uint32_t points_per_channel{0};         ///< Quantidade de amostras por canal neste bloco
    uint32_t payload_bytes{0};              ///< Tamanho do payload de amostras em bytes
    uint8_t channel_mask{0};                ///< Máscara dos canais presentes neste payload
    uint8_t flags{0};                       ///< BlockFlags (Gap, Overrun, etc.)
    uint8_t trailing_adc_words{0};          ///< V2, contagem de palavras da varredura parcial
    uint8_t physical_scan_width{0};         ///< V2, largura da varredura parcial
    uint32_t block_crc32{0};                ///< CRC32 sobre o payload de amostras
};
static_assert(sizeof(BlockHeader) == 36, "BlockHeader deve possuir exatamente 36 bytes");

#pragma pack(pop)

// Tail words occupy the first lanes of an incomplete physical scan in wire order.
constexpr bool valid_scan_tail(uint8_t channels, size_t words, uint8_t width) noexcept {
    if (!words) return width == 0;
    return width >= channels && width <= 8 && words < width;
}

/// Gerador de tabela CRC-32 (IEEE 802.3 padrão)
constexpr std::array<uint32_t, 256> make_crc32_table() noexcept {
    std::array<uint32_t, 256> t{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1) ? (0xEDB88320L ^ (c >> 1)) : (c >> 1);
        }
        t[i] = c;
    }
    return t;
}

/// Cálculo portátil e rápido de CRC32 (IEEE 802.3 padrão com lookup table)
class Crc32 {
public:
    static uint32_t calculate(std::span<const uint8_t> data, uint32_t init_crc = 0xFFFFFFFF) noexcept {
        uint32_t crc = init_crc;
        for (uint8_t byte : data) {
            uint8_t table_idx = static_cast<uint8_t>((crc ^ byte) & 0xFF);
            crc = (crc >> 8) ^ TABLE[table_idx];
        }
        return ~crc;
    }

private:
    static inline constexpr std::array<uint32_t, 256> TABLE = make_crc32_table();
};

} // namespace hantek::recording
