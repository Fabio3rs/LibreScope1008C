// libFuzzer target for the experimental LSREC containers (Arch E1, Arch E2-E4, Columnar Dir, Recovery).
// Focuses on header parser, compressed block directories, expanded index, footer, decompression bounds,
// and block reconstruction without leaks, OOB accesses, or runaway allocations.
#include "benchmarks/compression/arch_e_v2.hpp"
#include "benchmarks/compression/columnar_meta.hpp"
#include "benchmarks/compression/experimental_containers.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

const std::filesystem::path& fuzz_tmp_dir() {
    static const std::filesystem::path dir = []() {
        std::error_code ec;
        std::filesystem::path base = std::filesystem::exists("/dev/shm", ec) ? "/dev/shm" : std::filesystem::temp_directory_path();
        auto d = base / ("lsrec_fuzz_" + std::to_string(::getpid()));
        std::filesystem::create_directories(d, ec);
        return d;
    }();
    return dir;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace hantek::experimental;
    if (!data || size == 0 || size > 512 * 1024) return 0;

    // 1. Direct fuzzing of columnar/AoS/SoA directory decoder
    if (size >= 4) {
        const auto layout = static_cast<DirLayout>(data[0] % 4);
        const auto crc_s = static_cast<CrcStrategy>((data[0] >> 2) % 3);
        const size_t expected_blocks = 1 + (data[1] % 64);
        std::vector<ArchEV2BlockMeta> metas;
        std::vector<uint16_t> tw;
        (void)decode_block_directory(layout, crc_s, std::span(data + 2, size - 2),
                                     expected_blocks, expected_blocks * 8, metas, tw);
    }

    // 2. Write fuzzed container blob into tmpfs (/dev/shm) and exercise Readers & Recovery
    const auto p = fuzz_tmp_dir() / "input.bin";
    {
        std::ofstream os(p, std::ios::binary | std::ios::trunc);
        os.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }

    // Arch E v2 reader (header, footer, index, dir, channel frames, envelope, recovery)
    {
        ArchEV2Reader rv2;
        if (rv2.open(p, (data[0] & 1u) != 0)) {
            std::vector<hantek::core::SampleBatch> batches;
            const uint8_t mask = data[0] ? data[0] : 0xFF;
            if (!rv2.index_entries().empty()) {
                (void)rv2.read_chunk_batches(0, batches, mask);
                (void)rv2.read_sample_window(0, 256, batches, mask);
                std::vector<float> mn, mx;
                (void)rv2.get_overview_envelope(0, 16, mn, mx);
            }
            RecoveryReport rep{};
            (void)rv2.audit_integrity(rep);
            const auto out_rec = fuzz_tmp_dir() / "rec_v2.lsrec";
            (void)rv2.reconstruct_lsrec(out_rec, rep);
        }
    }

    // Arch E v1 reader
    {
        ArchEReader rv1;
        if (rv1.open(p)) {
            std::vector<hantek::core::SampleBatch> batches;
            if (!rv1.chunks().empty()) {
                (void)rv1.read_chunk_batches(0, batches);
            }
            size_t r = 0, l = 0;
            const auto out_rec = fuzz_tmp_dir() / "rec_v1.lsrec";
            (void)rv1.reconstruct_lsrec(out_rec, r, l);
        }
    }

    return 0;
}
