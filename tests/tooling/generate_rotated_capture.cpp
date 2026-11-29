// Auxiliary fixture generator for test_soak_manifest_audit.py.
#include <cmath>
#include <cstdint>
#include <string_view>

#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"

using namespace hantek;
using namespace hantek::recording;

namespace {

core::SampleBatch make_batch(uint64_t seq, size_t points) {
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * 0.01;
    b.host_timestamp_ns = 1'000'000'000ULL + seq * 10'000'000ULL;
    b.sample_rate_hz = 50'000.0;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    b.channels[0].resize(points);
    b.raw_channels[0].resize(points);
    for (size_t i = 0; i < points; ++i) {
        b.channels[0][i] = static_cast<float>(std::sin(i * 0.05 + seq));
        b.raw_channels[0][i] = static_cast<core::RawSample>((seq * 100 + i) % 4096);
    }
    return b;
}

} // namespace

int main(int argc, char** argv) {
    const bool adjacent_gaps = argc == 3 && std::string_view(argv[2]) == "--adjacent-gaps";
    if (argc != 2 && !adjacent_gaps) return 2;

    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    RotatingCaptureWriter writer;
    if (!writer.open(argv[1], 50'000, 1, SampleStorageFormat::Float32_Volts, 50'000,
                     0, CaptureCreation::Exclusive, std::nullopt, policy)) {
        return 1;
    }
    for (const auto sequence : {0u, 2u, adjacent_gaps ? 4u : 3u}) {
        auto batch = make_batch(sequence, adjacent_gaps ? 1 : 4);
        if (sequence == 3) batch.host_timestamp_ns = 1'020'030'000ULL;
        if (!writer.write_batch(batch)) return 1;
    }
    return writer.close(ClosureReason::Normal) ? 0 : 1;
}
