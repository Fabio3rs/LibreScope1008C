#include "hantek/core/staged_output.hpp"
#include "hantek/recording/file_sync.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"
#include "vendor/json11/json11.hpp"

#include <cstdio>
#include <cerrno>
#include <iomanip>
#include <sstream>
#include <fstream>
#include <algorithm>
#include <limits>
#include <random>

namespace hantek::recording {

static std::string utf8_path(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

RotatingCaptureWriter::RotatingCaptureWriter() = default;

RotatingCaptureWriter::~RotatingCaptureWriter() {
    if (is_open_) {
        close(ClosureReason::Normal);
    }
}

RotatingCaptureWriter::RotatingCaptureWriter(RotatingCaptureWriter&& other) noexcept {
    std::lock_guard lock(other.mutex_);
    base_path_ = std::move(other.base_path_);
    manifest_path_ = std::move(other.manifest_path_);
    manifest_published_ = other.manifest_published_;
    sample_rate_ = other.sample_rate_;
    channel_rate_hz_ = other.channel_rate_hz_;
    channel_mask_ = other.channel_mask_;
    format_ = other.format_;
    creation_ = other.creation_;
    ranges_ = other.ranges_;
    transforms_ = other.transforms_;
    policy_ = other.policy_;
    current_writer_ = std::move(other.current_writer_);
    current_segment_path_ = std::move(other.current_segment_path_);
    current_segment_index_ = other.current_segment_index_;
    session_uuid_ = other.session_uuid_;
    max_rotation_ns_.store(other.max_rotation_ns(), std::memory_order_relaxed);
    current_segment_first_seq_ = other.current_segment_first_seq_;
    current_segment_last_seq_ = other.current_segment_last_seq_;
    current_segment_start_ns_ = other.current_segment_start_ns_;
    current_segment_end_ns_ = other.current_segment_end_ns_;
    current_segment_blocks_ = other.current_segment_blocks_;
    current_segment_samples_ = other.current_segment_samples_;
    current_segment_open_time_ = other.current_segment_open_time_;
    global_total_blocks_ = other.global_total_blocks_;
    telemetry_ = other.telemetry_;
    expected_sequence_ = other.expected_sequence_;
    global_total_samples_per_channel_ = other.global_total_samples_per_channel_;
    completed_segments_ = std::move(other.completed_segments_);
    is_open_ = other.is_open_;
    disk_space_provider_ = std::move(other.disk_space_provider_);
    other.is_open_ = false;
}

RotatingCaptureWriter& RotatingCaptureWriter::operator=(RotatingCaptureWriter&& other) noexcept {
    if (this == &other) return *this;
    std::scoped_lock lock(mutex_, other.mutex_);
    if (is_open_) {
        close(ClosureReason::Normal);
    }
    base_path_ = std::move(other.base_path_);
    manifest_path_ = std::move(other.manifest_path_);
    manifest_published_ = other.manifest_published_;
    sample_rate_ = other.sample_rate_;
    channel_rate_hz_ = other.channel_rate_hz_;
    channel_mask_ = other.channel_mask_;
    format_ = other.format_;
    creation_ = other.creation_;
    ranges_ = other.ranges_;
    transforms_ = other.transforms_;
    policy_ = other.policy_;
    current_writer_ = std::move(other.current_writer_);
    current_segment_path_ = std::move(other.current_segment_path_);
    current_segment_index_ = other.current_segment_index_;
    session_uuid_ = other.session_uuid_;
    max_rotation_ns_.store(other.max_rotation_ns(), std::memory_order_relaxed);
    current_segment_first_seq_ = other.current_segment_first_seq_;
    current_segment_last_seq_ = other.current_segment_last_seq_;
    current_segment_start_ns_ = other.current_segment_start_ns_;
    current_segment_end_ns_ = other.current_segment_end_ns_;
    current_segment_blocks_ = other.current_segment_blocks_;
    current_segment_samples_ = other.current_segment_samples_;
    current_segment_open_time_ = other.current_segment_open_time_;
    global_total_blocks_ = other.global_total_blocks_;
    telemetry_ = other.telemetry_;
    expected_sequence_ = other.expected_sequence_;
    global_total_samples_per_channel_ = other.global_total_samples_per_channel_;
    completed_segments_ = std::move(other.completed_segments_);
    is_open_ = other.is_open_;
    disk_space_provider_ = std::move(other.disk_space_provider_);
    other.is_open_ = false;
    return *this;
}

std::filesystem::path RotatingCaptureWriter::make_segment_path(size_t index) const {
    if (!policy_.max_segment_bytes && !policy_.max_segment_duration) {
        return base_path_;
    }
    auto stem = base_path_.stem();
    auto ext = base_path_.extension();
    if (ext.empty()) ext = ".lsrec";

    std::ostringstream oss;
    oss << "_part" << std::setfill('0') << std::setw(4) << index;
    stem += oss.str();
    stem += ext;
    return base_path_.parent_path() / stem;
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::check_disk_reserve() const {
    if (!policy_.min_disk_free_bytes) return {};
    std::optional<uint64_t> available;
    if (disk_space_provider_) {
        available = disk_space_provider_(current_segment_path_);
    } else {
        std::error_code error;
        auto directory = current_segment_path_.parent_path();
        if (directory.empty()) directory = ".";
        const auto space = std::filesystem::space(directory, error);
        if (!error && space.available != static_cast<uintmax_t>(-1)) available = space.available;
    }
    if (!available) return std::unexpected(core::DeviceError::IoError);
    if (*available < policy_.min_disk_free_bytes) return std::unexpected(core::DeviceError::DiskSpaceLow);
    return {};
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::start_new_segment(uint64_t next_seq) {
    if (current_segment_index_ >= std::numeric_limits<uint32_t>::max())
        return std::unexpected(core::DeviceError::BufferOverflow);
    ++current_segment_index_;
    current_segment_path_ = make_segment_path(current_segment_index_);

    if (auto reserve = check_disk_reserve(); !reserve) return reserve;

    auto res = current_writer_.open(
        current_segment_path_,
        sample_rate_,
        channel_mask_,
        format_,
        channel_rate_hz_,
        next_seq,
        creation_,
        ranges_,
        true,
        transforms_,
        CaptureSegmentIdentity{session_uuid_, static_cast<uint32_t>(current_segment_index_)}
    );
    if (!res) return res;

    if (policy_.enable_completion_trailer) {
        current_writer_.enable_completion_trailer(true);
    }

    current_segment_first_seq_ = next_seq;
    current_segment_last_seq_ = next_seq;
    current_segment_blocks_ = 0;
    current_segment_samples_ = 0;
    current_segment_start_ns_ = 0;
    current_segment_end_ns_ = 0;
    current_segment_open_time_ = std::chrono::steady_clock::now();

    return {};
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::close_current_segment(ClosureReason reason, bool terminal_gap, bool complete) {
    if (!current_writer_.is_open()) return {};

    auto close_res = current_writer_.close(terminal_gap, reason,
                                           complete && policy_.enable_completion_trailer, policy_.sync_segments);
    if (!close_res) {
        std::fprintf(stderr, "[LSREC] Falha ao fechar segmento: %s\n", utf8_path(current_segment_path_).c_str());
        return close_res;
    }

    SegmentRecord rec;
    rec.index = current_segment_index_;
    rec.file_path = current_segment_path_;
    rec.file_name = utf8_path(current_segment_path_.filename());
    rec.file_size_bytes = current_writer_.file_bytes_;
    rec.file_crc32 = current_writer_.file_crc32_;
    rec.first_sequence = current_segment_first_seq_;
    rec.last_sequence = current_segment_last_seq_;
    rec.total_blocks = current_segment_blocks_;
    rec.gaps = current_writer_.telemetry().gap_count() + terminal_gap;
    rec.total_samples_per_channel = current_segment_samples_;
    rec.start_timestamp_ns = current_segment_start_ns_;
    rec.end_timestamp_ns = current_segment_end_ns_;
    rec.closure_reason = reason;

    completed_segments_.push_back(std::move(rec));
    return close_res;
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::open(
    const std::filesystem::path& base_path,
    double sample_rate,
    uint8_t channel_mask,
    SampleStorageFormat format,
    double channel_rate_hz,
    std::optional<uint64_t> first_sequence,
    CaptureCreation creation,
    std::optional<ChannelRanges> ranges,
    RotationPolicy policy,
    std::optional<CaptureTransformExtension> transforms
) {
    std::lock_guard lock(mutex_);
    if (is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    base_path_ = base_path;
    sample_rate_ = sample_rate;
    channel_rate_hz_ = channel_rate_hz;
    channel_mask_ = channel_mask;
    format_ = format;
    creation_ = creation;
    ranges_ = ranges;
    transforms_ = std::move(transforms);
    policy_ = policy;

    manifest_path_ = base_path_;
    manifest_path_ += ".manifest.json";
    manifest_published_ = false;
    if (creation_ == CaptureCreation::Exclusive) {
        std::error_code error;
        if (std::filesystem::exists(manifest_path_, error) || error)
            return std::unexpected(core::DeviceError::IoError);
    }

    current_segment_index_ = 0;
    try {
        std::random_device random;
        for (auto& byte : session_uuid_) byte = static_cast<uint8_t>(random());
    } catch (const std::exception&) {
        return std::unexpected(core::DeviceError::IoError);
    }
    session_uuid_[6] = (session_uuid_[6] & 0x0f) | 0x40;
    session_uuid_[8] = (session_uuid_[8] & 0x3f) | 0x80;
    max_rotation_ns_.store(0, std::memory_order_relaxed);
    global_total_blocks_ = 0;
    global_total_samples_per_channel_ = 0;
    completed_segments_.clear();

    const uint64_t initial_seq = first_sequence.value_or(0);
    telemetry_.reset();
    expected_sequence_ = initial_seq;
    auto seg_res = start_new_segment(initial_seq);
    if (!seg_res) return seg_res;

    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::write_batch(
    const core::SampleBatch& batch,
    uint8_t extra_flags
) {
    std::lock_guard lock(mutex_);
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }

    // 1. Verificação contínua de espaço em disco
    if (auto reserve = check_disk_reserve(); !reserve) {
        const bool low = reserve.error() == core::DeviceError::DiskSpaceLow;
        const auto reason = low ? ClosureReason::DiskSpaceLow : ClosureReason::IoError;
        const auto closed = close_current_segment(reason);
        is_open_ = false;
        if (!closed) return closed;
        if (auto checkpoint = write_manifest(reason, low); !checkpoint) return checkpoint;
        return reserve;
    }

    // 2. Verificação de necessidade de rotação
    bool should_rotate = false;
    if (current_segment_blocks_ > 0) {
        if (policy_.max_segment_bytes &&
            current_writer_.telemetry().total_bytes() >= *policy_.max_segment_bytes) {
            should_rotate = true;
        } else if (policy_.max_segment_duration) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - current_segment_open_time_);
            if (elapsed >= *policy_.max_segment_duration) {
                should_rotate = true;
            }
        }
    }

    if (should_rotate) {
        const auto rotation_start = std::chrono::steady_clock::now();
        auto close_res = close_current_segment(ClosureReason::Normal);
        if (!close_res) {
            is_open_ = false;
            return close_res;
        }
        if (auto checkpoint = write_manifest(ClosureReason::Interrupted, false); !checkpoint) {
            is_open_ = false;
            return checkpoint;
        }

        auto start_res = start_new_segment(batch.sequence_id);
        if (!start_res) {
            is_open_ = false;
            const auto reason = start_res.error() == core::DeviceError::DiskSpaceLow
                ? ClosureReason::DiskSpaceLow : ClosureReason::IoError;
            if (auto checkpoint = write_manifest(reason, reason == ClosureReason::DiskSpaceLow); !checkpoint)
                return checkpoint;
            return start_res;
        }
        const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - rotation_start).count());
        max_rotation_ns_.store(std::max(max_rotation_ns(), elapsed), std::memory_order_relaxed);
    }

    // 3. Gravação do lote
    if (batch.has_gap_before() || batch.sequence_id != expected_sequence_) extra_flags |= Flag_GapDetected;
    const auto before = current_writer_.telemetry().total_bytes();
    uint64_t timestamp_ns = 0;
    auto write_res = current_writer_.write_batch(batch, extra_flags, &timestamp_ns);
    if (!write_res) return write_res;

    expected_sequence_ = batch.sequence_id + 1;
    current_segment_last_seq_ = batch.sequence_id;
    if (current_segment_blocks_ == 0) current_segment_start_ns_ = timestamp_ns;
    current_segment_end_ns_ = timestamp_ns;
    ++current_segment_blocks_;
    ++global_total_blocks_;

    size_t batch_pts = 0;
    for (size_t ch = 0; ch < 8; ++ch) {
        if (channel_mask_ & (1u << ch)) {
            batch_pts = batch.sample_count(ch);
            break;
        }
    }
    current_segment_samples_ += batch_pts;
    global_total_samples_per_channel_ += batch_pts;
    telemetry_.record_block(static_cast<uint32_t>(batch_pts * std::popcount(channel_mask_)),
        static_cast<uint32_t>(current_writer_.telemetry().total_bytes() - before), extra_flags,
        static_cast<uint8_t>(batch.trailing_adc_words.size()));

    return {};
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::flush() {
    std::lock_guard lock(mutex_);
    if (!is_open_) return std::unexpected(core::DeviceError::InvalidState);
    return current_writer_.flush();
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::close(ClosureReason reason, bool terminal_gap, bool complete) {
    std::lock_guard lock(mutex_);
    if (!is_open_) return {};

    auto close_res = close_current_segment(reason, terminal_gap, complete);
    is_open_ = false;
    if (!close_res) return close_res;
    return write_manifest(reason, complete && !terminal_gap);
}

bool RotatingCaptureWriter::is_open() const noexcept {
    std::lock_guard lock(mutex_);
    return is_open_;
}

uint64_t RotatingCaptureWriter::flushed_blocks() const {
    std::lock_guard lock(mutex_);
    return global_total_blocks_ - current_segment_blocks_ + current_writer_.flushed_blocks();
}

std::vector<SegmentRecord> RotatingCaptureWriter::segments() const {
    std::lock_guard lock(mutex_);
    return completed_segments_;
}

std::filesystem::path RotatingCaptureWriter::manifest_path() const {
    std::lock_guard lock(mutex_);
    return manifest_path_;
}

uint64_t RotatingCaptureWriter::total_blocks() const noexcept {
    std::lock_guard lock(mutex_);
    return global_total_blocks_;
}

uint64_t RotatingCaptureWriter::total_samples_per_channel() const noexcept {
    std::lock_guard lock(mutex_);
    return global_total_samples_per_channel_;
}

size_t RotatingCaptureWriter::current_segment_index() const noexcept {
    std::lock_guard lock(mutex_);
    return current_segment_index_;
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::write_manifest(ClosureReason reason, bool final) {
    using namespace json11;

    Json::array segments_arr;
    for (const auto& seg : completed_segments_) {
        std::ostringstream crc_hex;
        crc_hex << "0x" << std::hex << std::setfill('0') << std::setw(8) << seg.file_crc32;

        Json::object obj;
        obj["index"] = static_cast<int>(seg.index);
        obj["file_name"] = seg.file_name;
        obj["file_path"] = utf8_path(seg.file_path);
        obj["file_size_bytes"] = std::to_string(seg.file_size_bytes);
        obj["file_crc32"] = crc_hex.str();
        obj["first_sequence"] = std::to_string(seg.first_sequence);
        obj["last_sequence"] = std::to_string(seg.last_sequence);
        obj["total_blocks"] = std::to_string(seg.total_blocks);
        obj["gaps"] = std::to_string(seg.gaps);
        obj["total_samples_per_channel"] = std::to_string(seg.total_samples_per_channel);
        obj["start_timestamp_ns"] = std::to_string(seg.start_timestamp_ns);
        obj["end_timestamp_ns"] = std::to_string(seg.end_timestamp_ns);
        obj["closure_reason"] = std::string(to_string(seg.closure_reason));
        segments_arr.push_back(obj);
    }

    Json::object root;
    root["manifest_version"] = 2;
    root["session_uuid"] = format_session_uuid(session_uuid_);
    root["base_file_path"] = utf8_path(base_path_);
    root["sample_rate_hz"] = sample_rate_;
    root["channel_rate_hz"] = channel_rate_hz_;
    root["channel_mask"] = static_cast<int>(channel_mask_);
    root["sample_format"] = (format_ == SampleStorageFormat::RawAdc12_Int16 ? "RawAdc12_Int16" : "Float32_Volts");
    root["closure_reason"] = std::string(to_string(reason));
    root["final"] = final;
    root["total_segments"] = static_cast<int>(completed_segments_.size());
    root["total_blocks"] = std::to_string(global_total_blocks_);
    root["total_samples_per_channel"] = std::to_string(global_total_samples_per_channel_);
    root["segments"] = segments_arr;

    const std::string json_text = Json(root).dump();
    core::StagedOutput staging;
    const bool replace = manifest_published_ || creation_ == CaptureCreation::Replace;
    const auto failure = [&](const char* operation, int error = 0) {
        const auto path = utf8_path(manifest_path_);
        if (error)
            std::fprintf(stderr, "[LSREC] Falha no manifesto (%s, errno=%d): %s\n",
                         operation, error, path.c_str());
        else
            std::fprintf(stderr, "[LSREC] Falha no manifesto (%s): %s\n", operation, path.c_str());
        return std::unexpected(core::DeviceError::IoError);
    };
    if (!staging.prepare(manifest_path_, replace)) return failure("preparar");
#ifdef _WIN32
    auto* file = _wfopen(staging.file().c_str(), L"wb");
#else
    auto* file = std::fopen(staging.file().c_str(), "wb");
#endif
    if (!file) return failure("abrir temporario", errno);
    const char* failed_operation = nullptr;
    if (std::fwrite(json_text.data(), 1, json_text.size(), file) != json_text.size())
        failed_operation = "escrever";
    else if (std::fflush(file) != 0 || std::ferror(file))
        failed_operation = "flush";
    else if (policy_.sync_segments && !sync_flushed_file(file))
        failed_operation = "sincronizar";
    const int stream_error = failed_operation ? errno : 0;
    const int close_status = std::fclose(file);
    if (failed_operation) return failure(failed_operation, stream_error);
    if (close_status != 0) return failure("fechar temporario", errno);
    if (!staging.publish(manifest_path_, replace)) return failure("publicar");
    manifest_published_ = true;
#ifndef _WIN32
    if (policy_.sync_segments && !sync_parent_directory(manifest_path_))
        return failure("sincronizar diretorio", errno);
#endif
    return {};
}

} // namespace hantek::recording
