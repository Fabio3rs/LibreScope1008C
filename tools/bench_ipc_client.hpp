#pragma once
// JSON line protocol client used by librescope_ipc_bench. It mirrors the
// request and decoding work OscilloscopeController performs per frame.
#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace bench {

inline constexpr const char* protocol_name = "json-v1";

struct Load {
    int channels{8};
    int rate{3};
    bool analysis{true};
    bool record{false};
    int analysis_points{0};
};

struct FrameResult {
    bool fresh{};
    size_t bytes{};
    size_t samples{};
    double decode_ms{};
};

class Client {
public:
    bool connect(const QString& endpoint) {
        socket_.connectToServer(endpoint);
        return socket_.waitForConnected(200);
    }
    bool connected() const { return socket_.state() == QLocalSocket::ConnectedState; }
    void close() { socket_.abort(); }
    const std::string& last_error() const { return error_; }

    bool configure(const Load& load) {
        return ok(request({{"op", "configure"}, {"device", "sim"}, {"storage", "volts"}, {"mode", "triggered"},
                           {"rate", load.rate}, {"channel_mask", (1 << load.channels) - 1},
                           {"record", load.record}}));
    }
    bool start(const Load&) { return ok(request({{"op", "start"}})); }
    bool stop() { return ok(request({{"op", "stop"}})); }
    bool status() { return ok(request({{"op", "status"}})); }

    bool frame(const Load& load, FrameResult& result) {
        QJsonObject message{{"op", "latest"}, {"include_preview_positions", true}};
        if (load.analysis) message["include_analysis_samples"] = true;
        if (load.analysis_points) message["analysis_points"] = load.analysis_points;
        if (!revision_.isEmpty()) message["if_preview_revision"] = revision_;
        QByteArray line;
        if (!exchange(message, line)) return false;
        result.bytes = static_cast<size_t>(line.size());
        QElapsedTimer decode;
        decode.start();
        const auto reply = QJsonDocument::fromJson(line).object();
        if (!reply.value("ok").toBool()) { error_ = reply.value("error").toString().toStdString(); return false; }
        revision_ = reply.value("preview_revision").toString();
        const auto traces = reply.value("latest").toArray();
        if (traces.size() == 8) {
            result.fresh = true;
            const auto positions = reply.value("preview_sample_indices").toArray();
            for (int ch = 0; ch < 8; ++ch) {
                for (const auto value : traces[ch].toArray()) display_[ch].push_back(static_cast<float>(value.toDouble()));
                for (const auto value : positions[ch].toArray()) offsets_[ch].push_back(value.toDouble());
                display_[ch].clear();
                offsets_[ch].clear();
            }
            const auto windows = reply.value("analysis_f32le").toArray();
            for (const auto window : windows) {
                const auto decoded = QByteArray::fromBase64Encoding(window.toString().toLatin1(),
                                                                    QByteArray::AbortOnBase64DecodingErrors);
                if (!decoded) { error_ = "invalid base64"; return false; }
                analysis_.resize(decoded.decoded.size() / sizeof(float));
                if (!analysis_.empty()) std::memcpy(analysis_.data(), decoded.decoded.constData(), decoded.decoded.size());
                result.samples += analysis_.size();
            }
        }
        result.decode_ms = decode.nsecsElapsed() / 1e6;
        return true;
    }

private:
    bool exchange(const QJsonObject& request, QByteArray& line) {
        auto message = request;
        message["v"] = 1;
        socket_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
        if (!socket_.waitForBytesWritten(5000)) { error_ = "write timeout"; return false; }
        while (!socket_.canReadLine())
            if (!socket_.waitForReadyRead(5000)) { error_ = "read timeout"; return false; }
        line = socket_.readLine();
        return true;
    }
    QJsonObject request(const QJsonObject& message) {
        QByteArray line;
        if (!exchange(message, line)) return {};
        return QJsonDocument::fromJson(line).object();
    }
    bool ok(const QJsonObject& reply) {
        if (reply.value("ok").toBool()) return true;
        error_ = reply.value("error").toString("no reply").toStdString();
        return false;
    }

    QLocalSocket socket_;
    QString revision_;
    std::string error_;
    std::array<std::vector<float>, 8> display_;
    std::array<std::vector<double>, 8> offsets_;
    std::vector<float> analysis_;
};

} // namespace bench
