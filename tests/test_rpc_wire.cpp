// Binary RPC core: codec round trips, golden vectors, framing and dispatch.
#include "hantek/rpc/rpc.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>

using namespace hantek::rpc;

static int total_tests = 0;
static int passed_tests = 0;

#define TEST_ASSERT(cond) do { \
    if (!(cond)) throw std::runtime_error("Assertion failed: " #cond " at line " + std::to_string(__LINE__)); \
} while (0)

template <class F> void run_test(const char* name, F f) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... " << std::flush;
    try {
        f();
        ++passed_tests;
        std::cout << "OK\n";
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    }
}

template <class F> bool throws_wire_error(F f) {
    try { f(); } catch (const WireError&) { return true; }
    return false;
}

enum class Colour : std::uint8_t { Red = 1, Green = 2 };
template <> struct hantek::rpc::WireEnum<Colour> {
    static constexpr bool valid(Colour c) { return c == Colour::Red || c == Colour::Green; }
};

struct Inner {
    std::int16_t a{};
    std::optional<std::string> label;
    bool operator==(const Inner&) const = default;
};
template <> struct hantek::rpc::WireFields<Inner> {
    static constexpr auto fields() { return std::tuple{field("a", &Inner::a), field("label", &Inner::label)}; }
};

struct Sample {
    std::uint8_t u8{};
    std::uint16_t u16{};
    std::uint32_t u32{};
    std::uint64_t u64{};
    std::int8_t i8{};
    std::int32_t i32{};
    std::int64_t i64{};
    float f32{};
    double f64{};
    bool flag{};
    Colour colour{Colour::Red};
    std::string text;
    std::vector<float> samples;
    std::vector<std::uint16_t> raw;
    std::array<std::uint8_t, 3> triple{};
    std::vector<Inner> inners;
    std::optional<double> missing;
    bool operator==(const Sample&) const = default;
};
template <> struct hantek::rpc::WireFields<Sample> {
    static constexpr auto fields() {
        return std::tuple{field("u8", &Sample::u8), field("u16", &Sample::u16), field("u32", &Sample::u32),
                          field("u64", &Sample::u64), field("i8", &Sample::i8), field("i32", &Sample::i32),
                          field("i64", &Sample::i64), field("f32", &Sample::f32), field("f64", &Sample::f64),
                          field("flag", &Sample::flag), field("colour", &Sample::colour), field("text", &Sample::text),
                          field("samples", &Sample::samples), field("raw", &Sample::raw),
                          field("triple", &Sample::triple), field("inners", &Sample::inners),
                          field("missing", &Sample::missing)};
    }
};

Sample make_sample() {
    Sample s;
    s.u8 = 0xAB;
    s.u16 = 0x1234;
    s.u32 = 0xDEADBEEF;
    s.u64 = 0x0102030405060708ull;
    s.i8 = -2;
    s.i32 = -123456;
    s.i64 = std::numeric_limits<std::int64_t>::min();
    s.f32 = -1.5f;
    s.f64 = 3.25;
    s.flag = true;
    s.colour = Colour::Green;
    s.text = "CH1 \xc3\xa1";
    s.samples = {0.0f, 1.0f, -2.5f, std::numeric_limits<float>::infinity()};
    s.raw = {0, 0x0FFF, 0xFFFF};
    s.triple = {7, 8, 9};
    s.inners = {Inner{-1, std::nullopt}, Inner{300, "x"}};
    return s;
}

void test_round_trip() {
    const auto sample = make_sample();
    const auto bytes = encode(sample);
    TEST_ASSERT(decode<Sample>(bytes) == sample);
    // NaN survives bit for bit.
    std::vector<float> nan{std::numeric_limits<float>::quiet_NaN()};
    const auto decoded = decode<std::vector<float>>(encode(nan));
    TEST_ASSERT(decoded.size() == 1 && std::isnan(decoded[0]));
    TEST_ASSERT(decode<std::vector<float>>(encode(std::vector<float>{})).empty());
}

void test_golden_vector() {
    // Platform-independent expected bytes for a small struct.
    Inner inner{0x0102, "hi"};
    const Bytes expected{0x02, 0x01, 0x01, 0x02, 0x00, 0x00, 0x00, 'h', 'i'};
    TEST_ASSERT(encode(inner) == expected);
    const Bytes floats{0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3F, 0x00, 0x00, 0x20, 0xC0};
    TEST_ASSERT(encode(std::vector<float>{1.0f, -2.5f}) == floats);
    const Bytes f64{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x40};
    TEST_ASSERT(encode(3.25) == f64);
    const Bytes i64{0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT(encode(std::int64_t{-2}) == i64);
}

void test_malformed_payloads() {
    const auto bytes = encode(make_sample());
    for (std::size_t cut = 0; cut < bytes.size(); ++cut)
        TEST_ASSERT(throws_wire_error([&] { (void)decode<Sample>(std::span(bytes).first(cut)); }));
    auto trailing = bytes;
    trailing.push_back(0);
    TEST_ASSERT(throws_wire_error([&] { (void)decode<Sample>(trailing); }));
    TEST_ASSERT(throws_wire_error([] { (void)decode<bool>(Bytes{2}); }));
    TEST_ASSERT(throws_wire_error([] { (void)decode<Colour>(Bytes{3}); }));
    // A huge declared count is rejected before any allocation.
    TEST_ASSERT(throws_wire_error([] { (void)decode<std::vector<float>>(Bytes{0xFF, 0xFF, 0xFF, 0x7F, 0, 0}); }));
    TEST_ASSERT(throws_wire_error([] { (void)decode<std::vector<Inner>>(Bytes{0xFF, 0xFF, 0xFF, 0xFF}); }));
    TEST_ASSERT(throws_wire_error([] { (void)decode<std::string>(Bytes{0x05, 0, 0, 0, 'a'}); }));
    // Random input never crashes the decoder.
    std::mt19937 random(1234);
    for (int i = 0; i < 20000; ++i) {
        Bytes noise(random() % 96);
        for (auto& b : noise) b = static_cast<std::uint8_t>(random());
        try { (void)decode<Sample>(noise); } catch (const WireError&) {}
    }
}

void test_array_view_matches_vector() {
    const std::vector<float> values{1, 2, 3};
    TEST_ASSERT(encode(ArrayView<float>{values}) == encode(values));
    const std::vector<std::uint8_t> bytes{1, 2, 3};
    TEST_ASSERT(encode(ByteView{bytes}) == encode(std::vector<std::uint8_t>{1, 2, 3}));
}

using Echo = Method<"test.echo", Inner, Inner>;
using Fail = Method<"test.fail", Empty, Empty>;
using Tick = Event<"test.tick", std::uint32_t>;
static_assert(unique_ids<Echo, Fail, Tick>());

void test_framing_partial_and_batched() {
    Bytes stream;
    append_request<Echo>(stream, 7, Inner{1, "a"});
    append_message(stream, MessageKind::Event, Tick::id, 0, std::uint32_t{42});
    append_request<Echo>(stream, 8, Inner{2, std::nullopt});
    // Feed one byte at a time: frames appear only when complete.
    FrameAssembler assembler;
    std::vector<FrameHeader> headers;
    std::vector<Bytes> payloads;
    for (const auto byte : stream) {
        assembler.feed(std::span(&byte, 1));
        while (auto frame = assembler.next()) {
            headers.push_back(frame->header);
            payloads.emplace_back(frame->payload.begin(), frame->payload.end());
        }
    }
    TEST_ASSERT(!assembler.failed() && headers.size() == 3 && assembler.buffered() == 0);
    TEST_ASSERT(headers[0].kind == MessageKind::Request && headers[0].id == Echo::id && headers[0].request_id == 7);
    TEST_ASSERT(headers[1].kind == MessageKind::Event && decode<std::uint32_t>(payloads[1]) == 42);
    TEST_ASSERT((decode<Inner>(payloads[2]) == Inner{2, std::nullopt}));
    // All at once.
    FrameAssembler batch;
    batch.feed(stream);
    int count = 0;
    while (batch.next()) ++count;
    TEST_ASSERT(count == 3);
    // Header golden bytes.
    Bytes one;
    append_message(one, MessageKind::Event, 0x11223344, 0, std::uint8_t{9});
    const Bytes header{'L', 'S', 'R', 'P', 1, 2, 0, 0, 0x44, 0x33, 0x22, 0x11, 0, 0, 0, 0, 1, 0, 0, 0, 9};
    TEST_ASSERT(one == header);
}

void test_framing_rejects_invalid_streams() {
    const auto failed_after = [](Bytes bytes, std::size_t max_payload = max_payload_size) {
        FrameAssembler assembler(max_payload);
        assembler.feed(bytes);
        while (assembler.next()) {}
        return assembler.failed();
    };
    Bytes frame;
    append_message(frame, MessageKind::Event, Tick::id, 0, std::uint32_t{1});
    auto bad_magic = frame; bad_magic[0] = 'X';
    auto bad_version = frame; bad_version[4] = 9;
    auto bad_kind = frame; bad_kind[5] = 7;
    TEST_ASSERT(failed_after(bad_magic) && failed_after(bad_version) && failed_after(bad_kind));
    TEST_ASSERT(failed_after(frame, 2)); // payload larger than the receiver's limit
    auto oversized = frame;
    oversized[16] = 0xFF; oversized[17] = 0xFF; oversized[18] = 0xFF; oversized[19] = 0xFF;
    TEST_ASSERT(failed_after(oversized));
    // A truncated frame is incomplete, not failed: the peer may still send the rest.
    FrameAssembler partial;
    partial.feed(std::span(frame).first(frame.size() - 1));
    TEST_ASSERT(!partial.next() && !partial.failed());
}

void test_dispatch() {
    Dispatcher dispatcher;
    dispatcher.bind<Echo>([](const Inner& request) -> Result<Inner> { return Inner{static_cast<std::int16_t>(request.a + 1), request.label}; });
    dispatcher.bind<Fail>([](const Empty&) -> Result<Empty> { return reject("not now"); });
    TEST_ASSERT(throws_wire_error([&] { dispatcher.bind<Echo>([](const Inner& r) -> Result<Inner> { return r; }); }));

    Bytes requests;
    append_request<Echo>(requests, 1, Inner{41, "q"});
    append_request<Fail>(requests, 2, Empty{});
    append_message(requests, MessageKind::Request, name_id("test.unknown"), 3, Empty{});
    append_frame(requests, MessageKind::Request, Echo::id, 4, 0, [](Writer& w) { w.scalar<std::uint8_t>(1); });

    FrameAssembler in;
    in.feed(requests);
    Bytes replies;
    while (auto frame = in.next()) dispatcher.dispatch(*frame, replies);
    FrameAssembler out;
    out.feed(replies);
    auto first = out.next();
    TEST_ASSERT(first && first->header.request_id == 1);
    const auto echo = decode_response<Echo>(*first);
    TEST_ASSERT(echo && echo->a == 42 && echo->label == "q");
    auto second = out.next();
    const auto fail = decode_response<Fail>(*second);
    TEST_ASSERT(!fail && fail.error().code == ErrorCode::Rejected && fail.error().message == "not now");
    auto third = out.next();
    TEST_ASSERT(third && third->header.request_id == 3 && (third->header.flags & FrameFlags::Error));
    TEST_ASSERT(decode<RpcError>(third->payload).code == ErrorCode::UnknownMethod);
    auto fourth = out.next();
    TEST_ASSERT(fourth && fourth->header.request_id == 4);
    TEST_ASSERT(decode<RpcError>(fourth->payload).code == ErrorCode::MalformedRequest);
    TEST_ASSERT(!out.next() && !out.failed());
}

int main() {
    std::cout << "=== TestRpcWire ===\n";
    run_test("Round trip of every wire type", test_round_trip);
    run_test("Golden little-endian vectors", test_golden_vector);
    run_test("Truncated, trailing, invalid and random payloads", test_malformed_payloads);
    run_test("Borrowed views encode like owned values", test_array_view_matches_vector);
    run_test("Framing with partial reads and batched frames", test_framing_partial_and_batched);
    run_test("Framing rejects magic, version, kind and size errors", test_framing_rejects_invalid_streams);
    run_test("Dispatch, error responses and unknown methods", test_dispatch);
    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    return passed_tests == total_tests ? 0 : 1;
}
