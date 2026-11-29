#include <gtest/gtest.h>

#include "benchmarks/compression/codecs.hpp"
#include "benchmarks/compression/experimental_containers.hpp"
#include "benchmarks/compression/lsrec_corpus.hpp"
#include "benchmarks/compression/reversible_filters.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "tests/support/temp_directory.hpp"

#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

using namespace hantek;
using namespace hantek::experimental;

namespace {

std::filesystem::path make_temp_subdir(const std::string& name) {
    auto dir = test::temp_directory() / ("lsrec_comp_test_" + name);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::vector<uint8_t> read_bytes(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(static_cast<bool>(is));
    const auto sz = is.tellg();
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    is.seekg(0, std::ios::beg);
    is.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

void write_bytes(const std::filesystem::path& p, const std::vector<uint8_t>& buf) {
    std::ofstream os(p, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(static_cast<bool>(os));
    os.write(reinterpret_cast<const char*>(buf.data()), buf.size());
    ASSERT_TRUE(static_cast<bool>(os));
}

} // namespace

TEST(LsrecCompressionTest, Raw16FiltersRoundTripAndEdgeCases) {
    const std::array<RawFilter, 10> filters{
        RawFilter::None, RawFilter::Pack12, RawFilter::Delta1ZigZag, RawFilter::Delta2ZigZag,
        RawFilter::ByteShuffle, RawFilter::BitShuffle, RawFilter::Delta1ByteShuffle,
        RawFilter::Delta1BitShuffle, RawFilter::Delta2ByteShuffle, RawFilter::Delta1Mod12Pack12,
    };

    std::vector<uint16_t> scratch, decoded;
    std::vector<uint8_t> encoded;

    for (size_t ch : {size_t{1}, size_t{3}, size_t{8}}) {
        for (size_t pts : {size_t{1}, size_t{2}, size_t{7}, size_t{17}, size_t{500}}) {
            std::vector<uint16_t> planar;
            generate_synthetic_samples_raw16(
                SyntheticSignalKind::UniformAdc12, static_cast<uint8_t>(ch), pts, 0, 0x12345ULL, planar);
            // Force exact boundary codes 0 and 4095
            planar.front() = 0;
            planar.back() = 4095;

            for (auto f : filters) {
                ASSERT_TRUE(encode_raw16_planar(f, planar, ch, pts, encoded, scratch))
                    << "encode failed filter=" << to_string(f) << " ch=" << ch << " pts=" << pts;
                ASSERT_TRUE(decode_raw16_planar(f, encoded, ch, pts, decoded, scratch))
                    << "decode failed filter=" << to_string(f) << " ch=" << ch << " pts=" << pts;
                EXPECT_EQ(decoded, planar)
                    << "mismatch filter=" << to_string(f) << " ch=" << ch << " pts=" << pts;
            }
        }
    }

    // Values > 4095 must be rejected by 12-bit packing
    std::vector<uint16_t> invalid{0, 4096, 100};
    EXPECT_FALSE(encode_raw16_planar(RawFilter::Pack12, invalid, 1, 3, encoded, scratch));
    EXPECT_FALSE(encode_raw16_planar(RawFilter::Delta1Mod12Pack12, invalid, 1, 3, encoded, scratch));
}

TEST(LsrecCompressionTest, Float32FiltersBitExactSpecialValues) {
    const std::array<FloatFilter, 5> filters{
        FloatFilter::None, FloatFilter::ByteShuffle, FloatFilter::BitShuffle,
        FloatFilter::XorByteShuffle, FloatFilter::XorBitShuffle,
    };

    // Include -0.0, +0.0, +Inf, -Inf, subnormals, quiet NaN with payload, signaling NaN with payload
    const std::vector<uint32_t> special_words{
        0x00000000u, // +0.0f
        0x80000000u, // -0.0f
        0x7F800000u, // +Inf
        0xFF800000u, // -Inf
        0x00000001u, // smallest subnormal
        0x80000001u, // negative subnormal
        0x7FC01234u, // quiet NaN with payload
        0x7F80ABCDu, // signaling NaN with payload
        0x3F800000u, // 1.0f
        0xBF800000u, // -1.0f
        0x41200000u, // 10.0f
        0xC1200000u, // -10.0f
        0x7FC0BEEFu, // another NaN payload
        0xFFC0DEADu, // negative NaN payload
    };

    // Repeat across 2 channels x 7 points
    std::vector<uint8_t> encoded;
    std::vector<uint32_t> scratch, decoded;
    for (auto f : filters) {
        ASSERT_TRUE(encode_float32_planar(f, special_words, 2, 7, encoded, scratch));
        ASSERT_TRUE(decode_float32_planar(f, encoded, 2, 7, decoded, scratch));
        EXPECT_EQ(decoded, special_words) << "bit-exact mismatch for filter " << to_string(f);
    }
}

TEST(LsrecCompressionTest, AllCodecsRoundTrip) {
    CodecContext ctx;
    std::vector<uint16_t> raw16;
    generate_synthetic_samples_raw16(SyntheticSignalKind::Ignition, 4, 1024, 0, 42, raw16);
    std::vector<uint8_t> raw_bytes(raw16.size() * 2);
    std::memcpy(raw_bytes.data(), raw16.data(), raw_bytes.size());

    std::vector<uint8_t> comp, dec;
    for (auto codec : {CodecId::None, CodecId::Zstd, CodecId::Lz4, CodecId::Lz4Hc, CodecId::Zlib, CodecId::Lzma2}) {
        const int lvl = (codec == CodecId::Zstd) ? 1 : (codec == CodecId::Lz4Hc ? 3 : 1);
        ASSERT_TRUE(ctx.compress(codec, lvl, raw_bytes, comp, 1, true)) << to_string(codec);
        ASSERT_TRUE(ctx.decompress(codec, comp, raw_bytes.size(), dec)) << to_string(codec);
        EXPECT_EQ(dec, raw_bytes) << to_string(codec);
    }

    // FLAC on Raw16 (including small <16 sample edge case)
    std::vector<uint16_t> dec16;
    ASSERT_TRUE(ctx.compress_flac_raw16(4, 200'000, 0, raw16, 1024, comp));
    ASSERT_TRUE(ctx.decompress_flac_raw16(comp, 4, 1024, dec16));
    EXPECT_EQ(dec16, raw16);

    std::vector<uint16_t> tiny16;
    generate_synthetic_samples_raw16(SyntheticSignalKind::Sine, 2, 5, 0, 99, tiny16);
    ASSERT_TRUE(ctx.compress_flac_raw16(2, 800, 0, tiny16, 5, comp));
    ASSERT_TRUE(ctx.decompress_flac_raw16(comp, 2, 5, dec16));
    EXPECT_EQ(dec16, tiny16);
}

TEST(LsrecCompressionTest, ArchitecturesLosslessRoundTripAndSeek) {
    const auto dir = make_temp_subdir("arch_rt");
    const auto raw_lsrec = dir / "raw16_tail.lsrec";

    // Non-contiguous mask 0xA5 (CH1, CH3, CH6, CH8 = 4 ch) with trailing_adc_words!
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::MixedChannels;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = 0xA5;
    spec.total_blocks = 30;
    spec.points_per_channel_override = 300;
    spec.include_trailing_adc_words = true;
    ASSERT_TRUE(generate_synthetic_lsrec(raw_lsrec, spec));
    const auto orig_bytes = read_bytes(raw_lsrec);

    ContainerBuildStats st{};

    // Arch B
    {
        const auto p_b = dir / "out_b.zst";
        const auto p_dec = dir / "dec_b.lsrec";
        ASSERT_TRUE(compress_file_arch_b(raw_lsrec, p_b, 1, 1, true, st));
        ASSERT_TRUE(decompress_file_arch_b(p_b, p_dec));
        EXPECT_EQ(read_bytes(p_dec), orig_bytes);
    }

    // Arch C (Zstd Seekable)
    {
        const auto p_c = dir / "out_c.zst";
        const auto p_dec = dir / "dec_c.lsrec";
        ASSERT_TRUE(compress_file_arch_c(raw_lsrec, p_c, 1, 16 * 1024, true, st));
        ArchCReader rc;
        ASSERT_TRUE(rc.open(p_c, false));
        EXPECT_TRUE(rc.used_seek_table());
        EXPECT_GT(rc.frame_count(), 1u);
        ASSERT_TRUE(rc.build_lsrec_block_index());
        ASSERT_TRUE(rc.decompress_all_to_file(p_dec));
        EXPECT_EQ(read_bytes(p_dec), orig_bytes);

        // Cross-frame byte range read
        std::vector<uint8_t> slice;
        ASSERT_TRUE(rc.read_range(16 * 1024 - 128, 512, slice));
        ASSERT_EQ(slice.size(), 512u);
        EXPECT_EQ(std::memcmp(slice.data(), orig_bytes.data() + 16 * 1024 - 128, 512), 0);

        // Sample window seek across frame boundary
        std::vector<core::SampleBatch> batches;
        ASSERT_TRUE(rc.read_sample_window_blocks(1200, 900, batches));
        EXPECT_FALSE(batches.empty());

        // Check standard zstd CLI compatibility if available
        if (std::system("command -v zstd >/dev/null 2>&1") == 0) {
            const auto cli_dec = dir / "cli_c.lsrec";
            const std::string cmd = "zstd -d -f -q \"" + p_c.string() + "\" -o \"" + cli_dec.string() + "\"";
            ASSERT_EQ(std::system(cmd.c_str()), 0);
            EXPECT_EQ(read_bytes(cli_dec), orig_bytes);
        }
    }

    // Arch D (Skippable metadata + checkpoints)
    {
        const auto p_d = dir / "out_d.zst";
        const auto p_dec = dir / "dec_d.lsrec";
        ASSERT_TRUE(compress_file_arch_d(raw_lsrec, p_d, 1, 16 * 1024, 2, true, st));
        ArchDReader rd;
        ASSERT_TRUE(rd.open(p_d));
        EXPECT_TRUE(rd.session_meta().has_value());
        EXPECT_GE(rd.checkpoints_found(), 1u);
        EXPECT_EQ(rd.total_samples_per_channel(), 30ULL * 300ULL);
        size_t rec_c = 0, lost_c = 0;
        ASSERT_TRUE(rd.recover_to_lsrec(p_dec, rec_c, lost_c));
        EXPECT_EQ(lost_c, 0u);
        EXPECT_EQ(read_bytes(p_dec), orig_bytes);

        if (std::system("command -v zstd >/dev/null 2>&1") == 0) {
            const auto cli_dec = dir / "cli_d.lsrec";
            const std::string cmd = "zstd -d -f -q \"" + p_d.string() + "\" -o \"" + cli_dec.string() + "\"";
            ASSERT_EQ(std::system(cmd.c_str()), 0);
            EXPECT_EQ(read_bytes(cli_dec), orig_bytes);
        }
    }

    // Arch E (Experimental Native Container with Delta1+ByteShuffle & trailing words)
    {
        const auto p_e = dir / "out_e.lsrecx";
        const auto p_dec = dir / "dec_e.lsrec";
        ArchEOptions opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.target_chunk_bytes = 16 * 1024;
        ASSERT_TRUE(compress_file_arch_e(raw_lsrec, p_e, opts, st));

        ArchEReader re;
        ASSERT_TRUE(re.open(p_e));
        EXPECT_TRUE(re.used_footer());
        EXPECT_EQ(re.total_blocks(), 30u);
        EXPECT_EQ(re.total_samples_per_channel(), 30ULL * 300ULL);

        size_t rec_c = 0, lost_c = 0;
        ASSERT_TRUE(re.reconstruct_lsrec(p_dec, rec_c, lost_c));
        EXPECT_EQ(lost_c, 0u);
        // ArchE reconstructs identical LSREC bytes (exact BlockHeaders, CRCs, trailing_adc_words, trailer!)
        EXPECT_EQ(read_bytes(p_dec), orig_bytes);

        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(p_dec));
        const auto audit = cr.audit_integrity();
        EXPECT_EQ(audit.status, recording::CaptureIntegrityStatus::Complete);
        EXPECT_EQ(audit.total_blocks_found, 30u);
    }
}

TEST(LsrecCompressionTest, IncompressibleChunkFallbackAndRawRleBlocks) {
    const auto dir = make_temp_subdir("incomp");
    const auto rand_lsrec = dir / "rand.lsrec";

    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::UniformAdc12;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = 0x0F;
    spec.total_blocks = 12;
    spec.points_per_channel_override = 1000;
    ASSERT_TRUE(generate_synthetic_lsrec(rand_lsrec, spec));

    // Uniform 12-bit ADC packed into 12 bits/sample has 8.0 bits/byte entropy: Zstd expands slightly,
    // triggering ArchE raw fallback (or storing <= raw_sample_bytes!).
    // Also test CodecId::Lz4 + Pack12 where packed bytes expand under LZ4, or full-entropy bytes with Zstd.
    ContainerBuildStats st{};
    const auto p_e = dir / "incomp.lsrecx";
    ArchEOptions opts;
    opts.codec = CodecId::Zstd;
    opts.level = 1;
    opts.raw_filter = RawFilter::Pack12;
    opts.target_chunk_bytes = 32 * 1024;
    opts.allow_raw_fallback = true;
    // Note: Pack12 shrinks 16-bit -> 12-bit (0.75x) BEFORE Zstd, so Zstd(Pack12) is ~0.75x < raw_sample_bytes!
    // Use RawFilter::None with CodecId::Zlib level 0 or Zstd on a uniform-byte stream directly to verify Raw_Block,
    // and test allow_raw_fallback by packing incompressible random 12-bit words with LZ4 on RawFilter::None?
    // Even simpler: test ArchE with CodecId::Zlib level 0 (stored uncompressed expansion) or Zstd on full-bit Float32 NaN/random words!
    ASSERT_TRUE(compress_file_arch_e(rand_lsrec, p_e, opts, st));

    // Full-entropy random uint32_t payloads inside Float32 LSREC guarantees Zstd expands (+frame header) -> raw fallback!
    const auto full_rand_lsrec = dir / "full_rand.lsrec";
    {
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(full_rand_lsrec, 200'000.0, 0x0F, recording::SampleStorageFormat::Float32_Volts, 200'000.0));
        uint64_t rng = 0xDEADBEEFCAFEBABEULL;
        for (size_t b = 0; b < 8; ++b) {
            core::SampleBatch batch{};
            batch.sequence_id = b;
            batch.sample_rate_hz = 200'000.0;
            for (size_t ch = 0; ch < 4; ++ch) {
                batch.channels[ch].resize(500);
                for (size_t i = 0; i < 500; ++i) {
                    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
                    uint32_t word = static_cast<uint32_t>(rng) & 0x7FBFFFFFu; // valid non-NaN/arbitrary bit pattern
                    std::memcpy(&batch.channels[ch][i], &word, 4);
                }
            }
            ASSERT_TRUE(w.write_batch(batch));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }
    opts.raw_filter = RawFilter::None;
    opts.float_filter = FloatFilter::None;
    ASSERT_TRUE(compress_file_arch_e(full_rand_lsrec, p_e, opts, st));
    EXPECT_GT(st.uncompressed_fallback_chunks, 0u);

    ArchEReader re;
    ASSERT_TRUE(re.open(p_e));
    const auto p_dec = dir / "incomp_dec.lsrec";
    size_t rec_c = 0, lost_c = 0;
    ASSERT_TRUE(re.reconstruct_lsrec(p_dec, rec_c, lost_c));
    EXPECT_EQ(read_bytes(p_dec), read_bytes(full_rand_lsrec));

    // Inspect RFC 8878 internal blocks on full-entropy random bytes -> Zstd emits Raw_Block!
    std::vector<uint8_t> raw_bytes(32 * 1024);
    uint64_t rng = 0x123456789ABCDEF0ULL;
    for (auto& byte : raw_bytes) {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        byte = static_cast<uint8_t>(rng >> 24);
    }
    CodecContext ctx;
    std::vector<uint8_t> comp;
    ASSERT_TRUE(ctx.compress(CodecId::Zstd, 1, raw_bytes, comp, 1, true));
    ZstdInternalBlockStats ibs{};
    ASSERT_TRUE(inspect_zstd_stream_blocks(comp, ibs));
    EXPECT_GE(ibs.raw_blocks, 1u);
}

TEST(LsrecCompressionTest, CorruptionTruncationAndRecovery) {
    const auto dir = make_temp_subdir("recovery");
    const auto src_lsrec = dir / "src.lsrec";

    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::Sine;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = 0x0F;
    spec.total_blocks = 60;
    spec.points_per_channel_override = 500;
    ASSERT_TRUE(generate_synthetic_lsrec(src_lsrec, spec));

    ContainerBuildStats st{};

    // 1. Arch C: Truncated EOF / Missing Seek Table -> fallback scan recovers prefix frames
    {
        const auto p_c = dir / "c.zst";
        ASSERT_TRUE(compress_file_arch_c(src_lsrec, p_c, 1, 32 * 1024, true, st));
        auto bytes = read_bytes(p_c);
        ASSERT_GE(st.chunk_count, 4u);
        // Truncate last 30% (destroys seek table + truncates final frame)
        bytes.resize(bytes.size() * 7 / 10);
        const auto p_trunc = dir / "c_trunc.zst";
        write_bytes(p_trunc, bytes);

        ArchCReader rc_strict;
        EXPECT_FALSE(rc_strict.open(p_trunc, false)); // strict requires seek table

        ArchCReader rc_fb;
        ASSERT_TRUE(rc_fb.open(p_trunc, true));
        EXPECT_FALSE(rc_fb.used_seek_table());
        EXPECT_GE(rc_fb.frame_count(), 1u);
        EXPECT_LT(rc_fb.frame_count(), st.chunk_count);

        const auto rec_lsrec = dir / "c_rec.lsrec";
        uint64_t valid_b = 0;
        ASSERT_TRUE(rc_fb.decompress_all_to_file(rec_lsrec, &valid_b));
        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(rec_lsrec));
        auto batches = cr.read_all_batches();
        ASSERT_TRUE(batches.has_value());
        EXPECT_GT(batches->size(), 0u);
    }

    // 2. Arch D: Mid-frame corruption -> prefix AND posterior chunks remain recoverable
    {
        const auto p_d = dir / "d.zst";
        ASSERT_TRUE(compress_file_arch_d(src_lsrec, p_d, 1, 32 * 1024, 2, true, st));
        ArchDReader rd_orig;
        ASSERT_TRUE(rd_orig.open(p_d));
        ASSERT_GE(rd_orig.chunks().size(), 4u);

        auto bytes = read_bytes(p_d);
        // Corrupt middle of chunk 1's Zstd payload
        const uint64_t off = rd_orig.chunks()[1].zstd_frame_offset + 16;
        bytes[off] ^= 0xFFu;
        bytes[off + 1] ^= 0x55u;
        const auto p_corrupt = dir / "d_corrupt.zst";
        write_bytes(p_corrupt, bytes);

        ArchDReader rd_corrupt;
        ASSERT_TRUE(rd_corrupt.open(p_corrupt));
        const auto rec_lsrec = dir / "d_rec.lsrec";
        size_t rec_c = 0, lost_c = 0;
        ASSERT_TRUE(rd_corrupt.recover_to_lsrec(rec_lsrec, rec_c, lost_c));
        EXPECT_EQ(lost_c, 1u);
        EXPECT_EQ(rec_c, rd_orig.chunks().size() - 1);
    }

    // 3. Arch E: Truncated mid-chunk, corrupted mid-chunk, corrupted footer, oversized DoS guard
    {
        const auto p_e = dir / "e.lsrecx";
        ArchEOptions opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.target_chunk_bytes = 32 * 1024;
        ASSERT_TRUE(compress_file_arch_e(src_lsrec, p_e, opts, st));

        ArchEReader re_orig;
        ASSERT_TRUE(re_orig.open(p_e));
        ASSERT_GE(re_orig.chunks().size(), 4u);

        // 3a. Corrupt chunk 1 payload -> chunks 0, 2, 3.. still recover!
        {
            auto bytes = read_bytes(p_e);
            const auto& c1 = re_orig.chunks()[1];
            const size_t pay_off = static_cast<size_t>(
                c1.file_offset + sizeof(ArchEChunkHeader) + c1.header.block_dir_stored_bytes + 4);
            bytes[pay_off] ^= 0xAAu;
            const auto p_bad = dir / "e_bad_c1.lsrecx";
            write_bytes(p_bad, bytes);

            ArchEReader re_bad;
            ASSERT_TRUE(re_bad.open(p_bad));
            const auto rec_lsrec = dir / "e_rec_c1.lsrec";
            size_t rec_c = 0, lost_c = 0;
            ASSERT_TRUE(re_bad.reconstruct_lsrec(rec_lsrec, rec_c, lost_c));
            EXPECT_EQ(lost_c, 1u);
            EXPECT_EQ(rec_c, re_orig.chunks().size() - 1);
        }

        // 3b. Truncate inside final chunk (simulates SIGKILL / power loss) -> no footer, prefix intact
        {
            auto bytes = read_bytes(p_e);
            bytes.resize(bytes.size() - 400);
            const auto p_trunc = dir / "e_trunc.lsrecx";
            write_bytes(p_trunc, bytes);

            ArchEReader re_trunc;
            ASSERT_TRUE(re_trunc.open(p_trunc));
            EXPECT_FALSE(re_trunc.used_footer());
            EXPECT_EQ(re_trunc.chunks().size(), re_orig.chunks().size() - 1);
        }

        // 3c. Oversized declared payload_raw_bytes (malformed / DoS guard)
        {
            auto bytes = read_bytes(p_e);
            const size_t hdr_off = static_cast<size_t>(re_orig.chunks()[0].file_offset);
            ArchEChunkHeader ch{};
            std::memcpy(&ch, bytes.data() + hdr_off, sizeof(ch));
            ch.payload_raw_bytes = 0x7FFFFFFFu; // 2 GiB claim!
            ch.header_crc32 = recording::Crc32::calculate(
                {reinterpret_cast<const uint8_t*>(&ch), offsetof(ArchEChunkHeader, header_crc32)});
            std::memcpy(bytes.data() + hdr_off, &ch, sizeof(ch));
            const auto p_dos = dir / "e_dos.lsrecx";
            write_bytes(p_dos, bytes);

            ArchEReader re_dos;
            // Chunk 0 rejected cleanly due to > kMaxSafeFrameBytes, subsequent chunks still scanned
            (void)re_dos.open(p_dos);
            EXPECT_EQ(re_dos.chunks().size(), re_orig.chunks().size() - 1);
        }
    }
}
