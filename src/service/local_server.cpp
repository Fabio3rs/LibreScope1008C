#include "hantek/service/acquisition.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "local_transport.hpp"
#include "vendor/json11/json11.hpp"
#include <cmath>
#include <charconv>
#include <bit>
#include <filesystem>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <thread>

namespace hantek::service {
namespace {

using json11::Json;

Json::object error(std::string detail) {
    return {{"ok", false}, {"error", detail}};
}

// Explicit IEEE float32 little-endian bytes, encoded without a Qt dependency.
std::string encode_analysis_samples(std::span<const float> samples) {
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const auto bytes = std::as_bytes(samples);
    const auto byte_at = [&](size_t index) -> uint32_t {
        if constexpr (std::endian::native == std::endian::little) {
            return std::to_integer<uint32_t>(bytes[index]);
        } else {
            const auto word = std::bit_cast<uint32_t>(samples[index / 4]);
            return (word >> (8 * (index % 4))) & 0xffu;
        }
    };
    const auto groups = bytes.size() / 3;
    const auto tail = bytes.size() % 3;
    std::string result((groups + (tail != 0)) * 4, '=');
    for (size_t group = 0; group < groups; ++group) {
        const auto input = group * 3;
        const auto output = group * 4;
        const auto word = (byte_at(input) << 16) | (byte_at(input + 1) << 8) | byte_at(input + 2);
        result[output] = alphabet[word >> 18];
        result[output + 1] = alphabet[(word >> 12) & 63];
        result[output + 2] = alphabet[(word >> 6) & 63];
        result[output + 3] = alphabet[word & 63];
    }
    if (tail) {
        const auto input = groups * 3;
        const auto output = groups * 4;
        const auto word = (byte_at(input) << 8) | (tail == 2 ? byte_at(input + 1) : 0);
        result[output] = alphabet[word >> 10];
        result[output + 1] = alphabet[(word >> 4) & 63];
        if (tail == 2) result[output + 2] = alphabet[(word << 2) & 63];
    }
    return result;
}

constexpr size_t history_page_points = 4000;

Json::object history_page(const core::SampleBatch& batch, size_t ch, size_t start,
                          size_t page_points = history_page_points) {
    const auto count = batch.sample_count(ch);
    Json::object reply{{"sequence", std::to_string(batch.sequence_id)}, {"offset", static_cast<double>(start)}, {"total_points", std::to_string(count)},
        {"sample_rate_hz", batch.sample_rate_hz}, {"time", batch.timestamp_seconds},
        {"channel_skew_ns", batch.channel_skew_ns[ch]},
        {"time_quality", static_cast<int>(batch.time_quality)}, {"unit", static_cast<int>(batch.transforms[ch].unit)},
        {"source", static_cast<int>(batch.source)},
        {"configuration_segment", static_cast<double>(batch.configuration_segment_id)},
        {"configuration_segment_id", std::to_string(batch.configuration_segment_id)},
        {"gap_before", batch.has_gap_before()}};
    if (!batch.session_id.empty()) reply["session_id"] = batch.session_id;
    if (batch.trigger_sample_index) reply["trigger_sample_index"] = std::to_string(*batch.trigger_sample_index);
    if (batch.gap_duration_ns) reply["gap_duration_ns"] = std::to_string(batch.gap_duration_ns);
    if (batch.utc_anchor_ns) reply["utc_anchor_ns"] = std::to_string(batch.utc_anchor_ns);
    if (batch.host_timestamp_ns) reply["host_time_ns"] = std::to_string(*batch.host_timestamp_ns);
    if (batch.host_arrival_ns) reply["host_arrival_ns"] = std::to_string(*batch.host_arrival_ns);
    const auto& volts = batch.channels[ch];
    reply["voltage_points"] = std::to_string(volts.size());
    if (page_points && start < volts.size())
        reply["analysis_f32le"] = encode_analysis_samples(std::span(volts).subspan(start, std::min(page_points, volts.size() - start)));
    const auto& raw = batch.raw_channels[ch];
    reply["raw_points"] = std::to_string(raw.size());
    if (page_points && start < raw.size()) {
        Json::array values;
        for (auto value : std::span(raw).subspan(start, std::min(page_points, raw.size() - start)))
            values.emplace_back(static_cast<int>(value));
        reply["raw16"] = std::move(values);
    }
    Json::array tail;
    for (auto value : batch.trailing_adc_words) tail.emplace_back(static_cast<int>(value));
    reply["trailing_adc_words"] = std::move(tail);
    reply["physical_scan_width"] = static_cast<int>(batch.physical_scan_width);
    return reply;
}

struct Session {
    std::filesystem::path directory;
    std::string device{"sim"}, storage{"volts"}, mode{"triggered"}, trigger, trigger_edge;
    int rate{3}, pre_trigger_percent{50}, trigger_channel{};
    std::optional<float> sim_ch1_hz;
    double trigger_level_volts{};
    uint8_t channel_mask{15};
    Json::object channel_ranges;
    Json::object channel_probes;
    Json::object channel_inverts;
    double channel_rate_hz{core::aggregate_sample_rate_hz(core::selectable_sample_rates[rate])};
    std::string state{"idle"}, file, manifest, last_error;
    bool recording_sync_on_close = false;
    bool single_mode{false};
    bool cancel_pending{false};
    bool record_enabled{true};
    Preview preview;
    size_t history_budget{AcquisitionHistory::default_budget};
    bool history_triggered = false;
    std::atomic_bool done{false};
    // Written by the worker, read only after it has joined.
    std::string worker_error;
    std::jthread worker;

    // Estado e persistência do gerador de sinais (G30)
    bool generator_running{false};
    bool generator_output_uncertain{false};
    bool generator_configured{false};
    uint32_t generator_period_us{0};
    uint32_t generator_points{0};
    std::vector<uint8_t> generator_pattern{};
    std::string generator_state_origin{"unknown"}; // "device_reported", "inferred_confirmed", "unknown"
    std::string generator_last_error;
    std::unique_ptr<core::IDevice> idle_device_;

    core::IDevice* get_or_create_device(std::string& err) {
        if (worker.joinable()) {
            err = "stop acquisition before accessing the generator";
            return nullptr;
        }
        if (!idle_device_) {
            if (device == "usb") {
                idle_device_ = std::make_unique<backends::UsbDevice>();
            } else {
                idle_device_ = std::make_unique<backends::SimulatedDevice>();
            }
            auto open_res = idle_device_->open();
            if (!open_res) {
                err = "failed to open device: " + std::string(to_string(open_res.error()));
                idle_device_.reset();
                return nullptr;
            }
        }
        return idle_device_.get();
    }

    bool generator_may_be_active() const {
        return generator_running || generator_output_uncertain;
    }

    void release_generator_device() {
        if (idle_device_) {
            idle_device_->close();
            idle_device_.reset();
        }
        generator_configured = false;
        generator_points = 0;
        generator_period_us = 0;
        generator_pattern.clear();
        generator_state_origin = "unknown";
        generator_last_error.clear();
    }

    explicit Session(const std::filesystem::path& dir) : directory(dir) {}

    void refresh() {
        if (done.exchange(false)) {
            worker.join();
            last_error = worker_error;
            if (!last_error.empty()) {
                state = "error";
                generator_state_origin = "unknown";
            } else {
                state = cancel_pending ? "idle" : "finished";
            }
            if (cancel_pending) single_mode = false;
            cancel_pending = false;
        } else if (state == "stopping") {
            return;
        } else if (state == "starting") {
            if (single_mode) {
                state = "armed";
            } else if (preview.recording) {
                state = "recording";
            } else if (worker.joinable()) {
                state = (preview.get_state() == Preview::State::Armed) ? "armed" : "acquiring";
            }
        } else if (worker.joinable()) {
            if (single_mode && preview.get_state() == Preview::State::Completed) {
                state = "stopping";
            } else if (single_mode && preview.get_state() == Preview::State::Armed) {
                state = "armed";
            } else if (preview.recording) {
                state = "recording";
            } else {
                state = (preview.get_state() == Preview::State::Armed) ? "armed" : "acquiring";
            }
        }
    }

    Json::object status(const Preview::GapStatus* gap_snapshot = nullptr) const {
        std::string reported_state = state;
        if (reported_state == "ready") reported_state = "idle";
        const auto history = preview.history.status();

        Json::object result{
            {"ok", true},
            {"state", reported_state},
            {"acquisition_state", (state == "idle" ? "ready" : (state == "finished" ? "completed" : state))},
            {"device", device},
            {"storage", storage},
            {"mode", mode},
            {"rate", rate},
            {"channels", std::popcount(channel_mask)},
            {"configured_channel_rate_hz", channel_rate_hz},
            {"channel_mask", static_cast<int>(channel_mask)},
            {"file", (record_enabled ? file : "")},
            {"manifest", (record_enabled ? manifest : "")},
            {"sync_on_close", recording_sync_on_close},
            {"recording", preview.recording.load()},
            {"single", single_mode},
            {"capture_generation", std::to_string(history.generation)},
            {"blocks", std::to_string(preview.blocks.load())},
            {"history_bytes", std::to_string(history.bytes)},
            {"history_retained_bytes", std::to_string(history.retained_bytes)},
            {"history_spare_bytes", std::to_string(history.spare_bytes)},
            {"history_detached_bytes", std::to_string(history.detached_bytes)},
            {"history_peak_bytes", std::to_string(history.peak_bytes)},
            {"history_budget_bytes", std::to_string(history_budget)},
            {"history_blocks", std::to_string(history.blocks)},
            {"history_spare_pool_blocks", std::to_string(history.spare_pool_blocks)},
            {"history_duration_sec", history.retained_duration_sec},
            {"error", last_error}
        };
        if (!trigger.empty()) {
            result["trigger"] = trigger;
            result["trigger_edge"] = trigger_edge;
            result["trigger_level_volts"] = trigger_level_volts;
            if (trigger_channel) result["trigger_channel"] = trigger_channel;
            result["pre_trigger_percent"] = pre_trigger_percent;
        }
        result["channel_ranges"] = channel_ranges;
        if (!channel_probes.empty()) result["channel_probes"] = channel_probes;
        if (!channel_inverts.empty()) result["channel_inverts"] = channel_inverts;
        const auto gaps = gap_snapshot ? *gap_snapshot : preview.gap_status();
        if (gaps.pending) {
            result["gap_pending_sequence"] = std::to_string(*gaps.pending);
            if (state == "recording" || state == "acquiring" || state == "armed")
                result["recovering_usb"] = true;
        }
        if (const auto& gap = gaps.last) {
            result["gap_expected_sequence"] = std::to_string(gap->first);
            result["gap_resumed_sequence"] = std::to_string(gap->second);
            if (gaps.last_host_recovery_ns)
                result["gap_host_recovery_ns"] = std::to_string(*gaps.last_host_recovery_ns);
        }
        const auto& usb_cause = gaps.pending ? gaps.pending_usb_cause : gaps.last_usb_cause;
        if (usb_cause) {
            result["gap_usb_error"] = std::string(core::to_string(usb_cause->error));
            if (usb_cause->opcode) {
                result["gap_usb_opcode"] = static_cast<int>(*usb_cause->opcode);
                result["gap_usb_direction"] = usb_cause->inbound ? "IN" : "OUT";
            }
        }
        result["generator_running"] = generator_running;
        result["generator_output_uncertain"] = generator_output_uncertain;
        result["generator_configured"] = generator_configured;
        result["generator_points"] = static_cast<int>(generator_points);
        result["generator_period_us"] = static_cast<double>(generator_period_us);
        result["generator_state_origin"] = generator_state_origin;
        if (!generator_last_error.empty()) {
            result["generator_error"] = generator_last_error;
        }
        return result;
    }

    Json::object handle(const Json& request) {
        refresh();
        if (request["v"].number_value() != 1) return error("unsupported version");
        const auto op = request["op"].string_value();
        if (op == "configure_history") {
            const auto& field = request["history_bytes"];
            const auto budget = field.number_value();
            if (!field.is_number() || !(budget >= 0 && budget <= 512 * 1024 * 1024) ||
                std::floor(budget) != budget) return error("history_bytes requires integer bytes from 0 to 512 MiB");
            if (history_budget != static_cast<size_t>(budget) || preview.history.status().budget != budget) {
                preview.history.reset(static_cast<size_t>(budget));
                history_budget = static_cast<size_t>(budget);
            }
            return status();
        }
        if (op == "history") {
            const auto h = preview.history.status();
            return Json::object{{"ok", true}, {"budget_bytes", std::to_string(h.budget)},
                {"configured_budget_bytes", std::to_string(history_budget)}, {"bytes", std::to_string(h.bytes)},
                {"retained_bytes", std::to_string(h.retained_bytes)},
                {"peak_bytes", std::to_string(h.peak_bytes)}, {"blocks", std::to_string(h.blocks)},
                {"spare_pool_blocks", std::to_string(h.spare_pool_blocks)},
                {"spare_bytes", std::to_string(h.spare_bytes)},
                {"detached_bytes", std::to_string(h.detached_bytes)},
                {"evicted", std::to_string(h.evicted)}, {"missed", std::to_string(h.missed)},
                {"generation", std::to_string(h.generation)},
                {"duration_seconds", h.retained_duration_sec},
                {"first_sequence", h.first ? Json(std::to_string(*h.first)) : Json()},
                {"last_sequence", h.last ? Json(std::to_string(*h.last)) : Json()}};
        }
        if (op == "history_block" || op == "history_range") {
            const auto& sequence = request["sequence"].string_value();
            const auto& generation = request["generation"].string_value();
            auto parse_index = [](std::string_view value, uint64_t& result) {
                const auto end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, result);
                return parsed.ec == std::errc{} && parsed.ptr == end;
            };
            uint64_t id = 0, capture = 0;
            const double channel = request["channel"].number_value();
            if (!parse_index(sequence, id) || !parse_index(generation, capture) ||
                !(channel >= 1 && channel <= 8) || std::floor(channel) != channel)
                return error("history query requires decimal generation and sequence and channel 1..8");
            const auto ch = static_cast<size_t>(channel - 1);
            if (op == "history_block") {
                const auto& offset = request["offset"];
                const auto start = offset.number_value();
                if ((!offset.is_null() && !offset.is_number()) ||
                    !(start >= 0 && start <= std::numeric_limits<uint32_t>::max()) || std::floor(start) != start)
                    return error("history_block offset must be a nonnegative integer");
                const auto range = preview.history.share_range(capture, id, 1);
                if (!range || !range->front()) return error("history block no longer available");
                const auto& batch = *range->front();
                if (start >= batch.sample_count(ch)) return error("history channel or offset outside block");
                auto reply = history_page(batch, ch, static_cast<size_t>(start));
                reply["ok"] = true;
                reply["generation"] = generation;
                return reply;
            }

            const double count = request["blocks"].number_value();
            if (!(count >= 1 && count <= AcquisitionHistory::max_query_blocks) || std::floor(count) != count)
                return error("history_range requires an integer block count from 1 to " + std::to_string(AcquisitionHistory::max_query_blocks));
            const auto& page_request = request["page_points"];
            const double requested_page_points = page_request.is_null() ? history_page_points : page_request.number_value();
            if ((!page_request.is_null() && !page_request.is_number()) ||
                !(requested_page_points >= 0 && requested_page_points <= history_page_points) ||
                std::floor(requested_page_points) != requested_page_points)
                return error("history_range page_points must be an integer from 0 to " + std::to_string(history_page_points));
            const auto range = preview.history.share_range(capture, id, static_cast<size_t>(count));
            if (!range) return error("invalid history generation or sequence range");
            // Per point, allow six bytes for raw16 plus comma and six
            // for base64 float32. Leave room for each span's metadata.
            const auto page_points = std::min(static_cast<size_t>(requested_page_points),
                (max_reply_bytes / range->size() - 1024) / 12);
            Json::array spans;
            const core::SampleBatch* previous = nullptr;
            for (size_t index = 0; index < range->size(); ++index) {
                const auto& block = (*range)[index];
                if (!block || !block->sample_count(ch)) {
                    spans.emplace_back(Json::object{{"sequence", std::to_string(id + index)},
                        {"unavailable", block ? "channel_absent" : "not_retained"}});
                    previous = nullptr;
                    continue;
                }
                auto span = history_page(*block, ch, 0, page_points);
                const char* boundary = "continuity_unverified";
                if (block->has_gap_before()) boundary = "acquisition_gap";
                else if (!previous) boundary = index == 0 ? "range_start" : "unavailable_before";
                else if (block->session_id != previous->session_id) boundary = "session_change";
                else if (!same_channel_configuration(*previous, *block, ch) ||
                         block->source != previous->source) boundary = "configuration_change";
                else if (history_triggered) boundary = "triggered_window";
                else if (previous->channels[ch].size() == previous->sample_count(ch) &&
                         block->channels[ch].size() == block->sample_count(ch) &&
                         contiguous_sample_batches(*previous, *block, ch))
                    boundary = "contiguous";
                span["boundary_before"] = boundary;
                spans.emplace_back(std::move(span));
                previous = &*block;
            }
            return Json::object{{"ok", true}, {"generation", generation},
                                {"page_points", static_cast<int>(page_points)}, {"spans", std::move(spans)}};
        }
        if (op == "recording") {
            auto reply = status();
            const auto diagnostics = preview.recording_diagnostics();
            reply["peak_queue_blocks"] = static_cast<int>(diagnostics.peak_queue_blocks);
            reply["rejected_blocks"] = std::to_string(diagnostics.rejected_blocks);
            reply["abandoned_blocks"] = std::to_string(diagnostics.abandoned_blocks);
            reply["dropped_blocks"] = std::to_string(diagnostics.rejected_blocks + diagnostics.abandoned_blocks);
            reply["sequence_gaps"] = std::to_string(diagnostics.sequence_gaps);
            reply["flagged_overruns"] = std::to_string(diagnostics.flagged_overruns);
            reply["unpublished_usb_bytes"] = std::to_string(diagnostics.unpublished_usb_bytes);
            reply["preview_dropped_frames"] = std::to_string(diagnostics.preview_dropped_frames);
            reply["in_flight_bytes"] = std::to_string(diagnostics.in_flight_bytes);
            reply["peak_in_flight_bytes"] = std::to_string(diagnostics.peak_in_flight_bytes);
            reply["retained_queue_bytes"] = std::to_string(worker.joinable() ? diagnostics.retained_queue_bytes : 0);
            if (!worker.joinable())
                reply["last_retained_queue_bytes"] = std::to_string(diagnostics.retained_queue_bytes);
            reply["queue_capacity"] = static_cast<int>(diagnostics.queue_capacity);
            reply["max_write_ns"] = std::to_string(diagnostics.max_write_ns);
            reply["max_flush_ns"] = std::to_string(diagnostics.max_flush_ns);
            reply["flush_ms"] = static_cast<int>(diagnostics.flush_ms);
            reply["max_queue_wait_ns"] = std::to_string(diagnostics.max_queue_wait_ns);
            reply["max_rotation_ns"] = std::to_string(diagnostics.max_rotation_ns);
            reply["occupied_queue_blocks"] = static_cast<int>(diagnostics.occupied_queue_blocks);
            if (!diagnostics.overflow_policy.empty()) {
                reply["overflow_policy"] = diagnostics.overflow_policy;
            }
            if (state == "error" || state == "finished") {
                reply["writer_accepted_blocks"] = std::to_string(diagnostics.writer_accepted_blocks);
                reply["unconfirmed_blocks"] = std::to_string(diagnostics.writer_accepted_blocks - preview.blocks.load());
                reply["cancelled_window_bytes"] = std::to_string(diagnostics.cancelled_window_bytes);
            }
            return reply;
        }
        if (op == "status" || op == "error") return status();
        if (op == "latest" || op == "measurements") {
            const bool latest = op == "latest";
            const bool measure = !latest || request["include_measurements"].bool_value();
            const bool analysis = latest && request["include_analysis_samples"].bool_value();
            const auto& desired = request["analysis_blocks"];
            const auto requested_blocks = desired.is_null() ? 1.0 : desired.number_value();
            if (!desired.is_null() && (!analysis || !desired.is_number() ||
                !(requested_blocks >= 1 && requested_blocks <= max_analysis_blocks) ||
                std::floor(requested_blocks) != requested_blocks))
                return error("analysis_blocks requires analysis samples and an integer from 1 to " + std::to_string(max_analysis_blocks));
            const auto& desired_points = request["analysis_points"];
            const auto target_points = desired_points.is_null() ? static_cast<double>(Preview::measurement_points)
                                                                 : desired_points.number_value();
            if (!desired_points.is_null() && (!analysis || !desired_points.is_number() ||
                !(target_points >= 1 && target_points <= Preview::measurement_points) ||
                std::floor(target_points) != target_points))
                return error("analysis_points requires analysis samples and an integer from 1 to " + std::to_string(Preview::measurement_points));
            const bool positions = latest && request["include_preview_positions"].bool_value();
            Preview::GapStatus gaps;
            const auto [revision, snapshot] = preview.share(
                latest ? request["if_preview_revision"].string_value() : std::string_view{}, &gaps);
            auto reply = status(&gaps);
            reply["preview_revision"] = revision;
            if (!snapshot || gaps.pending) return reply;
            const auto& batch = *snapshot;
            reply["sequence"] = std::to_string(batch.sequence_id);
            reply["time"] = batch.timestamp_seconds;
            reply["sample_rate_hz"] = batch.sample_rate_hz;
            reply["signal_source"] = static_cast<int>(batch.source);
            if (batch.host_arrival_ns) {
                reply["host_arrival_ns"] = std::to_string(*batch.host_arrival_ns);
                const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                if (now >= 0 && static_cast<uint64_t>(now) >= *batch.host_arrival_ns)
                    reply["host_arrival_age_ns"] = std::to_string(static_cast<uint64_t>(now) - *batch.host_arrival_ns);
            }
            Json::array traces, measurements, trace_positions, source_points;
            for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
                if (latest) {
                    Json::array samples;
                    const auto& channel = batch.channels[ch];
                    if (positions) {
                        std::vector<float> decimated;
                        std::vector<size_t> offsets;
                        dsp::decimate_min_max_envelope(channel, Preview::display_points, decimated, &offsets);
                        samples.reserve(decimated.size());
                        for (float v : decimated) samples.emplace_back(v);
                        Json::array indexes;
                        indexes.reserve(offsets.size());
                        for (const auto offset : offsets) indexes.emplace_back(static_cast<double>(offset));
                        trace_positions.emplace_back(std::move(indexes));
                        source_points.emplace_back(static_cast<double>(channel.size()));
                    } else if (channel.size() <= Preview::display_points) {
                        samples.reserve(channel.size());
                        for (float v : channel) samples.emplace_back(v);
                    } else {
                        std::vector<float> decimated;
                        dsp::decimate_min_max_envelope(channel, Preview::display_points, decimated);
                        samples.reserve(decimated.size());
                        for (float v : decimated) samples.emplace_back(v);
                    }
                    traces.emplace_back(std::move(samples));
                }
                if (!measure) continue;
                const auto st = batch.calculate_statistics(ch);
                if (st.valid) {
                    measurements.push_back(Json::object{{"points", static_cast<int>(batch.channels[ch].size())},
                        {"unit", static_cast<int>(batch.transforms[ch].unit)},
                        {"min", st.min_volts}, {"max", st.max_volts},
                        {"mean", st.mean_volts}, {"rms", st.rms_volts}, {"vpp", st.vpp_volts},
                        {"frequency", st.estimated_freq_hz}});
                } else measurements.push_back(nullptr);
            }
            if (latest) {
                size_t max_orig = 0;
                size_t max_disp = 0;
                for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
                    max_orig = std::max(max_orig, batch.channels[ch].size());
                    if (ch < traces.size()) max_disp = std::max(max_disp, traces[ch].array_items().size());
                }
                if (max_orig > 1 && max_disp > 1 && max_disp < max_orig && batch.sample_rate_hz > 0.0) {
                    reply["display_sample_rate_hz"] = dsp::decimated_sample_rate(max_orig, batch.sample_rate_hz, max_disp);
                }
                reply["latest"] = std::move(traces);
                if (positions) {
                    reply["preview_sample_indices"] = std::move(trace_positions);
                    reply["preview_source_points"] = std::move(source_points);
                }
            }
            if (analysis) {
                Json::array windows;
                Json::array transforms;
                Json::array units;
                size_t analysis_blocks = 1;
                uint64_t analysis_first_sequence = batch.sequence_id;
                bool analysis_gap_before = batch.has_gap_before();
                uint64_t analysis_gap_duration_ns = batch.gap_duration_ns;
                auto analysis_time_quality = batch.time_quality;
                auto analysis_host_time = batch.host_timestamp_ns;
                double analysis_time = batch.timestamp_seconds;
                const auto analysis_generation = preview.history.generation();
                std::array<std::vector<float>, 8> combined;
                if (!history_triggered && requested_blocks > 1) {
                    const auto back = std::min(batch.sequence_id, static_cast<uint64_t>(requested_blocks - 1));
                    const auto history = preview.history.share_range(analysis_generation,
                                                                   batch.sequence_id - back, back + 1);
                    if (history && history->back()) {
                        auto begin = history->size() - 1;
                        size_t points = 0;
                        for (const auto& channel : history->back()->channels) points = std::max(points, channel.size());
                        while (begin > 0 && points < target_points && (*history)[begin - 1]) {
                            const auto& before = *(*history)[begin - 1];
                            const auto& after = *(*history)[begin];
                            size_t previous_points = 0;
                            bool continuous = true;
                            for (size_t ch = 0; ch < before.channels.size(); ++ch) {
                                const auto n = before.channels[ch].size();
                                const auto after_points = after.channels[ch].size();
                                previous_points = std::max(previous_points, n);
                                if ((n != 0) != (after_points != 0) ||
                                    n != before.sample_count(ch) || after_points != after.sample_count(ch) ||
                                    (n && !contiguous_sample_batches(before, after, ch))) {
                                    continuous = false;
                                    break;
                                }
                            }
                            if (!continuous || !previous_points || points + previous_points > Preview::measurement_points)
                                break;
                            points += previous_points;
                            --begin;
                        }
                        analysis_blocks = history->size() - begin;
                        if (analysis_blocks > 1) {
                            analysis_first_sequence = (*history)[begin]->sequence_id;
                            analysis_gap_before = (*history)[begin]->has_gap_before();
                            analysis_gap_duration_ns = (*history)[begin]->gap_duration_ns;
                            analysis_time_quality = (*history)[begin]->time_quality;
                            analysis_host_time = (*history)[begin]->host_timestamp_ns;
                            analysis_time = (*history)[begin]->timestamp_seconds;
                            for (size_t ch = 0; ch < combined.size(); ++ch)
                                if (!(*history)[begin]->channels[ch].empty())
                                    combined[ch].reserve(points);
                            for (size_t i = begin; i < history->size(); ++i) {
                                const auto& block = *(*history)[i];
                                for (size_t ch = 0; ch < combined.size(); ++ch)
                                    combined[ch].insert(combined[ch].end(), block.channels[ch].begin(), block.channels[ch].end());
                            }
                        }
                    }
                }
                for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
                    windows.emplace_back(encode_analysis_samples(analysis_blocks > 1 ? combined[ch] : batch.channels[ch]));
                    const auto& transform = batch.transforms[ch];
                    units.emplace_back(static_cast<int>(transform.unit));
                    transforms.emplace_back(Json::object{
                        {"probe_attenuation", transform.probe_attenuation}, {"cal_gain", transform.cal_gain},
                        {"cal_zero", transform.cal_zero}, {"v_per_lsb", transform.v_per_lsb},
                        {"cal_offset", transform.cal_offset}, {"inverted", transform.inverted},
                        {"channel_skew_ns", batch.channel_skew_ns[ch]},
                    });
                }
                reply["analysis_f32le"] = std::move(windows);
                reply["analysis_units"] = std::move(units);
                reply["analysis_transforms"] = std::move(transforms);
                reply["analysis_blocks"] = static_cast<int>(analysis_blocks);
                reply["analysis_generation"] = std::to_string(analysis_generation);
                reply["analysis_first_sequence"] = std::to_string(analysis_first_sequence);
                if (!batch.session_id.empty()) reply["analysis_session_id"] = batch.session_id;
                reply["analysis_configuration_segment"] = std::to_string(batch.configuration_segment_id);
                reply["analysis_gap_before"] = analysis_gap_before;
                if (analysis_gap_before && analysis_gap_duration_ns)
                    reply["analysis_gap_duration_ns"] = std::to_string(analysis_gap_duration_ns);
                reply["analysis_time_quality"] = static_cast<int>(analysis_time_quality);
                if (analysis_host_time) reply["analysis_host_time_ns"] = std::to_string(*analysis_host_time);
                reply["analysis_time"] = analysis_time;
            }
            if (measure) reply["measurements"] = std::move(measurements);
            return reply;
        }
        if (op == "stop") {
            if (worker.joinable()) { worker.request_stop(); state = "stopping"; }
            else if (state != "finished") state = "idle";
            return status();
        }
        if (op == "cancel") {
            if (worker.joinable()) {
                cancel_pending = true;
                worker.request_stop();
                state = "stopping";
            } else {
                state = "idle";
                single_mode = false;
            }
            return status();
        }
        if (op == "reconnect") {
            if (worker.joinable()) return error("stop acquisition before reconnecting");
            if (generator_may_be_active()) return error("stop the generator before reconnecting");
            release_generator_device();
            return status();
        }
        if (op == "generator_configure") {
            if (generator_output_uncertain) return error("confirm generator stop before configuring");
            const auto& period_val = request["period_us"];
            const auto& pattern_val = request["pattern"];
            const double period = period_val.number_value();
            if (!period_val.is_number() || !(period >= 1 && period <= std::numeric_limits<uint32_t>::max()) ||
                std::trunc(period) != period ||
                !pattern_val.is_array() || pattern_val.array_items().empty() ||
                pattern_val.array_items().size() > protocol::DigitalPattern::editor_position_limit) {
                generator_state_origin = "unknown";
                generator_last_error = "invalid generator configuration parameters";
                return error(generator_last_error);
            }
            std::vector<uint8_t> pts;
            pts.reserve(pattern_val.array_items().size());
            for (const auto& item : pattern_val.array_items()) {
                const double value = item.number_value();
                if (!item.is_number() || !(value >= 0 && value <= 255) || std::trunc(value) != value) {
                    generator_state_origin = "unknown";
                    generator_last_error = "pattern item must be an integer from 0 to 255";
                    return error(generator_last_error);
                }
                pts.push_back(static_cast<uint8_t>(value));
            }
            const uint32_t period_us = static_cast<uint32_t>(period);
            std::string err;
            auto* dev = get_or_create_device(err);
            if (!dev) {
                generator_state_origin = "unknown";
                generator_last_error = err;
                return error(err);
            }
            auto cfg_res = dev->configure_generator(period_us, pts);
            if (!cfg_res) {
                generator_configured = false;
                generator_state_origin = "unknown";
                generator_last_error = "configure failed: " + std::string(to_string(cfg_res.error()));
                return error(generator_last_error);
            }
            generator_period_us = period_us;
            generator_points = static_cast<uint32_t>(pts.size());
            generator_pattern = std::move(pts);
            generator_configured = true;
            generator_state_origin = "inferred_confirmed";
            generator_last_error.clear();
            return status();
        }
        if (op == "generator_start") {
            if (generator_output_uncertain) return error("confirm generator stop before starting");
            if (!generator_configured) return error("configure the generator before starting");
            std::string err;
            auto* dev = get_or_create_device(err);
            if (!dev) {
                generator_state_origin = "unknown";
                generator_last_error = err;
                return error(err);
            }
            auto start_res = dev->start_generator();
            if (!start_res) {
                generator_output_uncertain = true;
                generator_state_origin = "unknown";
                generator_last_error = "start failed: " + std::string(to_string(start_res.error()));
                return error(generator_last_error);
            }
            generator_running = true;
            generator_state_origin = "inferred_confirmed";
            generator_last_error.clear();
            return status();
        }
        if (op == "generator_stop") {
            if (idle_device_ && !idle_device_->is_connected()) release_generator_device();
            std::string err;
            auto* dev = get_or_create_device(err);
            if (!dev) {
                generator_state_origin = "unknown";
                generator_last_error = err;
                return error(err);
            }
            auto stop_res = dev->stop_generator();
            if (!stop_res) {
                generator_output_uncertain = true;
                generator_state_origin = "unknown";
                generator_last_error = "stop failed: " + std::string(to_string(stop_res.error()));
                return error(generator_last_error);
            }
            generator_running = false;
            generator_output_uncertain = false;
            generator_state_origin = "inferred_confirmed";
            generator_last_error.clear();
            return status();
        }
        if (op == "generator_readback") {
            if (generator_output_uncertain) return error("confirm generator stop before readback");
            std::string err;
            auto* dev = get_or_create_device(err);
            if (!dev) {
                generator_state_origin = "unknown";
                generator_last_error = err;
                return error(err);
            }
            auto read_res = dev->readback_generator_pattern();
            if (!read_res) {
                if (read_res.error() == core::DeviceError::NotSupported) {
                    auto reply = status();
                    reply["readback_supported"] = false;
                    return reply;
                }
                generator_state_origin = "unknown";
                generator_last_error = "readback failed: " + std::string(to_string(read_res.error()));
                return error(generator_last_error);
            }
            if (generator_pattern != *read_res) generator_configured = false;
            generator_pattern = *read_res;
            generator_points = static_cast<uint32_t>(generator_pattern.size());
            generator_state_origin = "device_reported";
            generator_last_error.clear();
            Json::array arr;
            for (uint8_t b : generator_pattern) arr.push_back(b);
            auto reply = status();
            reply["readback_supported"] = true;
            reply["readback_points"] = static_cast<int>(generator_points);
            reply["readback_pattern"] = std::move(arr);
            return reply;
        }
        const bool arm_single = op == "arm_single";
        if (op != "configure" && op != "start" && !arm_single) return error("unknown operation");
        if (worker.joinable()) return error("acquisition in progress");
        if (op != "configure" && generator_may_be_active())
            return error("stop the generator before starting acquisition");
        const auto& single = request["single"];
        const auto& record = request["record"];
        if (request.object_items().contains("single") && !single.is_bool())
            return error("single must be a boolean");
        if (request.object_items().contains("record") && !record.is_bool())
            return error("record must be a boolean");
        if (op == "configure") {
            const auto d = request["device"].string_value();
            const auto s = request["storage"].string_value();
            const auto m = request["mode"].string_value();
            const auto r = request["rate"].number_value();
            const auto c = request["channels"].number_value();
            const bool has_mask = request.object_items().contains("channel_mask");
            const auto mask = request["channel_mask"].number_value();
            if (has_mask && (request.object_items().contains("channels") || !request["channel_mask"].is_number()
                    || !(mask >= 1 && mask <= 255) || std::floor(mask) != mask))
                return error("use channels or an integer channel_mask from 1 to 255");
            const bool triggered_usb = d == "usb" && m == "triggered";
            const bool has_edge = request.object_items().contains("trigger_edge");
            const auto edge = has_edge ? request["trigger_edge"].string_value() : "rising";
            if (has_edge && (!triggered_usb || (edge != "rising" && edge != "falling")))
                return error("trigger_edge must be rising or falling for USB triggered acquisition");
            const bool has_position = request.object_items().contains("pre_trigger_percent");
            const auto& position = request["pre_trigger_percent"];
            const double percent = has_position ? position.number_value() : 50;
            if (has_position && (!triggered_usb || !position.is_number() || percent < 0 ||
                    percent > 100 || percent != std::floor(percent) || (r == 0 && percent != 50)))
                return error("pre_trigger_percent requires USB triggered, integer 0..100, or 50 at rate 0");
            const bool has_trigger = request.object_items().contains("trigger");
            const auto t = has_trigger ? request["trigger"].string_value() : "auto";
            if (has_trigger && (!triggered_usb || (t != "auto" && t != "normal" && t != "single")))
                return error("trigger must be auto, normal or single for USB triggered acquisition");
            if ((d != "sim" && d != "usb") || (s != "volts" && s != "raw") ||
                (s == "raw" && d != "usb") || (m != "triggered" && m != "roll" && m != "scan") ||
                !request["rate"].is_number() || !(r >= 0 && r < core::selectable_sample_rates.size()) ||
                std::floor(r) != r || (!has_mask && (!(c >= 1 && c <= 8) || std::floor(c) != c)))
                return error("invalid acquisition configuration");
            const auto acquisition_mode = m == "scan" ? core::AcquisitionMode::Scan :
                (m == "roll" ? core::AcquisitionMode::Roll : core::AcquisitionMode::Triggered);
            const auto code = core::selectable_sample_rates[r];
            if ((d == "usb" && !protocol::supports_usb_rate(acquisition_mode, code)) ||
                (d == "sim" && (m == "scan" || code == core::SampleRateCode::Rate_Roll)))
                return error("unsupported rate or mode for selected device");
            if (single.bool_value() && acquisition_mode != core::AcquisitionMode::Triggered)
                return error("Single requires Triggered acquisition");
            const auto selected_mask = has_mask ? static_cast<uint8_t>(mask) : static_cast<uint8_t>((1u << static_cast<int>(c)) - 1);
            const auto source = request["trigger_channel"].number_value();
            if (request.object_items().contains("trigger_channel") &&
                (!triggered_usb || !request["trigger_channel"].is_number() || !(source >= 1 && source <= 8) ||
                 source != std::floor(source) || !(selected_mask & (1u << (static_cast<int>(source) - 1)))))
                return error("trigger_channel requires an active USB triggered input from 1 to 8");
            Json::object ranges;
            core::ChannelConfig trigger_input;
            const int source_channel = source ? static_cast<int>(source) : std::countr_zero(selected_mask) + 1;
            if (request.object_items().contains("channel_ranges")) {
                const auto& field = request["channel_ranges"];
                if (d != "usb" || !field.is_object()) return error("channel_ranges requires a USB channel map");
                for (const auto& [key, value] : field.object_items()) {
                    if (key.size() != 1 || key[0] < '1' || key[0] > '8' || !(selected_mask & (1u << (key[0] - '1'))))
                        return error("channel_ranges requires active inputs 1..8");
                    const auto& range = value.string_value();
                    if (range != "400mV" && range != "2.5V" && range != "20V")
                        return error("channel_ranges values must be 400mV, 2.5V or 20V");
                    if (range != "20V") ranges[key] = value;
                    if (key[0] - '0' == source_channel) {
                        if (range == "400mV") trigger_input.range = core::VoltageRange::Range_400mV;
                        if (range == "2.5V") trigger_input.range = core::VoltageRange::Range_2V5;
                    }
                }
            }
            auto active_channel = [selected_mask](const std::string& key) {
                return key.size() == 1 && key[0] >= '1' && key[0] <= '8' &&
                       (selected_mask & (1u << (key[0] - '1')));
            };
            auto probes = d == device ? channel_probes : Json::object{};
            auto inverts = d == device ? channel_inverts : Json::object{};
            if (request.object_items().contains("channel_probes")) {
                const auto& field = request["channel_probes"];
                if (!field.is_object()) return error("channel_probes requires an object");
                probes = field.object_items();
                for (const auto& [key, value] : probes)
                    if (!active_channel(key) || !calibration::probe_type_from_string(value.string_value()))
                        return error("channel_probes requires active inputs and known probe profiles");
            }
            if (request.object_items().contains("channel_inverts")) {
                const auto& field = request["channel_inverts"];
                if (!field.is_object()) return error("channel_inverts requires an object");
                inverts = field.object_items();
                for (const auto& [key, value] : inverts)
                    if (!active_channel(key) || !value.is_bool())
                        return error("channel_inverts requires active inputs and boolean values");
            }
            std::erase_if(probes, [&](const auto& entry) { return !active_channel(entry.first); });
            std::erase_if(inverts, [&](const auto& entry) { return !active_channel(entry.first); });

            const auto trigger_key = std::to_string(source_channel);
            if (const auto probe = probes.find(trigger_key); probe != probes.end()) {
                if (auto type = calibration::probe_type_from_string(probe->second.string_value()))
                    trigger_input.probe_attenuation = calibration::get_standard_probe(*type).scale_factor;
            }
            const auto invert = inverts.find(trigger_key);
            const bool source_inv = invert != inverts.end() && invert->second.bool_value();
            const auto& level = request["trigger_level_volts"];
            if (request.object_items().contains("trigger_level_volts")) {
                const float check_level = source_inv ? -static_cast<float>(level.number_value()) : static_cast<float>(level.number_value());
                if (!triggered_usb || !level.is_number() || std::abs(level.number_value()) > std::numeric_limits<float>::max() ||
                    !protocol::trigger_level_code(trigger_input, check_level))
                    return error("trigger_level_volts requires USB triggered and a numeric level within the trigger input range");
            }
            const auto& budget_field = request["history_bytes"];
            const auto configured_rate = configured_channel_rate_hz(d, acquisition_mode, code, std::popcount(selected_mask));
            const auto& frequency = request["sim_ch1_hz"];
            const auto hz = static_cast<float>(frequency.number_value());
            if (!frequency.is_null() && (d != "sim" || !(selected_mask & 1) || !frequency.is_number() ||
                                         !(hz > 0 && hz < configured_rate / 2)))
                return error("sim_ch1_hz requires simulated CH1 and a positive frequency below Nyquist");
            if (d != device && generator_may_be_active())
                return error("stop the generator before changing device");
            if (request.object_items().contains("history_bytes")) {
                const double budget = budget_field.number_value();
                if (!budget_field.is_number() || !(budget >= 0 && budget <= 512 * 1024 * 1024) ||
                    std::floor(budget) != budget) return error("history_bytes requires integer bytes from 0 to 512 MiB");
                history_budget = static_cast<size_t>(budget);
            }
            if (d != device) release_generator_device();
            trigger_level_volts = level.number_value();
            device = d; storage = s; mode = m; rate = r;
            channel_ranges = std::move(ranges);
            channel_probes = std::move(probes);
            channel_inverts = std::move(inverts);
            channel_mask = selected_mask;
            channel_rate_hz = configured_rate;
            sim_ch1_hz = frequency.is_null() ? std::nullopt : std::optional{hz};
            trigger_channel = static_cast<int>(source);
            trigger = triggered_usb ? t : "";
            trigger_edge = triggered_usb ? edge : "";
            pre_trigger_percent = static_cast<int>(percent);
            if (record.is_bool()) {
                record_enabled = record.bool_value();
            }
            if (acquisition_mode != core::AcquisitionMode::Triggered) {
                single_mode = false;
            } else if (single.is_bool()) {
                single_mode = single.bool_value();
            } else if (t == "single") {
                single_mode = true;
            }
            return status();
        }

        uint64_t rotate_bytes = 0;
        uint64_t rotate_seconds = 0;
        uint64_t disk_reserve_bytes = 0;
        uint64_t queue_blocks = 0;
        uint64_t flush_ms = 0;
        const bool has_disk_reserve = request.object_items().contains("disk_reserve_bytes");
        const bool recording = record.is_bool() ? record.bool_value() : record_enabled;
        const auto read_recording_limit = [&](const char* name, uint64_t& limit, double minimum) {
            if (!request.object_items().contains(name)) return true;
            const auto& field = request[name];
            const auto bytes = field.number_value();
            if (!recording || !field.is_number() || !(bytes >= minimum && bytes <= 9007199254740991.0) ||
                std::floor(bytes) != bytes)
                return false;
            limit = static_cast<uint64_t>(bytes);
            return true;
        };
        if (!read_recording_limit("rotate_bytes", rotate_bytes, 1) ||
            !read_recording_limit("rotate_seconds", rotate_seconds, 1))
            return error("rotation limits require recording and positive integer values");
        if (!read_recording_limit("disk_reserve_bytes", disk_reserve_bytes, 0))
            return error("disk_reserve_bytes requires recording and nonnegative integer bytes");
        if (!read_recording_limit("queue_blocks", queue_blocks,
                                  static_cast<double>(recording::RecordingQueue::min_capacity)) ||
            queue_blocks > recording::RecordingQueue::max_capacity_limit)
            return error("queue_blocks requires recording and an integer between 2 and 4096");
        if (!read_recording_limit("flush_ms", flush_ms, 1) || flush_ms > 60'000)
            return error("flush_ms requires recording and an integer between 1 and 60000");
        const auto& sync = request["sync_on_close"];
        if (request.object_items().contains("sync_on_close") &&
            (!sync.is_bool() || (sync.bool_value() && !recording)))
            return error("sync_on_close requires a boolean and an enabled recording");
        const bool requested_single = arm_single || (single.is_bool() ? single.bool_value() : trigger == "single");
        if (requested_single && mode != "triggered")
            return error("Single requires Triggered acquisition");
        single_mode = requested_single;
        record_enabled = recording;
        return start_worker(rotate_bytes, rotate_seconds,
                            has_disk_reserve ? std::optional{disk_reserve_bytes} : std::nullopt, sync.bool_value(),
                            queue_blocks, flush_ms);
    }

    Json::object start_worker(uint64_t rotate_bytes, uint64_t rotate_seconds,
                              std::optional<uint64_t> disk_reserve_bytes, bool sync_on_close,
                              uint64_t queue_blocks, uint64_t flush_ms) {
        if (generator_may_be_active()) return error("stop the generator before starting acquisition");
        release_generator_device();
        std::string output;
        recording_sync_on_close = sync_on_close;
        manifest.clear();
        if (record_enabled) {
            std::random_device random;
            std::ostringstream name;
            name << "capture-" << std::hex << random() << '-' << random() << '-' << random() << ".lsrec";
            const auto path = (directory / name.str()).u8string();
            output.assign(path.begin(), path.end());
            file = output;
            if (rotate_bytes || rotate_seconds || disk_reserve_bytes)
                manifest = output + ".manifest.json";
            if (rotate_bytes || rotate_seconds)
                file.insert(file.size() - std::string_view(".lsrec").size(), "_part0001");
        } else {
            file.clear();
        }

        std::vector<std::string> args = {"librescope_acqd", "--device", device, "--storage", storage,
            "--mode", mode, "--rate", std::to_string(rate), "--channel-mask", std::to_string(channel_mask),
            "--duration", "0"};
        if (sim_ch1_hz) args.insert(args.end(), {"--sim-ch1-hz", Json(*sim_ch1_hz).dump()});
        if (record_enabled) {
            args.insert(args.end(), {"--verify", "--output", output});
            if (rotate_bytes) args.insert(args.end(), {"--rotate-bytes", std::to_string(rotate_bytes)});
            if (rotate_seconds) args.insert(args.end(), {"--rotate-seconds", std::to_string(rotate_seconds)});
            if (disk_reserve_bytes)
                args.insert(args.end(), {"--disk-reserve-bytes", std::to_string(*disk_reserve_bytes)});
            if (sync_on_close) args.push_back("--sync-on-close");
            if (queue_blocks) args.insert(args.end(), {"--queue-blocks", std::to_string(queue_blocks)});
            if (flush_ms) args.insert(args.end(), {"--flush-ms", std::to_string(flush_ms)});
        } else {
            args.push_back("--no-record");
        }
        if (single_mode) {
            args.push_back("--single");
        }
        if (!trigger.empty()) {
            args.insert(args.end(), {"--trigger", (single_mode || trigger == "single" ? "normal" : trigger),
                                     "--trigger-edge", trigger_edge,
                                     "--pre-trigger", std::to_string(pre_trigger_percent),
                                     "--trigger-level", Json(static_cast<float>(trigger_level_volts)).dump()});
        }
        if (trigger_channel) args.insert(args.end(), {"--trigger-channel", std::to_string(trigger_channel)});
        for (const auto& [channel, range] : channel_ranges)
            args.insert(args.end(), {"--range", channel + "=" + range.string_value()});
        for (const auto& [channel, probe] : channel_probes)
            args.insert(args.end(), {"--probe", channel + "=" + probe.string_value()});
        for (const auto& [channel, inv] : channel_inverts)
            if (inv.bool_value()) args.insert(args.end(), {"--invert", channel});

        preview.reset();
        history_triggered = mode == "triggered";
        preview.history.reset(history_budget);
        preview.blocks = 0;
        preview.recording = record_enabled;
        preview.is_single = single_mode;
        if (single_mode) preview.set_state(Preview::State::Armed);
        worker_error.clear();
        last_error.clear();
        state = single_mode ? "armed" : (record_enabled ? "starting" : "acquiring");

        worker = std::jthread([this, strings = args](std::stop_token stop) mutable {
            std::atomic_bool running{true};
            std::vector<char*> argv;
            for (auto& a : strings) argv.push_back(a.data());
            std::ostringstream errors;
            try {
                if (run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview, errors, stop)) {
                    worker_error = errors.str();
                    worker_error.erase(worker_error.find_last_not_of(" \r\n\t") + 1);
                    if (worker_error.empty()) worker_error = "acquisition error";
                }
            } catch (const std::exception& e) { worker_error = e.what(); }
            preview.recording = false;
            done = true;
        });
        return status();
    }
};
} // namespace

int serve(int argc, char** argv, const std::atomic_bool& keep_serving) {
    if (argc != 4) {
        std::cerr << "Usage: librescope_acqd --serve NAME EXISTING_RECORDING_DIRECTORY\n";
        return 1;
    }
    try {
        auto directory = std::filesystem::absolute(argument_path(argv[3]));
        if (!std::filesystem::is_directory(directory)) throw std::runtime_error("Invalid recording directory");
        const std::string name = argv[2];
        if (name.empty() || name.size() > 64 ||
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
            throw std::runtime_error("Invalid service name");
        Session session(directory);
        std::mutex mutex;
        listen_local(name, keep_serving, [&](const std::string& line, std::string& line_out) {
            std::string parse_error;
            const auto request = Json::parse(line, parse_error);
            Json::object reply;
            if (parse_error.empty() && request.is_object()) {
                std::lock_guard lock(mutex);
                reply = session.handle(request);
            } else reply = error("invalid JSON request");
            reply["v"] = 1;
            Json(std::move(reply)).dump(line_out);
            if (line_out.size() >= max_reply_bytes) {
                auto too_large = error("response exceeds the IPC frame limit");
                too_large["v"] = 1;
                line_out = Json(std::move(too_large)).dump();
            }
            line_out.push_back('\n');
        });
        if (session.worker.joinable()) {
            session.worker.request_stop();
            session.worker.join();
            session.last_error = session.worker_error;
        }
        if (session.idle_device_) {
            session.idle_device_->close();
            session.idle_device_.reset();
        }
        if (!session.last_error.empty()) std::cerr << session.last_error << '\n';
        return session.last_error.empty() ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
} // namespace hantek::service
