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
#include <condition_variable>
#include <deque>
#include <thread>

namespace hantek::recording {

static std::string utf8_path(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

struct ManifestPublication {
    bool published{false};
    bool success{false}; // All requested operations, including sync, succeeded.
};

static ManifestPublication publish_manifest(
    const std::filesystem::path& manifest_path, const std::string& json_text, bool replace, bool sync,
    const RotatingCaptureWriter::ManifestDirectorySyncFunction& sync_directory) {
    core::StagedOutput staging;
    const auto failure = [&](const char* operation, int error = 0, bool published = false) {
        const auto path = utf8_path(manifest_path);
        if (error) {
            std::fprintf(stderr, "[LSREC] Falha no manifesto (%s, errno=%d): %s\n",
                         operation, error, path.c_str());
        } else {
            std::fprintf(stderr, "[LSREC] Falha no manifesto (%s): %s\n",
                         operation, path.c_str());
        }
        return ManifestPublication{.published = published};
    };
    if (!staging.prepare(manifest_path, replace)) {
        return failure("preparar");
    }
#ifdef _WIN32
    auto* file = _wfopen(staging.file().c_str(), L"wb");
#else
    auto* file = std::fopen(staging.file().c_str(), "wb");
#endif
    if (!file) {
        return failure("abrir temporario", errno);
    }
    const char* failed_operation = nullptr;
    if (std::fwrite(json_text.data(), 1, json_text.size(), file) !=
        json_text.size()) {
        failed_operation = "escrever";
    } else if (std::fflush(file) != 0 || std::ferror(file)) {
        failed_operation = "flush";
    } else if (sync && !sync_flushed_file(file)) {
        failed_operation = "sincronizar";
    }
    const int stream_error = failed_operation ? errno : 0;
    const int close_status = std::fclose(file);
    if (failed_operation) {
        return failure(failed_operation, stream_error);
    }
    if (close_status != 0) {
        return failure("fechar temporario", errno);
    }
    if (!staging.publish(manifest_path, replace)) {
        return failure("publicar");
    }
    if (sync && sync_directory && !sync_directory(manifest_path)) {
        return failure("sincronizar diretorio", errno, true);
    }
    return {.published = true, .success = true};
}

// Syncs closed segments and publishes the manifest checkpoint that lists them,
// in submission order, off the writer thread. It touches only the data in each
// job, never the RotatingCaptureWriter, so the writer can be moved freely.
class RotatingCaptureWriter::DurabilityWorker {
public:
    struct Job {
        std::filesystem::path segment;
        std::filesystem::path manifest;
        std::string manifest_json;
        bool replace{false};      // Replace mode, or a manifest this session already published.
        size_t segment_count{0};  // Closed segments the checkpoint lists, this one included.
    };
    using SyncFunction = std::function<bool(const std::filesystem::path&)>;

    explicit DurabilityWorker(SyncFunction sync, ManifestDirectorySyncFunction sync_directory)
        : sync_(sync ? std::move(sync) : SyncFunction(sync_closed_file)),
          sync_directory_(std::move(sync_directory)), thread_([this] { run(); }) {}
    ~DurabilityWorker() {
        {
            std::scoped_lock lock(mutex_);
            stop_ = true;
        }
        work_.notify_one();
        thread_.join(); // Finishes the queued jobs first.
    }
    DurabilityWorker(const DurabilityWorker&) = delete;
    DurabilityWorker& operator=(const DurabilityWorker&) = delete;

    // Blocks only when kMaxPending rotations are still waiting for their sync,
    // which falls back to the old behaviour of syncing in line.
    void submit(Job job) {
        std::unique_lock lock(mutex_);
        space_.wait(lock, [this] { return jobs_.size() < kMaxPending; });
        jobs_.push_back(std::move(job));
        work_.notify_one();
    }

    [[nodiscard]] std::expected<void, core::DeviceError> drain() {
        std::unique_lock lock(mutex_);
        idle_.wait(lock, [this] { return jobs_.empty() && !busy_; });
        if (failed_) {
            return std::unexpected(core::DeviceError::IoError);
        }
        return {};
    }

    [[nodiscard]] bool failed() const {
        std::scoped_lock lock(mutex_);
        return failed_;
    }

    [[nodiscard]] uint64_t max_sync_ns() const noexcept { return max_sync_ns_.load(std::memory_order_relaxed); }

    // Jobs run in order and stop at the first failure, so the confirmed
    // segments are always a prefix of the session's closed segments.
    [[nodiscard]] size_t confirmed_segments() const {
        std::scoped_lock lock(mutex_);
        return confirmed_segments_;
    }

    // True once a checkpoint publish has succeeded: from then on the manifest
    // path holds this session's manifest, never a file that was there before.
    [[nodiscard]] bool published() const {
        std::scoped_lock lock(mutex_);
        return published_;
    }

private:
    static constexpr size_t kMaxPending = 2;

    void run() {
        std::unique_lock lock(mutex_);
        for (;;) {
            work_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
            if (jobs_.empty()) {
                return;
            }
            Job job = std::move(jobs_.front());
            jobs_.pop_front();
            busy_ = true;
            space_.notify_one();
            // After a failure, later checkpoints would describe data that may not be
            // durable; the final manifest written by close() replaces them.
            const bool skip = failed_;
            const bool replace = job.replace || published_;
            lock.unlock();

            bool synced = false;
            ManifestPublication publication;
            const auto started = std::chrono::steady_clock::now();
            if (!skip) {
                synced = sync_(job.segment);
                if (!synced) {
                    std::fprintf(stderr, "[LSREC] Falha ao sincronizar segmento (errno=%d): %s\n",
                                 errno, utf8_path(job.segment).c_str());
                } else {
                    publication =
                        publish_manifest(job.manifest, job.manifest_json,
                                         replace, true, sync_directory_);
                }
            }
            const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started).count());
            if (elapsed > max_sync_ns_.load(std::memory_order_relaxed)) {
                max_sync_ns_.store(elapsed, std::memory_order_relaxed);
            }

            lock.lock();
            busy_ = false;
            if (!skip && !publication.success) {
                failed_ = true;
            }
            // A synced segment whose checkpoint failed to publish is still durable.
            if (synced && !skip) {
                confirmed_segments_ = job.segment_count;
            }
            published_ |= publication.published;
            if (jobs_.empty()) {
                idle_.notify_all();
            }
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable work_;
    std::condition_variable space_;
    std::condition_variable idle_;
    std::deque<Job> jobs_;
    bool busy_{false};
    bool stop_{false};
    bool failed_{false};
    bool published_{false};
    size_t confirmed_segments_{0};
    SyncFunction sync_;
    ManifestDirectorySyncFunction sync_directory_;
    std::atomic_uint64_t max_sync_ns_{0};
    std::thread thread_; // Last: starts after the state above exists.
};

RotatingCaptureWriter::RotatingCaptureWriter() = default;

RotatingCaptureWriter::~RotatingCaptureWriter() {
    if (is_open_) {
        close(ClosureReason::Normal);
    }
}

RotatingCaptureWriter::RotatingCaptureWriter(RotatingCaptureWriter&& other) noexcept {
    std::scoped_lock lock(other.mutex_);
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
    background_sync_function_ = std::move(other.background_sync_function_);
    manifest_directory_sync_function_ = std::move(other.manifest_directory_sync_function_);
    durability_ = std::move(other.durability_);
    other.is_open_ = false;
}

RotatingCaptureWriter& RotatingCaptureWriter::operator=(RotatingCaptureWriter&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    std::scoped_lock lock(mutex_, other.mutex_);
    close_locked(ClosureReason::Normal, false, true);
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
    background_sync_function_ = std::move(other.background_sync_function_);
    manifest_directory_sync_function_ = std::move(other.manifest_directory_sync_function_);
    durability_ = std::move(other.durability_);
    other.is_open_ = false;
    return *this;
}

std::filesystem::path RotatingCaptureWriter::make_segment_path(size_t index) const {
    if (!policy_.max_segment_bytes && !policy_.max_segment_duration) {
        return base_path_;
    }
    auto stem = base_path_.stem();
    auto ext = base_path_.extension();
    if (ext.empty()) {
        ext = ".lsrec";
    }

    std::ostringstream oss;
    oss << "_part" << std::setfill('0') << std::setw(4) << index;
    stem += oss.str();
    stem += ext;
    return base_path_.parent_path() / stem;
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::check_disk_reserve() const {
    if (!policy_.min_disk_free_bytes) {
        return {};
    }
    std::optional<uint64_t> available;
    if (disk_space_provider_) {
        available = disk_space_provider_(current_segment_path_);
    } else {
        std::error_code error;
        auto directory = current_segment_path_.parent_path();
        if (directory.empty()) {
            directory = ".";
        }
        const auto space = std::filesystem::space(directory, error);
        if (!error && space.available != static_cast<uintmax_t>(-1)) {
            available = space.available;
        }
    }
    if (!available) {
        return std::unexpected(core::DeviceError::IoError);
    }
    if (*available < policy_.min_disk_free_bytes) {
        return std::unexpected(core::DeviceError::DiskSpaceLow);
    }
    return {};
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::start_new_segment(uint64_t next_seq) {
    if (current_segment_index_ >= std::numeric_limits<uint32_t>::max()) {
        return std::unexpected(core::DeviceError::BufferOverflow);
    }
    ++current_segment_index_;
    current_segment_path_ = make_segment_path(current_segment_index_);

    if (auto reserve = check_disk_reserve(); !reserve) {
        return reserve;
    }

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
    if (!res) {
        return res;
    }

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

std::expected<void, core::DeviceError> RotatingCaptureWriter::close_current_segment(ClosureReason reason, bool terminal_gap, bool complete, bool defer_sync) {
    if (!current_writer_.is_open()) {
        return {};
    }

    auto close_res = current_writer_.close(terminal_gap, reason,
                                           complete && policy_.enable_completion_trailer,
                                           policy_.sync_segments && !defer_sync);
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
    std::scoped_lock lock(mutex_);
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
    transforms_ = transforms;
    policy_ = policy;
#ifndef _WIN32
    if (!manifest_directory_sync_function_) manifest_directory_sync_function_ = sync_parent_directory;
#endif

    manifest_path_ = base_path_;
    manifest_path_ += ".manifest.json";
    manifest_published_ = false;
    if (creation_ == CaptureCreation::Exclusive) {
        std::error_code error;
        if (std::filesystem::exists(manifest_path_, error) || error) {
            return std::unexpected(core::DeviceError::IoError);
        }
    }

    current_segment_index_ = 0;
    try {
        std::random_device random;
        for (auto &byte : session_uuid_) {
            byte = static_cast<uint8_t>(random());
        }
    } catch (const std::exception&) {
        return std::unexpected(core::DeviceError::IoError);
    }
    constexpr int UUID_VERSION_OFFSET_BYTES = 6;
    constexpr int UUID_VARIANT_OFFSET_BYTES = 8;
    session_uuid_[UUID_VERSION_OFFSET_BYTES] = (session_uuid_[UUID_VERSION_OFFSET_BYTES] & 0x0f) | 0x40;
    session_uuid_[UUID_VARIANT_OFFSET_BYTES] = (session_uuid_[UUID_VARIANT_OFFSET_BYTES] & 0x3f) | 0x80;
    max_rotation_ns_.store(0, std::memory_order_relaxed);
    durability_.reset();
    if (policy_.sync_segments && policy_.background_sync) {
        try {
            durability_ = std::make_unique<DurabilityWorker>(background_sync_function_, manifest_directory_sync_function_);
        } catch (const std::exception&) {
            return std::unexpected(core::DeviceError::IoError);
        }
    }
    global_total_blocks_ = 0;
    global_total_samples_per_channel_ = 0;
    completed_segments_.clear();

    const uint64_t initial_seq = first_sequence.value_or(0);
    telemetry_.reset();
    expected_sequence_ = initial_seq;
    auto seg_res = start_new_segment(initial_seq);
    if (!seg_res) {
        return seg_res;
    }

    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::write_batch(
    const core::SampleBatch& batch,
    uint8_t extra_flags
) {
    std::scoped_lock lock(mutex_);
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (durability_ && durability_->failed()) {
        return std::unexpected(core::DeviceError::IoError);
    }

    // 1. Verificação contínua de espaço em disco
    if (auto reserve = check_disk_reserve(); !reserve) {
        const bool low = reserve.error() == core::DeviceError::DiskSpaceLow;
        const auto reason = low ? ClosureReason::DiskSpaceLow : ClosureReason::IoError;
        const auto closed = close_current_segment(reason);
        is_open_ = false;
        if (!closed) {
            return closed;
        }
        if (auto checkpoint = write_manifest(reason, low); !checkpoint) {
            return checkpoint;
        }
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
        const bool background = durability_ != nullptr;
        auto close_res = close_current_segment(ClosureReason::Normal, false, true, background);
        if (!close_res) {
            is_open_ = false;
            return close_res;
        }
        if (background) {
            // Ownership of the manifest path is decided by the worker, once a publish
            // has actually succeeded; a queued checkpoint proves nothing.
            durability_->submit({completed_segments_.back().file_path, manifest_path_,
                                 manifest_json(ClosureReason::Interrupted, false),
                                 manifest_published_ || creation_ == CaptureCreation::Replace,
                                 completed_segments_.size()});
        } else if (auto checkpoint = write_manifest(ClosureReason::Interrupted, false); !checkpoint) {
            is_open_ = false;
            return checkpoint;
        }

        auto start_res = start_new_segment(batch.sequence_id);
        if (!start_res) {
            is_open_ = false;
            const auto reason = start_res.error() == core::DeviceError::DiskSpaceLow
                ? ClosureReason::DiskSpaceLow : ClosureReason::IoError;
            if (auto checkpoint = write_manifest(
                    reason, reason == ClosureReason::DiskSpaceLow);
                !checkpoint) {
                return checkpoint;
            }
            return start_res;
        }
        const auto elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - rotation_start).count());
        max_rotation_ns_.store(std::max(max_rotation_ns(), elapsed), std::memory_order_relaxed);
    }

    // 3. Gravação do lote
    if (batch.has_gap_before() || batch.sequence_id != expected_sequence_) {
        extra_flags |= Flag_GapDetected;
    }
    const auto before = current_writer_.telemetry().total_bytes();
    uint64_t timestamp_ns = 0;
    auto write_res = current_writer_.write_batch(batch, extra_flags, &timestamp_ns);
    if (!write_res) {
        return write_res;
    }

    expected_sequence_ = batch.sequence_id + 1;
    current_segment_last_seq_ = batch.sequence_id;
    if (current_segment_blocks_ == 0) {
        current_segment_start_ns_ = timestamp_ns;
    }
    current_segment_end_ns_ = timestamp_ns;
    ++current_segment_blocks_;
    ++global_total_blocks_;

    size_t batch_pts = 0;
    for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
        if (channel_mask_ & (1U << ch)) {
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
    std::scoped_lock lock(mutex_);
    if (!is_open_) {
        return std::unexpected(core::DeviceError::InvalidState);
    }
    if (durability_ && durability_->failed()) {
        return std::unexpected(core::DeviceError::IoError);
    }
    return current_writer_.flush();
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::close(ClosureReason reason, bool terminal_gap, bool complete) {
    std::scoped_lock lock(mutex_);
    return close_locked(reason, terminal_gap, complete);
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::close_locked(
    ClosureReason reason, bool terminal_gap, bool complete) {
    if (!is_open_) {
        return {};
    }

    auto close_res = close_current_segment(reason, terminal_gap, complete);
    is_open_ = false;
    if (!close_res) {
        (void)drain_background_sync();
        durability_.reset();
        return close_res;
    }
    auto manifest = write_manifest(reason, complete && !terminal_gap);
    durability_.reset();
    return manifest;
}

uint64_t RotatingCaptureWriter::max_segment_sync_ns() const noexcept {
    std::scoped_lock lock(mutex_);
    return durability_ ? durability_->max_sync_ns() : 0;
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::drain_background_sync() {
    return durability_ ? durability_->drain() : std::expected<void, core::DeviceError>{};
}

bool RotatingCaptureWriter::is_open() const noexcept {
    std::scoped_lock lock(mutex_);
    return is_open_;
}

uint64_t RotatingCaptureWriter::flushed_blocks() const {
    std::scoped_lock lock(mutex_);
    return global_total_blocks_ - current_segment_blocks_ + current_writer_.flushed_blocks();
}

std::vector<SegmentRecord> RotatingCaptureWriter::segments() const {
    std::scoped_lock lock(mutex_);
    return completed_segments_;
}

std::filesystem::path RotatingCaptureWriter::manifest_path() const {
    std::scoped_lock lock(mutex_);
    return manifest_path_;
}

uint64_t RotatingCaptureWriter::total_blocks() const noexcept {
    std::scoped_lock lock(mutex_);
    return global_total_blocks_;
}

uint64_t RotatingCaptureWriter::total_samples_per_channel() const noexcept {
    std::scoped_lock lock(mutex_);
    return global_total_samples_per_channel_;
}

size_t RotatingCaptureWriter::current_segment_index() const noexcept {
    std::scoped_lock lock(mutex_);
    return current_segment_index_;
}

std::string RotatingCaptureWriter::manifest_json(ClosureReason reason, bool final,
                                                 std::optional<size_t> confirmed) const {
    using namespace json11;

    const size_t listed = std::min(confirmed.value_or(completed_segments_.size()), completed_segments_.size());
    Json::array segments_arr;
    Json::array unconfirmed_arr;
    uint64_t listed_blocks = 0;
    uint64_t listed_samples = 0;
    for (size_t i = 0; i < completed_segments_.size(); ++i) {
        const auto& seg = completed_segments_[i];
        std::ostringstream crc_hex;
        crc_hex << MANIFEST_CRC32_PREFIX << std::hex << std::setfill('0') << std::setw(MANIFEST_CRC32_HEX_DIGITS) << seg.file_crc32;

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
        if (i < listed) {
            listed_blocks += seg.total_blocks;
            listed_samples += seg.total_samples_per_channel;
            segments_arr.push_back(obj);
        } else {
            unconfirmed_arr.push_back(obj);
        }
    }
    if (!confirmed) {
        // Every closed segment is listed, and the open one, if any, counts too.
        listed_blocks = global_total_blocks_;
        listed_samples = global_total_samples_per_channel_;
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
    root["total_segments"] = static_cast<int>(segments_arr.size());
    root["total_blocks"] = std::to_string(listed_blocks);
    root["total_samples_per_channel"] = std::to_string(listed_samples);
    root["segments"] = segments_arr;
    if (!unconfirmed_arr.empty()) {
        // Closed segments whose sync was not confirmed (or that follow one that
        // failed): kept out of "segments", which lists only durable data, but
        // named so that a recovery can still look at the files.
        root["trailing_omitted_segments"] = static_cast<int>(unconfirmed_arr.size());
        root["unconfirmed_segments"] = unconfirmed_arr;
    }

    return Json(root).dump();
}

std::expected<void, core::DeviceError> RotatingCaptureWriter::write_manifest(ClosureReason reason, bool final) {
    // Queued checkpoints go first, so the manifests on disk never go back in time.
    const auto drained = drain_background_sync();
    std::optional<size_t> confirmed;
    if (!drained) {
        // A segment or checkpoint failed to sync: the session is not durable,
        // so the published manifest must not describe a normal, final close,
        // and it lists only the segments whose sync was confirmed.
        reason = ClosureReason::IoError;
        final = false;
        confirmed = durability_->confirmed_segments();
    }
    const bool replace = manifest_published_ || creation_ == CaptureCreation::Replace ||
                         (durability_ && durability_->published());
    const auto publication = publish_manifest(manifest_path_, manifest_json(reason, final, confirmed), replace,
                                              policy_.sync_segments, manifest_directory_sync_function_);
    manifest_published_ |= publication.published;
    if (!publication.success) {
        return std::unexpected(core::DeviceError::IoError);
    }
    return drained;
}

} // namespace hantek::recording
