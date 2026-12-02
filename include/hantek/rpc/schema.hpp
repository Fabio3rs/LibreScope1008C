#pragma once
// Describes wire types as JSON for tools outside C++ (Python tests, agents).
// The description is generated from the same WireFields used by the codec,
// so it cannot drift from the binary format.
//
//   scalar:   "u8" "u16" "u32" "u64" "i8" "i16" "i32" "i64" "f32" "f64" "bool" "string"
//   enum:     {"enum": "<scalar>"}
//   optional: {"optional": T}
//   vector:   {"vector": T}
//   array:    {"array": T, "size": N}
//   struct:   {"struct": [["field", T], ...]}
#include "hantek/rpc/wire.hpp"

#include <string>
#include <type_traits>

namespace hantek::rpc {

template <class T> struct WireSchema;

template <class T> void describe(std::string& out) { WireSchema<T>::write(out); }

namespace detail {
template <class T> constexpr const char* scalar_name() {
    if constexpr (std::is_same_v<T, bool>) {
        return "bool";
    } else if constexpr (std::is_floating_point_v<T>) {
        return sizeof(T) == 4 ? "f32" : "f64";
    } else if constexpr (std::is_signed_v<T>) {
        return sizeof(T) == 1 ? "i8" : sizeof(T) == 2 ? "i16" : sizeof(T) == 4 ? "i32" : "i64";
    } else {
        return sizeof(T) == 1   ? "u8"
               : sizeof(T) == 2 ? "u16"
               : sizeof(T) == 4 ? "u32"
                                : "u64";
    }
}
} // namespace detail

template <class T> requires(WireArithmetic<T> || std::is_same_v<T, bool>) struct WireSchema<T> {
    static void write(std::string& out) { out += '"' + std::string(detail::scalar_name<T>()) + '"'; }
};
template <WireEnumeration E> struct WireSchema<E> {
    // Value names are listed when the enum provides them (index = value).
    static void write(std::string& out) {
        out += "{\"enum\":\"" + std::string(detail::scalar_name<std::underlying_type_t<E>>()) + '"';
        if constexpr (requires { WireEnum<E>::names; }) {
            out += ",\"names\":[";
            for (std::size_t i = 0; i < WireEnum<E>::names.size(); ++i) {
                out += (i ? ",\"" : "\"") + std::string(WireEnum<E>::names[i]) +
                       '"';
            }
            out += ']';
        }
        out += '}';
    }
};
template <> struct WireSchema<std::string> {
    static void write(std::string& out) { out += "\"string\""; }
};
template <> struct WireSchema<Empty> {
    static void write(std::string& out) { out += "{\"struct\":[]}"; }
};
template <class T> struct WireSchema<std::optional<T>> {
    static void write(std::string& out) {
        out += "{\"optional\":";
        describe<T>(out);
        out += '}';
    }
};
template <class T> struct WireSchema<std::vector<T>> {
    static void write(std::string& out) {
        out += "{\"vector\":";
        describe<T>(out);
        out += '}';
    }
};
template <class T, std::size_t N> struct WireSchema<std::array<T, N>> {
    static void write(std::string& out) {
        out += "{\"array\":";
        describe<T>(out);
        out += ",\"size\":" + std::to_string(N) + '}';
    }
};
template <HasWireFields T> struct WireSchema<T> {
    static void write(std::string& out) {
        // The encoded default value lets other languages start from T{}.
        if constexpr (std::is_default_constructible_v<T> && requires(Writer& w, const T& v) { WireCodec<T>::write(w, v); }) {
            constexpr char hex[] = "0123456789abcdef";
            out += "{\"default\":\"";
            for (const auto byte : encode(T{})) {
                out += hex[byte >> 4];
                out += hex[byte & 15];
            }
            out += "\",\"struct\":[";
        } else {
            out += "{\"struct\":[";
        }
        bool first = true;
        std::apply([&](auto... fields) {
            ((out += (std::exchange(first, false) ? "" : ","), out += "[\"" + std::string(fields.name) + "\",",
              describe<typename decltype(fields)::value_type>(out), out += ']'), ...);
        }, WireFields<T>::fields());
        out += "]}";
    }
};

// {"methods": {"name": {"id": N, "request": T, "response": T}}, "events": {...}}
template <class... Contracts> std::string contract_schema() {
    std::string out = "{\"protocol_version\":" + std::to_string(protocol_version) + ",\"contracts\":{";
    bool first = true;
    const auto one = [&]<class C>() {
        if (!std::exchange(first, false)) {
            out += ',';
        }
        out += '"' + std::string(C::name) + "\":{\"id\":" + std::to_string(C::id);
        if constexpr (requires { typename C::request_type; }) {
            out += ",\"request\":";
            describe<typename C::request_type>(out);
            out += ",\"response\":";
            describe<typename C::response_type>(out);
        } else {
            out += ",\"event\":";
            describe<typename C::payload_type>(out);
        }
        out += '}';
    };
    (one.template operator()<Contracts>(), ...);
    out += "}}";
    return out;
}

} // namespace hantek::rpc
