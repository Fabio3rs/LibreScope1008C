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
#include <iostream>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

void require(bool value, const char* detail) {
    if (!value) throw std::runtime_error(detail);
}

template<typename Fn>
bool poll(Fn check, int ms = 6000) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents();
        if (check()) return true;
        QThread::msleep(20);
    }
    return false;
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc != 2) return 2;
    if (!hantek::service::socket_name("../escape").isEmpty() ||
        !hantek::service::socket_name("service\n").isEmpty()) return 1;
    QTemporaryDir dir;
    if (!dir.isValid()) return 2;
#ifndef Q_OS_WIN
    // Unix-domain socket paths have a small length limit.
    QTemporaryDir runtime("/tmp/ls-runtime-XXXXXX");
    if (!runtime.isValid() || !qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()))) {
        std::cerr << "could not create a private socket directory\n";
        return 2;
    }
#endif
    const auto name = "ls-test-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    qputenv("LIBRESCOPE_ENDPOINT", name.toLatin1());
    QProcess daemon;
    daemon.setProcessChannelMode(QProcess::MergedChannels);
    const auto output = dir.filePath("sessions");
    if (!QDir().mkpath(output)) return 2;
    daemon.start(QString::fromLocal8Bit(argv[1]), {"--serve", name, output});
    QLocalSocket client;
    try {
        require(daemon.waitForStarted(5000), "daemon startup failed");
        require(poll([&] {
            if (client.state() == QLocalSocket::UnconnectedState)
                client.connectToServer(hantek::service::socket_name(name));
            return client.state() == QLocalSocket::ConnectedState || client.waitForConnected(100);
        }), "daemon unavailable");
        auto request = [&](QJsonObject obj) {
            client.write(QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n');
            client.flush();
            require(poll([&] { return client.canReadLine(); }), "missing service response");
            auto reply = QJsonDocument::fromJson(client.readLine()).object();
            require(reply.value("v").toInt() == 1, "missing protocol version");
            return reply;
        };
        auto op = [&](QString name) { return request({{"v", 1}, {"op", name}}); };
        require(!request({{"v", 99}, {"op", "start"}})["ok"].toBool(), "unsupported version accepted");
        require(!op("configure")["ok"].toBool(), "invalid config accepted");
        const auto idle = op("status");
        require(idle["state"] == "idle", "expected idle");
        require(!idle.contains("gap_usb_error") && !idle.contains("gap_usb_opcode") &&
                !idle.contains("gap_usb_direction"), "idle service reported a USB interruption");
        QJsonObject sparse{{"v", 1}, {"op", "configure"}, {"device", "sim"}, {"mode", "triggered"},
                           {"rate", 3}, {"channel_mask", 138}, {"storage", "volts"}};
        sparse["history_bytes"] = 256 * 1024;
        const auto selected = request(sparse);
        require(selected["ok"].toBool() && selected["channels"].toInt() == 3 &&
                selected["channel_mask"].toInt() == 138, "sparse channel mask lost");
        auto bad_profile = sparse;
        bad_profile["channel_mask"] = 1;
        bad_profile["channel_probes"] = QJsonObject{{"1", "unknown"}};
        require(!request(bad_profile)["ok"].toBool() && op("status")["channel_mask"].toInt() == 138,
                "unknown probe changed the confirmed configuration");
        sparse["channels"] = 3;
        require(!request(sparse)["ok"].toBool(), "ambiguous channel selection accepted");
        auto configure = [&](QString device, QString mode, int rate) {
            return request({{"v", 1}, {"op","configure"}, {"device", device}, {"mode", mode},
                            {"rate", rate}, {"channels", 1}, {"storage","volts"}})["ok"].toBool();
        };
        require(configure("usb", "scan", 10) && configure("usb", "roll", 8), "valid continuous mode rejected");
        require(!configure("sim", "scan", 10) && !configure("usb", "scan", 8) &&
                !configure("usb", "triggered", 10) && !configure("usb","roll", 3), "invalid mode/rate accepted");
        require(configure("sim", "triggered", 3), "failed to restore simulation");
        QJsonObject levelRequest{{"v",1},{"op","configure"},{"device","usb"},{"mode","triggered"},
            {"rate",1},{"channel_mask",10},{"storage","raw"},{"channel_ranges",QJsonObject{{"2","400mV"}}},
            {"trigger_level_volts",1.0}};
        require(!request(levelRequest)["ok"].toBool(), "level outside implicit CH2 trigger range accepted");
        levelRequest["trigger_channel"] = 4;
        require(request(levelRequest)["trigger_level_volts"].toDouble() == 1.0, "valid CH4 level rejected");
        levelRequest["trigger_level_volts"] = "0";
        require(!request(levelRequest)["ok"].toBool() && op("status")["trigger_level_volts"].toDouble() == 1.0,
                "invalid level changed configured state");
        levelRequest["trigger_level_volts"] = 0;
        levelRequest["mode"] = "roll";
        levelRequest["rate"] = 8;
        levelRequest.remove("trigger_channel");
        require(!request(levelRequest)["ok"].toBool(), "Roll accepted trigger level");
        require(configure("usb","triggered",1) && op("status")["trigger_level_volts"].toDouble(-1) == 0,
                "omitted level did not reset to zero");
        require(configure("sim","triggered",3), "failed to restore simulation after trigger tests");
        const auto refreshTimer = [](const hantek::presentation::OscilloscopeController& viewer) -> const QTimer* {
            for (const auto* timer : viewer.findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly)) {
                if (!timer->isSingleShot()) return timer;
            }
            return nullptr;
        };
        QString file;
        {
            hantek::presentation::OscilloscopeController gui;
            gui.set_trigger_channel(5);
            gui.set_trigger_level(1.5);
            gui.set_mode(2);
            require(poll([&] { return gui.service_status() == "idle"; }), "GUI failed to attach");
            const auto* refresh = refreshTimer(gui);
            require(refresh && refresh->isActive() && refresh->interval() == 150,
                    "idle GUI did not use the slow service cadence");
            constexpr qint64 budget = 64 * 1024 * 1024;
            gui.set_history_budget_bytes(budget);
            require(poll([&] { return gui.history_budget_bytes() == budget; }), "GUI did not confirm remote history budget");
            const auto history = op("history");
            require(history["budget_bytes"].toString().toLongLong() == budget &&
                    !request({{"v", 1}, {"op", "configure_history"}, {"history_bytes", 1.5}})["ok"].toBool(),
                    "service did not apply or validate the history budget");
            const auto duplicate = request({{"v", 1}, {"op", "configure_history"}, {"history_bytes", static_cast<double>(budget)}});
            require(duplicate["capture_generation"] == history["generation"], "unchanged budget reset the history");
            gui.set_history_budget_bytes(256 * 1024);
            require(poll([&] { return gui.history_budget_bytes() == 256 * 1024; }), "GUI did not restore history budget");
            int idlePolls = 0;
            int historyUpdates = 0;
            const auto pollConnection = QObject::connect(&gui, &hantek::presentation::OscilloscopeController::serviceChanged,
                                                         &gui, [&] { ++idlePolls; });
            const auto historyConnection = QObject::connect(&gui, &hantek::presentation::OscilloscopeController::historyTelemetryChanged,
                                                            &gui, [&] { ++historyUpdates; });
            require(poll([&] { return idlePolls >= 2; }) && historyUpdates == 0,
                    "unchanged idle polls refreshed history telemetry");
            QObject::disconnect(pollConnection);
            QObject::disconnect(historyConnection);
            require(request({{"v", 1}, {"op", "configure"}, {"device", "usb"}, {"mode", "triggered"},
                             {"storage", "raw"}, {"channel_mask", 138}, {"rate", 1},
                             {"channel_ranges", QJsonObject{{"2","400mV"},{"8","2.5V"}}},
                             {"trigger", "normal"}, {"trigger_edge", "falling"}, {"trigger_channel", 8}, {"trigger_level_volts",-0.25}, {"pre_trigger_percent", 37}})["ok"].toBool(),
                    "failed to seed USB configuration");
            require(poll([&] { return gui.service_channel_mask() == 138 && gui.isChannelActive(7)
                                     && !gui.isChannelActive(0) && gui.trigger_level() == -0.25 &&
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
            gui.configureServiceMask("usb", 137, 2);
            require(poll([&] { auto s = op("status"); return s["channel_mask"].toInt() == 137 &&
                s["rate"].toInt() == 2 && s["storage"] == "raw" && s["trigger"] == "normal" &&
                s["channel_ranges"].toObject() == QJsonObject{{"8","2.5V"}} &&
                s["pre_trigger_percent"].toInt() == 37 && s["trigger_edge"] == "falling" &&
                s["trigger_channel"].toInt() == 8 && s["trigger_level_volts"].toDouble() == -0.25; }), "GUI lost trigger or storage selection");
            gui.configureServiceMask("usb", 137, 2, "triggered",
                                     {{"trigger", "auto"}, {"trigger_edge", "rising"}, {"trigger_channel", 4},
                                      {"channel_ranges", QJsonObject{{"1","400mV"},{"8","20V"}}}});
            require(poll([&] { const auto s = gui.service_settings(); return s["trigger"] == "auto" &&
                s["trigger_edge"] == "rising" && s["trigger_channel"].toInt() == 4 &&
                s["channel_ranges"].toObject() == QJsonObject{{"1","400mV"}} &&
                s["pre_trigger_percent"].toInt() == 37; }), "GUI trigger edit did not round trip");
            gui.configureServiceMask("usb", 136, 2, "triggered", {{"trigger_channel", 0}, {"pre_trigger_percent", 0}});
            require(poll([&] { return gui.trigger_channel() == 3 && !gui.service_settings().contains("trigger_channel") &&
                    gui.service_settings()["pre_trigger_percent"].toInt(-1) == 0; }),
                    "GUI failed to restore first active trigger source");
            gui.configureServiceMask("usb", 137, 10, "scan");
            require(poll([&] { auto s = op("status"); return gui.trigger_channel() == -1 && s["mode"] == "scan" && s["rate"].toInt() == 10 &&
                    !s.contains("trigger") && s["storage"] == "raw"; }), "GUI could not configure Scan");
            gui.configureServiceMask("usb", 137, 10, "scan", {{"storage", "volts"}});
            require(poll([&] { return gui.service_settings()["storage"] == "volts"; }), "GUI volts edit failed");
            gui.configureServiceMask("usb", 137, 10, "scan", {{"storage", "raw"}});
            require(poll([&] { return gui.service_settings()["storage"] == "raw"; }), "GUI raw edit failed");
            gui.configureService("sim", 2, 3);
            require(poll([&] { return op("status")["channels"].toInt() == 2; }), "GUI configure failed");
            require(poll([&] { return gui.service_channel_mask() == 3 && gui.service_settings()["storage"] == "volts"; }),
                    "GUI did not restore simulated storage and mask");
            const auto beforePreset = gui.current_preset_name();
            require(gui.applyPreset("SEN_CRANK_INDUCTIVE"), "could not request simulated preset");
            require(gui.current_preset_name() == beforePreset, "preset committed before daemon acknowledgement");
            require(poll([&] { return gui.current_preset_name() != beforePreset &&
                gui.service_channel_mask() == 1 && op("status")["channel_mask"].toInt() == 1 &&
                op("status")["rate"].toInt() == 3; }), "daemon did not confirm the simulated preset");
            const auto confirmedPreset = gui.current_preset_name();
            gui.configureServiceMask("sim", 130, 3);
            require(poll([&] { return gui.isChannelActive(7) && !gui.isChannelActive(0); }),
                    "CH2/CH8 configuration failed");
            gui.setChannelActive(7, false);
            require(!gui.isChannelActive(7) && op("status")["channel_mask"].toInt() == 130,
                    "hiding a trace changed the recording");
            gui.setChannelActive(7, true);
            gui.configureServiceMask("sim", 130, 10, "scan");
            gui.start();
            require(poll([&] { return gui.service_status().contains("unsupported"); }),
                    "rejected configuration did not reach the viewer");
            require(op("status")["state"] == "idle", "start ran after a rejected configuration");
            // No event processing between edits: the last selection restores
            // the previously confirmed mask and start must use it.
            gui.configureServiceMask("sim", 137, 3);
            gui.configureServiceMask("sim", 129, 3);
            gui.configureServiceMask("sim", 130, 3);
            gui.set_fft_channel(1);
            gui.set_fft_size(4096);
            gui.set_fft_enabled(true);
            gui.set_math_channel_a(1);
            gui.set_math_use_scalar_b(true);
            gui.set_math_scalar_b(1);
            gui.set_math_enabled(true);
            gui.set_xy_channel_x(1);
            gui.set_xy_channel_y(7);
            gui.set_xy_mode_enabled(true);
            gui.start();
            require(poll([&] { return gui.is_running() && gui.get_channel_data_copy(7).size() == 512; }),
                    "GUI did not receive bounded samples");
            require(refresh->isActive() && refresh->interval() == 50,
                    "active capture did not use the fast service cadence");
            require(gui.applyPreset("IGN_PRI_VOLT_CURR"), "could not request preset while acquisition is active");
            require(poll([&] { return gui.service_status().contains("acquisition in progress"); }),
                    "daemon rejection did not reach the viewer");
            require(gui.current_preset_name() == confirmedPreset && gui.service_channel_mask() == 130,
                    "rejected preset changed the confirmed GUI state");
            require(gui.applyProcedure("PROC_IGN_PRI_SEC"), "could not select primary/secondary procedure");
            require(poll([&] { return gui.diagnostic_text().startsWith(QString::fromUtf8("CH2 Ignição:")); }),
                    "automatic ignition diagnosis did not consume the service's CH2 window");
            auto data = op("latest");
            require(data["channel_mask"].toInt() == 130, "recording used an intermediate selection");
            require(data["latest"].toArray()[1].toArray().size() == 512, "missing CH2");
            require(data["latest"].toArray()[2].toArray().isEmpty(), "inactive CH3 has data");
            require(data["sample_rate_hz"].toDouble() == 200000, "wrong channel clock");
            require(!data.contains("measurements"), "plain preview computed unsolicited measurements");
            require(!data.contains("analysis_f32le"), "plain preview sent unsolicited analysis samples");
            require(!data.contains("analysis_transforms"), "plain preview sent unsolicited analysis metadata");
            require(!data.contains("preview_sample_indices"), "plain preview sent unsolicited coordinates");
            require(poll([&] {
                const auto [samples, positions] = gui.get_channel_trace_copy(1);
                if (samples.size() != 512 || positions.size() != samples.size()) return false;
                for (size_t i = 1; i < positions.size(); ++i)
                    if (std::abs(positions[i] - double(i) / (positions.size() - 1)) > 1e-6) return true;
                return false;
            }), "Qt trace did not retain nonuniform coordinates");
            const auto positioned = request({{"v", 1}, {"op", "latest"}, {"include_preview_positions", true},
                                              {"include_analysis_samples", true}});
            const auto indexes = positioned["preview_sample_indices"].toArray()[1].toArray();
            const auto trace = positioned["latest"].toArray()[1].toArray();
            const auto full = QByteArray::fromBase64(positioned["analysis_f32le"].toArray()[1].toString().toLatin1());
            const auto transforms = positioned["analysis_transforms"].toArray();
            require(transforms.size() == 8 && transforms[1].toObject()["v_per_lsb"].toDouble() > 0,
                    "analysis response omitted the channel transformation");
            const auto points = positioned["preview_source_points"].toArray()[1].toInt();
            require(indexes.size() == 512 && indexes.size() == trace.size() &&
                    points > 512 && full.size() == points * 4, "invalid positioned preview shape");
            require(poll([&] {
                const auto expected = double(points - 1) / positioned["sample_rate_hz"].toDouble();
                return std::abs(gui.getChannelTimeSpan(1) - expected) < 1e-12 &&
                       std::abs(gui.time_span_seconds() - expected) < 1e-12 &&
                       gui.getChannelTimeSpan(2) == 0.0;
            }), "Qt preview time span did not match the source window");
            int previous = -1;
            for (qsizetype i = 0; i < indexes.size(); ++i) {
                const int sample = indexes[i].toInt(-1);
                require(sample >= 0 && sample >= previous && sample < points, "preview coordinates not ordered");
                const auto bits = qFromLittleEndian<quint32>(full.constData() + sample * 4);
                require(trace[i].toDouble() == std::bit_cast<float>(bits), "preview coordinate did not locate its sample");
                previous = sample;
            }
            require(poll([&] { return gui.fft_valid() &&
                std::abs(gui.fft_peak_frequency() - 100.0) <= gui.fft_frequency_step() &&
                gui.math_valid() && gui.get_math_data_copy().size() > 512 &&
                gui.xy_valid() && gui.get_xy_data_copy().size() == 4000; }),
                "Qt analyzed the display envelope instead of the full service window");
            require(poll([&] { const auto f = gui.getMeasurement(1, "freq"); return f == "100.0 Hz" || f == "100,0 Hz"; }),
                    "Qt failed to use the complete CH2 measurement window");
            require(gui.getMeasurement(0, "freq") == "---", "inactive CH1 has a measurement");
            gui.setChannelCustomProbe(1, "Local current probe", 1.0, "A", 0.0);
            require(gui.getMeasurement(1, "vpp").endsWith(" V"), "local probe relabeled daemon samples");
            auto stats = op("measurements");
            require(stats["measurements"].toArray()[7].toObject()["vpp"].toDouble() > 0, "missing measurements");
            require(stats["measurements"].toArray()[1].toObject()["unit"].toInt(-1) ==
                    static_cast<int>(hantek::core::PhysicalUnit::Volts), "daemon omitted the measurement unit");
            require(!op("start")["ok"].toBool(), "duplicate start accepted");
            file = data["file"].toString();
            gui.set_mode(1);
            require(!gui.fft_valid() && !gui.math_valid(), "service analysis leaked into another mode");
            require(gui.trigger_channel() == 5 && gui.trigger_level() == 1.5,
                    "remote trigger changes leaked into replay");
            gui.set_mode(2);
            require(poll([&] { return gui.service_ready() && gui.is_running(); }),
                    "could not reattach to the recording");
        }
        auto written = op("recording")["blocks"].toString().toULongLong();
        require(poll([&] { const auto r = op("recording"); return r["state"] == "recording" &&
            r["peak_queue_blocks"].toInt() >= 1 && r["dropped_blocks"] == "0" &&
            r["max_write_ns"].toString().toULongLong() > 0 &&
            r["max_flush_ns"].toString().toULongLong() > 0 &&
            r["max_queue_wait_ns"].toString().toULongLong() > 0; }),
            "recording diagnostics were unavailable during acquisition");
        require(poll([&] { auto r = op("status"); return r["state"] == "recording" &&
            r["blocks"].toString().toULongLong() > written && r["blocks"].toString().toULongLong() >= 4; }), "GUI destruction interrupted recording");
        // Emulate a slow viewer with one expensive preview request per refresh.
        const auto slowStart = op("recording")["blocks"].toString().toULongLong();
        constexpr int refreshes = 4;
        for (int refresh = 0; refresh < refreshes; ++refresh) {
            QThread::msleep(180);
            const auto reply = request({{"v", 1}, {"op", "latest"}, {"include_analysis_samples", true},
                                        {"include_measurements", true}, {"include_preview_positions", true}});
            require(reply["ok"].toBool() && !reply["analysis_f32le"].toArray()[1].toString().isEmpty(),
                    "slow preview did not get analysis data");
        }
        const auto slowEnd = op("recording");
        require(slowEnd["blocks"].toString().toULongLong() > slowStart + refreshes &&
                slowEnd["dropped_blocks"] == "0" && slowEnd["sequence_gaps"] == "0",
                "recording did not keep up independently of the slow preview");
        require(poll([&] { return op("history")["evicted"].toString().toULongLong() > 0; }),
                "full-rate history did not roll over its budget");
        const auto history = op("history");
        require(history["budget_bytes"] == "262144" && history["peak_bytes"].toString().toULongLong() <= 262144 &&
                history["blocks"].toString().toULongLong() >= 2, "history was not bounded or lost its block boundaries");
        QJsonObject oldBlock{{"v", 1}, {"op", "history_block"}, {"generation", history["generation"]},
                             {"sequence", history["last_sequence"]}, {"channel", 2}};
        const auto page = request(oldBlock);
        require(page["ok"].toBool() && page["total_points"] == "4000" &&
                QByteArray::fromBase64(page["analysis_f32le"].toString().toLatin1()).size() == 16000,
                "full-rate historical window unavailable");
        oldBlock["generation"] = "0";
        require(!request(oldBlock)["ok"].toBool(), "stale history generation matched a new session");
        require(op("stop")["ok"].toBool(), "stop failed");
        const auto repeatedStop = op("stop");
        require(repeatedStop["ok"].toBool() && (repeatedStop["state"] == "stopping" ||
                repeatedStop["state"] == "finished"), "duplicate stop changed session outcome");
        require(poll([&] { return op("status")["state"] == "finished"; }), "service did not finalize file");
        const auto retained = op("history");
        const auto first = retained["first_sequence"].toString().toULongLong();
        require(first > 0, "test did not expire an old history block");
        QJsonObject region{{"v", 1}, {"op", "history_range"}, {"generation", retained["generation"]},
                           {"sequence", QString::number(first - 1)}, {"channel", 2}, {"blocks", 3}};
        const auto regionReply = request(region);
        const auto spans = regionReply["spans"].toArray();
        require(regionReply["ok"].toBool() && spans.size() == 3 &&
                spans[0].toObject()["unavailable"] == "not_retained", "history masked an expired block");
        for (int index = 1; index <= 2; ++index) {
            const auto segment = spans[index].toObject();
            require(segment["sequence"].toString().toULongLong() == first + index - 1 &&
                    segment["total_points"] == "4000" &&
                    segment["boundary_before"] == (index == 1 ? "unavailable_before" : "triggered_window") &&
                    segment["configuration_segment"].isDouble() &&
                    segment["configuration_segment_id"].isString() && segment["source"].isDouble() &&
                    QByteArray::fromBase64(segment["analysis_f32le"].toString().toLatin1()).size() == 16000,
                    "history did not return an independently timed complete block");
        }
        const auto firstSpan = spans[1].toObject();
        const auto tailPage = request({{"v", 1}, {"op", "history_block"}, {"generation", retained["generation"]},
                                      {"sequence", firstSpan["sequence"]}, {"channel", 2}, {"offset", 17}});
        require(tailPage["ok"].toBool() && tailPage["offset"] == 17 &&
                tailPage["time"].isDouble() && tailPage["time"] == firstSpan["time"] &&
                tailPage["channel_skew_ns"].isDouble() && tailPage["channel_skew_ns"].toDouble() == 0 &&
                tailPage["channel_skew_ns"] == firstSpan["channel_skew_ns"] &&
                !tailPage.contains("utc_anchor_ns") && !firstSpan.contains("utc_anchor_ns") &&
                QByteArray::fromBase64(tailPage["analysis_f32le"].toString().toLatin1()) ==
                    QByteArray::fromBase64(firstSpan["analysis_f32le"].toString().toLatin1()).mid(17 * sizeof(float)),
                "history page did not preserve its block timing and sample offset");
        region["channel"] = 3;
        require(request(region)["spans"].toArray()[1].toObject()["unavailable"] == "channel_absent",
                "inactive history channel implied captured samples");
        region["sequence"] = "18446744073709551615";
        require(!request(region)["ok"].toBool(), "overflowing history interval was accepted");
        hantek::recording::CaptureReader reader;
        require(reader.open(QFileInfo(file).filesystemFilePath()).has_value(), "failed to open recording");
        require(reader.header().active_channels_mask == 130, "file header lost the final channel selection");
        require(reader.verify_remaining().has_value() && reader.valid_blocks_read() > written &&
                reader.has_completion_trailer(), "recording failed verification or lacks completion trailer");
        const auto final_recording = op("recording");
        require(final_recording["blocks"].toString().toULongLong() == reader.valid_blocks_read() &&
                final_recording["writer_accepted_blocks"] == final_recording["blocks"] &&
                final_recording["unconfirmed_blocks"] == "0" &&
                final_recording["rejected_blocks"] == "0" && final_recording["abandoned_blocks"] == "0" &&
                final_recording["sequence_gaps"] == "0" && final_recording["flagged_overruns"] == "0" &&
                final_recording["unpublished_usb_bytes"] == "0" &&
                final_recording["cancelled_window_bytes"] == "0", "wrong final recording diagnostics");
        reader.close();
        {
            constexpr double rate = 10'000.0;
            constexpr double delay = 50e-6;
            constexpr double frequency = 500.0;
            const auto path = dir.filePath("deskew-gap.lsrec");
            hantek::recording::CaptureWriter writer;
            require(writer.open(QFileInfo(path).filesystemFilePath(), rate, 3).has_value(),
                    "opening deskew replay fixture failed");
            hantek::core::SampleBatch batch;
            batch.time_quality = hantek::core::TimeQuality::HardwareClock;
            for (int i = 0; i < 1000; ++i) {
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
            inspect.set_xy_channel_x(0);
            inspect.set_xy_channel_y(1);
            inspect.set_xy_mode_enabled(true);
            require(inspect.loadLsrecFile(path) && poll([&] { return inspect.xy_phase_valid(); }),
                    "replay did not compute phase for the hardware-clock window");
            require(std::abs(inspect.xy_estimated_phase_deg() - 9.0) < 0.5,
                    "unexpected phase before deskew");
            inspect.set_xy_deskew_seconds(delay);
            require(inspect.xy_phase_valid() && std::abs(inspect.xy_estimated_phase_deg()) < 0.2,
                    "deskew did not correct replay phase");
            inspect.single();
            require(poll([&] { return inspect.replay_position().startsWith("Bloco 2") &&
                inspect.replay_position().contains("Lacuna") && !inspect.xy_phase_valid(); }),
                "unknown-clock replay window did not report the gap and invalidate phase");
        }
        {
            QFile original(file);
            require(original.open(QIODevice::ReadOnly), "opening replay fixture failed");
            auto bytes = original.readAll();
            const int block2 = 64 + 36 + qFromLittleEndian<quint32>(bytes.constData() + 64 + 24);
            require(bytes.size() > block2 + 36, "short replay fixture");
            bytes[block2 + 36] = char(bytes.at(block2 + 36) ^ 1);
            QFile corrupt(dir.filePath("gap.lsrec"));
            require(corrupt.open(QIODevice::WriteOnly) && corrupt.write(bytes) == bytes.size(), "writing replay fixture failed");
            corrupt.close();
            hantek::presentation::OscilloscopeController inspect;
            require(inspect.loadLsrecFile(corrupt.fileName()), "LSREC replay open failed");
            require(poll([&] { return inspect.replay_position() == "Bloco 0"; }), "first replay window missing");
            const auto before = inspect.get_channel_data_copy(1);
            const auto before_rms = inspect.getMeasurement(1, "vrms");
            inspect.single();
            require(poll([&] { return inspect.replay_position().startsWith("Bloco 2") &&
                inspect.replay_position().contains("CRC inválido") && !inspect.get_channel_data_copy(1).empty(); }),
                "manual replay failed to show and cross a damaged block");
            const auto after = inspect.get_channel_data_copy(1);
            inspect.showGapNeighbor();
            require(inspect.replay_position().startsWith("Bloco 0") && inspect.replay_position().contains("Lacuna") &&
                    inspect.get_channel_data_copy(1) == before && inspect.getMeasurement(1, "vrms") == before_rms,
                    "previous waveform or measurements were lost at the gap");
            inspect.single();
            require(inspect.replay_position().startsWith("Bloco 2") && inspect.get_channel_data_copy(1) == after,
                    "stepping from the previous window skipped the resumed waveform");
            inspect.single();
            require(poll([&] { return inspect.replay_position() == "Bloco 3" && inspect.gap_neighbor_action().isEmpty(); }),
                    "a later intact block retained the previous gap warning");
            QFile terminal(dir.filePath("terminal.lsrec"));
            require(terminal.open(QIODevice::WriteOnly) && terminal.write(bytes.constData(), block2) == block2 &&
                    terminal.write("LSGAP01\0", 8) == 8, "writing terminal gap fixture failed");
            terminal.close();
            require(inspect.loadLsrecFile(terminal.fileName()) && inspect.gap_neighbor_action().isEmpty(),
                    "loading another file retained a gap from the previous recording");
            require(poll([&] { return inspect.replay_position() == "Bloco 0"; }), "terminal fixture not ready");
            inspect.single();
            require(poll([&] {
                const auto position = inspect.replay_position();
                return position.startsWith("Fim da captura") &&
                       position.contains("falha de aquisição") &&
                       position.contains("Lacuna no fim") &&
                       inspect.get_channel_data_copy(1) == before;
            }), "terminal gap did not preserve the last good waveform and warning");
            require(inspect.gap_neighbor_action().isEmpty(), "terminal gap offered an unavailable next block");
            inspect.showGapNeighbor();
            require(inspect.get_channel_data_copy(1) == before, "terminal gap action changed the last good waveform");

            const auto emptyPath = dir.filePath("terminal-empty.lsrec");
            hantek::recording::CaptureWriter empty;
            require(empty.open(QFileInfo(emptyPath).filesystemFilePath(), 50'000, 130).has_value(),
                    "opening empty terminal segment failed");
            empty.enable_completion_trailer();
            require(empty.close().has_value(), "closing empty terminal segment failed");
            QFile manifest(dir.filePath("terminal-session.json"));
            const QByteArray json =
                R"({"segments":[{"file_name":"terminal.lsrec"},{"file_name":"terminal-empty.lsrec"}]})";
            require(manifest.open(QIODevice::WriteOnly) && manifest.write(json) == json.size(),
                    "writing terminal session manifest failed");
            manifest.close();
            require(inspect.loadReplayManifest(manifest.fileName()), "terminal session open failed");
            require(poll([&] {
                const auto overview = inspect.replay_overview();
                return overview.size() == 1 && overview.front().toList().value(2).toBool() &&
                       inspect.replay_position().startsWith("Bloco 0");
            }), "replay overview hid the terminal gap before the empty segment");
            require(inspect.seekReplayOverviewBin(0) && poll([&] {
                return inspect.replay_position().startsWith("Bloco 0") &&
                       inspect.replay_position().contains("Lacuna no fim") &&
                       inspect.get_channel_data_copy(1) == before;
            }), "seeking the terminal gap did not preserve the last good waveform");

            const auto resumedPath = dir.filePath("terminal-resumed.lsrec");
            hantek::recording::CaptureWriter resumed;
            const auto initialPath = dir.filePath("initial-channel.lsrec");
            require(resumed.open(QFileInfo(initialPath).filesystemFilePath(), 50'000, 2).has_value(),
                    "opening initial channel segment failed");
            hantek::core::SampleBatch initialBatch;
            initialBatch.channels[1] = before;
            require(resumed.write_batch(initialBatch).has_value() && resumed.close().has_value(),
                    "writing initial channel segment failed");
            require(resumed.open(QFileInfo(resumedPath).filesystemFilePath(), 50'000, 1).has_value(),
                    "opening resumed terminal segment failed");
            hantek::core::SampleBatch resumedBatch;
            resumedBatch.sequence_id = 1;
            resumedBatch.channels[0] = {2.0f, 3.0f};
            require(resumed.write_batch(resumedBatch).has_value() && resumed.close().has_value(),
                    "writing resumed terminal segment failed");
            const QByteArray resumedJson =
                R"({"segments":[{"file_name":"initial-channel.lsrec"},{"file_name":"terminal-resumed.lsrec"}]})";
            require(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                    manifest.write(resumedJson) == resumedJson.size(), "writing resumed session manifest failed");
            manifest.close();
            inspect.set_fft_channel(1);
            inspect.set_fft_size(1024);
            inspect.set_fft_enabled(true);
            require(inspect.loadReplayManifest(manifest.fileName()), "resumed session open failed");
            require(poll([&] {
                const auto overview = inspect.replay_overview();
                return overview.size() == 2 && inspect.replay_overview_channel() == 2 &&
                       overview.front().toList().value(0).isValid() &&
                       !overview.back().toList().value(0).isValid() &&
                       !overview.back().toList().value(2).toBool() &&
                       inspect.get_channel_data_copy(1) == before && inspect.fft_valid();
            }), "replay overview selected a channel with no samples at the start of the session");

            const auto unreadablePath = dir.filePath("terminal-resumed-moved.lsrec");
            require(QFile::rename(resumedPath, unreadablePath), "removing the indexed replay segment failed");
            inspect.single();
            require(poll([&] { return inspect.replay_position().startsWith("Falha ao ler sessão na sequência 1:") &&
                                      inspect.get_channel_data_copy(1).empty() && !inspect.fft_valid(); }),
                    "failed indexed read displayed the previous waveform or FFT");
            require(QFile::rename(unreadablePath, resumedPath), "restoring the indexed replay segment failed");
            inspect.single();
            require(poll([&] {
                return inspect.replay_position().startsWith("Bloco 1") &&
                       inspect.get_channel_data_copy(0) == resumedBatch.channels[0] &&
                       inspect.get_channel_data_copy(1).empty() && !inspect.fft_valid();
            }), "replay did not resume with the restored segment");
        }
        QJsonObject tone{{"v", 1}, {"op", "configure"}, {"device", "sim"}, {"mode", "roll"},
                         {"rate", 3}, {"channels", 1}, {"storage", "volts"}, {"sim_ch1_hz", 1000}};
        auto triggeredSingle = tone;
        triggeredSingle["mode"] = "triggered";
        triggeredSingle["single"] = true;
        require(request(triggeredSingle)["single"].toBool(), "could not configure simulated Single");
        auto invalidSingle = tone;
        invalidSingle["single"] = true;
        require(!request(invalidSingle)["ok"].toBool() && op("status")["single"].toBool(),
                "rejected Roll Single request changed the confirmed state");
        const auto configuredRoll = request(tone);
        require(configuredRoll["ok"].toBool() && !configuredRoll["single"].toBool(),
                "Roll configuration retained the previous Single setting");
        require(request({{"v", 1}, {"op", "configure_history"}, {"history_bytes", 1024 * 1024}})["ok"].toBool(),
                "could not reserve history for a deep analysis window");
        require(!op("arm_single")["ok"].toBool() && op("status")["mode"] == "roll",
                "Single silently changed the continuous configuration");
        const auto beforeInvalidStart = op("status");
        require(!request({{"v", 1}, {"op", "start"}, {"record", "false"}})["ok"].toBool() &&
                !request({{"v", 1}, {"op", "start"}, {"single", 1}})["ok"].toBool(),
                "start accepted a non-boolean recording or Single flag");
        const auto afterInvalidStart = op("status");
        require(afterInvalidStart["state"] == beforeInvalidStart["state"] &&
                afterInvalidStart["recording"] == beforeInvalidStart["recording"] &&
                afterInvalidStart["single"] == beforeInvalidStart["single"] &&
                afterInvalidStart["file"] == beforeInvalidStart["file"],
                "invalid start changed recording state");
        require(op("start")["ok"].toBool(), "could not start simulator Roll");
        require(poll([&] { return op("history")["blocks"].toString().toULongLong() >= 4; }),
                "simulator Roll did not publish four history blocks");
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_mode(2);
            viewer.set_math_channel_a(0);
            viewer.set_math_use_scalar_b(true);
            viewer.set_math_scalar_b(1);
            viewer.set_math_enabled(true);
            viewer.set_fft_channel(0);
            viewer.set_fft_size(4096);
            viewer.set_fft_size(4097);
            require(viewer.fft_size() == 4096, "controller accepted an unsupported FFT size");
            viewer.set_fft_enabled(true);
            require(poll([&] { return viewer.service_ready() && viewer.math_valid() &&
                    viewer.get_math_data_copy().size() == 4000 &&
                    viewer.get_channel_data_copy(0).size() == 512 &&
                    viewer.fft_valid() && std::abs(viewer.fft_peak_frequency() - 1000.0) <= viewer.fft_frequency_step(); }),
                    "Qt did not analyze the contiguous Roll window");
            require(viewer.history_budget_bytes() == op("status")["history_budget_bytes"].toString().toLongLong() &&
                    viewer.history_used_bytes() > 0 && viewer.history_used_bytes() <= viewer.history_budget_bytes(),
                    "local analysis overwrote the service history telemetry");
            const auto initialStep = viewer.fft_frequency_step();
            QElapsedTimer deepAnalysisTimer;
            deepAnalysisTimer.start();
            viewer.set_fft_size(65536);
            require(poll([&] {
                const auto rate = 2 * viewer.fft_nyquist_frequency();
                const auto step = viewer.fft_frequency_step();
                return viewer.analysis_window_points() == 65000 && viewer.service_ready() &&
                    viewer.get_channel_data_copy(0).size() == 512 && viewer.fft_valid() &&
                    step < initialStep && std::abs(step * 65536 - rate) < 1e-6 &&
                    std::abs(viewer.fft_window_duration() * rate - 65000) < 1e-6 &&
                    std::abs(viewer.fft_peak_frequency() - 1000.0) <= step;
            }),
                    "Qt did not compute FFT from the deep Roll window above the old IPC frame limit");
            std::cout << "Deep Roll IPC and FFT ready in " << deepAnalysisTimer.elapsed() << " ms\n";
            constexpr int geometryIterations = 32;
            qint64 fullGeometryNs = 0;
            qint64 envelopeGeometryNs = 0;
            for (int i = 0; i < geometryIterations; ++i) {
                QElapsedTimer geometryTimer;
                geometryTimer.start();
                const auto full = viewer.getFftMagnitudes();
                fullGeometryNs += geometryTimer.nsecsElapsed();
                geometryTimer.restart();
                const auto envelope = viewer.getFftEnvelope(800);
                envelopeGeometryNs += geometryTimer.nsecsElapsed();
                require(full.size() == 32769 && envelope.size() >= 2 && envelope.size() <= 1602,
                        "deep FFT returned unexpected plot geometry");
            }
            std::cout << "Deep FFT plot preparation mean ns: full=" << fullGeometryNs / geometryIterations
                      << " envelope=" << envelopeGeometryNs / geometryIterations << '\n';
        }
        require(op("stop")["ok"].toBool() &&
                poll([&] { return op("status")["state"] == "finished"; }), "simulator Roll did not stop");
        const auto rollHistory = op("history");
        const auto rollSpans = request({{"v", 1}, {"op", "history_range"}, {"generation", rollHistory["generation"]},
                                        {"sequence", rollHistory["first_sequence"]}, {"channel", 1}, {"blocks", 2}})
                                   ["spans"].toArray();
        require(rollSpans.size() == 2 && rollSpans[0].toObject()["boundary_before"] == "range_start" &&
                rollSpans[1].toObject()["boundary_before"] == "contiguous" &&
                rollSpans[1].toObject()["source"].toInt() == static_cast<int>(hantek::core::SignalSource::Simulated),
                "simulator Roll history lacked sample-clock continuity");
        const auto rollAnalysis = request({{"v", 1}, {"op", "latest"}, {"include_analysis_samples", true},
                                           {"analysis_blocks", 4}});
        const auto rollSamples = QByteArray::fromBase64(rollAnalysis["analysis_f32le"].toArray()[0].toString().toLatin1());
        if (!(rollAnalysis["analysis_blocks"].toInt() == 4 && rollSamples.size() == 16000 &&
              rollAnalysis["analysis_time"].toDouble() < rollAnalysis["time"].toDouble() &&
              rollAnalysis["latest"].toArray()[0].toArray().size() == 512))
            std::cerr << "roll analysis: blocks=" << rollAnalysis["analysis_blocks"].toInt()
                      << " bytes=" << rollSamples.size() << " analysis_time=" << rollAnalysis["analysis_time"].toDouble()
                      << " time=" << rollAnalysis["time"].toDouble()
                      << " preview=" << rollAnalysis["latest"].toArray()[0].toArray().size()
                      << " seq=" << rollAnalysis["sequence"].toString().toStdString()
                      << " first=" << rollHistory["first_sequence"].toString().toStdString()
                      << " last=" << rollHistory["last_sequence"].toString().toStdString()
                      << " history=" << QJsonDocument(request({{"v", 1}, {"op", "history_range"},
                             {"generation", rollHistory["generation"]},
                             {"sequence", QString::number(rollAnalysis["sequence"].toString().toULongLong() - 3)},
                             {"channel", 1}, {"blocks", 4}})).toJson(QJsonDocument::Compact).left(1500).toStdString()
                      << '\n';
        require(rollAnalysis["analysis_blocks"].toInt() == 4 && rollSamples.size() == 16000 &&
                rollAnalysis["analysis_time"].toDouble() < rollAnalysis["time"].toDouble() &&
                rollAnalysis["latest"].toArray()[0].toArray().size() == 512,
                "daemon did not separate multi-block analysis from the latest preview");
        const auto lastAnalysisSequence = rollAnalysis["sequence"].toString().toULongLong();
        require(lastAnalysisSequence >= 3, "multi-block analysis ended before the fourth block");
        require(rollAnalysis["analysis_generation"] == rollHistory["generation"] &&
                rollAnalysis["analysis_first_sequence"] == QString::number(lastAnalysisSequence - 3) &&
                rollAnalysis["analysis_configuration_segment"].isString() &&
                rollAnalysis["analysis_configuration_segment"] == rollSpans[1].toObject()["configuration_segment_id"] &&
                rollAnalysis["analysis_gap_before"].isBool(),
                "daemon did not identify the analysis interval independently of the preview");
        const auto analysisHistory = request({{"v", 1}, {"op", "history_range"},
            {"generation", rollHistory["generation"]}, {"sequence", QString::number(lastAnalysisSequence - 3)},
            {"channel", 1}, {"blocks", 4}})["spans"].toArray();
        QByteArray expectedAnalysis;
        const auto analysisSession = rollAnalysis["analysis_session_id"].toString();
        require(!analysisSession.isEmpty() && !page["session_id"].toString().isEmpty() &&
                analysisSession != page["session_id"].toString(),
                "restarted acquisition reused the previous session identity");
        for (const auto span : analysisHistory) {
            const auto block = span.toObject();
            require(block["session_id"].toString() == analysisSession,
                    "analysis spans crossed a session boundary");
            expectedAnalysis += QByteArray::fromBase64(block["analysis_f32le"].toString().toLatin1());
        }
        require(analysisHistory.size() == 4 && rollSamples == expectedAnalysis,
                "multi-block analysis samples did not match the history in order");
        const auto firstAnalysis = analysisHistory[0].toObject();
        require(firstAnalysis["time_quality"].isDouble() &&
                rollAnalysis["analysis_time_quality"] == firstAnalysis["time_quality"] &&
                rollAnalysis["analysis_host_time_ns"] == firstAnalysis["host_time_ns"],
                "analysis clock metadata did not match the first block");
        const auto rollFile = op("status")["file"].toString();
        {
            hantek::recording::CaptureReader recorded;
            require(recorded.open(QFileInfo(rollFile).filesystemFilePath()).has_value(),
                    "could not open the recording used for the analysis comparison");
            qsizetype comparedBytes = 0;
            for (;;) {
                auto batch = recorded.read_next_block();
                if (!batch) {
                    require(batch.error() == hantek::recording::ReadError::EndOfFile &&
                            recorded.has_completion_trailer(), "Roll recording did not end cleanly");
                    break;
                }
                if (batch->sequence_id < lastAnalysisSequence - 3 || batch->sequence_id > lastAnalysisSequence)
                    continue;
                require(batch->channels[0].size() == 1000, "recorded analysis block has an unexpected size");
                for (const float sample : batch->channels[0]) {
                    require(comparedBytes + 4 <= rollSamples.size() &&
                            qFromLittleEndian<quint32>(rollSamples.constData() + comparedBytes) ==
                                std::bit_cast<quint32>(sample),
                            "daemon analysis samples differ from the persisted recording");
                    comparedBytes += 4;
                }
            }
            require(comparedBytes == rollSamples.size(), "recording lacks part of the daemon analysis interval");
        }
        {
            hantek::presentation::OscilloscopeController replay;
            replay.set_fft_channel(0);
            replay.set_fft_size(1024);
            replay.set_fft_enabled(true);
            require(replay.loadLsrecFile(rollFile), "1 kHz LSREC replay did not open");
            require(poll([&] { return replay.fft_valid() && replay.get_channel_data_copy(0).size() == 1000 &&
                    replay.analysis_window_points() == 1000 &&
                    std::abs(replay.fft_peak_frequency() - 1000.0) <= replay.fft_frequency_step(); }),
                    "1 kHz LSREC replay FFT did not match the reference within one bin");
        }
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_mode(2);
            require(poll([&] { return viewer.service_ready() && !viewer.get_channel_data_copy(0).empty(); }),
                    "could not attach to the completed Roll generation");
            bool clearedAtStart = false;
            QObject::connect(&viewer, &hantek::presentation::OscilloscopeController::runningChanged,
                             &viewer, [&](bool running) {
                if (running) clearedAtStart = viewer.get_channel_data_copy(0).empty() &&
                    viewer.analysis_window_points() == 0;
            });
            viewer.start();
            require(poll([&] { return viewer.is_running(); }) && clearedAtStart,
                    "a new acquisition exposed the previous generation's samples");
            const auto restarted = op("status");
            require(restarted["capture_generation"].isString() &&
                    restarted["capture_generation"] != rollHistory["generation"],
                    "restarted capture reused the previous generation");
            const auto* refresh = refreshTimer(viewer);
            require(refresh && poll([&] { return viewer.service_status() == "recording" &&
                                                 refresh->isActive() && refresh->interval() == 50; }),
                    "restarted Roll capture did not use the fast cadence");
            viewer.stop();
            require(poll([&] { return op("status")["state"] == "finished"; }),
                    "could not stop the restarted Roll capture");
            require(poll([&] { return viewer.service_status() == "finished" &&
                                     refresh->isActive() && refresh->interval() == 150; }),
                    "finished Roll capture did not restore the slow cadence");
        }
        require(configure("sim", "triggered", 3), "could not restore Triggered mode");
        QString previousSingleFile;
        hantek::presentation::OscilloscopeController singleViewer;
        singleViewer.set_mode(2);
        require(poll([&] { return singleViewer.service_ready() && singleViewer.service_channel_mask() == 1; }),
                "Single viewer did not attach");
        for (int arm = 0; arm < 2; ++arm) {
            if (arm == 0) {
                const auto armed = op("arm_single");
                require(armed["ok"].toBool() && armed["state"] == "armed", "Single did not acknowledge arming");
            } else {
                const auto beforePreset = singleViewer.current_preset_name();
                require(singleViewer.setProperty("recordingFlushMs", 175),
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
                const auto current = op("status");
                return current["state"] == "finished" && current["file"].toString() != previousSingleFile;
            }), "Single did not finish a new recording");
            const auto settled = op("status");
            const auto singleFile = settled["file"].toString();
            require(!singleFile.isEmpty() && settled["blocks"] == "1", "Single produced more or fewer than one block");
            require(op("recording")["flush_ms"].toInt() == (arm == 0 ? 250 : 175),
                    "Single recording did not use the expected flush interval");
            hantek::recording::CaptureReader singleReader;
            require(singleReader.open(QFileInfo(singleFile).filesystemFilePath()).has_value() &&
                    singleReader.verify_remaining().has_value() && singleReader.valid_blocks_read() == 1 &&
                    singleReader.has_completion_trailer(),
                    "Single finished before a complete block was available");
            previousSingleFile = singleFile;
        }
        require(op("start")["ok"].toBool(), "could not start continuous simulation after Single");
        require(op("cancel")["ok"].toBool(), "continuous cancellation failed");
        require(poll([&] { return op("status")["state"] == "idle"; }), "cancellation did not settle idle");
        require(op("error")["error"].toString().isEmpty(), "unexpected error");
        for (const double bad : {0.0, 2.5, 60'001.0})
            require(!request({{"v", 1}, {"op", "start"}, {"flush_ms", bad}})["ok"].toBool(),
                    "invalid flush interval was accepted");
        require(!request({{"v", 1}, {"op", "start"}, {"flush_ms", 200}, {"record", false}})["ok"].toBool(),
                "preview-only start accepted a recording flush interval");
        const auto repeat = request({{"v", 1}, {"op", "start"}, {"flush_ms", 200}});
        require(repeat["ok"].toBool() && repeat["file"].toString() != file, "repeat recording failed or reused path");
        require(poll([&] { return op("status")["blocks"].toString().toULongLong() > 0; }), "repeat start failed");
        require(poll([&] { return op("recording")["flush_ms"].toInt() == 200; }),
                "daemon ignored the requested flush interval");
        op("stop");
        require(poll([&] { return op("status")["state"] == "finished"; }), "repeat stop failed");
        const auto rotate = [&](double bytes, bool record = true) {
            return request({{"v", 1}, {"op", "start"}, {"rotate_bytes", bytes}, {"record", record}});
        };
        require(!rotate(0)["ok"].toBool() && !rotate(1.5)["ok"].toBool() &&
                !rotate(1, false)["ok"].toBool(), "invalid rotation request was accepted");
        const auto started = rotate(1);
        require(started["ok"].toBool(), "rotated recording did not start");
        require(poll([&] { return op("status")["blocks"].toString().toULongLong() >= 3; }),
                "rotated recording did not write three blocks");
        require(op("stop")["ok"].toBool(), "rotated recording did not stop");
        require(poll([&] { return op("status")["state"] == "finished"; }), "rotated recording did not finish");
        require(op("recording")["max_rotation_ns"].toString().toULongLong() > 0,
                "recording diagnostics did not report the completed rotation");
        QFile manifestFile(started["manifest"].toString());
        require(manifestFile.open(QIODevice::ReadOnly), "rotated manifest did not open");
        const auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
        manifestFile.close();
        const auto segments = manifest["segments"].toArray();
        require(manifest["final"].toBool() && segments.size() >= 3, "rotated manifest was incomplete");
        require(segments.first().toObject()["file_name"].toString() ==
                QFileInfo(started["file"].toString()).fileName(), "wrong first segment in status");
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
            viewer.set_mode(2);
            require(poll([&] { return viewer.service_ready(); }), "rotation viewer could not attach");
            require(viewer.setProperty("recordingSegmentSeconds", 1), "duration property was unavailable");
            viewer.start();
            require(poll([&] { return viewer.is_running() &&
                    !viewer.recording_manifest().isEmpty() &&
                    viewer.recording_manifest() != started["manifest"].toString(); }),
                    "viewer did not start a new rotated session");
            require(poll([&] { return QFileInfo::exists(viewer.recording_manifest()); }),
                    "viewer recording did not reach a rotation checkpoint");
            viewer.stop();
            require(poll([&] { return op("status")["state"] == "finished"; }),
                    "viewer did not finish the rotated recording");
            QFile viewerManifest(viewer.recording_manifest());
            require(viewerManifest.open(QIODevice::ReadOnly), "viewer manifest was not published");
            const auto finalManifest = QJsonDocument::fromJson(viewerManifest.readAll()).object();
            const auto viewerSegments = finalManifest["segments"].toArray();
            require(finalManifest["final"].toBool() && viewerSegments.size() >= 2,
                    "viewer manifest did not contain multiple completed segments");
            for (const auto segment : viewerSegments) {
                const auto path = QFileInfo(viewerManifest).dir().filePath(segment.toObject()["file_name"].toString());
                hantek::recording::CaptureReader reader;
                require(reader.open(QFileInfo(path).filesystemFilePath()).has_value() &&
                        reader.audit_integrity().status == hantek::recording::CaptureIntegrityStatus::Complete,
                        "viewer segment did not pass integrity audit");
            }
        }
        const auto reserve = [&](double bytes) {
            return request({{"v", 1}, {"op", "start"}, {"disk_reserve_bytes", bytes}});
        };
        require(!reserve(-1)["ok"].toBool(), "negative free-space reserve was accepted");
        const auto reserved = reserve(9007199254740991.0);
        require(reserved["ok"].toBool(), "valid free-space reserve was rejected synchronously");
        require(poll([&] { return op("error")["error"].toString().contains("Espaco livre abaixo da reserva"); }),
                "free-space diagnostic did not reach the service client");
        require(!QFileInfo::exists(reserved["file"].toString()) &&
                !QFileInfo::exists(reserved["manifest"].toString()), "failed reserve created recording files");
        {
            hantek::presentation::OscilloscopeController viewer;
            viewer.set_mode(2);
            require(poll([&] { return viewer.service_ready(); }), "reserve viewer could not attach");
            require(viewer.setProperty("recordingDiskReserveMiB", 0), "reserve property was unavailable");
            require(viewer.setProperty("recordingSyncOnClose", true), "sync property was unavailable");
            require(viewer.setProperty("recordingFlushMs", 175), "flush property was unavailable");
            viewer.start();
            require(poll([&] { return viewer.is_running() && !viewer.recording_manifest().isEmpty() &&
                    viewer.recording_manifest() != reserved["manifest"].toString() &&
                    op("status")["blocks"].toString().toULongLong() > 0; }),
                    "viewer did not apply the disk reserve override");
            viewer.stop();
            require(poll([&] { return op("status")["state"] == "finished"; }),
                    "viewer did not finish the recording with a reserve override");
            require(op("status")["sync_on_close"].toBool(), "viewer sync policy was not applied");
            require(op("recording")["flush_ms"].toInt() == 175, "viewer flush interval was not applied");
            require(QFileInfo::exists(viewer.recording_manifest()), "reserve manifest was not published");
        }
        require(QDir().rename(output, dir.filePath("completed")), "test could not move recording directory");
        require(op("start")["ok"].toBool(), "start request failed unexpectedly");
        require(poll([&] { auto r = op("error"); return r["state"] == "error" &&
                !r["error"].toString().isEmpty(); }), "file-open failure did not reach client");
        const auto failed_recording = op("recording");
        require(failed_recording["blocks"] == "0" && failed_recording["peak_queue_blocks"].toInt(-1) == 0 &&
                failed_recording["max_rotation_ns"] == "0",
                "failed start retained previous recording diagnostics");

        // A user-space peer acknowledges the initial snapshot, then stalls a configure.
        const auto timeoutName = name + "-timeout";
        qputenv("LIBRESCOPE_ENDPOINT", timeoutName.toLatin1());
        QLocalServer silent;
        require(silent.listen(hantek::service::socket_name(timeoutName)), "could not start timeout peer");
        hantek::presentation::OscilloscopeController waiting;
        waiting.set_mode(2);
        auto connectPeer = [&](int mask) {
            require(poll([&] { return silent.hasPendingConnections(); }), "viewer did not connect");
            auto* peer = silent.nextPendingConnection();
            require(poll([&] { return peer->canReadLine(); }), "viewer did not request status");
            const auto snapshot = QJsonDocument::fromJson(peer->readLine()).object();
            require(snapshot["op"] == "latest",
                    "viewer sent a command before refreshing remote settings");
            require(snapshot["include_analysis_samples"].toBool() && !snapshot["include_measurements"].toBool(),
                    "viewer requested duplicate measurements alongside analysis samples");
            QJsonObject status{{"v", 1}, {"ok", true}, {"state", "idle"}, {"device", "sim"},
                               {"mode", "triggered"}, {"storage", "volts"}, {"rate", 3}, {"channel_mask", mask}};
            if (mask == 1) {
                QJsonArray traces{QJsonArray{1.0, 2.0}};
                for (int ch = 1; ch < 8; ++ch) traces.append(QJsonArray{});
                status["latest"] = traces;
                status["preview_revision"] = "1";
            }
            peer->write(QJsonDocument(status).toJson(QJsonDocument::Compact) + '\n');
            peer->flush();
            require(poll([&] { return waiting.service_channel_mask() == mask; }), "viewer did not refresh remote settings");
            return peer;
        };
        auto* stalled = connectPeer(3);
        const auto prior = waiting.current_preset_name();
        require(waiting.applyPreset("SEN_CRANK_INDUCTIVE"), "could not queue preset for rejection test");
        require(poll([&] { return stalled->canReadLine(); }), "missing preset request before rejection");
        require(QJsonDocument::fromJson(stalled->readLine()).object()["op"] == "configure",
                "unexpected request before rejection");
        waiting.single();
        stalled->write("{\"v\":1,\"ok\":false,\"error\":\"preset rejected\"}\n");
        stalled->flush();
        require(poll([&] { return waiting.service_status() == "preset rejected" || stalled->canReadLine(); }) &&
                waiting.service_status() == "preset rejected" && !stalled->canReadLine() &&
                waiting.current_preset_name() == prior,
                "rejected configuration armed Single or changed the confirmed preset");
        require(waiting.applyPreset("SEN_CRANK_INDUCTIVE"), "could not queue preset for mismatched ACK");
        require(poll([&] { return stalled->canReadLine(); }), "missing preset request before mismatched ACK");
        auto mismatched = QJsonDocument::fromJson(stalled->readLine()).object();
        require(mismatched["op"] == "configure", "unexpected request before mismatched ACK");
        waiting.start();
        waiting.set_history_budget_bytes(1024 * 1024);
        waiting.single();
        mismatched["v"] = 1;
        mismatched["ok"] = true;
        mismatched["state"] = "idle";
        mismatched["channel_mask"] = 3;
        stalled->write(QJsonDocument(mismatched).toJson(QJsonDocument::Compact) + '\n');
        stalled->flush();
        require(poll([&] { return stalled->canReadLine(); }), "deferred history request was lost");
        require(QJsonDocument::fromJson(stalled->readLine()).object()["op"] == "configure_history",
                "mismatched configuration sent Start instead of the independent history request");
        stalled->write("{\"v\":1,\"ok\":true,\"state\":\"idle\",\"history_bytes\":\"0\","
                       "\"history_budget_bytes\":\"1048576\"}\n");
        stalled->flush();
        require(poll([&] { return waiting.history_budget_bytes() == 1024 * 1024; }) &&
                !stalled->canReadLine() && waiting.current_preset_name() == prior,
                "mismatched configuration armed Single or changed the confirmed preset");
        require(waiting.applyPreset("SEN_CRANK_INDUCTIVE"), "could not queue preset for timeout test");
        require(poll([&] { return stalled->canReadLine(); }), "missing preset request");
        require(QJsonDocument::fromJson(stalled->readLine()).object()["op"] == "configure", "wrong pending operation");
        waiting.start();
        require(poll([&] { return !waiting.service_ready() && waiting.service_status().contains("Tempo limite"); },
                     7000), "configuration did not time out");
        require(waiting.current_preset_name() == prior && waiting.service_settings().isEmpty(),
                "timed-out configuration was reported as confirmed");
        require(!stalled->canReadLine(), "a queued start was sent after timeout");
        waiting.start(); // Reconnect for status; never replay the abandoned commands.
        auto* recoveryPeer = connectPeer(1);
        require(waiting.current_preset_name() == prior, "reconnect unexpectedly confirmed the abandoned preset");
        require(waiting.get_channel_data_copy(0) == std::vector<float>{1.0f, 2.0f},
                "recovery peer did not publish its initial waveform");
        waiting.start();
        require(poll([&] { return recoveryPeer->canReadLine(); }), "missing start request");
        require(QJsonDocument::fromJson(recoveryPeer->readLine()).object()["op"] == "start",
                "unexpected request before USB recovery");
        const QJsonObject recovery{{"v", 1}, {"ok", true}, {"state", "acquiring"}, {"device", "usb"},
                                   {"channel_mask", 1}, {"recovering_usb", true}, {"gap_pending_sequence", "2"},
                                   {"gap_usb_opcode", 0xc7}, {"gap_usb_direction", "IN"},
                                   {"latest", QJsonArray{QJsonArray{1.0, 2.0}, QJsonArray{}, QJsonArray{},
                                       QJsonArray{}, QJsonArray{}, QJsonArray{}, QJsonArray{}, QJsonArray{}}},
                                   {"preview_revision", "2"}};
        recoveryPeer->write(QJsonDocument(recovery).toJson(QJsonDocument::Compact) + '\n');
        recoveryPeer->flush();
        require(poll([&] { return waiting.replay_position().contains("Aguardando dados do USB") &&
                                  waiting.replay_position().contains("0xC7 IN") &&
                                  waiting.get_channel_data_copy(0).empty(); }),
                "USB recovery status kept a stale waveform");
        require(poll([&] { return recoveryPeer->canReadLine(); }), "viewer stopped polling during USB recovery");
        const auto retry = QJsonDocument::fromJson(recoveryPeer->readLine()).object();
        require(retry["op"] == "latest" && !retry.contains("if_preview_revision"),
                "viewer asked the service to omit the post-recovery snapshot");
        auto resumed = recovery;
        resumed.remove("recovering_usb");
        resumed.remove("gap_pending_sequence");
        resumed["gap_expected_sequence"] = "2";
        resumed["gap_resumed_sequence"] = "3";
        resumed["gap_host_recovery_ns"] = "125000000";
        resumed["sequence"] = "3";
        resumed["preview_revision"] = "3";
        QJsonArray resumedTraces{QJsonArray{3.0, 4.0}};
        for (int ch = 1; ch < 8; ++ch) resumedTraces.append(QJsonArray{});
        resumed["latest"] = resumedTraces;
        QJsonArray resumedMeasurements{QJsonObject{{"rms", 3.5}, {"vpp", QJsonValue::Null}, {"min", 0.0}}};
        for (int ch = 1; ch < 8; ++ch) resumedMeasurements.append(QJsonValue::Null);
        resumed["measurements"] = resumedMeasurements;
        recoveryPeer->write(QJsonDocument(resumed).toJson(QJsonDocument::Compact) + '\n');
        recoveryPeer->flush();
        const auto expectedRecoveryTime = QLocale().toString(125.0, 'f', 1) + " ms (host)";
        require(poll([&] { return waiting.replay_position().contains("retomada em 3") &&
                                  waiting.replay_position().contains("0xC7 IN") &&
                                  waiting.replay_position().contains(expectedRecoveryTime) &&
                                  waiting.get_channel_data_copy(0) == std::vector<float>{3.0f, 4.0f}; }),
                "USB recovery did not restore the waveform with a gap notice");
        require(waiting.getMeasurement(0, "vpp") == "---" && waiting.getMeasurement(0, "vtop") == "---" &&
                waiting.getMeasurement(0, "vmin") == "0,00 V" && waiting.getMeasurement(0, "vrms") == "3,50 V",
                "viewer confused unavailable IPC measurements with zero");

        require(poll([&] { return recoveryPeer->canReadLine(); }), "viewer did not request another preview");
        require(QJsonDocument::fromJson(recoveryPeer->readLine()).object()["op"] == "latest",
                "unexpected request before the wide Vpp preview");
        constexpr double wideVpp = 2.0 * std::numeric_limits<float>::max();
        auto wideMeasurement = resumedMeasurements[0].toObject();
        wideMeasurement["vpp"] = wideVpp;
        resumedMeasurements[0] = wideMeasurement;
        resumed["measurements"] = resumedMeasurements;
        resumed["preview_revision"] = "4";
        recoveryPeer->write(QJsonDocument(resumed).toJson(QJsonDocument::Compact) + '\n');
        recoveryPeer->flush();
        const auto expectedVpp = QLocale(QLocale::Portuguese, QLocale::Brazil).toString(wideVpp, 'f', 2) + " V";
        require(poll([&] { return waiting.getMeasurement(0, "vpp") == expectedVpp; }),
                "viewer narrowed a finite IPC Vpp to float");
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n" << daemon.readAll().toStdString();
        daemon.kill(); daemon.waitForFinished(); return 1;
    }
    daemon.kill(); daemon.waitForFinished();
    return 0;
}
