#include "hantek/service/acquisition.hpp"
#include "hantek/protocol/packets.hpp"
#include "hantek/service/socket_name.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <iostream>
#include <sstream>
#include <thread>

namespace hantek::service {
namespace {

QJsonObject error(QString detail) {
    return {{"ok", false}, {"error", detail}};
}

struct Session {
    QDir directory;
    QString device{"sim"}, storage{"volts"}, mode{"triggered"};
    int rate{3}, channels{4};
    QString state{"idle"}, file, last_error;
    Preview preview;
    std::atomic_bool running{false}, done{false};
    // Written by the worker, read only after it has joined.
    QString worker_error;
    std::jthread worker;

    explicit Session(const QDir& dir) : directory(dir) {}
    ~Session() { running = false; }

    void refresh() {
        if (done.exchange(false)) {
            worker.join();
            last_error = worker_error;
            state = last_error.isEmpty() ? "finished" : "error";
        } else if (state == "starting" && preview.recording) {
            state = "recording";
        }
    }

    QJsonObject status() const {
        return {{"ok", true}, {"state", state}, {"device", device}, {"storage", storage},
                {"mode", mode}, {"rate", rate}, {"channels", channels}, {"file", file},
                {"blocks", QString::number(preview.blocks.load())}, {"error", last_error}};
    }

    QJsonObject handle(const QJsonObject& request) {
        refresh();
        if (request.value("v").toDouble() != 1) return error("unsupported version");
        const auto op = request.value("op").toString();
        if (op == "status" || op == "recording" || op == "error") return status();
        if (op == "latest" || op == "measurements") {
            const auto batch = preview.read();
            auto reply = status();
            reply["sequence"] = QString::number(batch.sequence_id);
            reply["time"] = batch.timestamp_seconds;
            reply["sample_rate_hz"] = batch.sample_rate_hz;
            QJsonArray data;
            for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
                if (op == "latest") {
                    QJsonArray samples;
                    for (float v : batch.channels[ch]) samples.append(v);
                    data.append(samples);
                } else if (batch.is_channel_active(ch)) {
                    const auto st = batch.calculate_statistics(ch);
                    data.append(QJsonObject{{"min", st.min_volts}, {"max", st.max_volts},
                        {"mean", st.mean_volts}, {"rms", st.rms_volts}, {"vpp", st.vpp_volts},
                        {"frequency", st.estimated_freq_hz}});
                } else data.append(QJsonValue::Null);
            }
            reply[op] = data;
            return reply;
        }
        if (op == "stop") {
            if (worker.joinable()) { running = false; state = "stopping"; }
            return status();
        }
        if (op != "configure" && op != "start") return error("unknown operation");
        if (worker.joinable()) return error("acquisition in progress");
        if (op == "configure") {
            const auto d = request.value("device").toString();
            const auto s = request.value("storage").toString();
            const auto m = request.value("mode").toString();
            const auto r = request.value("rate").toInt(-1);
            const auto c = request.value("channels").toInt(-1);
            if ((d != "sim" && d != "usb") || (s != "volts" && s != "raw") ||
                (s == "raw" && d != "usb") || (m != "triggered" && m != "roll" && m != "scan") ||
                r < 0 || static_cast<size_t>(r) >= core::selectable_sample_rates.size() || c < 1 || c > 8)
                return error("invalid acquisition configuration");
            const auto acquisition_mode = m == "scan" ? core::AcquisitionMode::Scan :
                (m == "roll" ? core::AcquisitionMode::Roll : core::AcquisitionMode::Triggered);
            const auto code = core::selectable_sample_rates[r];
            if ((d == "usb" && !protocol::supports_usb_rate(acquisition_mode, code)) ||
                (d == "sim" && (m == "scan" || code == core::SampleRateCode::Rate_Roll)))
                return error("unsupported rate or mode for selected device");
            device = d; storage = s; mode = m; rate = r; channels = c;
            return status();
        }

        file = directory.absoluteFilePath("capture-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".lsrec");
        const QStringList args = {"librescope_acqd", "--device", device, "--storage", storage,
            "--mode", mode, "--rate", QString::number(rate), "--channels", QString::number(channels),
            "--duration", "0", "--verify", "--output", file};
        preview.reset();
        preview.blocks = 0; preview.recording = false;
        worker_error.clear(); last_error.clear();
        running = true; state = "starting";
        worker = std::jthread([this, args] {
            std::vector<std::string> strings;
            for (const auto& a : args) strings.push_back(a.toStdString());
            std::vector<char*> argv;
            for (auto& a : strings) argv.push_back(a.data());
            std::ostringstream errors;
            try {
                if (run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview, errors)) {
                    worker_error = QString::fromStdString(errors.str()).trimmed();
                    if (worker_error.isEmpty()) worker_error = "acquisition error";
                }
            } catch (const std::exception& e) { worker_error = QString::fromUtf8(e.what()); }
            preview.recording = false;
            done = true;
        });
        return status();
    }
};
} // namespace

int serve(int argc, char** argv, const std::atomic_bool& keep_serving) {
    QCoreApplication app(argc, argv);
    if (argc != 4) {
        std::cerr << "Usage: librescope_acqd --serve NAME EXISTING_RECORDING_DIRECTORY\n";
        return 1;
    }
    const auto name = QString::fromLocal8Bit(argv[2]);
    QDir directory(app.arguments().at(3));
    if (!directory.exists() || !QRegularExpression("^[a-zA-Z0-9_-]{1,64}$").match(name).hasMatch()) {
        std::cerr << "Invalid endpoint name or recording directory\n"; return 1;
    }
    const auto endpoint = socket_name(name);
    if (endpoint.isEmpty()) { std::cerr << "Private local socket directory unavailable\n"; return 1; }
#ifdef Q_OS_WIN
    const auto lock_dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!QDir().mkpath(lock_dir)) { std::cerr << "Cannot create service lock directory\n"; return 1; }
#else
    const auto lock_dir = QFileInfo(endpoint).absolutePath();
#endif
    QLockFile lock(QDir(lock_dir).filePath(name + ".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) { std::cerr << "Endpoint already in use\n"; return 1; }
    Session session(directory);
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
#ifndef Q_OS_WIN
    struct stat info{};
    if (::lstat(QFile::encodeName(endpoint).constData(), &info) == 0) {
        if (!S_ISSOCK(info.st_mode) || info.st_uid != ::geteuid()) {
            std::cerr << "Endpoint exists and is not an owned socket\n"; return 1;
        }
        QLocalSocket probe;
        probe.connectToServer(endpoint);
        if (probe.waitForConnected(500) || probe.error() != QLocalSocket::ConnectionRefusedError ||
            !QLocalServer::removeServer(endpoint)) {
            std::cerr << "Existing endpoint is active or unavailable\n"; return 1;
        }
    } else if (errno != ENOENT) {
        std::cerr << "Cannot inspect local socket path\n"; return 1;
    }
#endif
    if (!server.listen(endpoint)) { std::cerr << server.errorString().toStdString() << "\n"; return 1; }
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        while (auto* peer = server.nextPendingConnection()) {
            peer->setReadBufferSize(4097);
            QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            auto receive = [peer, &session] {
                while (peer->canReadLine()) {
                    auto line = peer->readLine(4097);
                    if (!line.endsWith('\n') || peer->bytesToWrite() > 128 * 1024) { peer->abort(); return; }
                    const auto request = QJsonDocument::fromJson(line);
                    auto reply = request.isObject() ? session.handle(request.object()) : error("invalid JSON request");
                    reply["v"] = 1;
                    peer->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                }
                if (peer->bytesAvailable() >= 4096) peer->abort();
            };
            QObject::connect(peer, &QLocalSocket::readyRead, peer, receive);
            receive();
        }
    });
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        session.refresh();
        if (!keep_serving) {
            server.close();
            session.running = false;
            if (session.worker.joinable()) {
                session.worker.join();
                session.done = false;
                session.last_error = session.worker_error;
            }
            if (!session.last_error.isEmpty()) std::cerr << session.last_error.toStdString() << "\n";
            app.exit(session.last_error.isEmpty() ? 0 : 1);
        }
    });
    timer.start(100);
    std::cout << "Listening on " << endpoint.toStdString() << std::endl;
    return app.exec();
}
} // namespace hantek::service
