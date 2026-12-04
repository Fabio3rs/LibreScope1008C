// librescope_acqd --serve: typed binary RPC over the local transport.
//
// Each connection is an RpcPeer. Requests are answered on the connection's
// reader thread; the writer thread sends responses, status events and, for
// subscribed clients, preview frames encoded from the newest snapshot when the
// client is ready for them. One StatusBroadcaster thread waits on Preview
// changes and hands the current status to every subscribed peer.
#include "acquisition_session.hpp"
#include "local_transport.hpp"
#include "preview_encoder.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/rpc/schema.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <vector>

namespace hantek::service {
namespace {

namespace a = api;

class RpcPeer final : public PeerHandler {
public:
    RpcPeer(AcquisitionSession& session, Outbox& outbox) : session_(session), outbox_(outbox) { bind(); }

    void on_frame(const rpc::FrameView& frame, rpc::Bytes& out) override {
        if (frame.header.id == a::GetPreview::id) {
            return preview_reply(frame, out);
        }
        if (frame.header.id == a::Subscribe::id || frame.header.id == a::Unsubscribe::id) {
            dispatcher_.dispatch(frame, out);
            outbox_.wake();
            return;
        }
        dispatcher_.dispatch(frame, out);
    }

    std::optional<Clock::time_point> stream(rpc::Bytes& out) override {
        std::unique_lock lock(mutex_);
        if (!subscription_) {
            return std::nullopt;
        }
        if (pending_status_) {
            rpc::append_message(out, rpc::MessageKind::Event, a::StatusChanged::id, 0, *pending_status_);
            pending_status_.reset();
        }
        if (subscription_->max_rate_hz == 0) {
            return std::nullopt;
        }
        const auto now = Clock::now();
        const auto revision = session_.preview().snapshot().revision;
        if (sent_revision_ && revision == *sent_revision_) {
            return std::nullopt;
        }
        if (now < next_frame_) {
            return next_frame_;
        }
        const auto shape = subscription_->shape;
        const auto interval = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / subscription_->max_rate_hz));
        next_frame_ = now + interval;
        const auto generation = generation_;
        lock.unlock();
        // Encoded only now that the client can take it, from the newest snapshot.
        const auto mark = out.size();
        const auto source = session_.preview_source();
        stream_encoder_.append(out, rpc::MessageKind::Event, a::PreviewEvent::id, 0, source, shape,
                               session_.preview(), std::nullopt);
        lock.lock();
        // A Subscribe or Unsubscribe answered meanwhile replaced the shape: drop the
        // stale frame and keep the new subscription's state, so its first frame is sent.
        if (generation != generation_) {
            out.resize(mark);
            return subscription_ ? std::optional{Clock::now()} : std::nullopt;
        }
        sent_revision_ = source.snapshot.revision;
        return std::nullopt;
    }

    // Broadcaster thread: the newest status; repeated statuses are not resent.
    // The broadcaster may still hold this peer after the connection closed and
    // its Outbox was destroyed, so the Outbox is touched only under mutex_ while
    // the connection is open; on_close() runs before the Outbox is destroyed.
    void observe(const a::ServiceStatus& status, bool preview_changed) {
        std::scoped_lock lock(mutex_);
        if (closed_ || !subscription_) {
            return;
        }
        bool wake = preview_changed;
        if (status != last_status_) {
            last_status_ = status;
            pending_status_ = status;
            wake = true;
        }
        if (wake) {
            outbox_.wake();
        }
    }

    void on_close() override {
        std::scoped_lock lock(mutex_);
        closed_ = true;
        subscription_.reset();
        pending_status_.reset();
    }

private:
    template <class M, class F> void on(F handler) { dispatcher_.bind<M>(std::move(handler)); }

    void bind() {
        on<a::Hello>([](const a::HelloRequest &r)
                         -> rpc::Result<a::HelloReply> {
            if (r.min_version > rpc::protocol_version ||
                r.max_version < rpc::protocol_version) {
                return std::unexpected(
                    rpc::RpcError{rpc::ErrorCode::UnsupportedVersion,
                                  "unsupported protocol version"});
            }
            return a::HelloReply{rpc::protocol_version, "librescope_acqd",
                {a::Hello::id, a::GetStatus::id, a::Configure::id, a::SetUsbCalibration::id,
                 a::PrepareUsbCalibration::id, a::MeasureUsbCalibration::id, a::GetUsbCalibration::id,
                 a::CancelUsbCalibration::id, a::Start::id, a::StartInDirectory::id, a::Stop::id, a::Cancel::id,
                 a::Reconnect::id, a::GetRecording::id, a::GetPreview::id, a::Subscribe::id, a::Unsubscribe::id,
                 a::ConfigureHistory::id, a::GetHistory::id, a::GetHistoryBlock::id, a::GetHistoryRange::id,
                 a::ConfigureGenerator::id, a::StartGenerator::id, a::StopGenerator::id, a::ReadGenerator::id},
                {a::StatusChanged::id, a::PreviewEvent::id}};
        });
        on<a::GetStatus>([this](const rpc::Empty&) -> rpc::Result<a::ServiceStatus> { return session_.status(); });
        on<a::Configure>([this](const a::AcquisitionConfig& c) { return session_.configure(c); });
        on<a::SetUsbCalibration>([this](const std::string& path) { return session_.set_usb_calibration(path); });
        on<a::PrepareUsbCalibration>([this](const rpc::Empty&) { return session_.prepare_usb_calibration(); });
        on<a::MeasureUsbCalibration>([this](const a::UsbCalibrationRequest& request) { return session_.measure_usb_calibration(request); });
        on<a::GetUsbCalibration>([this](const rpc::Empty&) -> rpc::Result<a::UsbCalibrationStatus> { return session_.usb_calibration_status(); });
        on<a::CancelUsbCalibration>([this](const std::string& output) -> rpc::Result<a::UsbCalibrationStatus> { return session_.usb_calibration_status(output); });
        on<a::Start>([this](const a::StartRequest& r) { return session_.start(r); });
        on<a::StartInDirectory>([this](const a::StartInDirectoryRequest& r) {
            return session_.start(r.start, r.directory);
        });
        on<a::Stop>([this](const rpc::Empty&) -> rpc::Result<a::ServiceStatus> { return session_.stop(); });
        on<a::Cancel>([this](const rpc::Empty&) -> rpc::Result<a::ServiceStatus> { return session_.cancel(); });
        on<a::Reconnect>([this](const rpc::Empty&) { return session_.reconnect(); });
        on<a::GetRecording>([this](const rpc::Empty&) -> rpc::Result<a::RecordingReport> {
            return session_.recording_report();
        });
        on<a::ConfigureHistory>([this](const a::HistoryBudget& b) { return session_.configure_history(b.bytes); });
        on<a::GetHistory>([this](const rpc::Empty&) -> rpc::Result<a::HistoryStatus> { return session_.history_status(); });
        on<a::GetHistoryBlock>([this](const a::HistoryBlockRequest& r) { return session_.history_block(r); });
        on<a::GetHistoryRange>([this](const a::HistoryRangeRequest& r) { return session_.history_range(r); });
        on<a::ConfigureGenerator>([this](const a::GeneratorConfig& c) { return session_.configure_generator(c); });
        on<a::StartGenerator>([this](const rpc::Empty&) { return session_.start_generator(); });
        on<a::StopGenerator>([this](const rpc::Empty&) { return session_.stop_generator(); });
        on<a::ReadGenerator>([this](const rpc::Empty&) { return session_.readback_generator(); });
        on<a::Subscribe>([this](const a::SubscribeRequest &r)
                             -> rpc::Result<a::ServiceStatus> {
            constexpr int MAX_PREVIEW_RATE_HZ = 1000;
            if (r.max_rate_hz > MAX_PREVIEW_RATE_HZ) {
                return rpc::reject("max_rate_hz must be at most 1000");
            }
            if (auto invalid = validate(r.shape)) {
                return std::unexpected(*invalid);
            }
            auto status = session_.status();
            std::scoped_lock lock(mutex_);
            subscription_ = r;
            ++generation_;
            sent_revision_ = r.shape.if_revision ? std::optional{r.shape.if_revision} : std::nullopt;
            last_status_ = status;
            next_frame_ = {};
            return status;
        });
        on<a::Unsubscribe>(
            [this](const rpc::Empty &) -> rpc::Result<rpc::Empty> {
                std::scoped_lock lock(mutex_);
                subscription_.reset();
                ++generation_;
                pending_status_.reset();
                return rpc::Empty{};
            });
    }

    static std::optional<rpc::RpcError> validate(const a::PreviewRequest& r) {
        if (r.analysis_blocks < 1 || r.analysis_blocks > max_analysis_blocks ||
            (r.analysis_blocks > 1 && !r.analysis)) {
            return rpc::RpcError{
                rpc::ErrorCode::Rejected,
                "analysis_blocks requires analysis samples and 1.." +
                    std::to_string(max_analysis_blocks)};
        }
        if (r.analysis_points > Preview::measurement_points ||
            (r.analysis_points && !r.analysis)) {
            return rpc::RpcError{
                rpc::ErrorCode::Rejected,
                "analysis_points requires analysis samples and 1.." +
                    std::to_string(Preview::measurement_points)};
        }
        return std::nullopt;
    }

    // The preview reply is encoded outside the session lock from the snapshot.
    void preview_reply(const rpc::FrameView& frame, rpc::Bytes& out) {
        const auto respond_error = [&](rpc::RpcError error) {
            rpc::append_message(out, rpc::MessageKind::Response, a::GetPreview::id, frame.header.request_id, error,
                                rpc::FrameFlags::Error);
        };
        a::PreviewRequest request;
        try {
            request = rpc::decode<a::PreviewRequest>(frame.payload);
        } catch (const rpc::WireError& e) {
            return respond_error({rpc::ErrorCode::MalformedRequest, e.what()});
        }
        if (auto invalid = validate(request)) {
            return respond_error(*invalid);
        }
        auto status = session_.status();
        const auto source = session_.preview_source();
        status.gaps.pending_sequence = source.snapshot.gaps.pending;
        reply_encoder_.append(out, rpc::MessageKind::Response, a::GetPreview::id, frame.header.request_id, source,
                              request, session_.preview(), std::move(status));
    }

    AcquisitionSession& session_;
    Outbox& outbox_;
    rpc::Dispatcher dispatcher_;
    PreviewEncoder reply_encoder_;   // reader thread
    PreviewEncoder stream_encoder_;  // writer thread
    std::mutex mutex_;
    std::optional<a::SubscribeRequest> subscription_;
    std::optional<a::ServiceStatus> last_status_, pending_status_;
    std::optional<std::uint64_t> sent_revision_;
    std::uint64_t generation_{0}; // bumped by Subscribe/Unsubscribe
    bool closed_{false};
    Clock::time_point next_frame_{};
};

class PeerRegistry {
public:
    void add(const std::shared_ptr<RpcPeer>& peer) {
        std::scoped_lock lock(mutex_);
        std::erase_if(peers_, [](const auto& weak) { return weak.expired(); });
        peers_.push_back(peer);
    }
    void observe(const a::ServiceStatus& status, bool preview_changed) {
        std::vector<std::shared_ptr<RpcPeer>> alive;
        {
            std::scoped_lock lock(mutex_);
            for (const auto &weak : peers_) {
                if (auto peer = weak.lock()) {
                    alive.push_back(std::move(peer));
                }
            }
        }
        for (const auto &peer : alive) {
            peer->observe(status, preview_changed);
        }
    }

private:
    std::mutex mutex_;
    std::vector<std::weak_ptr<RpcPeer>> peers_;
};

} // namespace

std::string rpc_schema() {
    return rpc::contract_schema<a::Hello, a::GetStatus, a::Configure, a::SetUsbCalibration, a::PrepareUsbCalibration, a::MeasureUsbCalibration, a::GetUsbCalibration,
        a::CancelUsbCalibration,
                                a::Start, a::StartInDirectory, a::Stop, a::Cancel, a::Reconnect,
                                a::GetRecording, a::GetPreview, a::Subscribe, a::Unsubscribe, a::ConfigureHistory,
                                a::GetHistory, a::GetHistoryBlock, a::GetHistoryRange, a::ConfigureGenerator,
                                a::StartGenerator, a::StopGenerator, a::ReadGenerator, a::StatusChanged,
                                a::PreviewEvent>();
}

int serve(int argc, char** argv, const std::atomic_bool& keep_serving) {
    if (argc != 4) {
        std::cerr << "Usage: librescope_acqd --serve NAME EXISTING_RECORDING_DIRECTORY\n";
        return 1;
    }
    try {
        auto directory = std::filesystem::absolute(argument_path(argv[3]));
        if (!std::filesystem::is_directory(directory)) {
            throw std::runtime_error("Invalid recording directory");
        }
        constexpr int MAX_SERVICE_NAME_BYTES = 64;
        const std::string name = argv[2];
        if (name.empty() || name.size() > MAX_SERVICE_NAME_BYTES ||
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
                std::string::npos) {
            throw std::runtime_error("Invalid service name");
        }
        AcquisitionSession session(directory);
        PeerRegistry registry;
        // Status and preview changes are pushed to subscribers; no client polls.
        // The jthread destructor stops it also when listen_local throws.
        std::jthread broadcaster([&](std::stop_token stop) {
            constexpr auto STATUS_RECHECK_INTERVAL = std::chrono::milliseconds{100};
            auto seen = session.preview().changes();
            std::uint64_t revision = 0;
            while (!stop.stop_requested()) {
                seen = session.preview().wait_for_change(seen, STATUS_RECHECK_INTERVAL);
                const auto status = session.status();
                const auto current = session.preview().snapshot().revision;
                registry.observe(status, std::exchange(revision, current) != current);
            }
        });
        listen_local(name, keep_serving, [&](Outbox& outbox) {
            auto peer = std::make_shared<RpcPeer>(session, outbox);
            registry.add(peer);
            return std::shared_ptr<PeerHandler>(peer);
        });
        broadcaster.request_stop();
        broadcaster.join();
        const auto error = session.shutdown();
        if (!error.empty()) {
            std::cerr << error << '\n';
        }
        return error.empty() ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

} // namespace hantek::service
