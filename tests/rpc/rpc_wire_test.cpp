// Binary RPC core: codec round trips, golden vectors, framing and dispatch.
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <string>

#include "hantek/rpc/rpc.hpp"

using namespace hantek::rpc;

namespace {

enum class Colour : std::uint8_t { Red = 1, Green = 2 };

struct Inner {
    std::int16_t a{};
    std::optional<std::string> label;
    bool operator==(const Inner&) const = default;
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

} // namespace

template <> struct hantek::rpc::WireEnum<Colour> {
    static constexpr bool valid(Colour c) { return c == Colour::Red || c == Colour::Green; }
};

template <> struct hantek::rpc::WireFields<Inner> {
    static constexpr auto fields() { return std::tuple{field("a", &Inner::a), field("label", &Inner::label)}; }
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

namespace {

Sample make_sample() {
    Sample s;
    s.u8 = 0xAB;
    s.u16 = 0x1234;
    s.u32 = 0xDEADBEEF;
    s.u64 = 0x0102030405060708ULL;
    s.i8 = -2;
    s.i32 = -123456;
    s.i64 = std::numeric_limits<std::int64_t>::min();
    s.f32 = -1.5F;
    s.f64 = 3.25;
    s.flag = true;
    s.colour = Colour::Green;
    s.text = "CH1 \xc3\xa1";
    s.samples = {0.0F, 1.0F, -2.5F, std::numeric_limits<float>::infinity()};
    s.raw = {0, 0x0FFF, 0xFFFF};
    s.triple = {7, 8, 9};
    s.inners = {Inner{-1, std::nullopt}, Inner{300, "x"}};
    return s;
}

using Echo = Method<"test.echo", Inner, Inner>;
using Fail = Method<"test.fail", Empty, Empty>;
using Tick = Event<"test.tick", std::uint32_t>;
static_assert(unique_ids<Echo, Fail, Tick>());

} // namespace

TEST(RpcWireTest, RoundTrip) {
    const auto sample = make_sample();
    const auto bytes = encode(sample);
    EXPECT_EQ(decode<Sample>(bytes), sample);

    std::vector<float> nan{std::numeric_limits<float>::quiet_NaN()};
    const auto decoded = decode<std::vector<float>>(encode(nan));
    ASSERT_EQ(decoded.size(), 1U);
    EXPECT_TRUE(std::isnan(decoded[0]));
    EXPECT_TRUE(decode<std::vector<float>>(encode(std::vector<float>{})).empty());
}

TEST(RpcWireTest, GoldenVector) {
    Inner inner{0x0102, "hi"};
    const Bytes expected{0x02, 0x01, 0x01, 0x02, 0x00, 0x00, 0x00, 'h', 'i'};
    EXPECT_EQ(encode(inner), expected);
    const Bytes floats{0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3F, 0x00, 0x00, 0x20, 0xC0};
    EXPECT_EQ(encode(std::vector<float>{1.0F, -2.5F}), floats);
    const Bytes f64{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x40};
    EXPECT_EQ(encode(3.25), f64);
    const Bytes i64{0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    EXPECT_EQ(encode(std::int64_t{-2}), i64);
}

TEST(RpcWireTest, MalformedPayloads) {
    constexpr int NOISE_SEED = 1234;
    constexpr int NOISE_CASE_COUNT = 20000;
    constexpr int NOISE_SIZE_LIMIT_BYTES = 96;
    const auto bytes = encode(make_sample());
    for (std::size_t cut = 0; cut < bytes.size(); ++cut) {
        EXPECT_THROW((void)decode<Sample>(std::span(bytes).first(cut)), WireError);
    }
    auto trailing = bytes;
    trailing.push_back(0);
    EXPECT_THROW((void)decode<Sample>(trailing), WireError);
    EXPECT_THROW((void)decode<bool>(Bytes{2}), WireError);
    EXPECT_THROW((void)decode<Colour>(Bytes{3}), WireError);
    EXPECT_THROW((void)decode<std::vector<float>>(Bytes{0xFF, 0xFF, 0xFF, 0x7F, 0, 0}), WireError);
    EXPECT_THROW((void)decode<std::vector<Inner>>(Bytes{0xFF, 0xFF, 0xFF, 0xFF}), WireError);
    EXPECT_THROW((void)decode<std::string>(Bytes{0x05, 0, 0, 0, 'a'}), WireError);

    std::mt19937 random(NOISE_SEED);
    for (int i = 0; i < NOISE_CASE_COUNT; ++i) {
        Bytes noise(random() % NOISE_SIZE_LIMIT_BYTES);
        for (auto &b : noise) {
            b = static_cast<std::uint8_t>(random());
        }
        try { (void)decode<Sample>(noise); } catch (const WireError&) {}
    }
}

TEST(RpcWireTest, ArrayViewMatchesVector) {
    const std::vector<float> values{1, 2, 3};
    EXPECT_EQ(encode(ArrayView<float>{values}), encode(values));
    const std::vector<std::uint8_t> bytes{1, 2, 3};
    EXPECT_EQ(encode(ByteView{bytes}), encode(std::vector<std::uint8_t>{1, 2, 3}));
}

TEST(RpcWireTest, FramingPartialAndBatched) {
    Bytes stream;
    append_request<Echo>(stream, 7, Inner{1, "a"});
    append_message(stream, MessageKind::Event, Tick::id, 0, std::uint32_t{42});
    append_request<Echo>(stream, 8, Inner{2, std::nullopt});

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
    EXPECT_FALSE(assembler.failed());
    ASSERT_EQ(headers.size(), 3U);
    EXPECT_EQ(assembler.buffered(), 0U);
    EXPECT_EQ(headers[0].kind, MessageKind::Request);
    EXPECT_EQ(headers[0].id, Echo::id);
    EXPECT_EQ(headers[0].request_id, 7U);
    EXPECT_EQ(headers[1].kind, MessageKind::Event);
    EXPECT_EQ(decode<std::uint32_t>(payloads[1]), 42U);
    EXPECT_EQ(decode<Inner>(payloads[2]), (Inner{2, std::nullopt}));

    FrameAssembler batch;
    batch.feed(stream);
    int count = 0;
    while (batch.next()) {
        ++count;
    }
    EXPECT_EQ(count, 3);

    Bytes one;
    append_message(one, MessageKind::Event, 0x11223344, 0, std::uint8_t{9});
    const Bytes header{'L', 'S', 'R', 'P', 1, 2, 0, 0, 0x44, 0x33, 0x22, 0x11, 0, 0, 0, 0, 1, 0, 0, 0, 9};
    EXPECT_EQ(one, header);
}

TEST(RpcWireTest, FramingRejectsInvalidStreams) {
    // Independent offsets for the documented version 1 wire header.
    constexpr int VERSION_OFFSET_BYTES = 4;
    constexpr int KIND_OFFSET_BYTES = 5;
    constexpr int PAYLOAD_LENGTH_OFFSET_BYTES = 16;
    constexpr int PAYLOAD_LENGTH_FIELD_BYTES = 4;
    constexpr int MAX_PAYLOAD_BELOW_FRAME_BYTES = 2;
    const auto failed_after = [](Bytes bytes, std::size_t max_payload = max_payload_size) {
        FrameAssembler assembler(max_payload);
        assembler.feed(bytes);
        while (assembler.next()) {}
        return assembler.failed();
    };
    Bytes frame;
    append_message(frame, MessageKind::Event, Tick::id, 0, std::uint32_t{1});
    auto bad_magic = frame; bad_magic[0] = 'X';
    auto bad_version = frame; bad_version[VERSION_OFFSET_BYTES] = 9;
    auto bad_kind = frame; bad_kind[KIND_OFFSET_BYTES] = 7;
    EXPECT_TRUE(failed_after(bad_magic));
    EXPECT_TRUE(failed_after(bad_version));
    EXPECT_TRUE(failed_after(bad_kind));
    EXPECT_TRUE(failed_after(frame, MAX_PAYLOAD_BELOW_FRAME_BYTES));
    auto oversized = frame;
    std::fill_n(oversized.begin() + PAYLOAD_LENGTH_OFFSET_BYTES, PAYLOAD_LENGTH_FIELD_BYTES, 0xFF);
    EXPECT_TRUE(failed_after(oversized));

    FrameAssembler partial;
    partial.feed(std::span(frame).first(frame.size() - 1));
    EXPECT_FALSE(partial.next().has_value());
    EXPECT_FALSE(partial.failed());
}

TEST(RpcWireTest, Dispatch) {
    Dispatcher dispatcher;
    dispatcher.bind<Echo>([](const Inner& request) -> Result<Inner> {
        return Inner{static_cast<std::int16_t>(request.a + 1), request.label};
    });
    dispatcher.bind<Fail>([](const Empty&) -> Result<Empty> { return reject("not now"); });
    EXPECT_THROW(dispatcher.bind<Echo>([](const Inner& r) -> Result<Inner> { return r; }), WireError);

    Bytes requests;
    append_request<Echo>(requests, 1, Inner{41, "q"});
    append_request<Fail>(requests, 2, Empty{});
    append_message(requests, MessageKind::Request, name_id("test.unknown"), 3, Empty{});
    append_frame(requests, MessageKind::Request, Echo::id, 4, 0, [](Writer& w) { w.scalar<std::uint8_t>(1); });

    FrameAssembler in;
    in.feed(requests);
    Bytes replies;
    while (auto frame = in.next()) {
        dispatcher.dispatch(*frame, replies);
    }
    FrameAssembler out;
    out.feed(replies);

    auto first = out.next();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->header.request_id, 1U);
    const auto echo = decode_response<Echo>(*first);
    ASSERT_TRUE(echo.has_value());
    EXPECT_EQ(echo->a, 42);
    EXPECT_EQ(echo->label, "q");

    auto second = out.next();
    ASSERT_TRUE(second.has_value());
    const auto fail = decode_response<Fail>(*second);
    ASSERT_FALSE(fail.has_value());
    EXPECT_EQ(fail.error().code, ErrorCode::Rejected);
    EXPECT_EQ(fail.error().message, "not now");

    auto third = out.next();
    ASSERT_TRUE(third.has_value());
    EXPECT_EQ(third->header.request_id, 3U);
    EXPECT_NE(third->header.flags & FrameFlags::Error, 0);
    EXPECT_EQ(decode<RpcError>(third->payload).code, ErrorCode::UnknownMethod);

    auto fourth = out.next();
    ASSERT_TRUE(fourth.has_value());
    EXPECT_EQ(fourth->header.request_id, 4U);
    EXPECT_EQ(decode<RpcError>(fourth->payload).code, ErrorCode::MalformedRequest);

    EXPECT_FALSE(out.next().has_value());
    EXPECT_FALSE(out.failed());
}
