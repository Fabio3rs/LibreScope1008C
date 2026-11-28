#include "acquisition_session.hpp"

#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/recording/recording_queue.hpp"

#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>

namespace hantek::service {
namespace {

using api::State;
using rpc::reject;

std::string shortest(float value) {
    std::array<char, 32> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), value).ptr;
    return {text.data(), end};
}

constexpr std::string_view range_name(core::VoltageRange range) {
    return range == core::VoltageRange::Range_400mV ? "400mV" : range == core::VoltageRange::Range_2V5 ? "2.5V" : "20V";
}

constexpr std::string_view queue_policy_name(api::QueuePolicy policy) {
    switch (policy) {
        case api::QueuePolicy::Stop: return "stop";
        case api::QueuePolicy::Drop: return "drop";
        case api::QueuePolicy::Block: return "block";
        case api::QueuePolicy::Default: break;
    }
    return {};
}

std::string device_error(std::string_view prefix, core::DeviceError error) {
    return std::string(prefix) + std::string(core::to_string(error));
}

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
    if (batch.trigger_sample_index) page.trigger_sample_index = *batch.trigger_sample_index;
    if (batch.gap_duration_ns) page.gap_duration_ns = batch.gap_duration_ns;
    if (batch.utc_anchor_ns) page.utc_anchor_ns = batch.utc_anchor_ns;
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

AcquisitionSession::AcquisitionSession(std::filesystem::path recording_directory)
    : directory_(std::move(recording_directory)),
      channel_rate_hz_(core::aggregate_sample_rate_hz(core::selectable_sample_rates[config_.rate])) {}

AcquisitionSession::~AcquisitionSession() { (void)shutdown(); }

void AcquisitionSession::refresh() {
    if (done_.exchange(false)) {
        worker_.join();
        last_error_ = worker_error_;
        if (cancel_pending_) {
            // A cancellation discards the run: stopping before the first block
            // is its consequence, not a failure to report.
            last_error_.clear();
            state_ = State::Idle;
        } else if (!last_error_.empty()) {
            state_ = State::Error;
            generator_.origin = api::GeneratorOrigin::Unknown;
        } else {
            state_ = State::Finished;
        }
        if (cancel_pending_) single_mode_ = false;
        cancel_pending_ = false;
        return;
    }
    if (state_ == State::Stopping || !worker_.joinable()) return;
    const auto preview_state = preview_.get_state();
    if (state_ == State::Starting) {
        if (single_mode_) state_ = State::Armed;
        else if (preview_.recording) state_ = State::Recording;
        else state_ = preview_state == Preview::State::Armed ? State::Armed : State::Acquiring;
        return;
    }
    if (single_mode_ && preview_state == Preview::State::Completed) state_ = State::Stopping;
    else if (single_mode_ && preview_state == Preview::State::Armed) state_ = State::Armed;
    else if (preview_.recording) state_ = State::Recording;
    else state_ = preview_state == Preview::State::Armed ? State::Armed : State::Acquiring;
}

api::ServiceStatus AcquisitionSession::status_locked(const Preview::GapStatus* gap_snapshot) const {
    api::ServiceStatus s;
    s.state = state_;
    s.config = config_;
    s.config.record = record_enabled_;
    s.config.single = single_mode_;
    s.configured_channel_rate_hz = channel_rate_hz_;
    if (record_enabled_) {
        s.file = file_;
        s.manifest = manifest_;
    }
    s.sync_on_close = sync_on_close_;
    s.recording = preview_.recording.load();
    s.single = single_mode_;
    s.blocks = preview_.blocks.load();
    const auto h = preview_.history.status();
    s.history = {h.generation, h.bytes, h.retained_bytes, h.spare_bytes, h.detached_bytes, h.peak_bytes,
                 history_budget_, history_budget_, h.blocks, h.spare_pool_blocks, h.evicted, h.missed,
                 h.retained_duration_sec, h.first, h.last};
    s.history.budget_bytes = h.budget;
    s.error = last_error_;
    const auto gaps = gap_snapshot ? *gap_snapshot : preview_.gap_status();
    s.gaps.pending_sequence = gaps.pending;
    s.gaps.recovering_usb = gaps.pending && (state_ == State::Recording || state_ == State::Acquiring ||
                                             state_ == State::Armed);
    if (gaps.last) {
        s.gaps.expected_sequence = gaps.last->first;
        s.gaps.resumed_sequence = gaps.last->second;
        if (gaps.last_host_recovery_ns) s.gaps.host_recovery_ns = *gaps.last_host_recovery_ns;
    }
    if (const auto& cause = gaps.pending ? gaps.pending_usb_cause : gaps.last_usb_cause)
        s.gaps.usb_cause = api::UsbGapCause{cause->error, cause->opcode, cause->inbound};
    s.generator = generator_;
    s.generator.points = static_cast<std::uint32_t>(generator_.points);
    return s;
}

api::ServiceStatus AcquisitionSession::status() {
    std::lock_guard lock(mutex_);
    refresh();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::configure(const api::AcquisitionConfig& c) {
    std::lock_guard lock(mutex_);
    refresh();
    if (worker_.joinable()) return reject("acquisition in progress");
    const bool usb = c.device == api::Device::Usb;
    const bool triggered = c.mode == core::AcquisitionMode::Triggered;
    const bool triggered_usb = usb && triggered;
    if (c.rate >= core::selectable_sample_rates.size() || c.channel_mask == 0 ||
        (c.storage == api::Storage::Raw && !usb))
        return reject("invalid acquisition configuration");
    const auto code = core::selectable_sample_rates[c.rate];
    if ((usb && !protocol::supports_usb_rate(c.mode, code)) ||
        (!usb && (c.mode == core::AcquisitionMode::Scan || code == core::SampleRateCode::Rate_Roll)))
        return reject("unsupported rate or mode for selected device");
    if (c.single.value_or(false) && !triggered) return reject("Single requires Triggered acquisition");
    if (c.trigger && !triggered_usb) return reject("trigger settings require USB triggered acquisition");
    const auto trigger = triggered_usb ? c.trigger.value_or(api::TriggerSettings{}) : api::TriggerSettings{};
    if (trigger.pre_trigger_percent > 100 || (c.rate == 0 && trigger.pre_trigger_percent != 50))
        return reject("pre_trigger_percent requires an integer 0..100, or 50 at rate 0");
    const auto active = [&](std::size_t ch) { return (c.channel_mask >> ch) & 1u; };
    if (trigger.channel > 8 || (trigger.channel && !active(trigger.channel - 1u)))
        return reject("trigger_channel requires an active USB triggered input from 1 to 8");
    for (std::size_t ch = 0; ch < 8; ++ch) {
        if (c.ranges[ch] != core::VoltageRange::Range_20V && (!usb || !active(ch)))
            return reject("channel ranges require active USB inputs");
        if (c.probes[ch] != calibration::ProbeType::Voltage1X && !active(ch))
            return reject("channel probes require active inputs");
    }
    if (c.invert_mask & ~c.channel_mask) return reject("channel inverts require active inputs");
    const int source_channel = trigger.channel ? trigger.channel : std::countr_zero(c.channel_mask) + 1;
    core::ChannelConfig trigger_input;
    trigger_input.range = c.ranges[static_cast<std::size_t>(source_channel - 1)];
    trigger_input.probe_attenuation = static_cast<float>(
        calibration::get_standard_probe(c.probes[static_cast<std::size_t>(source_channel - 1)]).scale_factor);
    const bool source_inverted = (c.invert_mask >> (source_channel - 1)) & 1u;
    const auto level = static_cast<float>(source_inverted ? -trigger.level_volts : trigger.level_volts);
    if (triggered_usb && (!std::isfinite(trigger.level_volts) ||
                          std::abs(trigger.level_volts) > std::numeric_limits<float>::max() ||
                          !protocol::trigger_level_code(trigger_input, level)))
        return reject("trigger_level_volts must lie within the trigger input range");
    const auto device = std::string(api::to_string(c.device));
    const auto configured_rate = configured_channel_rate_hz(device, c.mode, code,
                                                             static_cast<std::uint8_t>(std::popcount(c.channel_mask)));
    if (c.sim_ch1_hz && (usb || !active(0) || !(*c.sim_ch1_hz > 0 && *c.sim_ch1_hz < configured_rate / 2)))
        return reject("sim_ch1_hz requires simulated CH1 and a positive frequency below Nyquist");
    if (c.device != config_.device && generator_may_be_active())
        return reject("stop the generator before changing device");
    if (c.history_bytes && *c.history_bytes > 512u * 1024 * 1024)
        return reject("history_bytes requires bytes from 0 to 512 MiB");

    if (c.history_bytes) history_budget_ = static_cast<std::size_t>(*c.history_bytes);
    if (c.device != config_.device) release_generator_device();
    config_ = c;
    config_.trigger = triggered_usb ? std::optional{trigger} : std::nullopt;
    config_.history_bytes.reset();
    config_.record.reset();
    config_.single.reset();
    channel_rate_hz_ = configured_rate;
    if (c.record) record_enabled_ = *c.record;
    if (!triggered) single_mode_ = false;
    else if (c.single) single_mode_ = *c.single;
    else if (trigger.mode == api::TriggerMode::Single) single_mode_ = true;
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::start(const api::StartRequest& request) {
    std::lock_guard lock(mutex_);
    refresh();
    if (worker_.joinable()) return reject("acquisition in progress");
    if (generator_may_be_active()) return reject("stop the generator before starting acquisition");
    const auto& o = request.recording;
    const bool recording = request.record.value_or(record_enabled_);
    if ((o.rotate_bytes && (!recording || *o.rotate_bytes == 0)) ||
        (o.rotate_seconds && (!recording || *o.rotate_seconds == 0)))
        return reject("rotation limits require recording and positive integer values");
    if (o.disk_reserve_bytes && !recording) return reject("disk_reserve_bytes requires recording");
    if (o.queue_blocks && (!recording || *o.queue_blocks < recording::RecordingQueue::min_capacity ||
                           *o.queue_blocks > recording::RecordingQueue::max_capacity_limit))
        return reject("queue_blocks requires recording and an integer between 2 and 4096");
    if (o.flush_ms && (!recording || *o.flush_ms == 0 || *o.flush_ms > 60'000))
        return reject("flush_ms requires recording and an integer between 1 and 60000");
    if (o.queue_policy != api::QueuePolicy::Default && !recording)
        return reject("queue_policy requires recording and one of stop, drop, or block");
    if (o.sync_on_close && !recording) return reject("sync_on_close requires an enabled recording");
    const bool requested_single = request.single.value_or(
        config_.trigger && config_.trigger->mode == api::TriggerMode::Single);
    if (requested_single && config_.mode != core::AcquisitionMode::Triggered)
        return reject("Single requires Triggered acquisition");
    single_mode_ = requested_single;
    record_enabled_ = recording;
    return start_worker(o);
}

rpc::Result<api::ServiceStatus> AcquisitionSession::start_worker(const api::RecordingOptions& o) {
    release_generator_device();
    std::string output;
    sync_on_close_ = o.sync_on_close;
    manifest_.clear();
    if (record_enabled_) {
        std::random_device random;
        std::ostringstream name;
        name << "capture-" << std::hex << random() << '-' << random() << '-' << random() << ".lsrec";
        const auto path = (directory_ / name.str()).u8string();
        output.assign(path.begin(), path.end());
        file_ = output;
        if (o.rotate_bytes || o.rotate_seconds || o.disk_reserve_bytes) manifest_ = output + ".manifest.json";
        if (o.rotate_bytes || o.rotate_seconds) file_.insert(file_.size() - std::string_view(".lsrec").size(), "_part0001");
    } else {
        file_.clear();
    }

    // run_acquisition is the same entry point as the headless CLI, so the
    // service passes the confirmed configuration as its arguments.
    const auto mode = std::string(api::mode_name(config_.mode));
    std::vector<std::string> args = {"librescope_acqd", "--device", std::string(api::to_string(config_.device)),
        "--storage", std::string(api::to_string(config_.storage)), "--mode", mode,
        "--rate", std::to_string(config_.rate), "--channel-mask", std::to_string(config_.channel_mask),
        "--duration", "0"};
    if (config_.sim_ch1_hz) args.insert(args.end(), {"--sim-ch1-hz", shortest(*config_.sim_ch1_hz)});
    if (record_enabled_) {
        args.insert(args.end(), {"--verify", "--output", output});
        if (o.rotate_bytes) args.insert(args.end(), {"--rotate-bytes", std::to_string(*o.rotate_bytes)});
        if (o.rotate_seconds) args.insert(args.end(), {"--rotate-seconds", std::to_string(*o.rotate_seconds)});
        if (o.disk_reserve_bytes) args.insert(args.end(), {"--disk-reserve-bytes", std::to_string(*o.disk_reserve_bytes)});
        if (o.sync_on_close) args.push_back("--sync-on-close");
        if (o.queue_blocks) args.insert(args.end(), {"--queue-blocks", std::to_string(*o.queue_blocks)});
        if (const auto policy = queue_policy_name(o.queue_policy); !policy.empty())
            args.insert(args.end(), {"--queue-policy", std::string(policy)});
        if (o.flush_ms) args.insert(args.end(), {"--flush-ms", std::to_string(*o.flush_ms)});
    } else {
        args.push_back("--no-record");
    }
    if (single_mode_) args.push_back("--single");
    if (const auto& t = config_.trigger) {
        const auto trigger_mode = single_mode_ || t->mode != api::TriggerMode::Auto ? "normal" : "auto";
        args.insert(args.end(), {"--trigger", trigger_mode,
                                 "--trigger-edge", t->edge == api::TriggerEdge::Falling ? "falling" : "rising",
                                 "--pre-trigger", std::to_string(t->pre_trigger_percent),
                                 "--trigger-level", shortest(static_cast<float>(t->level_volts))});
        if (t->channel) args.insert(args.end(), {"--trigger-channel", std::to_string(t->channel)});
    }
    for (std::size_t ch = 0; ch < 8; ++ch) {
        const auto key = std::to_string(ch + 1);
        if (config_.ranges[ch] != core::VoltageRange::Range_20V)
            args.insert(args.end(), {"--range", key + "=" + std::string(range_name(config_.ranges[ch]))});
        if (config_.probes[ch] != calibration::ProbeType::Voltage1X)
            args.insert(args.end(), {"--probe", key + "=" + std::string(calibration::to_string(config_.probes[ch]))});
        if ((config_.invert_mask >> ch) & 1u) args.insert(args.end(), {"--invert", key});
    }

    preview_.reset();
    history_triggered_ = config_.mode == core::AcquisitionMode::Triggered;
    preview_.history.reset(history_budget_);
    preview_.blocks = 0;
    preview_.recording = record_enabled_;
    preview_.is_single = single_mode_;
    if (single_mode_) preview_.set_state(Preview::State::Armed);
    worker_error_.clear();
    last_error_.clear();
    state_ = single_mode_ ? State::Armed : (record_enabled_ ? State::Starting : State::Acquiring);

    worker_ = std::jthread([this, strings = std::move(args)](std::stop_token stop) mutable {
        std::atomic_bool running{true};
        std::vector<char*> argv;
        for (auto& a : strings) argv.push_back(a.data());
        std::ostringstream errors;
        try {
            if (run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview_, errors, stop)) {
                worker_error_ = errors.str();
                worker_error_.erase(worker_error_.find_last_not_of(" \r\n\t") + 1);
                if (worker_error_.empty()) worker_error_ = "acquisition error";
            }
        } catch (const std::exception& e) {
            worker_error_ = e.what();
        }
        preview_.recording = false;
        done_ = true;
        // Wake status observers: the worker outcome is a state change.
        preview_.notify_observers();
    });
    return status_locked();
}

api::ServiceStatus AcquisitionSession::stop() {
    std::lock_guard lock(mutex_);
    refresh();
    if (worker_.joinable()) {
        worker_.request_stop();
        state_ = State::Stopping;
    } else if (state_ != State::Finished) {
        state_ = State::Idle;
    }
    return status_locked();
}

api::ServiceStatus AcquisitionSession::cancel() {
    std::lock_guard lock(mutex_);
    refresh();
    if (worker_.joinable()) {
        cancel_pending_ = true;
        worker_.request_stop();
        state_ = State::Stopping;
    } else {
        state_ = State::Idle;
        single_mode_ = false;
    }
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::reconnect() {
    std::lock_guard lock(mutex_);
    refresh();
    if (worker_.joinable()) return reject("stop acquisition before reconnecting");
    if (generator_may_be_active()) return reject("stop the generator before reconnecting");
    release_generator_device();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::configure_history(std::uint64_t bytes) {
    std::lock_guard lock(mutex_);
    refresh();
    if (bytes > 512u * 1024 * 1024) return reject("history_bytes requires bytes from 0 to 512 MiB");
    if (history_budget_ != bytes || preview_.history.status().budget != bytes) {
        preview_.history.reset(static_cast<std::size_t>(bytes));
        history_budget_ = static_cast<std::size_t>(bytes);
    }
    return status_locked();
}

api::HistoryStatus AcquisitionSession::history_status() {
    std::lock_guard lock(mutex_);
    return status_locked().history;
}

rpc::Result<api::HistoryPage> AcquisitionSession::history_block(const api::HistoryBlockRequest& r) {
    if (r.channel < 1 || r.channel > 8) return reject("history query requires channel 1..8");
    const auto ch = static_cast<std::size_t>(r.channel - 1);
    const auto range = preview_.history.share_range(r.generation, r.sequence, 1);
    if (!range || !range->front()) return reject("history block no longer available");
    const auto& batch = *range->front();
    if (r.offset >= batch.sample_count(ch)) return reject("history channel or offset outside block");
    return history_page(batch, ch, r.offset, api::history_page_points);
}

rpc::Result<api::HistoryRange> AcquisitionSession::history_range(const api::HistoryRangeRequest& r) {
    if (r.channel < 1 || r.channel > 8) return reject("history query requires channel 1..8");
    if (r.blocks < 1 || r.blocks > AcquisitionHistory::max_query_blocks)
        return reject("history_range requires a block count from 1 to " +
                      std::to_string(AcquisitionHistory::max_query_blocks));
    const auto requested = r.page_points.value_or(api::history_page_points);
    if (requested > api::history_page_points)
        return reject("history_range page_points must be from 0 to " + std::to_string(api::history_page_points));
    bool triggered;
    {
        std::lock_guard lock(mutex_);
        triggered = history_triggered_;
    }
    const auto ch = static_cast<std::size_t>(r.channel - 1);
    const auto range = preview_.history.share_range(r.generation, r.sequence, r.blocks);
    if (!range) return reject("invalid history generation or sequence range");
    // Each point costs 4 bytes of float32 and 2 of raw16; keep room for metadata.
    const auto page_points = static_cast<std::uint32_t>(std::min<std::size_t>(
        requested, (rpc::max_payload_size / range->size() - 1024) / 6));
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
        if (block->has_gap_before()) boundary = B::AcquisitionGap;
        else if (!previous) boundary = index == 0 ? B::RangeStart : B::UnavailableBefore;
        else if (block->session_id != previous->session_id) boundary = B::SessionChange;
        else if (!same_channel_configuration(*previous, *block, ch) || block->source != previous->source)
            boundary = B::ConfigurationChange;
        else if (triggered) boundary = B::TriggeredWindow;
        else if (previous->channels[ch].size() == previous->sample_count(ch) &&
                 block->channels[ch].size() == block->sample_count(ch) &&
                 contiguous_sample_batches(*previous, *block, ch))
            boundary = B::Contiguous;
        span.boundary_before = boundary;
        span.page = history_page(*block, ch, 0, page_points);
        result.spans.push_back(std::move(span));
        previous = &*block;
    }
    return result;
}

api::RecordingReport AcquisitionSession::recording_report() {
    std::lock_guard lock(mutex_);
    refresh();
    api::RecordingReport r;
    r.status = status_locked();
    const auto d = preview_.recording_diagnostics();
    r.peak_queue_blocks = d.peak_queue_blocks;
    r.rejected_blocks = d.rejected_blocks;
    r.abandoned_blocks = d.abandoned_blocks;
    r.sequence_gaps = d.sequence_gaps;
    r.flagged_overruns = d.flagged_overruns;
    r.unpublished_usb_bytes = d.unpublished_usb_bytes;
    r.preview_dropped_frames = d.preview_dropped_frames;
    r.in_flight_bytes = d.in_flight_bytes;
    r.peak_in_flight_bytes = d.peak_in_flight_bytes;
    const bool live = worker_.joinable();
    r.retained_queue_bytes = live ? d.retained_queue_bytes : 0;
    r.last_retained_queue_bytes = live ? 0 : d.retained_queue_bytes;
    r.queue_capacity = d.queue_capacity;
    r.max_write_ns = d.max_write_ns;
    r.max_flush_ns = d.max_flush_ns;
    r.flush_ms = d.flush_ms;
    r.max_queue_wait_ns = d.max_queue_wait_ns;
    r.max_rotation_ns = d.max_rotation_ns;
    r.occupied_queue_blocks = d.occupied_queue_blocks;
    r.overflow_policy = d.overflow_policy;
    if (state_ == State::Error || state_ == State::Finished) {
        r.writer_accepted_blocks = d.writer_accepted_blocks;
        r.unconfirmed_blocks = d.writer_accepted_blocks - preview_.blocks.load();
        r.cancelled_window_bytes = d.cancelled_window_bytes;
    }
    return r;
}

// ---- generator ---------------------------------------------------------------

core::IDevice* AcquisitionSession::generator_device(std::string& error) {
    if (worker_.joinable()) {
        error = "stop acquisition before accessing the generator";
        return nullptr;
    }
    if (!idle_device_) {
        if (config_.device == api::Device::Usb) idle_device_ = std::make_unique<backends::UsbDevice>();
        else idle_device_ = std::make_unique<backends::SimulatedDevice>();
        if (auto opened = idle_device_->open(); !opened) {
            error = device_error("failed to open device: ", opened.error());
            idle_device_.reset();
            return nullptr;
        }
    }
    return idle_device_.get();
}

void AcquisitionSession::release_generator_device() {
    if (idle_device_) {
        idle_device_->close();
        idle_device_.reset();
    }
    generator_.configured = false;
    generator_.points = 0;
    generator_.period_us = 0;
    generator_pattern_.clear();
    generator_.origin = api::GeneratorOrigin::Unknown;
    generator_.error.clear();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::generator_failure(std::string message) {
    generator_.origin = api::GeneratorOrigin::Unknown;
    generator_.error = message;
    return reject(std::move(message));
}

rpc::Result<api::ServiceStatus> AcquisitionSession::configure_generator(const api::GeneratorConfig& c) {
    std::lock_guard lock(mutex_);
    refresh();
    if (generator_.output_uncertain) return reject("confirm generator stop before configuring");
    if (c.period_us < 1 || c.pattern.empty() || c.pattern.size() > protocol::DigitalPattern::editor_position_limit)
        return generator_failure("invalid generator configuration parameters");
    std::string error;
    auto* device = generator_device(error);
    if (!device) return generator_failure(error);
    if (auto configured = device->configure_generator(c.period_us, c.pattern); !configured) {
        generator_.configured = false;
        return generator_failure(device_error("configure failed: ", configured.error()));
    }
    generator_.period_us = c.period_us;
    generator_.points = static_cast<std::uint32_t>(c.pattern.size());
    generator_pattern_ = c.pattern;
    generator_.configured = true;
    generator_.origin = api::GeneratorOrigin::InferredConfirmed;
    generator_.error.clear();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::start_generator() {
    std::lock_guard lock(mutex_);
    refresh();
    if (generator_.output_uncertain) return reject("confirm generator stop before starting");
    if (!generator_.configured) return reject("configure the generator before starting");
    std::string error;
    auto* device = generator_device(error);
    if (!device) return generator_failure(error);
    if (auto started = device->start_generator(); !started) {
        generator_.output_uncertain = true;
        return generator_failure(device_error("start failed: ", started.error()));
    }
    generator_.running = true;
    generator_.origin = api::GeneratorOrigin::InferredConfirmed;
    generator_.error.clear();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::stop_generator() {
    std::lock_guard lock(mutex_);
    refresh();
    if (idle_device_ && !idle_device_->is_connected()) release_generator_device();
    std::string error;
    auto* device = generator_device(error);
    if (!device) return generator_failure(error);
    if (auto stopped = device->stop_generator(); !stopped) {
        generator_.output_uncertain = true;
        return generator_failure(device_error("stop failed: ", stopped.error()));
    }
    generator_.running = false;
    generator_.output_uncertain = false;
    generator_.origin = api::GeneratorOrigin::InferredConfirmed;
    generator_.error.clear();
    return status_locked();
}

rpc::Result<api::GeneratorReadback> AcquisitionSession::readback_generator() {
    std::lock_guard lock(mutex_);
    refresh();
    if (generator_.output_uncertain) return reject("confirm generator stop before readback");
    std::string error;
    auto* device = generator_device(error);
    if (!device) {
        generator_.origin = api::GeneratorOrigin::Unknown;
        generator_.error = error;
        return reject(error);
    }
    auto pattern = device->readback_generator_pattern();
    if (!pattern) {
        if (pattern.error() == core::DeviceError::NotSupported) return api::GeneratorReadback{status_locked(), false, {}};
        generator_.origin = api::GeneratorOrigin::Unknown;
        generator_.error = device_error("readback failed: ", pattern.error());
        return reject(generator_.error);
    }
    if (generator_pattern_ != *pattern) generator_.configured = false;
    generator_pattern_ = std::move(*pattern);
    generator_.points = static_cast<std::uint32_t>(generator_pattern_.size());
    generator_.origin = api::GeneratorOrigin::DeviceReported;
    generator_.error.clear();
    return api::GeneratorReadback{status_locked(), true, generator_pattern_};
}

AcquisitionSession::PreviewSource AcquisitionSession::preview_source() {
    std::lock_guard lock(mutex_);
    return {preview_.snapshot(), history_triggered_};
}

std::string AcquisitionSession::shutdown() {
    std::lock_guard lock(mutex_);
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
        last_error_ = worker_error_;
        done_ = false;
    }
    if (idle_device_) {
        idle_device_->close();
        idle_device_.reset();
    }
    return last_error_;
}

} // namespace hantek::service
