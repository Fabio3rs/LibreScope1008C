// libFuzzer target: arbitrary bytes through the frame assembler and decoders.
// Build: clang++ -std=c++23 -g -O1 -fsanitize=fuzzer,address,undefined -Iinclude \
//        tests/fuzz/fuzz_rpc_frames.cpp -o fuzz_rpc_frames
#include "hantek/rpc/rpc.hpp"
#include "hantek/service/rpc_contracts.hpp"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace hantek;
    rpc::FrameAssembler assembler(1 << 20);
    // Split the input in two reads to exercise reassembly.
    const auto half = size / 2;
    assembler.feed(std::span(data, half));
    for (int pass = 0; pass < 2; ++pass) {
        while (auto frame = assembler.next()) {
            try {
                (void)rpc::decode<rpc::RpcError>(frame->payload);
            } catch (const rpc::WireError&) {}
            service::rpc_contracts_fuzz_decode(frame->header.id, frame->payload);
        }
        if (pass == 0) assembler.feed(std::span(data + half, size - half));
    }
    return 0;
}
