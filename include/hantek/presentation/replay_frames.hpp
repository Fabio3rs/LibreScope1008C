#pragma once
// Reading of replay frames, off the GUI thread.
//
// A frame is the next block of an open recording (sequential reader) or the
// block at a cursor (indexed session), converted to physical units with its
// statistics, plus the gap and error descriptions the viewer shows. Reading
// touches only the reader it is given; applying the frame to the display is
// the presentation layer's job.
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"

#include <QString>

#include <array>
#include <expected>
#include <memory>
#include <optional>
#include <stop_token>

namespace hantek::presentation {

using ReplayChannelStatistics = std::array<core::ChannelStatistics, core::SampleBatch::CHANNEL_SLOTS>;

// The intact block before a gap, kept so the viewer can step back to it.
struct ReplayNeighbor {
    core::SampleBatch batch;
    ReplayChannelStatistics stats{};
    QString position;
    bool showing_before{};
};

struct ReplayFrame {
    std::expected<core::SampleBatch, recording::ReadError> batch{std::unexpected(recording::ReadError::EndOfFile)};
    ReplayChannelStatistics stats{};
    std::optional<ReplayNeighbor> previous;
    QString gap;
    QString error;
    bool terminal_gap{false};
    std::optional<std::size_t> cache_bytes;
};

// Marks the batch as replay, converts raw ADC words and computes statistics.
void prepare_replay_batch(core::SampleBatch& batch, ReplayChannelStatistics& stats);

// Reads the frame at `block` of an indexed session, or the next frame of a
// sequential reader when `index` is null. Blocking; cancelled by `stop`.
[[nodiscard]] ReplayFrame read_replay_frame(const std::shared_ptr<recording::CaptureReader>& reader,
                                            const std::shared_ptr<recording::IndexedCaptureReader>& index,
                                            std::size_t block, std::stop_token stop);

} // namespace hantek::presentation
