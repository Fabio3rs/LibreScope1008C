#include "acquisition_session.hpp"

#include "hantek/backends/simulated_device.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/service/acquisition_options.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "hantek/service/usb_calibration.hpp"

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

} // namespace

AcquisitionSession::AcquisitionSession(std::filesystem::path recording_directory)
    : directory_(std::move(recording_directory)),
      channel_rate_hz_(core::aggregate_sample_rate_hz(core::selectable_sample_rates[config_.rate])) {}

AcquisitionSession::~AcquisitionSession() { (void)shutdown(); }

void AcquisitionSession::refresh_calibration() {
    using namespace std::chrono_literals;
    if (!calibration_result_.valid() || calibration_result_.wait_for(0s) != std::future_status::ready) {
        return;
    }
    calibration_worker_.join();
    calibration_status_.error = calibration_result_.get();
    calibration_status_.busy = false;
    calibration_status_.saved = calibration_status_.error.empty();
}

api::UsbCalibrationStatus AcquisitionSession::usb_calibration_status(const std::string& cancel_output) {
    std::scoped_lock lock(mutex_);
    refresh_calibration();
    if (!cancel_output.empty() && calibration_status_.output == cancel_output && calibration_worker_.joinable()) {
        calibration_worker_.request_stop();
    }
    return calibration_status_;
}

rpc::Result<api::UsbCalibrationStatus> AcquisitionSession::measure_usb_calibration(api::UsbCalibrationRequest request) {
    std::scoped_lock lock(mutex_);
    refresh();
    if (worker_.joinable() || calibration_status_.busy || generator_may_be_active()) {
        return reject("Pare a aquisição ou o gerador antes de calibrar.");
    }
    const auto output = argument_path(request.output);
    const auto input = argument_path(request.input);
    if (!output.is_absolute() || request.output.find(char{}) != std::string::npos ||
        (!request.input.empty() && (!input.is_absolute() || request.input.find(char{}) != std::string::npos)) ||
        (request.channel && request.input.empty())) {
        return reject("Informe os caminhos dos perfis de calibração.");
    }
    std::error_code path_error;
    if (std::filesystem::exists(output, path_error) || path_error) {
        return reject("Escolha um arquivo de destino novo.");
    }
    release_generator_device();
    const auto output_id = request.output;
    std::packaged_task<std::string(std::stop_token)> task(
        [request = std::move(request), input, output](std::stop_token stop) -> std::string {
            try {
                using Device = backends::UsbDevice;
                std::optional<Device::Calibration> profile;
                if (!input.empty()) {
                    auto loaded = read_usb_calibration(input);
                    if (!loaded) {
                        return loaded.error();
                    }
                    profile = std::move(*loaded);
                }
                Device device;
                const auto opened = request.check_temperature ? device.open_for_diagnostics() : device.open();
                if (!opened) {
                    return std::string(core::to_string(opened.error()));
                }
                if (request.check_temperature) {
                    if (!profile || !profile->zero_temperature || !profile->zero_timestamp) {
                        return "Perfil sem temperatura de referência do zero.";
                    }
                    if (const auto selected = device.set_calibration(*profile); !selected) {
                        return std::string(core::to_string(selected.error()));
                    }
                    const auto temperature = device.read_temperature();
                    if (!temperature) {
                        return "Leitura de temperatura indisponível.";
                    }
                    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                    const auto delta = std::abs(*temperature - *profile->zero_temperature);
                    if (delta >= 2.0 || (delta >= 1.0 && now - profile->zero_timestamp > 120)) {
                        return "A temperatura mudou. Considere reajustar o zero.";
                    }
                    return "Temperatura próxima à referência do zero.";
                }
                if (request.channel) {
                    const auto result = device.calibrate_point(*profile, static_cast<uint8_t>(request.channel - 1),
                        static_cast<core::VoltageRange>(request.range), request.volts, stop);
                    if (!result) {
                        return std::string(core::to_string(result.error()));
                    }
                } else {
                    auto zero = device.calibrate_zero(stop);
                    if (!zero) {
                        return std::string(core::to_string(zero.error()));
                    }
                    if (profile) {
                        if (profile->device_id != zero->device_id) {
                            return "O perfil pertence a outro aparelho.";
                        }
                        profile->zero = zero->zero;
                    } else {
                        profile = std::move(*zero);
                    }
                    const auto temperature = device.read_temperature();
                    profile->zero_temperature = temperature ? std::optional(*temperature) : std::nullopt;
                    profile->zero_timestamp = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                }
                if (stop.stop_requested()) {
                    return "Calibração cancelada.";
                }
                const auto saved = write_usb_calibration(output, *profile);
                return saved ? std::string{} : saved.error();
            } catch (const std::exception& error) {
                return error.what();
            }
        });
    calibration_result_ = task.get_future();
    calibration_worker_ = std::jthread([task = std::move(task)](std::stop_token stop) mutable { task(stop); });
    calibration_status_ = {.busy = true, .saved = false, .error = {}, .output = output_id};
    return calibration_status_;
}

void AcquisitionSession::refresh() {
    refresh_calibration();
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
        if (cancel_pending_) {
            single_mode_ = false;
        }
        cancel_pending_ = false;
        return;
    }
    if (state_ == State::Stopping || !worker_.joinable()) {
        return;
    }
    const auto preview_state = preview_.get_state();
    if (state_ == State::Starting) {
        if (single_mode_) {
            state_ = State::Armed;
        } else if (preview_.recording) {
            state_ = State::Recording;
        } else {
            state_ = preview_state == Preview::State::Armed ? State::Armed
                                                            : State::Acquiring;
        }
        return;
    }
    if (single_mode_ && preview_state == Preview::State::Completed) {
        state_ = State::Stopping;
    } else if (single_mode_ && preview_state == Preview::State::Armed) {
        state_ = State::Armed;
    } else if (preview_.recording) {
        state_ = State::Recording;
    } else {
        state_ = preview_state == Preview::State::Armed ? State::Armed
                                                        : State::Acquiring;
    }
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
        if (gaps.last_host_recovery_ns) {
            s.gaps.host_recovery_ns = *gaps.last_host_recovery_ns;
        }
    }
    if (const auto &cause =
            gaps.pending ? gaps.pending_usb_cause : gaps.last_usb_cause) {
        s.gaps.usb_cause =
            api::UsbGapCause{cause->error, cause->opcode, cause->inbound};
    }
    s.generator = generator_;
    s.generator.points = static_cast<std::uint32_t>(generator_.points);
    return s;
}

api::ServiceStatus AcquisitionSession::status() {
    std::scoped_lock lock(mutex_);
    refresh();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::configure(const api::AcquisitionConfig& c) {
    std::scoped_lock lock(mutex_);
    refresh();
    if (calibration_status_.busy) {
        return reject("calibration in progress");
    }
    if (worker_.joinable()) {
        return reject("acquisition in progress");
    }
    const bool usb = c.device == api::Device::Usb;
    const bool triggered = c.mode == core::AcquisitionMode::Triggered;
    const bool triggered_usb = usb && triggered;
    if (c.rate >= core::selectable_sample_rates.size() || c.channel_mask == 0 ||
        (c.storage == api::Storage::Raw && !usb)) {
        return reject("invalid acquisition configuration");
    }
    const auto code = core::selectable_sample_rates[c.rate];
    if ((usb && !protocol::supports_usb_rate(c.mode, code)) ||
        (!usb && (c.mode == core::AcquisitionMode::Scan ||
                  code == core::SampleRateCode::Rate_Roll))) {
        return reject("unsupported rate or mode for selected device");
    }
    if (c.single.value_or(false) && !triggered) {
        return reject("Single requires Triggered acquisition");
    }
    if (c.trigger && !triggered_usb) {
        return reject("trigger settings require USB triggered acquisition");
    }
    const auto trigger = triggered_usb ? c.trigger.value_or(api::TriggerSettings{}) : api::TriggerSettings{};
    if (trigger.pre_trigger_percent > api::TriggerSettings::MAX_PRE_TRIGGER_PERCENT ||
        (c.rate == 0 && trigger.pre_trigger_percent != protocol::PEAK_RATE_PRE_TRIGGER_PERCENT)) {
        return reject(
            "pre_trigger_percent requires an integer 0..100, or 50 at rate 0");
    }
    const auto active = [&](std::size_t ch) {
        return (c.channel_mask >> ch) & 1U;
    };
    if (trigger.channel > api::ANALOG_CHANNEL_SLOTS ||
        (trigger.channel && !active(trigger.channel - 1U))) {
        return reject("trigger_channel requires an active USB triggered input from 1 to 8");
    }
    for (std::size_t ch = 0; ch < api::ANALOG_CHANNEL_SLOTS; ++ch) {
        if (c.ranges[ch] != core::VoltageRange::Range_20V &&
            (!usb || !active(ch))) {
            return reject("channel ranges require active USB inputs");
        }
        if (c.probes[ch] != calibration::ProbeType::Voltage1X && !active(ch)) {
            return reject("channel probes require active inputs");
        }
    }
    if (c.invert_mask & ~c.channel_mask) {
        return reject("channel inverts require active inputs");
    }
    const int source_channel = trigger.channel ? trigger.channel : std::countr_zero(c.channel_mask) + 1;
    core::ChannelConfig trigger_input;
    trigger_input.range = c.ranges[static_cast<std::size_t>(source_channel - 1)];
    trigger_input.probe_attenuation = static_cast<float>(
        calibration::get_standard_probe(c.probes[static_cast<std::size_t>(source_channel - 1)]).scale_factor);
    const bool source_inverted = (c.invert_mask >> (source_channel - 1)) & 1U;
    const auto level = static_cast<float>(source_inverted ? -trigger.level_volts : trigger.level_volts);
    const auto edge = static_cast<core::TriggerSlope>(trigger.edge);
    core::ChannelTransform orientation{};
    orientation.inverted = source_inverted;
    const auto effective_edge = protocol::effective_trigger_slope(orientation, edge);
    const auto trigger_code = usb_calibration_ && triggered_usb
        ? protocol::trigger_level_code(
            usb_calibration_->transform(trigger_input, static_cast<uint8_t>(source_channel - 1)), level,
            effective_edge)
        : protocol::trigger_level_code(trigger_input, level);
    if (triggered_usb &&
        (!std::isfinite(trigger.level_volts) ||
         std::abs(trigger.level_volts) > std::numeric_limits<float>::max() ||
         !trigger_code)) {
        return reject(
            "trigger_level_volts must lie within the trigger input range");
    }
    const auto device = std::string(api::to_string(c.device));
    const auto configured_rate = configured_channel_rate_hz(device, c.mode, code,
                                                             static_cast<std::uint8_t>(std::popcount(c.channel_mask)));
    if (c.sim_ch1_hz &&
        (usb || !active(0) ||
         !(*c.sim_ch1_hz > 0 && *c.sim_ch1_hz < configured_rate / 2))) {
        return reject("sim_ch1_hz requires simulated CH1 and a positive frequency below Nyquist");
    }
    if (c.device != config_.device && generator_may_be_active()) {
        return reject("stop the generator before changing device");
    }
    if (c.history_bytes && *c.history_bytes > MAX_HISTORY_BYTES) {
        return reject("history_bytes requires bytes from 0 to 512 MiB");
    }

    if (c.history_bytes) {
        history_budget_ = static_cast<std::size_t>(*c.history_bytes);
    }
    if (c.device != config_.device) {
        release_generator_device();
    }
    config_ = c;
    config_.trigger = triggered_usb ? std::optional{trigger} : std::nullopt;
    config_.history_bytes.reset();
    config_.record.reset();
    config_.single.reset();
    channel_rate_hz_ = configured_rate;
    if (c.record) {
        record_enabled_ = *c.record;
    }
    if (!triggered) {
        single_mode_ = false;
    } else if (c.single) {
        single_mode_ = *c.single;
    } else if (trigger.mode == api::TriggerMode::Single) {
        single_mode_ = true;
    }
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::set_usb_calibration(const std::string& path) {
    std::optional<calibration::UsbProfile> selected;
    if (!path.empty()) {
        if (path.find('\0') != std::string::npos || !argument_path(path).is_absolute()) {
            return reject("USB calibration requires an absolute profile path");
        }
        auto profile = read_usb_calibration(argument_path(path));
        if (!profile) {
            return reject(profile.error());
        }
        selected = std::move(*profile);
    }
    std::scoped_lock lock(mutex_);
    refresh();
    if (calibration_status_.busy) {
        return reject("calibration in progress");
    }
    if (worker_.joinable()) {
        return reject("acquisition in progress");
    }
    usb_calibration_ = std::move(selected);
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::prepare_usb_calibration() {
    std::scoped_lock lock(mutex_);
    refresh();
    if (worker_.joinable() || calibration_status_.busy) {
        return reject("stop acquisition or calibration first");
    }
    if (config_.device == api::Device::Usb) {
        if (generator_may_be_active()) {
            return reject("confirm generator stop before calibrating");
        }
        release_generator_device();
    }
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::start(const api::StartRequest& request, std::string_view directory) {
    std::scoped_lock lock(mutex_);
    refresh();
    if (calibration_status_.busy) {
        return reject("calibration in progress");
    }
    if (worker_.joinable()) {
        return reject("acquisition in progress");
    }
    if (generator_may_be_active()) {
        return reject("stop the generator before starting acquisition");
    }
    const auto& o = request.recording;
    const bool recording = request.record.value_or(record_enabled_);
    if ((o.rotate_bytes && (!recording || *o.rotate_bytes == 0)) ||
        (o.rotate_seconds && (!recording || *o.rotate_seconds == 0))) {
        return reject(
            "rotation limits require recording and positive integer values");
    }
    if (o.disk_reserve_bytes && !recording) {
        return reject("disk_reserve_bytes requires recording");
    }
    if (o.queue_blocks &&
        (!recording ||
         *o.queue_blocks < recording::RecordingQueue::min_capacity ||
         *o.queue_blocks > recording::RecordingQueue::max_capacity_limit)) {
        return reject("queue_blocks requires recording and an integer between 2 and 4096");
    }
    if (o.flush_ms &&
        (!recording || *o.flush_ms == 0 || *o.flush_ms > AcquisitionOptions::MAX_RECORDING_FLUSH_MS)) {
        return reject(
            "flush_ms requires recording and an integer between 1 and 60000");
    }
    if (o.queue_policy != api::QueuePolicy::Default && !recording) {
        return reject(
            "queue_policy requires recording and one of stop, drop, or block");
    }
    if (o.sync_on_close && !recording) {
        return reject("sync_on_close requires an enabled recording");
    }
    const bool requested_single = request.single.value_or(
        config_.trigger && config_.trigger->mode == api::TriggerMode::Single);
    if (requested_single && config_.mode != core::AcquisitionMode::Triggered) {
        return reject("Single requires Triggered acquisition");
    }
    auto destination = directory_;
    if (!directory.empty()) {
        if (!recording || directory.find('\0') != std::string_view::npos) {
            return reject("Pasta de gravação inválida");
        }
        try {
            destination = std::filesystem::path(std::u8string(directory.begin(), directory.end()));
            std::error_code error;
            if (!destination.is_absolute() ||
                !std::filesystem::is_directory(destination, error)) {
                return reject(
                    "A pasta de gravação não existe ou está inacessível");
            }
            core::StagedOutput probe;
            if (!probe.prepare(destination / ".librescope-write-test", true)) {
                return reject("Sem permissão para gravar na pasta escolhida");
            }
        } catch (const std::exception&) {
            return reject("Não foi possível acessar a pasta de gravação");
        }
    }
    single_mode_ = requested_single;
    record_enabled_ = recording;
    return start_worker(o, destination);
}

rpc::Result<api::ServiceStatus> AcquisitionSession::start_worker(
    const api::RecordingOptions& o, const std::filesystem::path& directory) {
    release_generator_device();
    std::string output;
    sync_on_close_ = o.sync_on_close;
    manifest_.clear();
    if (record_enabled_) {
        std::random_device random;
        std::ostringstream name;
        name << "capture-" << std::hex << random() << '-' << random() << '-' << random() << ".lsrec";
        const auto path = (directory / name.str()).u8string();
        output.assign(path.begin(), path.end());
        file_ = output;
        if (o.rotate_bytes || o.rotate_seconds || o.disk_reserve_bytes) {
            manifest_ = output + ".manifest.json";
        }
        if (o.rotate_bytes || o.rotate_seconds) {
            file_.insert(file_.size() - std::string_view(".lsrec").size(),
                         "_part0001");
        }
    } else {
        file_.clear();
    }

    // The same run as the headless CLI, with options built from the confirmed
    // configuration instead of command-line strings.
    AcquisitionOptions run;
    run.device_type = std::string(api::to_string(config_.device));
    if (config_.device == api::Device::Usb) {
        run.usb_calibration = usb_calibration_;
    }
    run.storage = config_.storage == api::Storage::Raw ? recording::SampleStorageFormat::RawAdc12_Int16
                                                       : recording::SampleStorageFormat::Float32_Volts;
    run.acq_mode_str = std::string(api::mode_name(config_.mode));
    run.rate_code = core::selectable_sample_rates[config_.rate];
    run.rate_specified = true;
    run.channel_mask = config_.channel_mask;
    run.duration_sec = 0;
    run.sim_ch1_hz = config_.sim_ch1_hz;
    run.record = record_enabled_;
    if (record_enabled_) {
        run.verify_after_run = true;
        run.output_path = output;
        run.rotate_bytes = o.rotate_bytes.value_or(0);
        run.rotate_seconds = o.rotate_seconds.value_or(0);
        run.disk_reserve_bytes = o.disk_reserve_bytes;
        run.sync_on_close = o.sync_on_close;
        if (o.queue_blocks) {
            run.queue_blocks = *o.queue_blocks;
        }
        if (o.flush_ms) {
            run.flush_ms = *o.flush_ms;
        }
        if (o.queue_policy == api::QueuePolicy::Drop) {
            run.queue_policy = recording::QueueOverflowPolicy::DropAndRecordGap;
        }
        if (o.queue_policy == api::QueuePolicy::Block) {
            run.queue_policy = recording::QueueOverflowPolicy::BlockProducer;
        }
    }
    run.single_mode = single_mode_;
    if (const auto& t = config_.trigger) {
        run.trigger = single_mode_ || t->mode != api::TriggerMode::Auto ? "normal" : "auto";
        run.trigger_edge = t->edge == api::TriggerEdge::Falling ? core::TriggerSlope::Falling : core::TriggerSlope::Rising;
        run.pre_trigger = t->pre_trigger_percent;
        run.trigger_level = static_cast<float>(t->level_volts);
        if (t->channel) {
            run.trigger_channel = t->channel;
        }
    }
    static_assert(AcquisitionOptions::CHANNEL_SLOTS == api::ANALOG_CHANNEL_SLOTS);
    for (std::size_t ch = 0; ch < config_.ranges.size(); ++ch) {
        if (config_.ranges[ch] != core::VoltageRange::Range_20V) {
            run.channel_settings[ch].range = config_.ranges[ch];
            run.ranges_specified |= static_cast<uint8_t>(1U << ch);
        }
        if (config_.probes[ch] != calibration::ProbeType::Voltage1X) {
            const auto spec = calibration::get_standard_probe(config_.probes[ch]);
            run.channel_settings[ch].probe_attenuation = static_cast<float>(spec.scale_factor);
            run.probe_units[ch] = spec.unit;
        }
    }
    run.inverted_channels_mask = config_.invert_mask;

    preview_.reset();
    history_triggered_ = config_.mode == core::AcquisitionMode::Triggered;
    preview_.history.reset(history_budget_);
    preview_.blocks = 0;
    preview_.recording = record_enabled_;
    preview_.is_single = single_mode_;
    if (single_mode_) {
        preview_.set_state(Preview::State::Armed);
    }
    worker_error_.clear();
    last_error_.clear();
    state_ = single_mode_ ? State::Armed : (record_enabled_ ? State::Starting : State::Acquiring);

    worker_ = std::jthread([this, run = std::move(run)](std::stop_token stop) mutable {
        std::atomic_bool running{true};
        std::ostringstream errors;
        try {
            if (run_acquisition(std::move(run), running, &preview_, errors, stop)) {
                worker_error_ = errors.str();
                worker_error_.erase(worker_error_.find_last_not_of(" \r\n\t") + 1);
                if (worker_error_.empty()) {
                    worker_error_ = "acquisition error";
                }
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
    std::scoped_lock lock(mutex_);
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
    std::scoped_lock lock(mutex_);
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
    std::scoped_lock lock(mutex_);
    refresh();
    if (worker_.joinable() || calibration_status_.busy) {
        return reject("stop acquisition or calibration before reconnecting");
    }
    if (generator_may_be_active()) {
        return reject("stop the generator before reconnecting");
    }
    release_generator_device();
    return status_locked();
}

rpc::Result<api::ServiceStatus> AcquisitionSession::configure_history(std::uint64_t bytes) {
    std::scoped_lock lock(mutex_);
    refresh();
    if (bytes > MAX_HISTORY_BYTES) {
        return reject("history_bytes requires bytes from 0 to 512 MiB");
    }
    if (history_budget_ != bytes || preview_.history.status().budget != bytes) {
        preview_.history.reset(static_cast<std::size_t>(bytes));
        history_budget_ = static_cast<std::size_t>(bytes);
    }
    return status_locked();
}

api::RecordingReport AcquisitionSession::recording_report() {
    std::scoped_lock lock(mutex_);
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

AcquisitionSession::PreviewSource AcquisitionSession::preview_source() {
    std::scoped_lock lock(mutex_);
    return {preview_.snapshot(), history_triggered_};
}

std::string AcquisitionSession::shutdown() {
    std::scoped_lock lock(mutex_);
    if (calibration_worker_.joinable()) {
        calibration_worker_.request_stop();
        calibration_worker_.join();
        calibration_status_.busy = false;
        calibration_result_ = {};
    }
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
