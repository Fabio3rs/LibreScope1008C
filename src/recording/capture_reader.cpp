#include "hantek/recording/capture_reader.hpp"
#include <cstring>

namespace hantek::recording {

CaptureReader::CaptureReader() = default;

CaptureReader::~CaptureReader() {
    close();
}

CaptureReader::CaptureReader(CaptureReader&& other) noexcept
    : file_(std::move(other.file_))
    , path_(std::move(other.path_))
    , header_(other.header_)
    , is_open_(other.is_open_)
    , expected_seq_(other.expected_seq_)
    , valid_blocks_read_(other.valid_blocks_read_)
    , corrupted_blocks_(other.corrupted_blocks_)
    , gaps_detected_(other.gaps_detected_)
    , is_truncated_(other.is_truncated_)
{
    other.is_open_ = false;
}

CaptureReader& CaptureReader::operator=(CaptureReader&& other) noexcept {
    if (this != &other) {
        close();
        file_ = std::move(other.file_);
        path_ = std::move(other.path_);
        header_ = other.header_;
        is_open_ = other.is_open_;
        expected_seq_ = other.expected_seq_;
        valid_blocks_read_ = other.valid_blocks_read_;
        corrupted_blocks_ = other.corrupted_blocks_;
        gaps_detected_ = other.gaps_detected_;
        is_truncated_ = other.is_truncated_;
        other.is_open_ = false;
    }
    return *this;
}

std::expected<void, ReadError> CaptureReader::open(const std::filesystem::path& file_path) {
    close();
    path_ = file_path;

    if (!std::filesystem::exists(path_)) {
        return std::unexpected(ReadError::FileNotFound);
    }

    auto size = std::filesystem::file_size(path_);
    if (size < sizeof(CaptureFileHeader)) {
        return std::unexpected(ReadError::FileTooSmall);
    }

    file_.open(path_, std::ios::binary | std::ios::in);
    if (!file_.is_open()) {
        return std::unexpected(ReadError::FileNotFound);
    }

    // Lê cabeçalho fixo
    file_.read(reinterpret_cast<char*>(&header_), sizeof(CaptureFileHeader));
    if (!file_.good()) {
        close();
        return std::unexpected(ReadError::CorruptedHeader);
    }

    // 1. Valida Magic
    if (header_.magic != CAPTURE_FILE_MAGIC) {
        close();
        return std::unexpected(ReadError::InvalidMagic);
    }

    // 2. Valida CRC32 do cabeçalho
    auto header_span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(&header_),
        sizeof(CaptureFileHeader) - sizeof(uint32_t)
    );
    uint32_t expected_crc = Crc32::calculate(header_span);
    if (header_.header_crc32 != expected_crc) {
        close();
        return std::unexpected(ReadError::CorruptedHeader);
    }

    is_open_ = true;
    expected_seq_ = 0;
    valid_blocks_read_ = 0;
    corrupted_blocks_ = 0;
    gaps_detected_ = 0;
    is_truncated_ = false;

    return {};
}

void CaptureReader::close() {
    if (is_open_) {
        file_.close();
        is_open_ = false;
    }
}

bool CaptureReader::is_open() const noexcept {
    return is_open_;
}

std::expected<core::SampleBatch, ReadError> CaptureReader::read_next_block() {
    if (!is_open_) {
        return std::unexpected(ReadError::FileNotFound);
    }

    BlockHeader b_hdr{};

    // Varre até encontrar o sync marker (0xAA55BEEF) para resiliência a bytes espúrios
    while (true) {
        file_.read(reinterpret_cast<char*>(&b_hdr.sync_marker), sizeof(uint32_t));
        if (file_.eof()) {
            return std::unexpected(ReadError::EndOfFile);
        }
        if (!file_.good()) {
            return std::unexpected(ReadError::EndOfFile);
        }

        if (b_hdr.sync_marker == BLOCK_SYNC_MARKER) {
            break; // Sincronização encontrada
        }

        // Avança 1 byte para tentar ressincronizar
        file_.seekg(-3, std::ios::cur);
    }

    // Lê o restante do BlockHeader (32 bytes restantes após sync_marker)
    file_.read(
        reinterpret_cast<char*>(&b_hdr) + sizeof(uint32_t),
        sizeof(BlockHeader) - sizeof(uint32_t)
    );
    if (!file_.good()) {
        is_truncated_ = true;
        return std::unexpected(ReadError::PayloadTruncated);
    }

    // Aloca e lê o payload de amostras
    if (b_hdr.payload_bytes > 50 * 1024 * 1024) { // Limite de sanidade de 50 MB por bloco
        corrupted_blocks_++;
        return std::unexpected(ReadError::ChecksumMismatch);
    }

    payload_buffer_.resize(b_hdr.payload_bytes);
    file_.read(reinterpret_cast<char*>(payload_buffer_.data()), b_hdr.payload_bytes);
    if (!file_.good()) {
        is_truncated_ = true;
        corrupted_blocks_++;
        return std::unexpected(ReadError::PayloadTruncated);
    }

    // Valida integridade via CRC32 do payload
    uint32_t actual_crc = Crc32::calculate(std::span<const uint8_t>(payload_buffer_.data(), b_hdr.payload_bytes));
    if (actual_crc != b_hdr.block_crc32) {
        corrupted_blocks_++;
        return std::unexpected(ReadError::ChecksumMismatch);
    }

    // Verifica descontinuidade monotônica de sequência
    if (valid_blocks_read_ > 0 && b_hdr.seq_id > expected_seq_) {
        gaps_detected_++;
    }
    expected_seq_ = b_hdr.seq_id + 1;
    valid_blocks_read_++;

    // Desempacota as amostras para o SampleBatch
    core::SampleBatch batch{};
    batch.sequence_id = b_hdr.seq_id;
    batch.timestamp_seconds = static_cast<double>(b_hdr.timestamp_ns) / 1e9;
    batch.sample_rate_hz = header_.sample_rate_hz;

    const uint8_t* src = payload_buffer_.data();
    for (size_t ch = 0; ch < 8; ++ch) {
        if (b_hdr.channel_mask & (1 << ch)) {
            batch.channels[ch].resize(b_hdr.points_per_channel);
            size_t copy_bytes = b_hdr.points_per_channel * sizeof(float);
            std::memcpy(batch.channels[ch].data(), src, copy_bytes);
            src += copy_bytes;
        }
    }

    return batch;
}

std::expected<std::vector<core::SampleBatch>, ReadError> CaptureReader::read_all_batches() {
    std::vector<core::SampleBatch> batches;
    while (true) {
        auto next = read_next_block();
        if (next.has_value()) {
            batches.push_back(std::move(*next));
        } else {
            if (next.error() == ReadError::EndOfFile) {
                break; // Fim normal
            }
            if (is_truncated_) {
                // Arquivo truncado: retorna todos os blocos válidos até o ponto de corte
                break;
            }
            return std::unexpected(next.error());
        }
    }
    return batches;
}

} // namespace hantek::recording
