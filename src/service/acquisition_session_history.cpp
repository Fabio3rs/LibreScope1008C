#include "acquisition_session.hpp"

#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/service/acquisition_options.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>

// AcquisitionSession: the in-memory history the service keeps for clients
// (status, single blocks and decimated ranges).
namespace hantek::service {
namespace {
using api::State;
using rpc::reject;

api::HistoryPage history_page(const core::SampleBatch& batch, std::size_t ch, std::size_t start, std::size_t page_points) {
    api::HistoryPage page;
    page.sequence = batch.sequence_id;
    page.offset = static_cast<std::uint32_t>(start);
    page.total_points = batch.sample_count(ch);
    page.sample_rate_hz = batch.sample_rate_hz;
    page.time = batch.timestamp_seconds;
    page.channel_skew_ns = batch.channel_skew_ns[ch];
    page.time_quality = batch.time_quality;
    page.unit = batch.transforms[ch].unit;
    page.source = batch.source;
    page.configuration_segment = batch.configuration_segment_id;
    page.gap_before = batch.has_gap_before();
    page.session_id = batch.session_id;
    if (batch.trigger_sample_index) {
        page.trigger_sample_index = *batch.trigger_sample_index;
    }
    if (batch.gap_duration_ns) {
        page.gap_duration_ns = batch.gap_duration_ns;
    }
    if (batch.utc_anchor_ns) {
        page.utc_anchor_ns = batch.utc_anchor_ns;
    }
    page.host_time_ns = batch.host_timestamp_ns;
    page.host_arrival_ns = batch.host_arrival_ns;
    const auto& volts = batch.channels[ch];
    page.voltage_points = volts.size();
    if (page_points && start < volts.size()) {
        const auto n = std::min(page_points, volts.size() - start);
        page.analysis.assign(volts.begin() + static_cast<std::ptrdiff_t>(start),
                             volts.begin() + static_cast<std::ptrdiff_t>(start + n));
    }
    const auto& raw = batch.raw_channels[ch];
    page.raw_points = raw.size();
    if (page_points && start < raw.size()) {
        const auto n = std::min(page_points, raw.size() - start);
        page.raw16.assign(raw.begin() + static_cast<std::ptrdiff_t>(start), raw.begin() + static_cast<std::ptrdiff_t>(start + n));
    }
    page.trailing_adc_words.assign(batch.trailing_adc_words.begin(), batch.trailing_adc_words.end());
    page.physical_scan_width = static_cast<std::uint8_t>(batch.physical_scan_width);
    return page;
}

} // namespace

api::HistoryStatus AcquisitionSession::history_status() {
    std::scoped_lock lock(mutex_);
    return status_locked().history;
}

rpc::Result<api::HistoryPage> AcquisitionSession::history_block(const api::HistoryBlockRequest& r) {
    if (r.channel < 1 || r.channel > api::ANALOG_CHANNEL_SLOTS) {
        return reject("history query requires channel 1..8");
    }
    const auto ch = static_cast<std::size_t>(r.channel - 1);
    const auto range = preview_.history.share_range(r.generation, r.sequence, 1);
    if (!range || !range->front()) {
        return reject("history block no longer available");
    }
    const auto& batch = *range->front();
    if (r.offset >= batch.sample_count(ch)) {
        return reject("history channel or offset outside block");
    }
    return history_page(batch, ch, r.offset, api::history_page_points);
}

rpc::Result<api::HistoryRange> AcquisitionSession::history_range(const api::HistoryRangeRequest& r) {
    if (r.channel < 1 || r.channel > api::ANALOG_CHANNEL_SLOTS) {
        return reject("history query requires channel 1..8");
    }
    if (r.blocks < 1 || r.blocks > AcquisitionHistory::max_query_blocks) {
        return reject("history_range requires a block count from 1 to " +
                      std::to_string(AcquisitionHistory::max_query_blocks));
    }
    const auto requested = r.page_points.value_or(api::history_page_points);
    if (requested > api::history_page_points) {
        return reject("history_range page_points must be from 0 to " +
                      std::to_string(api::history_page_points));
    }
    bool triggered;
    {
        std::scoped_lock lock(mutex_);
        triggered = history_triggered_;
    }
    const auto ch = static_cast<std::size_t>(r.channel - 1);
    const auto range = preview_.history.share_range(r.generation, r.sequence, r.blocks);
    if (!range) {
        return reject("invalid history generation or sequence range");
    }
    constexpr int METADATA_RESERVE_BYTES_PER_SPAN = 1024;
    constexpr int VOLTAGE_AND_RAW_BYTES_PER_POINT = 4 + 2; // float32 and raw16 on the wire
    const auto page_points = static_cast<std::uint32_t>(std::min<std::size_t>(
        requested, (rpc::max_payload_size / range->size() - METADATA_RESERVE_BYTES_PER_SPAN) /
                       VOLTAGE_AND_RAW_BYTES_PER_POINT));
    api::HistoryRange result;
    result.generation = r.generation;
    result.page_points = page_points;
    result.spans.reserve(range->size());
    const core::SampleBatch* previous = nullptr;
    for (std::size_t index = 0; index < range->size(); ++index) {
        const auto& block = (*range)[index];
        api::HistorySpan span;
        span.sequence = r.sequence + index;
        if (!block || !block->sample_count(ch)) {
            span.availability = block ? api::SpanAvailability::ChannelAbsent : api::SpanAvailability::NotRetained;
            result.spans.push_back(std::move(span));
            previous = nullptr;
            continue;
        }
        using B = api::SpanBoundary;
        auto boundary = B::ContinuityUnverified;
        if (block->has_gap_before()) {
            boundary = B::AcquisitionGap;
        } else if (!previous) {
            boundary = index == 0 ? B::RangeStart : B::UnavailableBefore;
        } else if (block->session_id != previous->session_id) {
            boundary = B::SessionChange;
        } else if (!same_channel_configuration(*previous, *block, ch) ||
                   block->source != previous->source) {
            boundary = B::ConfigurationChange;
        } else if (triggered) {
            boundary = B::TriggeredWindow;
        } else if (previous->channels[ch].size() ==
                       previous->sample_count(ch) &&
                   block->channels[ch].size() == block->sample_count(ch) &&
                   contiguous_sample_batches(*previous, *block, ch)) {
            boundary = B::Contiguous;
        }
        span.boundary_before = boundary;
        span.page = history_page(*block, ch, 0, page_points);
        result.spans.push_back(std::move(span));
        previous = &*block;
    }
    return result;
}

} // namespace hantek::service
