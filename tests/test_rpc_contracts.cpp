// Service RPC contracts: round trips, borrowed-view encoding and stable ids.
#include "hantek/service/rpc_contracts.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

using namespace hantek;
using namespace hantek::service::api;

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
    s.config.sim_ch1_hz = 100.0f;
    s.configured_channel_rate_hz = 802.4;
    s.file = "C:/capturas/capture-1.lsrec";
    s.blocks = 1u << 20;
    s.history.generation = 7;
    s.history.first_sequence = 3;
    s.gaps.pending_sequence = 590;
    s.gaps.usb_cause = UsbGapCause{core::DeviceError::DeviceNotFound, 0xF3, false};
    s.generator.points = 1440;
    s.generator.origin = GeneratorOrigin::DeviceReported;
    return s;
}

void test_status_round_trip() {
    const auto status = sample_status();
    TEST_ASSERT(rpc::decode<ServiceStatus>(rpc::encode(status)) == status);
    auto invalid = rpc::encode(status);
    invalid[0] = 99; // State
    bool rejected = false;
    try { (void)rpc::decode<ServiceStatus>(invalid); } catch (const rpc::WireError&) { rejected = true; }
    TEST_ASSERT(rejected);
}

void test_preview_view_matches_owning_frame() {
    std::vector<float> display{1, 2, 3}, analysis(4000, 0.5f);
    std::vector<std::uint32_t> positions{0, 10, 20};
    PreviewFrame owning;
    PreviewFrameView view;
    owning.revision = view.revision = 11;
    owning.has_data = view.has_data = true;
    owning.sample_rate_hz = view.sample_rate_hz = 200000;
    owning.analysis = view.analysis = AnalysisWindow{4, 2, 100, "s", 1, false, 0, core::TimeQuality::HostMonotonic, 5u, 1.0};
    owning.channels[1].display = display;
    owning.channels[1].positions = positions;
    owning.channels[1].analysis = analysis;
    owning.channels[1].source_points = 4000;
    owning.channels[1].measurement = ChannelMeasurement{4000, core::PhysicalUnit::Volts, -1, 1, 0, 0.7, 2, 100};
    view.channels[1].display = {display};
    view.channels[1].positions = {positions};
    // Two chunks encode like the joined vector.
    view.channels[1].analysis.chunks = {std::span(analysis).first(1000), std::span(analysis).subspan(1000)};
    view.channels[1].source_points = 4000;
    view.channels[1].measurement = owning.channels[1].measurement;
    const auto bytes = rpc::encode(view);
    TEST_ASSERT(bytes == rpc::encode(owning));
    const auto decoded = rpc::decode<PreviewFrame>(bytes);
    TEST_ASSERT(decoded.channels[1].analysis == analysis && decoded.channels[1].positions == positions);
    TEST_ASSERT(decoded.channels[0].display.empty() && !decoded.channels[0].measurement);
    // Samples dominate the frame: metadata is about 70 bytes per channel.
    TEST_ASSERT(bytes.size() < (display.size() + analysis.size()) * 4 + positions.size() * 4 + 1024);
}

void test_history_range_round_trip() {
    HistoryRange range;
    range.generation = 3;
    range.page_points = 2;
    HistoryPage page;
    page.sequence = 9;
    page.analysis = {1.5f, 2.5f};
    page.raw16 = {0x0FFF, 1};
    page.session_id = "abc";
    page.trigger_sample_index = 12;
    range.spans = {HistorySpan{8, SpanAvailability::NotRetained, SpanBoundary::RangeStart, std::nullopt},
                   HistorySpan{9, SpanAvailability::Available, SpanBoundary::UnavailableBefore, page}};
    const auto decoded = rpc::decode<HistoryRange>(rpc::encode(range));
    TEST_ASSERT(decoded.spans.size() == 2 && !decoded.spans[0].page && decoded.spans[1].page->raw16 == page.raw16);
    TEST_ASSERT(decoded.spans[1].page->trigger_sample_index == 12u);
}

void test_stable_identifiers() {
    // Identifiers are part of the protocol: renaming a contract changes them.
    static_assert(GetStatus::id == rpc::name_id("service.status"));
    TEST_ASSERT(rpc::name_id("") == 2166136261u);
    TEST_ASSERT(rpc::name_id("a") == 0xe40c292cu);
}

int main() {
    std::cout << "=== TestRpcContracts ===\n";
    run_test("ServiceStatus round trip and enum validation", test_status_round_trip);
    run_test("Borrowed preview view encodes like the owning frame", test_preview_view_matches_owning_frame);
    run_test("History range with absent and present pages", test_history_range_round_trip);
    run_test("FNV-1a identifiers are stable", test_stable_identifiers);
    std::cout << "\nResults: " << passed_tests << " / " << total_tests << " tests passed.\n";
    return passed_tests == total_tests ? 0 : 1;
}
