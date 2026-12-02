#include "preview_encoder.hpp"

#include "hantek/dsp/decimation.hpp"
#include "hantek/service/ipc_limits.hpp"

#include <algorithm>
#include <chrono>

namespace hantek::service {

void PreviewEncoder::append(rpc::Bytes& out, rpc::MessageKind kind, std::uint32_t id, std::uint32_t request_id,
                            const AcquisitionSession::PreviewSource& source, const api::PreviewRequest& request,
                            const Preview& preview, std::optional<api::ServiceStatus> status) {
    const auto& snapshot = source.snapshot;
    api::PreviewFrameView frame;
    frame.status = std::move(status);
    frame.revision = snapshot.revision;
    // if_revision 0 means the client knows no revision yet.
    frame.has_data = snapshot.batch && !snapshot.gaps.pending &&
                     (request.if_revision == 0 || snapshot.revision != request.if_revision);
    // Retained history blocks referenced by the analysis chunks stay alive here.
    std::optional<AcquisitionHistory::SharedBlocks> history;
    if (frame.has_data) {
        const auto& batch = *snapshot.batch;
        frame.sequence = batch.sequence_id;
        frame.time = batch.timestamp_seconds;
        frame.sample_rate_hz = batch.sample_rate_hz;
        frame.source = batch.source;
        if (batch.host_arrival_ns) {
            frame.host_arrival_ns = *batch.host_arrival_ns;
            const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            if (now >= 0 &&
                static_cast<std::uint64_t>(now) >= *batch.host_arrival_ns) {
                frame.host_arrival_age_ns =
                    static_cast<std::uint64_t>(now) - *batch.host_arrival_ns;
            }
        }
        std::size_t max_source = 0, max_display = 0;
        for (std::size_t ch = 0; ch < batch.channels.size(); ++ch) {
            const auto& channel = batch.channels[ch];
            auto& preview_channel = frame.channels[ch];
            if (request.traces) {
                // Short channels are sent as they are: a view into the snapshot.
                if (request.positions || channel.size() > Preview::display_points) {
                    dsp::decimate_min_max_envelope(channel, Preview::display_points, display_[ch],
                                                   request.positions ? &offsets_[ch] : nullptr);
                    preview_channel.display = {display_[ch]};
                } else {
                    preview_channel.display = {channel};
                }
                if (request.positions) {
                    positions_[ch].assign(offsets_[ch].begin(), offsets_[ch].end());
                    preview_channel.positions = {positions_[ch]};
                    preview_channel.source_points = static_cast<std::uint32_t>(channel.size());
                }
                max_source = std::max(max_source, channel.size());
                max_display = std::max(max_display, preview_channel.display.values.size());
            }
            if (request.measurements) {
                const auto stats = batch.calculate_statistics(ch);
                if (stats.valid) {
                    preview_channel.measurement = api::ChannelMeasurement{
                        static_cast<std::uint32_t>(channel.size()),
                        batch.transforms[ch].unit,
                        stats.min_volts,
                        stats.max_volts,
                        stats.mean_volts,
                        stats.rms_volts,
                        stats.vpp_volts,
                        stats.estimated_freq_hz};
                }
            }
        }
        if (max_source > 1 && max_display > 1 && max_display < max_source &&
            batch.sample_rate_hz > 0.0) {
            frame.display_sample_rate_hz = dsp::decimated_sample_rate(
                max_source, batch.sample_rate_hz, max_display);
        }

        if (request.analysis) {
            api::AnalysisWindow window;
            window.generation = preview.history.generation();
            window.first_sequence = batch.sequence_id;
            window.session_id = batch.session_id;
            window.configuration_segment = batch.configuration_segment_id;
            window.gap_before = batch.has_gap_before();
            window.gap_duration_ns = batch.gap_duration_ns;
            window.time_quality = batch.time_quality;
            window.host_time_ns = batch.host_timestamp_ns;
            window.time = batch.timestamp_seconds;
            const std::size_t target_points = request.analysis_points ? request.analysis_points : Preview::measurement_points;
            std::size_t begin = 0;
            if (!source.triggered_history && request.analysis_blocks > 1) {
                // Join retained blocks before the preview while they are contiguous.
                const auto back = std::min<std::uint64_t>(batch.sequence_id, request.analysis_blocks - 1);
                history = preview.history.share_range(window.generation, batch.sequence_id - back, back + 1);
                if (history && history->back()) {
                    begin = history->size() - 1;
                    std::size_t points = 0;
                    for (const auto &channel : history->back()->channels) {
                        points = std::max(points, channel.size());
                    }
                    while (begin > 0 && points < target_points && (*history)[begin - 1]) {
                        const auto& before = *(*history)[begin - 1];
                        const auto& after = *(*history)[begin];
                        std::size_t previous_points = 0;
                        bool continuous = true;
                        for (std::size_t ch = 0; ch < before.channels.size(); ++ch) {
                            const auto n = before.channels[ch].size();
                            const auto after_points = after.channels[ch].size();
                            previous_points = std::max(previous_points, n);
                            if ((n != 0) != (after_points != 0) || n != before.sample_count(ch) ||
                                after_points != after.sample_count(ch) ||
                                (n && !contiguous_sample_batches(before, after, ch))) {
                                continuous = false;
                                break;
                            }
                        }
                        if (!continuous || !previous_points ||
                            points + previous_points >
                                Preview::measurement_points) {
                            break;
                        }
                        points += previous_points;
                        --begin;
                    }
                    if (history->size() - begin > 1) {
                        const auto& first = *(*history)[begin];
                        window.blocks = static_cast<std::uint32_t>(history->size() - begin);
                        window.first_sequence = first.sequence_id;
                        window.gap_before = first.has_gap_before();
                        window.gap_duration_ns = first.gap_duration_ns;
                        window.time_quality = first.time_quality;
                        window.host_time_ns = first.host_timestamp_ns;
                        window.time = first.timestamp_seconds;
                    } else {
                        history.reset();
                    }
                } else {
                    history.reset();
                }
            }
            for (std::size_t ch = 0; ch < batch.channels.size(); ++ch) {
                auto& chunks = frame.channels[ch].analysis.chunks;
                if (history) {
                    for (std::size_t i = begin; i < history->size(); ++i) {
                        chunks.emplace_back((*history)[i]->channels[ch]);
                    }
                } else {
                    chunks.emplace_back(batch.channels[ch]);
                }
                const auto& t = batch.transforms[ch];
                frame.channels[ch].transform = {t.unit, t.probe_attenuation, t.cal_gain, t.cal_zero, t.v_per_lsb,
                                                t.cal_offset, t.inverted, batch.channel_skew_ns[ch]};
            }
            frame.analysis = std::move(window);
        }
    }
    rpc::append_message(out, kind, id, request_id, frame);
}

} // namespace hantek::service
