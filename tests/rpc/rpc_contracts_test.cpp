// Service RPC contracts: round trips, borrowed-view encoding and stable ids.
#include <gtest/gtest.h>
#include <string>
#include <vector>

#include "hantek/service/rpc_contracts.hpp"

using namespace hantek;
using namespace hantek::service::api;

namespace {

ServiceStatus sample_status() {
    ServiceStatus s;
    s.state = State::Recording;
    s.config.device = Device::Usb;
    s.config.storage = Storage::Raw;
    s.config.mode = core::AcquisitionMode::Roll;
    s.config.rate = 8;
    s.config.channel_mask = 0x89;
    s.config.ranges[1] = core::VoltageRange::Range_400mV;
    s.config.probes[7] = calibration::ProbeType::SecondaryIgnition_HT25;
    s.config.invert_mask = 0x80;
    s.config.trigger = TriggerSettings{TriggerMode::Normal, TriggerEdge::Falling, 8, -0.25, 37};
    s.config.sim_ch1_hz = 100.0F;
    s.configured_channel_rate_hz = 802.4;
    s.file = "C:/capturas/capture-1.lsrec";
    s.blocks = 1U << 20;
    s.history.generation = 7;
    s.history.first_sequence = 3;
    s.gaps.pending_sequence = 590;
    s.gaps.usb_cause = UsbGapCause{core::DeviceError::DeviceNotFound, 0xF3, false};
    s.generator.points = 1440;
    s.generator.origin = GeneratorOrigin::DeviceReported;
    return s;
}

} // namespace

TEST(RpcContractsTest, StatusRoundTrip) {
    const auto status = sample_status();
    EXPECT_EQ(rpc::decode<ServiceStatus>(rpc::encode(status)), status);
    auto invalid = rpc::encode(status);
    invalid[0] = 99;
    EXPECT_THROW((void)rpc::decode<ServiceStatus>(invalid), rpc::WireError);
}

TEST(RpcContractsTest, PreviewViewMatchesOwningFrame) {
    constexpr int ANALYSIS_WINDOW_SAMPLES = 4000;
    constexpr int FIRST_ANALYSIS_CHUNK_SAMPLES = 1000;
    constexpr int SAMPLE_WIRE_BYTES = 4;
    constexpr int POSITION_WIRE_BYTES = 4;
    constexpr int PREVIEW_METADATA_BUDGET_BYTES = 1024;
    std::vector<float> display{1, 2, 3}, analysis(ANALYSIS_WINDOW_SAMPLES, 0.5F);
    std::vector<std::uint32_t> positions{0, 10, 20};
    PreviewFrame owning;
    PreviewFrameView view;
    owning.revision = view.revision = 11;
    owning.has_data = view.has_data = true;
    owning.sample_rate_hz = view.sample_rate_hz = 200000;
    owning.analysis = view.analysis = AnalysisWindow{
        4, 2, 100, "s", 1, false, 0, core::TimeQuality::HostMonotonic, 5U, 1.0};
    owning.channels[1].display = display;
    owning.channels[1].positions = positions;
    owning.channels[1].analysis = analysis;
    owning.channels[1].source_points = ANALYSIS_WINDOW_SAMPLES;
    owning.channels[1].measurement =
        ChannelMeasurement{ANALYSIS_WINDOW_SAMPLES, core::PhysicalUnit::Volts, -1, 1, 0, 0.7, 2, 100};
    view.channels[1].display = {display};
    view.channels[1].positions = {positions};
    view.channels[1].analysis.chunks = {std::span(analysis).first(FIRST_ANALYSIS_CHUNK_SAMPLES),
                                        std::span(analysis).subspan(FIRST_ANALYSIS_CHUNK_SAMPLES)};
    view.channels[1].source_points = ANALYSIS_WINDOW_SAMPLES;
    view.channels[1].measurement = owning.channels[1].measurement;
    const auto bytes = rpc::encode(view);
    EXPECT_EQ(bytes, rpc::encode(owning));
    const auto decoded = rpc::decode<PreviewFrame>(bytes);
    EXPECT_EQ(decoded.channels[1].analysis, analysis);
    EXPECT_EQ(decoded.channels[1].positions, positions);
    EXPECT_TRUE(decoded.channels[0].display.empty());
    EXPECT_FALSE(decoded.channels[0].measurement.has_value());
    EXPECT_LT(bytes.size(), (display.size() + analysis.size()) * SAMPLE_WIRE_BYTES +
                                positions.size() * POSITION_WIRE_BYTES + PREVIEW_METADATA_BUDGET_BYTES);
}

TEST(RpcContractsTest, HistoryRangeRoundTrip) {
    constexpr int AVAILABLE_PAGE_SEQUENCE = 9;
    HistoryRange range;
    range.generation = 3;
    range.page_points = 2;
    HistoryPage page;
    page.sequence = AVAILABLE_PAGE_SEQUENCE;
    page.analysis = {1.5F, 2.5F};
    page.raw16 = {0x0FFF, 1};
    page.session_id = "abc";
    page.trigger_sample_index = 12;
    range.spans = {HistorySpan{8, SpanAvailability::NotRetained, SpanBoundary::RangeStart, std::nullopt},
                   HistorySpan{AVAILABLE_PAGE_SEQUENCE, SpanAvailability::Available, SpanBoundary::UnavailableBefore, page}};
    const auto decoded = rpc::decode<HistoryRange>(rpc::encode(range));
    ASSERT_EQ(decoded.spans.size(), 2U);
    EXPECT_FALSE(decoded.spans[0].page.has_value());
    ASSERT_TRUE(decoded.spans[1].page.has_value());
    EXPECT_EQ(decoded.spans[1].page->raw16, page.raw16);
    EXPECT_EQ(decoded.spans[1].page->trigger_sample_index, 12U);
}

TEST(RpcContractsTest, StableIdentifiers) {
    static_assert(GetStatus::id == rpc::name_id("service.status"));
    EXPECT_EQ(rpc::name_id(""), 2166136261U);
    EXPECT_EQ(rpc::name_id("a"), 0xe40c292cU);
}
