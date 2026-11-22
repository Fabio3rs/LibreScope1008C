#include "hantek/recording/capture_writer.hpp"
#include <chrono>

namespace hantek::recording {

CaptureWriter::CaptureWriter() = default;

CaptureWriter::~CaptureWriter() {
    close();
}

CaptureWriter::CaptureWriter(CaptureWriter&& other) noexcept {
    std::lock_guard<std::mutex> lock(other.write_mutex_);
    file_ = std::move(other.file_);
    path_ = std::move(other.path_);
    header_ = other.header_;
    expected_seq_ = other.expected_seq_;
    is_open_ = other.is_open_;
    telemetry_ = other.telemetry_;
    other.is_open_ = false;
}

CaptureWriter& CaptureWriter::operator=(CaptureWriter&& other) noexcept {
    if (this != &other) {
        close();
        std::scoped_lock lock(write_mutex_, other.write_mutex_);
        file_ = std::move(other.file_);
        path_ = std::move(other.path_);
        header_ = other.header_;
        expected_seq_ = other.expected_seq_;
        is_open_ = other.is_open_;
        telemetry_ = other.telemetry_;
        other.is_open_ = false;
    }
    return *this;
}

std::expected<void, core::DeviceError> CaptureWriter::open(
    const std::filesystem::path& file_path,
    double sample_rate,
    uint8_t channel_mask,
    SampleStorageFormat format
) {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (is_open_) {
        return std::unexpected(core::DeviceError::DeviceBusy);
    }

    path_ = file_path;
    file_.open(path_, std::ios::binary | std::ios::out | std::ios::trunc);
    if (!file_.is_open()) {
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    // Preenche cabeçalho
    header_ = CaptureFileHeader{};
    header_.magic = CAPTURE_FILE_MAGIC;
    header_.version = CAPTURE_FORMAT_VERSION;
    header_.header_size = sizeof(CaptureFileHeader);

    auto now = std::chrono::system_clock::now();
    header_.start_timestamp_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count()
    );

    header_.sample_rate_hz = sample_rate;
    header_.active_channels_mask = channel_mask;
    header_.sample_format = static_cast<uint8_t>(format);

    uint8_t count = 0;
    for (int i = 0; i < 8; ++i) {
        if (channel_mask & (1 << i)) count++;
    }
    header_.channel_count = count;

    // Calcula CRC32 dos primeiros 60 bytes (exclui o campo crc32 no fim)
    auto header_span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(&header_),
        sizeof(CaptureFileHeader) - sizeof(uint32_t)
    );
    header_.header_crc32 = Crc32::calculate(header_span);

    // Escreve cabeçalho no arquivo
    file_.write(reinterpret_cast<const char*>(&header_), sizeof(CaptureFileHeader));
    if (!file_.good()) {
        file_.close();
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    expected_seq_ = 0;
    is_open_ = true;
    telemetry_.reset();

    return {};
}

void CaptureWriter::close() {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (is_open_) {
        file_.flush();
        file_.close();
        is_open_ = false;
    }
}

bool CaptureWriter::is_open() const noexcept {
    return is_open_;
}

std::expected<void, core::DeviceError> CaptureWriter::write_batch(
    const core::SampleBatch& batch,
    uint8_t extra_flags
) {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    // Determina canais ativos e quantidade de pontos
    uint8_t active_mask = 0;
    uint32_t points_per_channel = 0;
    for (size_t ch = 0; ch < 8; ++ch) {
        if (!batch.channels[ch].empty()) {
            active_mask |= (1 << ch);
            if (points_per_channel == 0) {
                points_per_channel = static_cast<uint32_t>(batch.channels[ch].size());
            }
        }
    }

    if (active_mask == 0 || points_per_channel == 0) {
        return {}; // Nada a escrever
    }

    // Verificação de descontinuidade monotônica (detecção de Gap)
    uint8_t flags = extra_flags;
    if (expected_seq_ != 0 && batch.sequence_id > expected_seq_) {
        flags |= Flag_GapDetected;
    }
    expected_seq_ = batch.sequence_id + 1;

    // Constrói payload: amostras contíguas por canal (canal 0, canal 1...)
    size_t active_count = 0;
    for (size_t ch = 0; ch < 8; ++ch) {
        if (batch.is_channel_active(ch)) {
            ++active_count;
        }
    }
    const size_t total_samples = points_per_channel * active_count;
    const size_t payload_bytes = total_samples * sizeof(float);

    payload_buffer_.resize(payload_bytes);
    uint8_t* dst = payload_buffer_.data();

    for (size_t ch = 0; ch < 8; ++ch) {
        if (batch.is_channel_active(ch)) {
            const auto& src = batch.channels[ch];
            size_t copy_bytes = points_per_channel * sizeof(float);
            std::memcpy(dst, src.data(), copy_bytes);
            dst += copy_bytes;
        }
    }

    // Calcula CRC32 do payload
    uint32_t block_crc = Crc32::calculate(std::span<const uint8_t>(payload_buffer_.data(), payload_bytes));

    // Preenche cabeçalho do bloco
    BlockHeader b_hdr{};
    b_hdr.sync_marker = BLOCK_SYNC_MARKER;
    b_hdr.seq_id = batch.sequence_id;

    auto now = std::chrono::system_clock::now();
    b_hdr.timestamp_ns = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count()
    );

    b_hdr.points_per_channel = points_per_channel;
    b_hdr.payload_bytes = static_cast<uint32_t>(payload_bytes);
    b_hdr.channel_mask = active_mask;
    b_hdr.flags = flags;
    b_hdr.block_crc32 = block_crc;

    // Grava cabeçalho e payload
    file_.write(reinterpret_cast<const char*>(&b_hdr), sizeof(BlockHeader));
    file_.write(reinterpret_cast<const char*>(payload_buffer_.data()), payload_bytes);

    if (!file_.good()) {
        telemetry_.record_error(false);
        return std::unexpected(core::DeviceError::CommunicationFailed);
    }

    telemetry_.record_block(
        static_cast<uint32_t>(total_samples),
        static_cast<uint32_t>(sizeof(BlockHeader) + payload_bytes),
        flags
    );

    return {};
}

void CaptureWriter::flush() {
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (is_open_) {
        file_.flush();
    }
}

} // namespace hantek::recording
