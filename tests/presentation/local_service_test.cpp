#include <gtest/gtest.h>
#include "hantek/presentation/acquisition_client.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/service/socket_name.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QtEndian>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLocale>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <array>
#include <iostream>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace api = hantek::service::api;
namespace rpc = hantek::rpc;


namespace {
constexpr int DEFAULT_TEST_WAIT_MS = 6000;

void require(bool value, const char* detail) {
    if (!value) {
        throw std::runtime_error(detail);
    }
}

template<typename Fn>
bool poll(Fn check, int ms = DEFAULT_TEST_WAIT_MS) {
    constexpr int CONDITION_POLL_INTERVAL_MS = 20;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents();
        if (check()) {
            return true;
        }
        QThread::msleep(CONDITION_POLL_INTERVAL_MS);
    }
    return false;
}

// A user-space stand-in for the service: decodes the viewer's requests and
// answers with hand-built typed frames.
struct FakeService {
    QLocalSocket* peer{};
    rpc::FrameAssembler assembler;
    struct Request {
        std::uint32_t id;
        std::uint32_t request_id;
        rpc::Bytes payload;
    };
    std::vector<Request> received;

    bool pump() {
        if (peer->bytesAvailable()) {
            const auto bytes = peer->readAll();
            assembler.feed(bytes.constData(), static_cast<std::size_t>(bytes.size()));
            while (auto frame = assembler.next()) {
                received.push_back(
                    {frame->header.id, frame->header.request_id,
                     rpc::Bytes(frame->payload.begin(), frame->payload.end())});
            }
        }
        return !received.empty();
    }
    std::optional<Request> next(int ms = DEFAULT_TEST_WAIT_MS) {
        if (!poll([&] { return pump(); }, ms)) {
            return std::nullopt;
        }
        auto request = received.front();
        received.erase(received.begin());
        return request;
    }
    static constexpr int IDLE_OBSERVATION_MS = 300;
    bool idle(int ms = IDLE_OBSERVATION_MS) {
        constexpr int UNEXPECTED_REQUEST_POLL_INTERVAL_MS = 10;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QCoreApplication::processEvents();
            if (pump()) {
                return false;
            }
            QThread::msleep(UNEXPECTED_REQUEST_POLL_INTERVAL_MS);
        }
        return true;
    }
    template <class T> void send(rpc::MessageKind kind, std::uint32_t id, std::uint32_t request_id, const T& body,
                                 std::uint16_t flags = 0) {
        rpc::Bytes out;
        rpc::append_message(out, kind, id, request_id, body, flags);
        peer->write(reinterpret_cast<const char*>(out.data()), static_cast<qint64>(out.size()));
        peer->flush();
    }
    template <class T> void reply(const Request& request, const T& body) {
        send(rpc::MessageKind::Response, request.id, request.request_id, body);
    }
    void reject(const Request& request, std::string message) {
        send(rpc::MessageKind::Response, request.id, request.request_id,
             rpc::RpcError{rpc::ErrorCode::Rejected, std::move(message)}, rpc::FrameFlags::Error);
    }
    void status(const api::ServiceStatus& status) {
        send(rpc::MessageKind::Event, api::StatusChanged::id, 0, status);
    }
    void preview(const api::PreviewFrame& frame) {
        send(rpc::MessageKind::Event, api::PreviewEvent::id, 0, frame);
    }
};

api::PreviewFrame trace_frame(std::uint64_t revision, std::vector<float> ch1) {
    api::PreviewFrame frame;
    frame.revision = revision;
    frame.has_data = true;
    frame.channels[0].display = std::move(ch1);
    return frame;
}

} // namespace

TEST(LocalServiceTest, RoundTripAndLimits) {

    if (!hantek::service::socket_name("../escape").isEmpty() ||
        !hantek::service::socket_name("service\n").isEmpty()) {
        FAIL() << "exit code 1";
    }
    QTemporaryDir dir;
    if (!dir.isValid()) {
        FAIL() << "exit code 2";
    }
#ifndef Q_OS_WIN
    // Unix-domain socket paths have a small length limit.
    QTemporaryDir runtime("/tmp/ls-runtime-XXXXXX");
    if (!runtime.isValid() || !qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()))) {
        std::cerr << "could not create a private socket directory\n";
        FAIL() << "exit code 2";
    }
#endif
    const auto name = "ls-test-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QProcess daemon;
    daemon.setProcessChannelMode(QProcess::MergedChannels);
    const auto output = dir.filePath("sessions");
    if (!QDir().mkpath(output)) {
        FAIL() << "exit code 2";
    }
    daemon.start(QString::fromUtf8(LIBRESCOPE_TEST_ACQD_PATH), {"--serve", name, output});
    hantek::presentation::AcquisitionClient client;
    try {
        constexpr int DAEMON_START_TIMEOUT_MS = 5000;
        constexpr int CLIENT_CONNECT_ATTEMPT_TIMEOUT_MS = 100;
        require(daemon.waitForStarted(DAEMON_START_TIMEOUT_MS), "daemon startup failed");
        require(poll([&] {
                    if (!client.is_connected()) {
                        client.connect_to(hantek::service::socket_name(name));
                    }
                    return client.is_connected() || client.wait_connected(CLIENT_CONNECT_ATTEMPT_TIMEOUT_MS);
                }),
                "daemon unavailable");
        const auto status = [&] {
            auto reply = client.call_sync<api::GetStatus>({});
            require(reply.has_value(), "status failed");
            return *reply;
        };
        const auto configure = [&](const api::AcquisitionConfig& c) { return client.call_sync<api::Configure>(c); };
        const auto start = [&](const api::StartRequest& r = {}) { return client.call_sync<api::Start>(r); };
        const auto stop = [&] { return client.call_sync<api::Stop>({}); };
        const auto history = [&] {
            auto reply = client.call_sync<api::GetHistory>({});
            require(reply.has_value(), "history failed");
            return *reply;
        };
        const auto recording = [&] {
            auto reply = client.call_sync<api::GetRecording>({});
            require(reply.has_value(), "recording report failed");
            return *reply;
        };
        const auto preview = [&](const api::PreviewRequest& r) {
            auto reply = client.call_sync<api::GetPreview>(r);
            require(reply.has_value(), "preview failed");
            return std::move(*reply);
        };
        const auto sim = [](std::uint8_t mask, std::uint8_t rate = 3,
                            hantek::core::AcquisitionMode mode = hantek::core::AcquisitionMode::Triggered) {
            api::AcquisitionConfig c;
            c.device = api::Device::Sim;
            c.mode = mode;
            c.rate = rate;
            c.channel_mask = mask;
            return c;
        };
        const auto usb = [](hantek::core::AcquisitionMode mode, std::uint8_t rate, std::uint8_t mask,
                            api::Storage storage = api::Storage::Volts) {
            api::AcquisitionConfig c;
            c.device = api::Device::Usb;
            c.mode = mode;
            c.rate = rate;
            c.channel_mask = mask;
            c.storage = storage;
            return c;
        };
        using Mode = hantek::core::AcquisitionMode;

        constexpr int UNSUPPORTED_RPC_VERSION = 99;
        api::HelloRequest future;
        future.min_version = future.max_version = UNSUPPORTED_RPC_VERSION;
        const auto hello = client.call_sync<api::Hello>(future);
        require(!hello && hello.error().code == rpc::ErrorCode::UnsupportedVersion, "unsupported version accepted");
        const auto supported = client.call_sync<api::Hello>(api::HelloRequest{});
        require(supported.has_value(), "handshake failed for the supported version");
        constexpr std::array expectedMethods{
            api::Hello::id, api::GetStatus::id, api::Configure::id,
            api::SetUsbCalibration::id, api::PrepareUsbCalibration::id, api::MeasureUsbCalibration::id,
            api::GetUsbCalibration::id, api::CancelUsbCalibration::id, api::Start::id,
            api::StartInDirectory::id, api::Stop::id, api::Cancel::id, api::Reconnect::id,
            api::GetRecording::id, api::GetPreview::id, api::Subscribe::id, api::Unsubscribe::id,
            api::ConfigureHistory::id, api::GetHistory::id, api::GetHistoryBlock::id,
            api::GetHistoryRange::id, api::ConfigureGenerator::id, api::StartGenerator::id,
            api::StopGenerator::id, api::ReadGenerator::id
        };
        constexpr std::array expectedEvents{api::StatusChanged::id, api::PreviewEvent::id};
        require(std::ranges::is_permutation(supported->methods, expectedMethods),
                "handshake advertised unexpected service methods");
        require(std::ranges::is_permutation(supported->events, expectedEvents),
                "handshake advertised unexpected service events");
        require(!configure(sim(0)), "empty channel mask accepted");
        const auto idle = status();
        require(idle.state == api::State::Idle, "expected idle");
        require(!idle.gaps.usb_cause, "idle service reported a USB interruption");
        constexpr int CH2_CH4_CH8_MASK = 138;
        constexpr int RETENTION_BUDGET_BYTES = 256 * 1024;
        auto sparse = sim(CH2_CH4_CH8_MASK);
        sparse.history_bytes = RETENTION_BUDGET_BYTES;
        const auto selected = configure(sparse);
        require(selected && std::popcount(selected->config.channel_mask) == 3 &&
                selected->config.channel_mask == CH2_CH4_CH8_MASK, "sparse channel mask lost");
        auto bad_profile = sim(1);
        bad_profile.probes[3] = hantek::calibration::ProbeType::Voltage10X;
        require(!configure(bad_profile) && status().config.channel_mask == CH2_CH4_CH8_MASK,
                "probe on an inactive input changed the confirmed configuration");
        const auto configured = [&](api::AcquisitionConfig c) { return configure(c).has_value(); };
        constexpr int SCAN_RATE_ID = 10;
        constexpr int ROLL_RATE_ID = 8;
        require(configured(usb(Mode::Scan, SCAN_RATE_ID, 1)) &&
                configured(usb(Mode::Roll, ROLL_RATE_ID, 1)), "valid continuous mode rejected");
        require(!configured(sim(1, SCAN_RATE_ID, Mode::Scan)) && !configured(usb(Mode::Scan, ROLL_RATE_ID, 1)) &&
                !configured(usb(Mode::Triggered, SCAN_RATE_ID, 1)) && !configured(usb(Mode::Roll, 3, 1)),
                "invalid mode/rate accepted");
        require(configured(sim(1)), "failed to restore simulation");
        auto level_request = usb(Mode::Triggered, 1, 10, api::Storage::Raw);
        level_request.ranges[1] = hantek::core::VoltageRange::Range_400mV;
        level_request.trigger = api::TriggerSettings{};
        level_request.trigger->level_volts = 1.0;
        require(!configure(level_request), "level outside implicit CH2 trigger range accepted");
        level_request.trigger->channel = 4;
        const auto level_ok = configure(level_request);
        require(level_ok && level_ok->config.trigger->level_volts == 1.0, "valid CH4 level rejected");
        level_request.trigger->level_volts = std::numeric_limits<double>::quiet_NaN();
        require(!configure(level_request) && status().config.trigger->level_volts == 1.0,
                "invalid level changed configured state");
        auto roll_level = usb(Mode::Roll, ROLL_RATE_ID, 10, api::Storage::Raw);
        roll_level.trigger = api::TriggerSettings{};
        require(!configure(roll_level), "Roll accepted trigger settings");
        require(configured(usb(Mode::Triggered, 1, 1)) && status().config.trigger->level_volts == 0,
                "omitted level did not reset to zero");
        require(configured(sim(1)), "failed to restore simulation after trigger tests");
        const auto refreshTimer = [](const hantek::presentation::OscilloscopeController& viewer) -> const QTimer* {
            for (const auto* timer : viewer.findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly)) {
                if (!timer->isSingleShot()) {
                    return timer;
                }
            }
            return nullptr;
        };
        QString file;
        hantek::service::api::HistoryPage page;
        constexpr int CH2_CH8_MASK = 130;
        constexpr int CH1_CH4_CH8_MASK = 137;
        constexpr int EXPECTED_PREVIEW_SAMPLES = 512;
        constexpr int EXPECTED_TRIGGERED_BLOCK_SAMPLES = 4000;
        {
            hantek::presentation::OscilloscopeController gui;
            gui.set_service_endpoint(name);
            constexpr int LOCAL_TRIGGER_CHANNEL_INDEX = 5;
            constexpr double LOCAL_TRIGGER_LEVEL_V = 1.5;
            gui.set_trigger_channel(LOCAL_TRIGGER_CHANNEL_INDEX);
            gui.set_trigger_level(LOCAL_TRIGGER_LEVEL_V);
            gui.set_mode(2);
            require(poll([&] { return gui.service_status() == "idle"; }), "GUI failed to attach");
            const auto* refresh = refreshTimer(gui);
            require(refresh && !refresh->isActive(), "attached GUI polls the service instead of subscribing");
            constexpr qint64 budget = 64 * 1024 * 1024;
            gui.set_history_budget_bytes(budget);
            require(poll([&] { return gui.history_budget_bytes() == budget; }), "GUI did not confirm remote history budget");
            const auto budgeted = history();
            require(budgeted.configured_budget_bytes == budget, "service did not apply the history budget");
            constexpr unsigned OVER_LIMIT_HISTORY_BYTES = 513U * 1024 * 1024;
            require(!client.call_sync<api::ConfigureHistory>(
                        api::HistoryBudget{OVER_LIMIT_HISTORY_BYTES}),
                    "service accepted a history budget above 512 MiB");
            const auto duplicate = client.call_sync<api::ConfigureHistory>(api::HistoryBudget{budget});
            require(duplicate && duplicate->history.generation == budgeted.generation, "unchanged budget reset the history");
            gui.set_history_budget_bytes(RETENTION_BUDGET_BYTES);
            require(poll([&] { return gui.history_budget_bytes() == RETENTION_BUDGET_BYTES; }), "GUI did not restore history budget");
            // An idle service has nothing new to say: no repeated status events.
            constexpr int HISTORY_UPDATE_SETTLE_MS = 400;
            constexpr int IDLE_STATUS_OBSERVATION_MS = 600;
            poll([] { return false; }, HISTORY_UPDATE_SETTLE_MS); // let the budget change settle
            int idleUpdates = 0;
            int historyUpdates = 0;
            const auto pollConnection = QObject::connect(&gui, &hantek::presentation::OscilloscopeController::serviceChanged,
                                                         &gui, [&] { ++idleUpdates; });
            const auto historyConnection = QObject::connect(&gui, &hantek::presentation::OscilloscopeController::historyTelemetryChanged,
                                                            &gui, [&] { ++historyUpdates; });
            idleUpdates = historyUpdates = 0;
            poll([] { return false; }, IDLE_STATUS_OBSERVATION_MS);
            require(idleUpdates == 0 && historyUpdates == 0, "an unchanged idle service resent its status");
            QObject::disconnect(pollConnection);
            QObject::disconnect(historyConnection);
            constexpr double REMOTE_TRIGGER_LEVEL_V = -0.25;
            constexpr int REMOTE_PRE_TRIGGER_PERCENT = 37;
            auto seeded = usb(Mode::Triggered, 1, CH2_CH4_CH8_MASK, api::Storage::Raw);
            seeded.ranges[1] = hantek::core::VoltageRange::Range_400mV;
            seeded.ranges[7] = hantek::core::VoltageRange::Range_2V5;
            seeded.trigger = api::TriggerSettings{api::TriggerMode::Normal, api::TriggerEdge::Falling, 8, REMOTE_TRIGGER_LEVEL_V, REMOTE_PRE_TRIGGER_PERCENT};
            require(configured(seeded), "failed to seed USB configuration");
            require(poll([&] { return gui.service_channel_mask() == CH2_CH4_CH8_MASK && gui.isChannelActive(7)
                                     && !gui.isChannelActive(0) && gui.trigger_level() == REMOTE_TRIGGER_LEVEL_V &&
                                     gui.trigger_channel() == 7 && gui.trigger_slope() == 1; }), "GUI did not follow remote trigger or mask");
            auto options = gui.serviceRateOptions("usb", "triggered");
            require(options.size() == 9 && options.front().toMap()["id"].toInt() == 1 &&
                    options[3].toMap()["hz"].toDouble() == 75000, "wrong USB timebases for 37% pre-trigger");
            auto roll = gui.serviceRateOptions("usb", "roll");
            require(roll.size() == 3 && roll.front().toMap()["id"].toInt() == 8 &&
                    roll.front().toMap()["hz"].toDouble() == 4012, "wrong Roll rates");
            auto scan = gui.serviceRateOptions("usb", "scan");
            require(std::abs(gui.usbChannelRate("triggered", 1, 31) - 800000.0 / 6) < 1e-6 &&
                    std::abs(gui.usbChannelRate("roll", 8, 137) - 802.4) < 1e-6,
                    "draft channel rate ignored physical scan width or Roll metadata");
            require(scan.size() == 1 && scan.front().toMap()["id"].toInt() == 10 &&
                    scan.front().toMap()["hz"].toDouble() == 800, "wrong Scan rate");
            gui.configureServiceMask("usb", CH1_CH4_CH8_MASK, 2);
            require(poll([&] { const auto s = status().config; return s.channel_mask == CH1_CH4_CH8_MASK && s.rate == 2 &&
                s.storage == api::Storage::Raw && s.trigger && s.trigger->mode == api::TriggerMode::Normal &&
                s.ranges[7] == hantek::core::VoltageRange::Range_2V5 &&
                s.ranges[1] == hantek::core::VoltageRange::Range_20V && s.trigger->pre_trigger_percent == REMOTE_PRE_TRIGGER_PERCENT &&
                s.trigger->edge == api::TriggerEdge::Falling && s.trigger->channel == 8 &&
                s.trigger->level_volts == REMOTE_TRIGGER_LEVEL_V; }), "GUI lost trigger or storage selection");
            gui.configureServiceMask("usb", CH1_CH4_CH8_MASK, 2, "triggered",
                                     {{"trigger", "auto"}, {"trigger_edge", "rising"}, {"trigger_channel", 4},
                                      {"channel_ranges", QJsonObject{{"1","400mV"},{"8","20V"}}}});
            require(poll([&] { const auto s = gui.service_settings(); return s["trigger"] == "auto" &&
                s["trigger_edge"] == "rising" && s["trigger_channel"].toInt() == 4 &&
                s["channel_ranges"].toObject() == QJsonObject{{"1","400mV"}} &&
                s["pre_trigger_percent"].toInt() == REMOTE_PRE_TRIGGER_PERCENT; }), "GUI trigger edit did not round trip");
            gui.configureServiceMask("usb", 136, 2, "triggered", {{"trigger_channel", 0}, {"pre_trigger_percent", 0}});
            require(poll([&] { return gui.trigger_channel() == 3 && !gui.service_settings().contains("trigger_channel") &&
                    gui.service_settings()["pre_trigger_percent"].toInt(-1) == 0; }),
                    "GUI failed to restore first active trigger source");
            gui.configureServiceMask("usb", CH1_CH4_CH8_MASK, SCAN_RATE_ID, "scan");
            require(poll([&] { const auto s = status().config; return gui.trigger_channel() == -1 &&
                    s.mode == Mode::Scan && s.rate == 10 && !s.trigger && s.storage == api::Storage::Raw; }),
                    "GUI could not configure Scan");
            gui.configureServiceMask("usb", CH1_CH4_CH8_MASK, SCAN_RATE_ID, "scan", {{"storage", "volts"}});
            require(poll([&] { return gui.service_settings()["storage"] == "volts"; }), "GUI volts edit failed");
            gui.configureServiceMask("usb", CH1_CH4_CH8_MASK, SCAN_RATE_ID, "scan", {{"storage", "raw"}});
            require(poll([&] { return gui.service_settings()["storage"] == "raw"; }), "GUI raw edit failed");
            gui.configureService("sim", 2, 3);
            require(poll([&] { return status().config.channel_mask == 3; }), "GUI configure failed");
            require(poll([&] { return gui.service_channel_mask() == 3 && gui.service_settings()["storage"] == "volts"; }),
                    "GUI did not restore simulated storage and mask");
            const auto beforePreset = gui.current_preset_name();
            require(gui.applyPreset("SEN_CRANK_INDUCTIVE"), "could not request simulated preset");
            require(gui.current_preset_name() == beforePreset, "preset committed before daemon acknowledgement");
            require(poll([&] { return gui.current_preset_name() != beforePreset &&
                gui.service_channel_mask() == 1 && status().config.channel_mask == 1 &&
                status().config.rate == 3; }), "daemon did not confirm the simulated preset");
            const auto confirmedPreset = gui.current_preset_name();
            gui.configureServiceMask("sim", CH2_CH8_MASK, 3);
            require(poll([&] { return gui.isChannelActive(7) && !gui.isChannelActive(0); }),
                    "CH2/CH8 configuration failed");
            gui.setChannelActive(7, false);
            require(!gui.isChannelActive(7) && status().config.channel_mask == CH2_CH8_MASK,
                    "hiding a trace changed the recording");
            gui.setChannelActive(7, true);
            gui.configureServiceMask("sim", CH2_CH8_MASK, SCAN_RATE_ID, "scan");
            gui.start();
            require(poll([&] { return gui.service_status().contains("unsupported"); }),
                    "rejected configuration did not reach the viewer");
            require(status().state == api::State::Idle, "start ran after a rejected configuration");
            // No event processing between edits: the last selection restores
            // the previously confirmed mask and start must use it.
            gui.configureServiceMask("sim", 137, 3);
            gui.configureServiceMask("sim", 129, 3);
            gui.configureServiceMask("sim", CH2_CH8_MASK, 3);
            gui.spectrum().set_channel(1);
            constexpr int LIVE_FFT_SAMPLES = 4096;
            gui.spectrum().set_size(LIVE_FFT_SAMPLES);
            gui.spectrum().set_enabled(true);
            gui.math().set_channel_a(1);
            gui.math().set_use_scalar_b(true);
            gui.math().set_scalar_b(1);
            gui.math().set_enabled(true);
            gui.xy().set_channel_x(1);
            gui.xy().set_channel_y(7);
            gui.xy().set_enabled(true);
            gui.start();
            require(poll([&] { return gui.is_running() && gui.get_channel_data_copy(7).size() == EXPECTED_PREVIEW_SAMPLES; }),
                    "GUI did not receive bounded samples");
            require(!refresh->isActive(), "active capture polled the service instead of receiving frames");
            require(gui.applyPreset("IGN_PRI_VOLT_CURR"), "could not request preset while acquisition is active");
            require(poll([&] { return gui.service_status().contains("acquisition in progress"); }),
                    "daemon rejection did not reach the viewer");
            require(gui.current_preset_name() == confirmedPreset && gui.service_channel_mask() == CH2_CH8_MASK,
                    "rejected preset changed the confirmed GUI state");
            require(gui.applyProcedure("PROC_IGN_PRI_SEC"), "could not select primary/secondary procedure");
            require(poll([&] { return gui.diagnostic_text().startsWith(QString::fromUtf8("CH2 Ignição:")); }),
                    "automatic ignition diagnosis did not consume the service's CH2 window");
            const auto data = preview({});
            require(data.status && data.status->config.channel_mask == CH2_CH8_MASK, "recording used an intermediate selection");
            require(data.channels[1].display.size() == EXPECTED_PREVIEW_SAMPLES, "missing CH2");
            require(data.channels[2].display.empty(), "inactive CH3 has data");
            require(data.sample_rate_hz == 200000, "wrong channel clock");
            require(!data.channels[1].measurement, "plain preview computed unsolicited measurements");
            require(data.channels[1].analysis.empty() && !data.analysis, "plain preview sent unsolicited analysis samples");
            require(data.channels[1].positions.empty(), "plain preview sent unsolicited coordinates");
            require(poll([&] {
                const auto [samples, positions] = gui.get_channel_trace_copy(1);
                if (samples.size() != EXPECTED_PREVIEW_SAMPLES ||
                    positions.size() != samples.size()) {
                    return false;
                }
                for (size_t i = 1; i < positions.size(); ++i) {
                    if (std::abs(positions[i] -
                                 double(i) / (positions.size() - 1)) > 1e-6) {
                        return true;
                    }
                }
                return false;
            }), "Qt trace did not retain nonuniform coordinates");
            api::PreviewRequest positioned_request;
            positioned_request.positions = true;
            positioned_request.analysis = true;
            const auto positioned = preview(positioned_request);
            const auto& indexes = positioned.channels[1].positions;
            const auto& trace = positioned.channels[1].display;
            const auto& full = positioned.channels[1].analysis;
            require(positioned.analysis && positioned.channels[1].transform.v_per_lsb > 0,
                    "analysis response omitted the channel transformation");
            const auto points = positioned.channels[1].source_points;
            require(indexes.size() == EXPECTED_PREVIEW_SAMPLES && indexes.size() == trace.size() &&
                    points > EXPECTED_PREVIEW_SAMPLES && full.size() == points, "invalid positioned preview shape");
            require(poll([&] {
                const auto expected = double(points - 1) / positioned.sample_rate_hz;
                return std::abs(gui.getChannelTimeSpan(1) - expected) < 1e-12 &&
                       std::abs(gui.time_span_seconds() - expected) < 1e-12 &&
                       gui.getChannelTimeSpan(2) == 0.0;
            }), "Qt preview time span did not match the source window");
            std::uint32_t previous = 0;
            for (size_t i = 0; i < indexes.size(); ++i) {
                const auto sample = indexes[i];
                require(sample >= previous && sample < points, "preview coordinates not ordered");
                require(std::bit_cast<std::uint32_t>(trace[i]) == std::bit_cast<std::uint32_t>(full[sample]),
                        "preview coordinate did not locate its sample");
                previous = sample;
            }
            require(poll([&] { return gui.spectrum().valid() &&
                std::abs(gui.spectrum().peak_frequency() - 100.0) <= gui.spectrum().frequency_step() &&
                gui.math().valid() && gui.math().samples_copy().size() > EXPECTED_PREVIEW_SAMPLES &&
                gui.xy().valid() && gui.xy().points_copy().size() == EXPECTED_TRIGGERED_BLOCK_SAMPLES; }),
                "Qt analyzed the display envelope instead of the full service window");
            require(poll([&] { const auto f = gui.getMeasurement(1, "freq"); return f == "100.0 Hz" || f == "100,0 Hz"; }),
                    "Qt failed to use the complete CH2 measurement window");
            require(gui.getMeasurement(0, "freq") == "---", "inactive CH1 has a measurement");
            gui.setChannelCustomProbe(1, "Local current probe", 1.0, "A", 0.0);
            require(gui.getMeasurement(1, "vpp").endsWith(" V"), "local probe relabeled daemon samples");
            api::PreviewRequest measure;
            measure.traces = false;
            measure.measurements = true;
            const auto stats = preview(measure);
            require(stats.channels[7].measurement && stats.channels[7].measurement->vpp > 0, "missing measurements");
            require(stats.channels[1].measurement->unit == hantek::core::PhysicalUnit::Volts,
                    "daemon omitted the measurement unit");
            require(!start(), "duplicate start accepted");
            file = QString::fromStdString(data.status->file);
            gui.set_mode(1);
            require(!gui.spectrum().valid() && !gui.math().valid(), "service analysis leaked into another mode");
            require(gui.trigger_channel() == LOCAL_TRIGGER_CHANNEL_INDEX && gui.trigger_level() == LOCAL_TRIGGER_LEVEL_V,
                    "remote trigger changes leaked into replay");
            gui.set_mode(2);
            require(poll([&] { return gui.service_ready() && gui.is_running(); }),
                    "could not reattach to the recording");
        }
        const auto written = recording().status.blocks;
        require(poll([&] { const auto r = recording(); return r.status.state == api::State::Recording &&
            r.peak_queue_blocks >= 1 && r.rejected_blocks + r.abandoned_blocks == 0 &&
            r.max_write_ns > 0 && r.max_flush_ns > 0 && r.max_queue_wait_ns > 0; }),
            "recording diagnostics were unavailable during acquisition");
        require(poll([&] { const auto r = status(); return r.state == api::State::Recording &&
            r.blocks > written && r.blocks >= 4; }), "GUI destruction interrupted recording");
        // Emulate a slow viewer with one expensive preview request per refresh.
        const auto slowStart = recording().status.blocks;
        constexpr int refreshes = 4;
        constexpr int SLOW_VIEWER_REFRESH_DELAY_MS = 180;
        for (int refresh = 0; refresh < refreshes; ++refresh) {
            QThread::msleep(SLOW_VIEWER_REFRESH_DELAY_MS);
            api::PreviewRequest heavy;
            heavy.positions = heavy.analysis = heavy.measurements = true;
            const auto reply = preview(heavy);
            require(!reply.channels[1].analysis.empty(), "slow preview did not get analysis data");
        }
        const auto slowEnd = recording();
        require(slowEnd.status.blocks > slowStart + refreshes && slowEnd.rejected_blocks + slowEnd.abandoned_blocks == 0 &&
                slowEnd.sequence_gaps == 0, "recording did not keep up independently of the slow preview");
        require(poll([&] { return history().evicted > 0; }), "full-rate history did not roll over its budget");
        const auto bounded = history();
        require(bounded.budget_bytes == RETENTION_BUDGET_BYTES && bounded.peak_bytes <= RETENTION_BUDGET_BYTES && bounded.blocks >= 2,
                "history was not bounded or lost its block boundaries");
        api::HistoryBlockRequest oldBlock{bounded.generation, *bounded.last_sequence, 2, 0};
        const auto oldPage = client.call_sync<api::GetHistoryBlock>(oldBlock);
        require(oldPage && oldPage->total_points == EXPECTED_TRIGGERED_BLOCK_SAMPLES && oldPage->analysis.size() == EXPECTED_TRIGGERED_BLOCK_SAMPLES,
                "full-rate historical window unavailable");
        page = *oldPage;
        oldBlock.generation = 0;
        require(!client.call_sync<api::GetHistoryBlock>(oldBlock), "stale history generation matched a new session");
        require(stop().has_value(), "stop failed");
        const auto repeatedStop = stop();
        require(repeatedStop && (repeatedStop->state == api::State::Stopping ||
                repeatedStop->state == api::State::Finished), "duplicate stop changed session outcome");
        require(poll([&] { return status().state == api::State::Finished; }), "service did not finalize file");
        const auto retained = history();
        const auto first = *retained.first_sequence;
        require(first > 0, "test did not expire an old history block");
        api::HistoryRangeRequest region{retained.generation, first - 1, 2, 3, std::nullopt};
        const auto regionReply = client.call_sync<api::GetHistoryRange>(region);
        require(regionReply && regionReply->spans.size() == 3 &&
                regionReply->spans[0].availability == api::SpanAvailability::NotRetained,
                "history masked an expired block");
        for (int index = 1; index <= 2; ++index) {
            const auto& segment = regionReply->spans[index];
            require(segment.sequence == first + index - 1 && segment.page && segment.page->total_points == EXPECTED_TRIGGERED_BLOCK_SAMPLES &&
                    segment.boundary_before == (index == 1 ? api::SpanBoundary::UnavailableBefore
                                                           : api::SpanBoundary::TriggeredWindow) &&
                    segment.page->analysis.size() == EXPECTED_TRIGGERED_BLOCK_SAMPLES,
                    "history did not return an independently timed complete block");
        }
        const auto& firstSpan = *regionReply->spans[1].page;
        constexpr int HISTORY_PAGE_OFFSET_SAMPLES = 17;
        const auto tailPage = client.call_sync<api::GetHistoryBlock>(
            api::HistoryBlockRequest{retained.generation, firstSpan.sequence, 2, HISTORY_PAGE_OFFSET_SAMPLES});
        require(tailPage && tailPage->offset == HISTORY_PAGE_OFFSET_SAMPLES && tailPage->time == firstSpan.time &&
                tailPage->channel_skew_ns == 0 && tailPage->channel_skew_ns == firstSpan.channel_skew_ns &&
                !tailPage->utc_anchor_ns && !firstSpan.utc_anchor_ns &&
                tailPage->analysis == std::vector<float>(firstSpan.analysis.begin() + HISTORY_PAGE_OFFSET_SAMPLES, firstSpan.analysis.end()),
                "history page did not preserve its block timing and sample offset");
        region.channel = 3;
        const auto absent = client.call_sync<api::GetHistoryRange>(region);
        require(absent && absent->spans[1].availability == api::SpanAvailability::ChannelAbsent,
                "inactive history channel implied captured samples");
        region.sequence = std::numeric_limits<std::uint64_t>::max();
        require(!client.call_sync<api::GetHistoryRange>(region), "overflowing history interval was accepted");
        hantek::recording::CaptureReader reader;
        require(reader.open(QFileInfo(file).filesystemFilePath()).has_value(), "failed to open recording");
        require(reader.header().active_channels_mask == CH2_CH8_MASK, "file header lost the final channel selection");
        require(reader.verify_remaining().has_value() && reader.valid_blocks_read() > written &&
                reader.has_completion_trailer(), "recording failed verification or lacks completion trailer");
        const auto final_recording = recording();
        require(final_recording.status.blocks == reader.valid_blocks_read() &&
                    final_recording.writer_accepted_blocks ==
                        final_recording.status.blocks &&
                    final_recording.unconfirmed_blocks == 0U &&
                    final_recording.rejected_blocks == 0 &&
                    final_recording.abandoned_blocks == 0 &&
                    final_recording.sequence_gaps == 0 &&
                    final_recording.flagged_overruns == 0 &&
                    final_recording.unpublished_usb_bytes == 0 &&
                    final_recording.cancelled_window_bytes == 0U,
                "wrong final recording diagnostics");
        reader.close();
        {
            constexpr double rate = 10'000.0;
            constexpr double delay = 50e-6;
            constexpr double frequency = 500.0;
            constexpr int DESKEW_WINDOW_SAMPLES = 1000;
            const auto path = dir.filePath("deskew-gap.lsrec");
            hantek::recording::CaptureWriter writer;
            require(writer.open(QFileInfo(path).filesystemFilePath(), rate, 3).has_value(),
                    "opening deskew replay fixture failed");
            hantek::core::SampleBatch batch;
            batch.time_quality = hantek::core::TimeQuality::HardwareClock;
            for (int i = 0; i < DESKEW_WINDOW_SAMPLES; ++i) {
                const double time = i / rate;
                batch.channels[0].push_back(std::sin(2 * std::numbers::pi * frequency * time));
                batch.channels[1].push_back(std::sin(2 * std::numbers::pi * frequency * (time + delay)));
            }
            require(writer.write_batch(batch).has_value(), "writing deskew window failed");
            batch.sequence_id = 2;
            batch.time_quality = hantek::core::TimeQuality::Unknown;
            require(writer.write_batch(batch).has_value() && writer.close().has_value(),
                    "writing deskew gap window failed");

            hantek::presentation::OscilloscopeController inspect;
            inspect.set_service_endpoint(name);
            inspect.xy().set_channel_x(0);
            inspect.xy().set_channel_y(1);
            inspect.xy().set_enabled(true);
            require(inspect.replay().loadLsrec(path) && poll([&] { return inspect.xy().phase_valid(); }),
                    "replay did not compute phase for the hardware-clock window");
            require(std::abs(inspect.xy().estimated_phase_deg() - 9.0) < 0.5,
                    "unexpected phase before deskew");
            inspect.xy().set_deskew_seconds(delay);
            require(inspect.xy().phase_valid() && std::abs(inspect.xy().estimated_phase_deg()) < 0.2,
                    "deskew did not correct replay phase");
            inspect.single();
            require(poll([&] { return inspect.replay().position_text().startsWith("Bloco 2") &&
                inspect.replay().position_text().contains("Lacuna") && !inspect.xy().phase_valid(); }),
                "unknown-clock replay window did not report the gap and invalidate phase");
        }
        {
            constexpr int FILE_HEADER_BYTES = 64;
            constexpr int BLOCK_HEADER_BYTES = 36;
            constexpr int PAYLOAD_SIZE_OFFSET = 24;
            QFile original(file);
            require(original.open(QIODevice::ReadOnly), "opening replay fixture failed");
            auto bytes = original.readAll();
            const int block2 = FILE_HEADER_BYTES + BLOCK_HEADER_BYTES + qFromLittleEndian<quint32>(
                bytes.constData() + FILE_HEADER_BYTES + PAYLOAD_SIZE_OFFSET);
            const int block2Payload = block2 + BLOCK_HEADER_BYTES;
            require(bytes.size() > block2Payload, "short replay fixture");
            bytes[block2Payload] = char(bytes.at(block2Payload) ^ 1);
            QFile corrupt(dir.filePath("gap.lsrec"));
            require(corrupt.open(QIODevice::WriteOnly) && corrupt.write(bytes) == bytes.size(), "writing replay fixture failed");
            corrupt.close();
            hantek::presentation::OscilloscopeController inspect;
            inspect.set_service_endpoint(name);
            require(inspect.replay().loadLsrec(corrupt.fileName()), "LSREC replay open failed");
            require(poll([&] { return inspect.replay().position_text() == "Bloco 0"; }), "first replay window missing");
            const auto before = inspect.get_channel_data_copy(1);
            const auto before_rms = inspect.getMeasurement(1, "vrms");
            inspect.single();
            require(poll([&] { return inspect.replay().position_text().startsWith("Bloco 2") &&
                inspect.replay().position_text().contains("CRC inválido") && !inspect.get_channel_data_copy(1).empty(); }),
                "manual replay failed to show and cross a damaged block");
            const auto after = inspect.get_channel_data_copy(1);
            inspect.replay().showGapNeighbor();
            require(inspect.replay().position_text().startsWith("Bloco 0") && inspect.replay().position_text().contains("Lacuna") &&
                    inspect.get_channel_data_copy(1) == before && inspect.getMeasurement(1, "vrms") == before_rms,
                    "previous waveform or measurements were lost at the gap");
            inspect.single();
            require(inspect.replay().position_text().startsWith("Bloco 2") && inspect.get_channel_data_copy(1) == after,
                    "stepping from the previous window skipped the resumed waveform");
            inspect.single();
            require(poll([&] { return inspect.replay().position_text() == "Bloco 3" && inspect.replay().gap_neighbor_action().isEmpty(); }),
                    "a later intact block retained the previous gap warning");
            QFile terminal(dir.filePath("terminal.lsrec"));
            constexpr int TERMINAL_GAP_MAGIC_BYTES = 8;
            require(terminal.open(QIODevice::WriteOnly) && terminal.write(bytes.constData(), block2) == block2 &&
                    terminal.write("LSGAP01\0", TERMINAL_GAP_MAGIC_BYTES) == 8, "writing terminal gap fixture failed");
            terminal.close();
            require(inspect.replay().loadLsrec(terminal.fileName()) && inspect.replay().gap_neighbor_action().isEmpty(),
                    "loading another file retained a gap from the previous recording");
            require(poll([&] { return inspect.replay().position_text() == "Bloco 0"; }), "terminal fixture not ready");
            inspect.single();
            require(poll([&] {
                const auto position = inspect.replay().position_text();
                return position.startsWith("Fim da captura") &&
                       position.contains("falha de aquisição") &&
                       position.contains("Lacuna no fim") &&
                       inspect.get_channel_data_copy(1) == before;
            }), "terminal gap did not preserve the last good waveform and warning");
            require(inspect.replay().gap_neighbor_action().isEmpty(), "terminal gap offered an unavailable next block");
            inspect.replay().showGapNeighbor();
            require(inspect.get_channel_data_copy(1) == before, "terminal gap action changed the last good waveform");

            const auto emptyPath = dir.filePath("terminal-empty.lsrec");
            hantek::recording::CaptureWriter empty;
            constexpr int SESSION_SAMPLE_RATE_HZ = 50'000;
            require(empty.open(QFileInfo(emptyPath).filesystemFilePath(), SESSION_SAMPLE_RATE_HZ, CH2_CH8_MASK).has_value(),
                    "opening empty terminal segment failed");
            empty.enable_completion_trailer();
            require(empty.close().has_value(), "closing empty terminal segment failed");
            QFile manifest(dir.filePath("terminal-session.json"));
            const QByteArray json =
                R"({"segments":[{"file_name":"terminal.lsrec"},{"file_name":"terminal-empty.lsrec"}]})";
            require(manifest.open(QIODevice::WriteOnly) && manifest.write(json) == json.size(),
                    "writing terminal session manifest failed");
            manifest.close();
            require(inspect.replay().loadManifest(manifest.fileName()), "terminal session open failed");
            require(poll([&] {
                const auto overview = inspect.replay().overview_bins();
                return overview.size() == 1 && overview.front().toList().value(2).toBool() &&
                       inspect.replay().position_text().startsWith("Bloco 0");
            }), "replay overview hid the terminal gap before the empty segment");
            require(inspect.replay().seekOverviewBin(0) && poll([&] {
                return inspect.replay().position_text().startsWith("Bloco 0") &&
                       inspect.replay().position_text().contains("Lacuna no fim") &&
                       inspect.get_channel_data_copy(1) == before;
            }), "seeking the terminal gap did not preserve the last good waveform");

            const auto resumedPath = dir.filePath("terminal-resumed.lsrec");
            hantek::recording::CaptureWriter resumed;
            const auto initialPath = dir.filePath("initial-channel.lsrec");
            require(resumed.open(QFileInfo(initialPath).filesystemFilePath(), SESSION_SAMPLE_RATE_HZ, 2).has_value(),
                    "opening initial channel segment failed");
            hantek::core::SampleBatch initialBatch;
            initialBatch.channels[1] = before;
            require(resumed.write_batch(initialBatch).has_value() && resumed.close().has_value(),
                    "writing initial channel segment failed");
            require(resumed.open(QFileInfo(resumedPath).filesystemFilePath(), SESSION_SAMPLE_RATE_HZ, 1).has_value(),
                    "opening resumed terminal segment failed");
            hantek::core::SampleBatch resumedBatch;
            resumedBatch.sequence_id = 1;
            resumedBatch.channels[0] = {2.0F, 3.0F};
            require(resumed.write_batch(resumedBatch).has_value() && resumed.close().has_value(),
                    "writing resumed terminal segment failed");
            const QByteArray resumedJson =
                R"({"segments":[{"file_name":"initial-channel.lsrec"},{"file_name":"terminal-resumed.lsrec"}]})";
            require(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                    manifest.write(resumedJson) == resumedJson.size(), "writing resumed session manifest failed");
            manifest.close();
            inspect.spectrum().set_channel(1);
            inspect.spectrum().set_size(1024);
            inspect.spectrum().set_enabled(true);
            require(inspect.replay().loadManifest(manifest.fileName()), "resumed session open failed");
            require(poll([&] {
                const auto overview = inspect.replay().overview_bins();
                return overview.size() == 2 && inspect.replay().overview_source() == 2 &&
                       overview.front().toList().value(0).isValid() &&
                       !overview.back().toList().value(0).isValid() &&
                       !overview.back().toList().value(2).toBool() &&
                       inspect.get_channel_data_copy(1) == before && inspect.spectrum().valid();
            }), "replay overview selected a channel with no samples at the start of the session");

            const auto unreadablePath = dir.filePath("terminal-resumed-moved.lsrec");
            require(QFile::rename(resumedPath, unreadablePath), "removing the indexed replay segment failed");
            inspect.single();
            require(poll([&] { return inspect.replay().position_text().startsWith("Falha ao ler sessão na sequência 1:") &&
                                      inspect.get_channel_data_copy(1).empty() && !inspect.spectrum().valid(); }),
                    "failed indexed read displayed the previous waveform or FFT");
            require(QFile::rename(unreadablePath, resumedPath), "restoring the indexed replay segment failed");
            inspect.single();
            require(poll([&] {
                return inspect.replay().position_text().startsWith("Bloco 1") &&
                       inspect.get_channel_data_copy(0) == resumedBatch.channels[0] &&
                       inspect.get_channel_data_copy(1).empty() && !inspect.spectrum().valid();
            }), "replay did not resume with the restored segment");
        }
        constexpr double ROLL_TONE_HZ = 1000.0;
        constexpr int EXPECTED_SHORT_ROLL_WINDOW_SAMPLES = 4000;
        constexpr int EXPECTED_ROLL_BLOCK_SAMPLES = 1000;
        auto tone = sim(1, 3, Mode::Roll);
        tone.sim_ch1_hz = static_cast<float>(ROLL_TONE_HZ);
        auto triggeredSingle = tone;
        triggeredSingle.mode = Mode::Triggered;
        triggeredSingle.single = true;
        const auto armedConfig = configure(triggeredSingle);
        require(armedConfig && armedConfig->single, "could not configure simulated Single");
        auto invalidSingle = tone;
        invalidSingle.single = true;
        require(!configure(invalidSingle) && status().single,
                "rejected Roll Single request changed the confirmed state");
        const auto configuredRoll = configure(tone);
        require(configuredRoll && !configuredRoll->single, "Roll configuration retained the previous Single setting");
        constexpr int DEEP_ANALYSIS_HISTORY_BYTES = 1024 * 1024;
        require(client.call_sync<api::ConfigureHistory>(api::HistoryBudget{DEEP_ANALYSIS_HISTORY_BYTES}).has_value(),
                "could not reserve history for a deep analysis window");
        api::StartRequest arm;
        arm.single = true;
        require(!start(arm) && status().config.mode == Mode::Roll,
                "Single silently changed the continuous configuration");
        require(start().has_value(), "could not start simulator Roll");
        require(poll([&] { return history().blocks >= 4; }), "simulator Roll did not publish four history blocks");
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_service_endpoint(name);
            viewer.set_mode(2);
            viewer.math().set_channel_a(0);
            viewer.math().set_use_scalar_b(true);
            viewer.math().set_scalar_b(1);
            viewer.math().set_enabled(true);
            viewer.spectrum().set_channel(0);
            constexpr int INITIAL_FFT_SAMPLES = 4096;
            constexpr int UNSUPPORTED_FFT_SAMPLES = 4097;
            viewer.spectrum().set_size(INITIAL_FFT_SAMPLES);
            viewer.spectrum().set_size(UNSUPPORTED_FFT_SAMPLES);
            require(viewer.spectrum().size() == INITIAL_FFT_SAMPLES, "controller accepted an unsupported FFT size");
            viewer.spectrum().set_enabled(true);
            require(poll([&] { return viewer.service_ready() && viewer.math().valid() &&
                    viewer.math().samples_copy().size() == EXPECTED_SHORT_ROLL_WINDOW_SAMPLES &&
                    viewer.get_channel_data_copy(0).size() == EXPECTED_PREVIEW_SAMPLES &&
                    viewer.spectrum().valid() && std::abs(viewer.spectrum().peak_frequency() - ROLL_TONE_HZ) <=
                        viewer.spectrum().frequency_step(); }),
                    "Qt did not analyze the contiguous Roll window");
            require(viewer.history_budget_bytes() == static_cast<qint64>(status().history.configured_budget_bytes) &&
                    viewer.history_used_bytes() > 0 && viewer.history_used_bytes() <= viewer.history_budget_bytes(),
                    "local analysis overwrote the service history telemetry");
            const auto initialStep = viewer.spectrum().frequency_step();
            QElapsedTimer deepAnalysisTimer;
            deepAnalysisTimer.start();
            constexpr int DEEP_FFT_SAMPLES = 65536;
            constexpr int EXPECTED_DEEP_ROLL_SAMPLES = 65000;
            viewer.spectrum().set_size(DEEP_FFT_SAMPLES);
            require(poll([&] {
                const auto rate = 2 * viewer.spectrum().nyquist_frequency();
                const auto step = viewer.spectrum().frequency_step();
                return viewer.analysis_window_points() == EXPECTED_DEEP_ROLL_SAMPLES && viewer.service_ready() &&
                    viewer.get_channel_data_copy(0).size() == EXPECTED_PREVIEW_SAMPLES && viewer.spectrum().valid() &&
                    step < initialStep && std::abs(step * DEEP_FFT_SAMPLES - rate) < 1e-6 &&
                    std::abs(viewer.spectrum().window_duration() * rate - EXPECTED_DEEP_ROLL_SAMPLES) < 1e-6 &&
                    std::abs(viewer.spectrum().peak_frequency() - ROLL_TONE_HZ) <= step;
            }),
                    "Qt did not compute FFT from the deep Roll window");
            std::cout << "Deep Roll IPC and FFT ready in " << deepAnalysisTimer.elapsed() << " ms\n";
            constexpr int geometryIterations = 32;
            qint64 fullGeometryNs = 0;
            qint64 envelopeGeometryNs = 0;
            for (int i = 0; i < geometryIterations; ++i) {
                QElapsedTimer geometryTimer;
                geometryTimer.start();
                const auto full = viewer.spectrum().magnitudes();
                fullGeometryNs += geometryTimer.nsecsElapsed();
                geometryTimer.restart();
                const auto envelope = viewer.spectrum().envelope(800);
                envelopeGeometryNs += geometryTimer.nsecsElapsed();
                require(full.size() == 32769 && envelope.size() >= 2 && envelope.size() <= 1602,
                        "deep FFT returned unexpected plot geometry");
            }
            std::cout << "Deep FFT plot preparation mean ns: full=" << fullGeometryNs / geometryIterations
                      << " envelope=" << envelopeGeometryNs / geometryIterations << '\n';
        }
        require(stop() && poll([&] { return status().state == api::State::Finished; }), "simulator Roll did not stop");
        const auto rollHistory = history();
        const auto rollRange = client.call_sync<api::GetHistoryRange>(
            api::HistoryRangeRequest{rollHistory.generation, *rollHistory.first_sequence, 1, 2, std::nullopt});
        require(rollRange && rollRange->spans.size() == 2 &&
                rollRange->spans[0].boundary_before == api::SpanBoundary::RangeStart &&
                rollRange->spans[1].boundary_before == api::SpanBoundary::Contiguous &&
                rollRange->spans[1].page->source == hantek::core::SignalSource::Simulated,
                "simulator Roll history lacked sample-clock continuity");
        api::PreviewRequest rollShape;
        constexpr int ROLL_ANALYSIS_BLOCKS = 4;
        rollShape.analysis = true;
        rollShape.analysis_blocks = ROLL_ANALYSIS_BLOCKS;
        const auto rollAnalysis = preview(rollShape);
        const auto& rollSamples = rollAnalysis.channels[0].analysis;
        require(rollAnalysis.analysis && rollAnalysis.analysis->blocks == ROLL_ANALYSIS_BLOCKS &&
                rollSamples.size() == EXPECTED_SHORT_ROLL_WINDOW_SAMPLES &&
                rollAnalysis.analysis->time < rollAnalysis.time && rollAnalysis.channels[0].display.size() == EXPECTED_PREVIEW_SAMPLES,
                "daemon did not separate multi-block analysis from the latest preview");
        const auto lastAnalysisSequence = rollAnalysis.sequence;
        require(lastAnalysisSequence >= 3, "multi-block analysis ended before the fourth block");
        const auto firstAnalysisSequence = lastAnalysisSequence - (ROLL_ANALYSIS_BLOCKS - 1);
        require(rollAnalysis.analysis->generation == rollHistory.generation &&
                rollAnalysis.analysis->first_sequence == firstAnalysisSequence &&
                rollAnalysis.analysis->configuration_segment == rollRange->spans[1].page->configuration_segment,
                "daemon did not identify the analysis interval independently of the preview");
        const auto analysisHistory = client.call_sync<api::GetHistoryRange>(
            api::HistoryRangeRequest{rollHistory.generation, firstAnalysisSequence, 1, ROLL_ANALYSIS_BLOCKS, std::nullopt});
        require(analysisHistory.has_value(), "analysis history unavailable");
        std::vector<float> expectedAnalysis;
        const auto& analysisSession = rollAnalysis.analysis->session_id;
        require(!analysisSession.empty() && !page.session_id.empty() && analysisSession != page.session_id,
                "restarted acquisition reused the previous session identity");
        for (const auto& span : analysisHistory->spans) {
            require(span.page && span.page->session_id == analysisSession, "analysis spans crossed a session boundary");
            expectedAnalysis.insert(expectedAnalysis.end(), span.page->analysis.begin(), span.page->analysis.end());
        }
        require(analysisHistory->spans.size() == ROLL_ANALYSIS_BLOCKS && rollSamples == expectedAnalysis,
                "multi-block analysis samples did not match the history in order");
        const auto& firstAnalysis = *analysisHistory->spans[0].page;
        require(rollAnalysis.analysis->time_quality == firstAnalysis.time_quality &&
                rollAnalysis.analysis->host_time_ns == firstAnalysis.host_time_ns,
                "analysis clock metadata did not match the first block");
        const auto rollFile = QString::fromStdString(status().file);
        {
            hantek::recording::CaptureReader recorded;
            require(recorded.open(QFileInfo(rollFile).filesystemFilePath()).has_value(),
                    "could not open the recording used for the analysis comparison");
            std::size_t compared = 0;
            for (;;) {
                auto batch = recorded.read_next_block();
                if (!batch) {
                    require(batch.error() == hantek::recording::ReadError::EndOfFile &&
                            recorded.has_completion_trailer(), "Roll recording did not end cleanly");
                    break;
                }
                if (batch->sequence_id < firstAnalysisSequence ||
                    batch->sequence_id > lastAnalysisSequence) {
                    continue;
                }
                require(batch->channels[0].size() == EXPECTED_ROLL_BLOCK_SAMPLES, "recorded analysis block has an unexpected size");
                for (const float sample : batch->channels[0]) {
                    require(compared < rollSamples.size() &&
                            std::bit_cast<std::uint32_t>(rollSamples[compared]) == std::bit_cast<std::uint32_t>(sample),
                            "daemon analysis samples differ from the persisted recording");
                    ++compared;
                }
            }
            require(compared == rollSamples.size(), "recording lacks part of the daemon analysis interval");
        }
        {
            hantek::presentation::OscilloscopeController replay;
            replay.set_service_endpoint(name);
            replay.spectrum().set_channel(0);
            replay.spectrum().set_size(1024);
            replay.spectrum().set_enabled(true);
            require(replay.replay().loadLsrec(rollFile), "1 kHz LSREC replay did not open");
            require(poll([&] { return replay.spectrum().valid() &&
                    replay.get_channel_data_copy(0).size() == EXPECTED_ROLL_BLOCK_SAMPLES &&
                    replay.analysis_window_points() == EXPECTED_ROLL_BLOCK_SAMPLES &&
                    std::abs(replay.spectrum().peak_frequency() - ROLL_TONE_HZ) <= replay.spectrum().frequency_step(); }),
                    "1 kHz LSREC replay FFT did not match the reference within one bin");
        }
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_service_endpoint(name);
            viewer.set_mode(2);
            require(poll([&] { return viewer.service_ready() && !viewer.get_channel_data_copy(0).empty(); }),
                    "could not attach to the completed Roll generation");
            bool clearedAtStart = false;
            QObject::connect(
                &viewer,
                &hantek::presentation::OscilloscopeController::runningChanged,
                &viewer, [&](bool running) {
                    if (running) {
                        clearedAtStart =
                            viewer.get_channel_data_copy(0).empty() &&
                            viewer.analysis_window_points() == 0;
                    }
                });
            viewer.start();
            require(poll([&] { return viewer.is_running(); }) && clearedAtStart,
                    "a new acquisition exposed the previous generation's samples");
            require(status().history.generation != rollHistory.generation,
                    "restarted capture reused the previous generation");
            require(poll([&] { return viewer.service_status() == "recording" &&
                                      !viewer.get_channel_data_copy(0).empty(); }),
                    "restarted Roll capture did not stream frames");
            viewer.stop();
            require(poll([&] { return status().state == api::State::Finished; }),
                    "could not stop the restarted Roll capture");
            require(poll([&] { return viewer.service_status() == "finished"; }),
                    "viewer did not observe the finished Roll capture");
        }
        require(configured(sim(1)), "could not restore Triggered mode");
        QString previousSingleFile;
        hantek::presentation::OscilloscopeController singleViewer;
        singleViewer.set_service_endpoint(name);
        constexpr int SINGLE_OVERRIDE_FLUSH_MS = 175;
        constexpr unsigned EXPECTED_DEFAULT_FLUSH_MS = 250U;
        singleViewer.set_mode(2);
        require(poll([&] { return singleViewer.service_ready() && singleViewer.service_channel_mask() == 1; }),
                "Single viewer did not attach");
        for (int round = 0; round < 2; ++round) {
            if (round == 0) {
                const auto armed = start(arm);
                require(armed && armed->state == api::State::Armed, "Single did not acknowledge arming");
            } else {
                const auto beforePreset = singleViewer.current_preset_name();
                require(singleViewer.recording().setProperty("flushMs", SINGLE_OVERRIDE_FLUSH_MS),
                        "could not set the Single flush interval");
                require(singleViewer.applyPreset("SEN_CRANK_INDUCTIVE"),
                        "could not configure the preset before Single");
                require(singleViewer.current_preset_name() == beforePreset,
                        "Single preset committed before acknowledgement");
                singleViewer.single();
                require(poll([&] { return singleViewer.current_preset_name() != beforePreset; }),
                        "Single preset was not acknowledged");
            }
            require(poll([&] {
                const auto current = status();
                return current.state == api::State::Finished &&
                       QString::fromStdString(current.file) != previousSingleFile;
            }), "Single did not finish a new recording");
            const auto settled = status();
            const auto singleFile = QString::fromStdString(settled.file);
            require(!singleFile.isEmpty() && settled.blocks == 1, "Single produced more or fewer than one block");
            require(recording().flush_ms == (round == 0 ? EXPECTED_DEFAULT_FLUSH_MS : static_cast<unsigned>(SINGLE_OVERRIDE_FLUSH_MS)),
                    "Single recording did not use the expected flush interval");
            hantek::recording::CaptureReader singleReader;
            require(singleReader.open(QFileInfo(singleFile).filesystemFilePath()).has_value() &&
                    singleReader.verify_remaining().has_value() && singleReader.valid_blocks_read() == 1 &&
                    singleReader.has_completion_trailer(),
                    "Single finished before a complete block was available");
            previousSingleFile = singleFile;
        }
        require(start().has_value(), "could not start continuous simulation after Single");
        require(client.call_sync<api::Cancel>({}).has_value(), "continuous cancellation failed");
        if (!poll([&] { return status().state == api::State::Idle; })) {
            const auto s = status();
            std::cerr << "state=" << api::to_string(s.state) << " error=" << s.error << " blocks=" << s.blocks << std::endl;
            require(false, "cancellation did not settle idle");
        }
        require(status().error.empty(), "unexpected error");
        const auto with_flush = [](std::uint32_t ms, std::optional<bool> record = std::nullopt) {
            api::StartRequest r;
            r.recording.flush_ms = ms;
            r.record = record;
            return r;
        };
        for (const std::uint32_t bad : {0U, 60'001U}) {
            require(!start(with_flush(bad)),
                    "invalid flush interval was accepted");
        }
        constexpr int DROP_RUN_FLUSH_MS = 200;
        require(!start(with_flush(DROP_RUN_FLUSH_MS, false)), "preview-only start accepted a recording flush interval");
        api::StartRequest dropping = with_flush(DROP_RUN_FLUSH_MS);
        dropping.recording.queue_policy = api::QueuePolicy::Drop;
        api::StartRequest preview_drop = dropping;
        preview_drop.record = false;
        require(!start(preview_drop), "preview-only start accepted a recording queue policy");
        const auto repeat = start(dropping);
        require(repeat && QString::fromStdString(repeat->file) != file, "repeat recording failed or reused path");
        require(poll([&] { return status().blocks > 0; }), "repeat start failed");
        require(poll([&] { const auto r = recording(); return r.flush_ms == DROP_RUN_FLUSH_MS && r.overflow_policy == "drop"; }),
                "daemon ignored the requested flush interval or queue policy");
        (void)stop();
        require(poll([&] { return status().state == api::State::Finished; }), "repeat stop failed");
        const auto rotate = [&](std::uint64_t bytes, bool record = true) {
            api::StartRequest r;
            r.recording.rotate_bytes = bytes;
            r.record = record;
            return start(r);
        };
        require(!rotate(0) && !rotate(1, false), "invalid rotation request was accepted");
        const auto started = rotate(1);
        require(started.has_value(), "rotated recording did not start");
        require(poll([&] { return status().blocks >= 3; }), "rotated recording did not write three blocks");
        require(stop().has_value(), "rotated recording did not stop");
        require(poll([&] { return status().state == api::State::Finished; }), "rotated recording did not finish");
        require(recording().max_rotation_ns > 0, "recording diagnostics did not report the completed rotation");
        QFile manifestFile(QString::fromStdString(started->manifest));
        require(manifestFile.open(QIODevice::ReadOnly), "rotated manifest did not open");
        const auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
        manifestFile.close();
        const auto segments = manifest["segments"].toArray();
        require(manifest["final"].toBool() && segments.size() >= 3, "rotated manifest was incomplete");
        require(segments.first().toObject()["file_name"].toString() ==
                QFileInfo(QString::fromStdString(started->file)).fileName(), "wrong first segment in status");
        for (const auto segment : segments) {
            const auto path = QFileInfo(manifestFile).dir().filePath(segment.toObject()["file_name"].toString());
            hantek::recording::CaptureReader segmentReader;
            require(segmentReader.open(QFileInfo(path).filesystemFilePath()).has_value() &&
                    segmentReader.verify_remaining().has_value() && segmentReader.valid_blocks_read() == 1 &&
                    segmentReader.has_completion_trailer(),
                    "rotated segment could not be verified");
        }
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_service_endpoint(name);
            viewer.set_mode(2);
            require(poll([&] { return viewer.service_ready(); }), "rotation viewer could not attach");
            require(viewer.recording().setProperty("segmentSeconds", 1), "duration property was unavailable");
            viewer.start();
            require(poll([&] { return viewer.is_running() &&
                    !viewer.recording_manifest().isEmpty() &&
                    viewer.recording_manifest() != QString::fromStdString(started->manifest); }),
                    "viewer did not start a new rotated session");
            require(poll([&] { return QFileInfo::exists(viewer.recording_manifest()); }),
                    "viewer recording did not reach a rotation checkpoint");
            viewer.stop();
            require(poll([&] { return status().state == api::State::Finished; }),
                    "viewer did not finish the rotated recording");
            QFile viewerManifest(viewer.recording_manifest());
            require(viewerManifest.open(QIODevice::ReadOnly), "viewer manifest was not published");
            const auto finalManifest = QJsonDocument::fromJson(viewerManifest.readAll()).object();
            const auto viewerSegments = finalManifest["segments"].toArray();
            require(finalManifest["final"].toBool() && viewerSegments.size() >= 2,
                    "viewer manifest did not contain multiple completed segments");
            for (const auto segment : viewerSegments) {
                const auto path = QFileInfo(viewerManifest).dir().filePath(segment.toObject()["file_name"].toString());
                hantek::recording::CaptureReader segmentReader;
                require(segmentReader.open(QFileInfo(path).filesystemFilePath()).has_value() &&
                        segmentReader.audit_integrity().status == hantek::recording::CaptureIntegrityStatus::Complete,
                        "viewer segment did not pass integrity audit");
            }
        }
        constexpr unsigned long long DISK_RESERVE_TOO_LARGE_FOR_TEST_VOLUME_BYTES = 9007199254740991ULL;
        api::StartRequest reserve;
        reserve.recording.disk_reserve_bytes = DISK_RESERVE_TOO_LARGE_FOR_TEST_VOLUME_BYTES;
        const auto reserved = start(reserve);
        require(reserved.has_value(), "valid free-space reserve was rejected synchronously");
        require(poll([&] { return status().error.find("Espaco livre abaixo da reserva") != std::string::npos; }),
                "free-space diagnostic did not reach the service client");
        require(!QFileInfo::exists(QString::fromStdString(reserved->file)) &&
                !QFileInfo::exists(QString::fromStdString(reserved->manifest)), "failed reserve created recording files");
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_service_endpoint(name);
            viewer.set_mode(2);
            require(poll([&] { return viewer.service_ready(); }), "reserve viewer could not attach");
            require(viewer.recording().setProperty("diskReserveMiB", 0), "reserve property was unavailable");
            require(viewer.recording().setProperty("syncOnClose", true), "sync property was unavailable");
            constexpr int VIEWER_OVERRIDE_FLUSH_MS = 175;
            require(viewer.recording().setProperty("flushMs", VIEWER_OVERRIDE_FLUSH_MS), "flush property was unavailable");
            viewer.start();
            require(poll([&] { return viewer.is_running() && !viewer.recording_manifest().isEmpty() &&
                    viewer.recording_manifest() != QString::fromStdString(reserved->manifest) &&
                    status().blocks > 0; }),
                    "viewer did not apply the disk reserve override");
            viewer.stop();
            require(poll([&] { return status().state == api::State::Finished; }),
                    "viewer did not finish the recording with a reserve override");
            require(status().sync_on_close, "viewer sync policy was not applied");
            require(recording().flush_ms == VIEWER_OVERRIDE_FLUSH_MS, "viewer flush interval was not applied");
            require(QFileInfo::exists(viewer.recording_manifest()), "reserve manifest was not published");
        }
        require(QDir().rename(output, dir.filePath("completed")), "test could not move recording directory");
        require(start().has_value(), "start request failed unexpectedly");
        require(poll([&] { const auto r = status(); return r.state == api::State::Error && !r.error.empty(); }),
                "file-open failure did not reach client");
        const auto failed_recording = recording();
        require(failed_recording.status.blocks == 0 && failed_recording.peak_queue_blocks == 0 &&
                failed_recording.max_rotation_ns == 0,
                "failed start retained previous recording diagnostics");

        // A user-space peer acknowledges the subscription, then rejects, mismatches and stalls configurations.
        const auto timeoutName = name + "-timeout";
        QLocalServer silent;
        require(silent.listen(hantek::service::socket_name(timeoutName)), "could not start timeout peer");
        hantek::presentation::OscilloscopeController waiting;
        waiting.set_service_endpoint(timeoutName);
        waiting.set_mode(2);
        const auto fake_status = [](std::uint8_t mask) {
            api::ServiceStatus s;
            s.config.channel_mask = mask;
            return s;
        };
        auto connectPeer = [&](std::uint8_t mask) {
            require(poll([&] { return silent.hasPendingConnections(); }), "viewer did not connect");
            auto service = std::make_unique<FakeService>();
            service->peer = silent.nextPendingConnection();
            const auto subscribe = service->next();
            require(subscribe && subscribe->id == api::Subscribe::id,
                    "viewer sent a command before subscribing to the service state");
            const auto shape = rpc::decode<api::SubscribeRequest>(subscribe->payload).shape;
            require(shape.analysis && !shape.measurements,
                    "viewer requested duplicate measurements alongside analysis samples");
            service->reply(*subscribe, fake_status(mask));
            if (mask == 1) {
                service->preview(trace_frame(1, {1.0F, 2.0F}));
            }
            require(poll([&] { return waiting.service_channel_mask() == mask; }), "viewer did not refresh remote settings");
            return service;
        };
        auto stalled = connectPeer(3);
        const auto prior = waiting.current_preset_name();
        require(waiting.applyPreset("SEN_CRANK_INDUCTIVE"), "could not queue preset for rejection test");
        auto request = stalled->next();
        require(request && request->id == api::Configure::id, "unexpected request before rejection");
        waiting.single();
        stalled->reject(*request, "preset rejected");
        require(poll([&] { return waiting.service_status() == "preset rejected"; }) && stalled->idle() &&
                waiting.current_preset_name() == prior,
                "rejected configuration armed Single or changed the confirmed preset");
        require(waiting.applyPreset("SEN_CRANK_INDUCTIVE"), "could not queue preset for mismatched ACK");
        request = stalled->next();
        require(request && request->id == api::Configure::id, "unexpected request before mismatched ACK");
        waiting.start();
        constexpr int REQUESTED_HISTORY_BUDGET_BYTES = 1024 * 1024;
        waiting.set_history_budget_bytes(REQUESTED_HISTORY_BUDGET_BYTES);
        waiting.single();
        // History is independent of the pending configuration; starts wait for it.
        const auto history_request = stalled->next();
        require(history_request && history_request->id == api::ConfigureHistory::id,
                "the independent history request was held behind the configuration");
        require(stalled->idle(), "a start was sent before the configuration was confirmed");
        stalled->reply(*request, fake_status(3));
        auto history_status = fake_status(3);
        history_status.history.configured_budget_bytes = history_status.history.budget_bytes =
            REQUESTED_HISTORY_BUDGET_BYTES;
        stalled->reply(*history_request, history_status);
        require(poll([&] { return waiting.history_budget_bytes() == REQUESTED_HISTORY_BUDGET_BYTES; }) &&
                stalled->idle() && waiting.current_preset_name() == prior,
                "mismatched configuration armed Single or changed the confirmed preset");
        require(waiting.applyPreset("SEN_CRANK_INDUCTIVE"), "could not queue preset for timeout test");
        request = stalled->next();
        require(request && request->id == api::Configure::id, "wrong pending operation");
        waiting.start();
        constexpr int CONFIGURATION_TIMEOUT_TEST_WAIT_MS = 7000;
        require(poll([&] { return !waiting.service_ready() && waiting.service_status().contains("Tempo limite"); },
                     CONFIGURATION_TIMEOUT_TEST_WAIT_MS), "configuration did not time out");
        require(waiting.current_preset_name() == prior && waiting.service_settings().isEmpty(),
                "timed-out configuration was reported as confirmed");
        require(stalled->idle(), "a queued start was sent after timeout");
        waiting.start(); // Reconnect for status; never replay the abandoned commands.
        auto recovery = connectPeer(1);
        require(waiting.current_preset_name() == prior, "reconnect unexpectedly confirmed the abandoned preset");
        require(poll([&] {
                    return waiting.get_channel_data_copy(0) ==
                           std::vector<float>{1.0F, 2.0F};
                }),
                "recovery peer did not publish its initial waveform");
        waiting.start();
        request = recovery->next();
        require(request && request->id == api::Start::id, "unexpected request before USB recovery");
        auto recovering = fake_status(1);
        recovering.state = api::State::Acquiring;
        recovering.config.device = api::Device::Usb;
        recovering.gaps.recovering_usb = true;
        recovering.gaps.pending_sequence = 2;
        recovering.gaps.usb_cause = api::UsbGapCause{hantek::core::DeviceError::Timeout, 0xc7, true};
        recovery->reply(*request, recovering);
        recovery->preview(trace_frame(2, {1.0F, 2.0F}));
        require(poll([&] { return waiting.replay().position_text().contains("Aguardando dados do USB") &&
                                  waiting.replay().position_text().contains("0xC7 IN") &&
                                  waiting.get_channel_data_copy(0).empty(); }),
                "USB recovery status kept a stale waveform");
        auto resumed = recovering;
        resumed.gaps = {};
        resumed.gaps.expected_sequence = 2;
        resumed.gaps.resumed_sequence = 3;
        constexpr int USB_RECOVERY_DURATION_NS = 125'000'000;
        resumed.gaps.host_recovery_ns = USB_RECOVERY_DURATION_NS;
        resumed.gaps.usb_cause = recovering.gaps.usb_cause;
        recovery->status(resumed);
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        auto resumedFrame = trace_frame(3, {3.0F, 4.0F});
        resumedFrame.sequence = 3;
        resumedFrame.channels[0].measurement = api::ChannelMeasurement{2, hantek::core::PhysicalUnit::Volts,
                                                                       0.0, nan, nan, 3.5, nan, nan};
        recovery->preview(resumedFrame);
        const auto expectedRecoveryTime = QLocale().toString(125.0, 'f', 1) + " ms (host)";
        require(poll([&] {
                    return waiting.replay().position_text().contains(
                               "retomada em 3") &&
                           waiting.replay().position_text().contains(
                               "0xC7 IN") &&
                           waiting.replay().position_text().contains(
                               expectedRecoveryTime) &&
                           waiting.get_channel_data_copy(0) ==
                               std::vector<float>{3.0F, 4.0F};
                }),
                "USB recovery did not restore the waveform with a gap notice");
        require(waiting.getMeasurement(0, "vpp") == "---" && waiting.getMeasurement(0, "vtop") == "---" &&
                waiting.getMeasurement(0, "vmin") == "0,00 V" && waiting.getMeasurement(0, "vrms") == "3,50 V",
                "viewer confused unavailable IPC measurements with zero");
        constexpr double wideVpp = 2.0 * std::numeric_limits<float>::max();
        resumedFrame.revision = 4;
        resumedFrame.channels[0].measurement->vpp = wideVpp;
        recovery->preview(resumedFrame);
        const auto expectedVpp = QLocale(QLocale::Portuguese, QLocale::Brazil).toString(wideVpp, 'f', 2) + " V";
        require(poll([&] { return waiting.getMeasurement(0, "vpp") == expectedVpp; }),
                "viewer narrowed a finite IPC Vpp to float");
        require(recovery->idle(), "viewer polled the service while frames were pushed");
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n" << daemon.readAll().toStdString();
        daemon.kill(); daemon.waitForFinished(); FAIL() << "exit code 1";
    }
    daemon.kill(); daemon.waitForFinished();
    return;

}
