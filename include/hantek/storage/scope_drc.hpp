#pragma once

#include <cstdint>
#include <array>
#include <atomic>
#include <expected>
#include <filesystem>
#include <functional>
#include <istream>
#include <span>
#include <vector>

#include "hantek/core/samples.hpp"

namespace hantek::storage {

enum class ScopeDrcError {
    Truncated, UnsupportedMetadata, InvalidRecord, Cancelled, OpenFailed, FrameOutOfRange,
    UnsupportedProbe, SampleLimitExceeded, OutputFailed
};

struct ScopeDrcWaveform {
    static constexpr int CHANNEL_SLOTS = 8;

    std::uint64_t frame;
    unsigned channel; // 1..8
    unsigned probe_index;
    unsigned vertical_scale_index;
    unsigned timebase_index;
    std::uint32_t sample_offset;
    std::uint32_t sample_count;
    std::span<const std::int16_t> samples; // Valid only during the callback.
};

// Visits waveform chunks in file order, without assigning physical timestamps.
// A caller publishing an output file should stage it until this returns success.
[[nodiscard]] std::expected<std::uint64_t, ScopeDrcError> read_scope_drc(
    std::istream& input, const std::function<bool(const ScopeDrcWaveform&)>& visitor);

// Indexes the record boundaries of one immutable segment. Frame positions
// preserve file order and do not represent elapsed acquisition time.
class IndexedScopeDrc {
public:
    [[nodiscard]] static std::expected<IndexedScopeDrc, ScopeDrcError>
    open(const std::filesystem::path& path, const std::atomic<bool>* cancel = nullptr);
    [[nodiscard]] std::size_t frame_count() const noexcept { return frame_offsets_.size(); }
    [[nodiscard]] std::expected<void, ScopeDrcError> read_frame(
        std::size_t frame, const std::function<bool(const ScopeDrcWaveform&)>& visitor);
    // Builds a nominal display frame. The limit applies across all channels.
    [[nodiscard]] std::expected<core::SampleBatch, ScopeDrcError>
    read_display_frame(std::size_t frame, std::size_t max_samples);

private:
    friend class IndexedScopeDrcSession;
    static std::expected<IndexedScopeDrc, ScopeDrcError> open_segment(
        const std::filesystem::path& path, const std::atomic<bool>* cancel, bool keep_complete_frames);
    std::filesystem::path path_;
    std::array<int, ScopeDrcWaveform::CHANNEL_SLOTS> probe_indices_{};
    std::vector<std::streamoff> frame_offsets_;
    bool damaged_tail_{};
};

class IndexedScopeDrcSession {
public:
    [[nodiscard]] static std::expected<IndexedScopeDrcSession, ScopeDrcError>
    open(const std::filesystem::path& path, const std::atomic<bool>* cancel = nullptr);
    [[nodiscard]] std::size_t frame_count() const noexcept { return frame_count_; }
    [[nodiscard]] std::size_t damaged_segment_count() const noexcept { return damaged_segment_count_; }
    [[nodiscard]] bool has_terminal_gap() const noexcept { return terminal_gap_; }
    // Visits only complete indexed frames, opening one segment at a time.
    [[nodiscard]] std::expected<void, ScopeDrcError> visit_frames(
        const std::function<bool(const ScopeDrcWaveform&, bool gap_before, bool terminal_gap_after)>& visitor) const;
    [[nodiscard]] std::expected<core::SampleBatch, ScopeDrcError>
    read_display_frame(std::size_t frame, std::size_t max_samples);

private:
    struct Segment {
        std::size_t first_frame;
        bool gap_before;
        IndexedScopeDrc index;
    };
    std::vector<Segment> segments_;
    std::size_t frame_count_{};
    std::size_t damaged_segment_count_{};
    bool terminal_gap_{};
};

struct ScopeDrcCsvSummary {
    std::uint64_t frames{};
    std::size_t damaged_segments{};
    std::size_t gaps{};
};

[[nodiscard]] std::expected<ScopeDrcCsvSummary, ScopeDrcError> export_scope_drc_csv(
    const std::filesystem::path& input, const std::filesystem::path& output,
    bool recover_session, const std::atomic<bool>* cancel = nullptr,
    const std::function<void(std::size_t frames_written, std::size_t total_frames)>& progress = {});

} // namespace hantek::storage
