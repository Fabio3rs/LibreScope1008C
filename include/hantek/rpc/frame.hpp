#pragma once
// Message framing for LibreScope RPC, independent of the byte transport.
//
// Every message is a 20-byte little-endian header followed by its payload:
//
//   offset size field
//   0      4    magic        "LSRP" (0x4C 0x53 0x52 0x50)
//   4      1    version      protocol_version
//   5      1    kind         MessageKind
//   6      2    flags        FrameFlags
//   8      4    id           method or event identifier
//   12     4    request_id   correlates a Response with its Request; 0 for events
//   16     4    payload_size bytes after the header
//
// A Response with FrameFlags::Error carries an RpcError payload instead of
// the method's response type.
#include "hantek/rpc/wire.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace hantek::rpc {

inline constexpr std::array<std::uint8_t, 4> frame_magic{'L', 'S', 'R', 'P'};
inline constexpr std::uint8_t protocol_version = 1;
inline constexpr std::size_t frame_header_size = 20;

enum class MessageKind : std::uint8_t { Request = 0, Response = 1, Event = 2, Stream = 3 };

namespace FrameFlags {
inline constexpr std::uint16_t Error = 1U << 0;
}

struct FrameHeader {
    MessageKind kind{MessageKind::Request};
    std::uint16_t flags{};
    std::uint32_t id{};
    std::uint32_t request_id{};
    std::uint32_t payload_size{};
};

enum class ErrorCode : std::uint32_t {
    UnknownMethod = 1,
    MalformedRequest = 2,
    UnsupportedVersion = 3,
    Rejected = 4,     // the service refused the request; message explains why
    Internal = 5,
};

struct RpcError {
    ErrorCode code{ErrorCode::Internal};
    std::string message;
};

template <> struct WireEnum<ErrorCode> {
    static constexpr bool valid(ErrorCode c) {
        return c >= ErrorCode::UnknownMethod && c <= ErrorCode::Internal;
    }
};
template <> struct WireFields<RpcError> {
    static constexpr auto fields() {
        return std::tuple{field("code", &RpcError::code), field("message", &RpcError::message)};
    }
};

// Appends one frame to out. The payload is written in place by fill(Writer&),
// and the header's size is patched afterwards, so no payload copy is made.
template <class Fill>
void append_frame(Bytes& out, MessageKind kind, std::uint32_t id, std::uint32_t request_id,
                  std::uint16_t flags, Fill&& fill) {
    constexpr int FRAME_PAYLOAD_SIZE_OFFSET_BYTES = 16;
    const auto start = out.size();
    Writer w(out);
    w.raw(frame_magic);
    w.scalar(protocol_version);
    w.scalar(static_cast<std::uint8_t>(kind));
    w.scalar(flags);
    w.scalar(id);
    w.scalar(request_id);
    w.scalar(std::uint32_t{0});
    try {
        fill(w);
    } catch (...) {
        out.resize(start);
        throw;
    }
    const auto payload = out.size() - start - frame_header_size;
    if (payload > max_payload_size) {
        out.resize(start);
        throw WireError("payload too large");
    }
    w.patch_u32(start + FRAME_PAYLOAD_SIZE_OFFSET_BYTES, static_cast<std::uint32_t>(payload));
}

template <class T>
void append_message(Bytes& out, MessageKind kind, std::uint32_t id, std::uint32_t request_id, const T& body,
                    std::uint16_t flags = 0) {
    append_frame(out, kind, id, request_id, flags, [&](Writer& w) { encode(w, body); });
}

struct FrameView {
    FrameHeader header;
    std::span<const std::uint8_t> payload; // valid until the next FrameAssembler call
};

// Reassembles frames from arbitrary read sizes. Malformed input puts the
// assembler in a failed state: the stream can no longer be trusted and the
// connection should be closed.
class FrameAssembler {
public:
    explicit FrameAssembler(std::size_t max_payload = max_payload_size) : max_payload_(max_payload) {}

    void feed(std::span<const std::uint8_t> data) {
        compact();
        buffer_.insert(buffer_.end(), data.begin(), data.end());
    }
    void feed(const char* data, std::size_t size) {
        feed({reinterpret_cast<const std::uint8_t*>(data), size});
    }

    // Returns the next complete frame, or nullopt when more bytes are needed
    // or the stream failed (check failed()).
    std::optional<FrameView> next() {
        if (!error_.empty()) {
            return std::nullopt;
        }
        const auto available = std::span(buffer_).subspan(consumed_);
        if (available.size() < frame_header_size) {
            return std::nullopt;
        }
        if (!std::equal(frame_magic.begin(), frame_magic.end(),
                        available.begin())) {
            return fail("bad frame magic");
        }
        Reader r(available.first(frame_header_size));
        (void)r.raw(frame_magic.size());
        const auto version = r.scalar<std::uint8_t>();
        if (version != protocol_version) {
            return fail("unsupported protocol version");
        }
        const auto kind = r.scalar<std::uint8_t>();
        if (kind > static_cast<std::uint8_t>(MessageKind::Stream)) {
            return fail("unknown message kind");
        }
        FrameHeader header;
        header.kind = static_cast<MessageKind>(kind);
        header.flags = r.scalar<std::uint16_t>();
        header.id = r.scalar<std::uint32_t>();
        header.request_id = r.scalar<std::uint32_t>();
        header.payload_size = r.scalar<std::uint32_t>();
        if (header.payload_size > max_payload_) {
            return fail("frame payload too large");
        }
        if (available.size() - frame_header_size < header.payload_size) {
            return std::nullopt;
        }
        consumed_ += frame_header_size + header.payload_size;
        return FrameView{header, available.subspan(frame_header_size, header.payload_size)};
    }

    [[nodiscard]] bool failed() const noexcept { return !error_.empty(); }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] std::size_t buffered() const noexcept { return buffer_.size() - consumed_; }

private:
    std::optional<FrameView> fail(const char* reason) {
        error_ = reason;
        return std::nullopt;
    }
    void compact() {
        if (!consumed_) {
            return;
        }
        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(consumed_));
        consumed_ = 0;
    }

    std::size_t max_payload_;
    Bytes buffer_;
    std::size_t consumed_ = 0;
    std::string error_;
};

} // namespace hantek::rpc
