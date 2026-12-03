#pragma once
// Typed little-endian wire codec for LibreScope RPC.
//
// The Reader/Writer/WireCodec/WireFields design is adapted from
// cpp-webview-gui (src/app/binary_rpc.h, src/app/wire_codec.h),
// MIT License, Copyright (c) 2025 Fabio R. Sluzala. This version adds
// 8..64-bit integers, float32, validated enums, std::array, bulk transfer
// of contiguous numeric arrays and borrowed views. It has no Qt dependency.
//
// Representation (independent of the host ABI):
//  - integers: fixed width, little-endian, two's complement
//  - bool: one byte, 0 or 1 (other values are rejected)
//  - float/double: IEEE-754 binary32/binary64 bit pattern, little-endian
//  - enums: their underlying integer; WireEnum<T>::valid() rejects unknown values
//  - string/bytes/vector: u32 element count followed by the elements
//  - optional: bool presence byte followed by the value when present
//  - array<T, N>: N elements, no count
//  - structs: the WireFields<T> members in declaration order, no padding
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

namespace hantek::rpc {

static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559,
              "the wire format requires IEEE-754 floating point");

using Bytes = std::vector<std::uint8_t>;

// Largest payload either side accepts. Eight channels of 65,536 float32
// analysis samples plus raw16 history pages fit with room for metadata.
inline constexpr std::size_t max_payload_size = std::size_t{8} * 1024 * 1024;

class WireError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

template <class T>
concept WireArithmetic = (std::integral<T> || std::floating_point<T>) && !std::same_as<T, bool> &&
                         (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8);

namespace detail {
inline constexpr int WIRE_BITS_PER_BYTE = 8;

template <class T> using Bits = std::conditional_t<sizeof(T) == 1, std::uint8_t,
    std::conditional_t<sizeof(T) == 2, std::uint16_t, std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;

template <WireArithmetic T> constexpr Bits<T> to_bits(T value) noexcept { return std::bit_cast<Bits<T>>(value); }
template <WireArithmetic T> constexpr T from_bits(Bits<T> bits) noexcept { return std::bit_cast<T>(bits); }
} // namespace detail

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {
        if (bytes.size() > max_payload_size) {
            throw WireError("payload too large");
        }
    }

    template <WireArithmetic T> [[nodiscard]] T scalar() {
        require(sizeof(T));
        detail::Bits<T> bits = 0;
        for (std::size_t i = 0; i < sizeof(T); ++i) {
            bits |= static_cast<detail::Bits<T>>(
                static_cast<detail::Bits<T>>(bytes_[offset_ + i]) << (detail::WIRE_BITS_PER_BYTE * i));
        }
        offset_ += sizeof(T);
        return detail::from_bits<T>(bits);
    }

    [[nodiscard]] std::uint32_t count(std::size_t element_size) {
        const auto n = scalar<std::uint32_t>();
        // Reject before allocating: every element needs at least one byte.
        if (element_size && n > unread_size() / element_size) {
            throw WireError("truncated sequence");
        }
        if (!element_size && n > max_payload_size) {
            throw WireError("sequence too long");
        }
        return n;
    }

    [[nodiscard]] std::span<const std::uint8_t> raw(std::size_t size) {
        require(size);
        const auto result = bytes_.subspan(offset_, size);
        offset_ += size;
        return result;
    }

    // Copies a little-endian numeric block into a reusable vector.
    template <WireArithmetic T> void array_into(std::vector<T>& values) {
        const auto n = count(sizeof(T));
        const auto block = raw(std::size_t{n} * sizeof(T));
        values.resize(n);
        if (n == 0) {
            return;
        }
        if constexpr (std::endian::native == std::endian::little) {
            std::memcpy(values.data(), block.data(), block.size());
        } else {
            for (std::uint32_t i = 0; i < n; ++i) {
                Reader element(block.subspan(std::size_t{i} * sizeof(T), sizeof(T)));
                values[i] = element.scalar<T>();
            }
        }
    }

    [[nodiscard]] std::size_t unread_size() const noexcept { return bytes_.size() - offset_; }
    [[nodiscard]] std::size_t offset() const noexcept { return offset_; }

    void finish() const {
        if (offset_ != bytes_.size()) {
            throw WireError("trailing bytes");
        }
    }

private:
    void require(std::size_t size) const {
        if (size > bytes_.size() - offset_) {
            throw WireError("truncated payload");
        }
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t offset_ = 0;
};

class Writer {
public:
    Writer() = default;
    // Appends to a caller-owned buffer so frames can be built without copies.
    explicit Writer(Bytes& out) : out_(&out) {}

    template <WireArithmetic T> void scalar(T value) {
        reserve_more(sizeof(T));
        const auto bits = detail::to_bits(value);
        for (std::size_t i = 0; i < sizeof(T); ++i) {
            buffer().push_back(static_cast<std::uint8_t>(bits >> (detail::WIRE_BITS_PER_BYTE * i)));
        }
    }

    void count(std::size_t n) {
        if (n > (std::numeric_limits<std::uint32_t>::max)() ||
            n > max_payload_size) {
            throw WireError("sequence too long");
        }
        scalar(static_cast<std::uint32_t>(n));
    }

    void raw(std::span<const std::uint8_t> bytes) {
        reserve_more(bytes.size());
        buffer().insert(buffer().end(), bytes.begin(), bytes.end());
    }

    template <WireArithmetic T> void array(std::span<const T> values) {
        count(values.size());
        elements(values);
    }

    // Appends numeric elements without a count (see ChunkedView).
    template <WireArithmetic T> void elements(std::span<const T> values) {
        if constexpr (std::endian::native == std::endian::little) {
            reserve_more(values.size_bytes());
            const auto bytes = std::as_bytes(values);
            const auto* first = reinterpret_cast<const std::uint8_t*>(bytes.data());
            buffer().insert(buffer().end(), first, first + bytes.size());
        } else {
            for (const auto value : values) {
                scalar(value);
            }
        }
    }

    // Overwrites a u32 already written at offset (used for frame lengths).
    void patch_u32(std::size_t offset, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) {
            buffer().at(offset + i) =
                static_cast<std::uint8_t>(value >> (detail::WIRE_BITS_PER_BYTE * i));
        }
    }

    [[nodiscard]] std::size_t size() const noexcept { return out_ ? out_->size() : own_.size(); }
    [[nodiscard]] Bytes take() && { return out_ ? std::move(*out_) : std::move(own_); }
    [[nodiscard]] const Bytes& bytes() const noexcept { return out_ ? *out_ : own_; }

private:
    Bytes& buffer() noexcept { return out_ ? *out_ : own_; }
    void reserve_more(std::size_t n) {
        if (n > max_payload_size * 2 || size() > max_payload_size * 2 - n) {
            throw WireError("message too large");
        }
    }

    Bytes own_;
    Bytes* out_ = nullptr;
};

// ---- codecs ---------------------------------------------------------------

template <class T> struct WireCodec;

// Field descriptions shared by the codec and contract tooling.
template <class T, class M> struct WireField {
    const char* name;
    M T::* member;
    using value_type = M;
};
template <class T, class M> constexpr WireField<T, M> field(const char* name, M T::* member) { return {name, member}; }

template <class T> struct WireFields;
template <class T> concept HasWireFields = requires { WireFields<T>::fields(); };

// Enumerations opt in with a validity check for decoded values.
template <class E> struct WireEnum;
template <class E> concept WireEnumeration = std::is_enum_v<E> && requires(E value) {
    { WireEnum<E>::valid(value) } -> std::convertible_to<bool>;
};

template <class T> concept Encodable = requires(Writer& w, const T& v) { WireCodec<T>::write(w, v); };
template <class T> concept Decodable = requires(Reader& r) { { WireCodec<T>::read(r) } -> std::same_as<T>; };

template <> struct WireCodec<bool> {
    static bool read(Reader& r) {
        const auto value = r.scalar<std::uint8_t>();
        if (value > 1) {
            throw WireError("invalid boolean");
        }
        return value == 1;
    }
    static void write(Writer& w, bool value) { w.scalar<std::uint8_t>(value ? 1 : 0); }
};

template <WireArithmetic T> struct WireCodec<T> {
    static T read(Reader& r) { return r.scalar<T>(); }
    static void write(Writer& w, T value) { w.scalar(value); }
};

template <WireEnumeration E> struct WireCodec<E> {
    using U = std::underlying_type_t<E>;
    static E read(Reader& r) {
        const auto value = static_cast<E>(r.scalar<U>());
        if (!WireEnum<E>::valid(value)) {
            throw WireError("invalid enumeration value");
        }
        return value;
    }
    static void write(Writer& w, E value) { w.scalar(static_cast<U>(value)); }
};

template <> struct WireCodec<std::string> {
    static std::string read(Reader& r) {
        const auto data = r.raw(r.count(1));
        return {reinterpret_cast<const char*>(data.data()), data.size()};
    }
    static void write(Writer& w, std::string_view value) {
        w.count(value.size());
        w.raw({reinterpret_cast<const std::uint8_t*>(value.data()), value.size()});
    }
};

// Borrows bytes from the received payload; valid only while the payload is alive.
struct ByteView {
    std::span<const std::uint8_t> bytes;
};
template <> struct WireCodec<ByteView> {
    static ByteView read(Reader& r) { return {r.raw(r.count(1))}; }
    static void write(Writer& w, ByteView value) {
        w.count(value.bytes.size());
        w.raw(value.bytes);
    }
};

// Borrows a contiguous numeric block for encoding without copying it into a vector.
template <WireArithmetic T> struct ArrayView {
    std::span<const T> values;
};
template <WireArithmetic T> struct WireCodec<ArrayView<T>> {
    static void write(Writer& w, ArrayView<T> value) { w.array(value.values); }
};

// Several contiguous blocks encoded as one array, without joining them first.
template <WireArithmetic T> struct ChunkedView {
    std::vector<std::span<const T>> chunks;
};
template <WireArithmetic T> struct WireCodec<ChunkedView<T>> {
    static void write(Writer& w, const ChunkedView<T>& value) {
        std::size_t total = 0;
        for (const auto chunk : value.chunks) {
            total += chunk.size();
        }
        w.count(total);
        for (const auto chunk : value.chunks) {
            w.elements(chunk);
        }
    }
};

template <class T> struct WireCodec<std::optional<T>> {
    static std::optional<T> read(Reader& r) {
        if (!WireCodec<bool>::read(r)) {
            return std::nullopt;
        }
        return WireCodec<T>::read(r);
    }
    static void write(Writer& w, const std::optional<T>& value) {
        WireCodec<bool>::write(w, value.has_value());
        if (value) {
            WireCodec<T>::write(w, *value);
        }
    }
};

template <class T> struct WireCodec<std::vector<T>> {
    static std::vector<T> read(Reader& r) {
        std::vector<T> values;
        if constexpr (WireArithmetic<T>) {
            r.array_into(values);
        } else {
            const auto n = r.count(1);
            values.reserve(n);
            for (std::uint32_t i = 0; i < n; ++i) {
                values.push_back(WireCodec<T>::read(r));
            }
        }
        return values;
    }
    static void write(Writer& w, const std::vector<T>& values) {
        if constexpr (WireArithmetic<T>) {
            w.array(std::span<const T>(values));
        } else {
            w.count(values.size());
            for (const auto &value : values) {
                WireCodec<T>::write(w, value);
            }
        }
    }
};

template <class T, std::size_t N> struct WireCodec<std::array<T, N>> {
    static std::array<T, N> read(Reader& r) {
        std::array<T, N> values{};
        for (auto &value : values) {
            value = WireCodec<T>::read(r);
        }
        return values;
    }
    static void write(Writer& w, const std::array<T, N>& values) {
        for (const auto &value : values) {
            WireCodec<T>::write(w, value);
        }
    }
};

template <HasWireFields T> struct WireCodec<T> {
    static T read(Reader& r) {
        T value{};
        std::apply([&](auto... fields) {
            ((value.*(fields.member) = WireCodec<typename decltype(fields)::value_type>::read(r)), ...);
        }, WireFields<T>::fields());
        return value;
    }
    static void write(Writer& w, const T& value) {
        std::apply([&](auto... fields) {
            (WireCodec<typename decltype(fields)::value_type>::write(w, value.*(fields.member)), ...);
        }, WireFields<T>::fields());
    }
};

// Empty request/response bodies.
struct Empty {};
template <> struct WireCodec<Empty> {
    static Empty read(Reader&) { return {}; }
    static void write(Writer&, Empty) {}
};

template <class T> void encode(Writer& w, const T& value) { WireCodec<T>::write(w, value); }

template <class T> [[nodiscard]] Bytes encode(const T& value) {
    Writer w;
    WireCodec<T>::write(w, value);
    return std::move(w).take();
}

// Decodes a complete payload; trailing bytes are an error.
template <class T> [[nodiscard]] T decode(std::span<const std::uint8_t> payload) {
    Reader r(payload);
    auto value = WireCodec<T>::read(r);
    r.finish();
    return value;
}

} // namespace hantek::rpc
