#pragma once
// Typed methods, events and request dispatch for LibreScope RPC.
//
// A contract names a method and its request/response structs:
//
//   using Start = rpc::Method<"acquisition.start", StartRequest, ServiceStatus>;
//
// Identifiers are FNV-1a hashes of the names (as in cpp-webview-gui's
// method_id). Dispatcher::bind rejects duplicate identifiers, so a hash
// collision between two contract names is detected when the server starts;
// check_unique_ids() verifies a contract list at compile time.
#include "hantek/rpc/frame.hpp"
#include "hantek/rpc/wire.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace hantek::rpc {

template <std::size_t N> struct FixedName {
    char value[N]{};
    constexpr FixedName(const char (&text)[N]) { std::copy_n(text, N, value); }
    [[nodiscard]] constexpr std::string_view view() const { return {value, N - 1}; }
};

[[nodiscard]] constexpr std::uint32_t name_id(std::string_view name) {
    constexpr auto FNV1A_OFFSET_BASIS = 2166136261U;
    constexpr auto FNV1A_PRIME = 16777619U;
    std::uint32_t hash = FNV1A_OFFSET_BASIS;
    for (const char c : name) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= FNV1A_PRIME;
    }
    return hash;
}

template <FixedName Name, class Request, class Response> struct Method {
    using request_type = Request;
    using response_type = Response;
    static constexpr std::string_view name = Name.view();
    static constexpr std::uint32_t id = name_id(name);
    static_assert(id != 0, "method identifier 0 is reserved");
};

template <FixedName Name, class Payload> struct Event {
    using payload_type = Payload;
    static constexpr std::string_view name = Name.view();
    static constexpr std::uint32_t id = name_id(name);
    static_assert(id != 0, "event identifier 0 is reserved");
};

template <class... Contracts> [[nodiscard]] constexpr bool unique_ids() {
    constexpr std::array<std::uint32_t, sizeof...(Contracts)> ids{Contracts::id...};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        for (std::size_t j = i + 1; j < ids.size(); ++j) {
            if (ids[i] == ids[j]) {
                return false;
            }
        }
    }
    return true;
}

template <class T> using Result = std::expected<T, RpcError>;

[[nodiscard]] inline std::unexpected<RpcError> reject(std::string message) {
    return std::unexpected(RpcError{ErrorCode::Rejected, std::move(message)});
}

// Server side: decodes typed requests, calls the bound handler and appends the
// correlated Response frame (or an error Response) to the output buffer.
class Dispatcher {
public:
    using Handler = std::function<void(std::uint32_t request_id, Reader&, Bytes& out)>;

    template <class M, class F> void bind(F handler) {
        auto adapter = [handler = std::move(handler)](std::uint32_t request_id, Reader& reader, Bytes& out) {
            auto request = WireCodec<typename M::request_type>::read(reader);
            reader.finish();
            Result<typename M::response_type> result = handler(request);
            if (result) {
                append_message(out, MessageKind::Response, M::id, request_id, *result);
            } else {
                append_message(out, MessageKind::Response, M::id, request_id,
                               result.error(), FrameFlags::Error);
            }
        };
        if (!handlers_.emplace(M::id, std::move(adapter)).second) {
            throw WireError("duplicate RPC method identifier");
        }
        names_.emplace(M::id, M::name);
    }

    // Handles one Request frame. Decoding failures and unknown methods are
    // answered with error responses; the connection stays usable.
    void dispatch(const FrameView& frame, Bytes& out) const {
        const auto& header = frame.header;
        const auto found = handlers_.find(header.id);
        if (found == handlers_.end()) {
            append_message(out, MessageKind::Response, header.id, header.request_id,
                           RpcError{ErrorCode::UnknownMethod, "unknown method"}, FrameFlags::Error);
            return;
        }
        const auto start = out.size();
        try {
            Reader reader(frame.payload);
            found->second(header.request_id, reader, out);
        } catch (const WireError& e) {
            out.resize(start);
            append_message(out, MessageKind::Response, header.id, header.request_id,
                           RpcError{ErrorCode::MalformedRequest, e.what()}, FrameFlags::Error);
        } catch (const std::exception& e) {
            out.resize(start);
            append_message(out, MessageKind::Response, header.id, header.request_id,
                           RpcError{ErrorCode::Internal, e.what()}, FrameFlags::Error);
        }
    }

    [[nodiscard]] std::string_view name(std::uint32_t id) const {
        const auto found = names_.find(id);
        return found == names_.end() ? std::string_view{} : found->second;
    }

private:
    std::unordered_map<std::uint32_t, Handler> handlers_;
    std::unordered_map<std::uint32_t, std::string_view> names_;
};

// Client side: encodes a typed request frame.
template <class M>
void append_request(Bytes& out, std::uint32_t request_id, const typename M::request_type& request) {
    append_message(out, MessageKind::Request, M::id, request_id, request);
}

// Decodes a Response frame for method M.
template <class M> [[nodiscard]] Result<typename M::response_type> decode_response(const FrameView& frame) {
    if (frame.header.kind != MessageKind::Response ||
        frame.header.id != M::id) {
        return std::unexpected(
            RpcError{ErrorCode::MalformedRequest, "unexpected response"});
    }
    if (frame.header.flags & FrameFlags::Error) {
        return std::unexpected(decode<RpcError>(frame.payload));
    }
    return decode<typename M::response_type>(frame.payload);
}

} // namespace hantek::rpc
