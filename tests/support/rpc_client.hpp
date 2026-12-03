#pragma once

#include "hantek/rpc/frame.hpp"
#include "hantek/rpc/rpc.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace hantek::test {

class RpcClient {
public:
    static constexpr auto DEFAULT_CONNECT_TIMEOUT = std::chrono::seconds(8);

    RpcClient() = default;
    ~RpcClient();

    RpcClient(RpcClient&& other) noexcept;
    RpcClient& operator=(RpcClient&& other) noexcept;
    RpcClient(const RpcClient&) = delete;
    RpcClient& operator=(const RpcClient&) = delete;

    static std::expected<RpcClient, std::string> connect(
        const std::filesystem::path& runtime_dir,
        std::string_view endpoint,
        std::chrono::milliseconds timeout = DEFAULT_CONNECT_TIMEOUT);

    static bool endpoint_exists(
        const std::filesystem::path& runtime_dir,
        std::string_view endpoint);

    void close() noexcept;
    [[nodiscard]] bool is_open() const noexcept;

    bool write_raw(std::span<const std::uint8_t> bytes);

    template <class M>
    rpc::Result<typename M::response_type> call(const typename M::request_type& req = {}) {
        rpc::Bytes out;
        const std::uint32_t req_id = next_request_id_++;
        rpc::append_message(out, rpc::MessageKind::Request, M::id, req_id, req);
        if (!write_raw(out)) {
            return std::unexpected(rpc::RpcError{rpc::ErrorCode::Internal, "write failed"});
        }
        while (true) {
            auto frame = read_next_frame();
            if (!frame) {
                return std::unexpected(rpc::RpcError{rpc::ErrorCode::Internal, frame.error()});
            }
            if (frame->kind == rpc::MessageKind::Event || frame->kind == rpc::MessageKind::Stream) {
                continue;
            }
            if (frame->kind != rpc::MessageKind::Response || frame->request_id != req_id) {
                return std::unexpected(rpc::RpcError{rpc::ErrorCode::Internal, "mismatched response frame"});
            }
            if (frame->flags & rpc::FrameFlags::Error) {
                return std::unexpected(rpc::decode<rpc::RpcError>(frame->payload));
            }
            return rpc::decode<typename M::response_type>(frame->payload);
        }
    }

private:
    struct RawFrame {
        rpc::MessageKind kind{rpc::MessageKind::Response};
        std::uint16_t flags{};
        std::uint32_t id{};
        std::uint32_t request_id{};
        rpc::Bytes payload;
    };

    struct Impl;
    Impl* impl_ = nullptr;
    std::uint32_t next_request_id_ = 1;

    explicit RpcClient(Impl* impl) noexcept : impl_(impl) {}
    std::expected<RawFrame, std::string> read_next_frame();
};

} // namespace hantek::test
