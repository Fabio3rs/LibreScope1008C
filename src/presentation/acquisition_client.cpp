#include "hantek/presentation/acquisition_client.hpp"

namespace hantek::presentation {

namespace api = service::api;

AcquisitionClient::AcquisitionClient(QObject* parent) : QObject(parent) {
    constexpr int PENDING_TIMEOUT_CHECK_INTERVAL_MS = 250;
    socket_.setReadBufferSize(0);
    timer_.setInterval(PENDING_TIMEOUT_CHECK_INTERVAL_MS);
    connect(&timer_, &QTimer::timeout, this, &AcquisitionClient::check_timeouts);
    connect(&socket_, &QLocalSocket::connected, this, [this] {
        assembler_ = rpc::FrameAssembler{};
        emit connected();
    });
    connect(&socket_, &QLocalSocket::readyRead, this, &AcquisitionClient::read_frames);
    connect(&socket_, &QLocalSocket::disconnected, this, [this] {
        fail_pending(QStringLiteral("service disconnected"));
        emit disconnected(QStringLiteral("service disconnected"));
    });
    connect(&socket_, &QLocalSocket::errorOccurred, this,
            [this](QLocalSocket::LocalSocketError) {
                if (socket_.state() != QLocalSocket::ConnectedState) {
                    emit disconnected(socket_.errorString());
                }
            });
}

void AcquisitionClient::connect_to(const QString& endpoint) {
    if (socket_.state() != QLocalSocket::UnconnectedState) {
        return;
    }
    socket_.connectToServer(endpoint);
}

void AcquisitionClient::abort(const QString& reason) {
    const bool was_open = socket_.state() != QLocalSocket::UnconnectedState;
    {
        const QSignalBlocker blocker(&socket_);
        socket_.abort();
    }
    timer_.stop();
    fail_pending(reason.isEmpty() ? QStringLiteral("service disconnected") : reason);
    if (was_open) {
        emit disconnected(reason);
    }
}

void AcquisitionClient::fail_pending(const QString& reason) {
    auto pending = std::move(pending_);
    pending_.clear();
    const rpc::RpcError error{rpc::ErrorCode::Internal, reason.toStdString()};
    for (auto &[id, entry] : pending) {
        entry.done(nullptr, &error);
    }
}

void AcquisitionClient::check_timeouts() {
    if (pending_.empty()) {
        timer_.stop();
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    for (const auto &[id, entry] : pending_) {
        if (entry.deadline <= now) {
            return abort(QStringLiteral("no reply from the service"));
        }
    }
}

void AcquisitionClient::read_frames() {
    while (socket_.bytesAvailable() > 0) {
        const auto count = socket_.read(buffer_.data(), static_cast<qint64>(buffer_.size()));
        if (count <= 0) {
            break;
        }
        bytes_received_ += static_cast<std::uint64_t>(count);
        assembler_.feed(buffer_.data(), static_cast<std::size_t>(count));
        while (auto frame = assembler_.next()) {
            const auto& header = frame->header;
            if (header.kind == rpc::MessageKind::Response) {
                const auto found = pending_.find(header.request_id);
                if (found == pending_.end() ||
                    found->second.method != header.id) {
                    return abort(
                        QStringLiteral("unexpected reply from the service"));
                }
                auto done = std::move(found->second.done);
                pending_.erase(found);
                done(&*frame, nullptr);
                if (!is_connected()) {
                    return;
                }
                continue;
            }
            if (header.kind != rpc::MessageKind::Event) {
                continue;
            }
            try {
                if (header.id == api::StatusChanged::id && on_status) {
                    on_status(rpc::decode<api::ServiceStatus>(frame->payload));
                } else if (header.id == api::PreviewEvent::id && on_preview) {
                    const auto began = std::chrono::steady_clock::now();
                    auto preview = rpc::decode<api::PreviewFrame>(frame->payload);
                    last_decode_ = std::chrono::steady_clock::now() - began;
                    on_preview(std::move(preview));
                }
            } catch (const rpc::WireError&) {
                return abort(QStringLiteral("invalid event from the service"));
            }
            if (!is_connected()) {
                return;
            }
        }
        if (assembler_.failed()) {
            return abort(QString::fromStdString("invalid service stream: " +
                                                assembler_.error()));
        }
    }
}

} // namespace hantek::presentation
