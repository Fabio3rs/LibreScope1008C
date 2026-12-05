#include <gtest/gtest.h>

#include "benchmarks/compression/arch_e_v2.hpp"
#include "benchmarks/compression/codecs.hpp"
#include "benchmarks/compression/columnar_meta.hpp"
#include "benchmarks/compression/experimental_containers.hpp"
#include "benchmarks/compression/lsrec_corpus.hpp"
#include "benchmarks/compression/reversible_filters.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/recording_queue.hpp"
#include "tests/support/temp_directory.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <thread>
#include <vector>

using namespace hantek;
using namespace hantek::experimental;

namespace {

constexpr int SPARSE_CHANNEL_MASK = 0xA5;
constexpr int CONTIGUOUS_FOUR_CHANNEL_MASK = 0x0F;
constexpr int SPLIT_FIXTURE_CHANNELS = 4;
constexpr size_t SPLIT_FIXTURE_SAMPLES_PER_CHANNEL = 16'384;
constexpr double SPLIT_FIXTURE_SAMPLE_RATE_HZ = 200'000.0;
constexpr int SPLIT_FIXTURE_TARGET_CHUNK_BYTES = 16 * 1024;

core::SampleBatch make_split_fixture_batch(size_t block, std::vector<uint16_t>& planar) {
    constexpr int SIGNAL_SEED = 77;
    core::SampleBatch batch{};
    batch.sequence_id = block;
    batch.sample_rate_hz = SPLIT_FIXTURE_SAMPLE_RATE_HZ;
    generate_synthetic_samples_raw16(SyntheticSignalKind::Sine, SPLIT_FIXTURE_CHANNELS,
                                     SPLIT_FIXTURE_SAMPLES_PER_CHANNEL,
                                     block * SPLIT_FIXTURE_SAMPLES_PER_CHANNEL, SIGNAL_SEED, planar);
    for (size_t channel = 0; channel < SPLIT_FIXTURE_CHANNELS; ++channel) {
        const auto* first = planar.data() + channel * SPLIT_FIXTURE_SAMPLES_PER_CHANNEL;
        batch.raw_channels[channel].assign(first, first + SPLIT_FIXTURE_SAMPLES_PER_CHANNEL);
    }
    return batch;
}

uint64_t next_fixture_random_word(uint64_t& state) {
    // Shared xorshift64 sequence for the deterministic entropy fixtures.
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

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
        0x00000000U, // +0.0f
        0x80000000U, // -0.0f
        0x7F800000U, // +Inf
        0xFF800000U, // -Inf
        0x00000001U, // smallest subnormal
        0x80000001U, // negative subnormal
        0x7FC01234U, // quiet NaN with payload
        0x7F80ABCDU, // signaling NaN with payload
        0x3F800000U, // 1.0f
        0xBF800000U, // -1.0f
        0x41200000U, // 10.0f
        0xC1200000U, // -10.0f
        0x7FC0BEEFU, // another NaN payload
        0xFFC0DEADU, // negative NaN payload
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
    constexpr int IGNITION_CHANNELS = 4;
    constexpr int IGNITION_SAMPLES_PER_CHANNEL = 1024;
    constexpr int IGNITION_SEED = 42;
    CodecContext ctx;
    std::vector<uint16_t> raw16;
    generate_synthetic_samples_raw16(SyntheticSignalKind::Ignition, IGNITION_CHANNELS,
                                     IGNITION_SAMPLES_PER_CHANNEL, 0, IGNITION_SEED, raw16);
    std::vector<uint8_t> raw_bytes(raw16.size() * 2);
    std::memcpy(raw_bytes.data(), raw16.data(), raw_bytes.size());

    std::vector<uint8_t> comp, dec;
    for (auto codec : {CodecId::None, CodecId::Zstd, CodecId::Lz4, CodecId::Lz4Hc, CodecId::Zlib, CodecId::Lzma2}) {
        if (!is_codec_available(codec)) {
            continue;
        }
        const int lvl = (codec == CodecId::Zstd) ? 1 : (codec == CodecId::Lz4Hc ? 3 : 1);
        ASSERT_TRUE(ctx.compress(codec, lvl, raw_bytes, comp, 1, true)) << to_string(codec);
        ASSERT_TRUE(ctx.decompress(codec, comp, raw_bytes.size(), dec)) << to_string(codec);
        EXPECT_EQ(dec, raw_bytes) << to_string(codec);
    }

    if (is_codec_available(CodecId::Flac)) {
        // FLAC on Raw16 (including small <16 sample edge case)
        std::vector<uint16_t> dec16;
        ASSERT_TRUE(ctx.compress_flac_raw16(IGNITION_CHANNELS, 200'000, 0, raw16, IGNITION_SAMPLES_PER_CHANNEL, comp));
        ASSERT_TRUE(ctx.decompress_flac_raw16(comp, IGNITION_CHANNELS, IGNITION_SAMPLES_PER_CHANNEL, dec16));
        EXPECT_EQ(dec16, raw16);

        std::vector<uint16_t> tiny16;
        constexpr int TINY_FLAC_SAMPLES_PER_CHANNEL = 5;
        generate_synthetic_samples_raw16(SyntheticSignalKind::Sine, 2, TINY_FLAC_SAMPLES_PER_CHANNEL, 0, 99, tiny16);
        ASSERT_TRUE(ctx.compress_flac_raw16(2, 800, 0, tiny16, TINY_FLAC_SAMPLES_PER_CHANNEL, comp));
        ASSERT_TRUE(ctx.decompress_flac_raw16(comp, 2, TINY_FLAC_SAMPLES_PER_CHANNEL, dec16));
        EXPECT_EQ(dec16, tiny16);
    }
}

TEST(LsrecCompressionTest, ExclusiveOpenPreservesExistingUnicodePath) {
    const test::TempDirectory temp;
    const auto path = temp.path() / std::filesystem::path{u8"captura-\u00e1.lsrecx"};
    const auto open_exclusive = [&](ExperimentalChunkWriter& writer) {
        constexpr auto sample_rate = 50'000.0;
        return writer.open(path, sample_rate, 0x01, recording::SampleStorageFormat::RawAdc12_Int16,
                           sample_rate, std::nullopt, recording::CaptureCreation::Exclusive);
    };

    ExperimentalChunkWriter writer;
    ASSERT_TRUE(open_exclusive(writer));
    ASSERT_TRUE(writer.finalize(recording::ClosureReason::Normal, false));
    const auto original = read_bytes(path);
    ASSERT_FALSE(original.empty());

    ExperimentalChunkWriter second_writer;
    const auto collision = open_exclusive(second_writer);
    ASSERT_FALSE(collision);
    EXPECT_EQ(collision.error(), core::DeviceError::IoError);
    EXPECT_EQ(read_bytes(path), original);
}

TEST(LsrecCompressionTest, ArchitecturesLosslessRoundTripAndSeek) {
    const auto dir = make_temp_subdir("arch_rt");
    const auto raw_lsrec = dir / "raw16_tail.lsrec";

    // Non-contiguous mask 0xA5 (CH1, CH3, CH6, CH8 = 4 ch) with trailing_adc_words!
    constexpr int CORPUS_BLOCKS = 30;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 300;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::MixedChannels;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = SPARSE_CHANNEL_MASK;
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
    spec.include_trailing_adc_words = true;
    ASSERT_TRUE(generate_synthetic_lsrec(raw_lsrec, spec));
    const auto orig_bytes = read_bytes(raw_lsrec);

    constexpr int TEST_TARGET_CHUNK_BYTES = 16 * 1024;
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
        ASSERT_TRUE(compress_file_arch_c(raw_lsrec, p_c, 1, TEST_TARGET_CHUNK_BYTES, true, st));
        ArchCReader rc;
        ASSERT_TRUE(rc.open(p_c, false));
        EXPECT_TRUE(rc.used_seek_table());
        EXPECT_GT(rc.frame_count(), 1U);
        ASSERT_TRUE(rc.build_lsrec_block_index());
        ASSERT_TRUE(rc.decompress_all_to_file(p_dec));
        EXPECT_EQ(read_bytes(p_dec), orig_bytes);

        // Cross-frame byte range read
        constexpr int CROSS_FRAME_READ_START_BYTES = TEST_TARGET_CHUNK_BYTES - 128;
        constexpr int CROSS_FRAME_READ_BYTES = 512;
        std::vector<uint8_t> slice;
        ASSERT_TRUE(rc.read_range(CROSS_FRAME_READ_START_BYTES, CROSS_FRAME_READ_BYTES, slice));
        ASSERT_EQ(slice.size(), 512U);
        EXPECT_EQ(std::memcmp(slice.data(), orig_bytes.data() + CROSS_FRAME_READ_START_BYTES, CROSS_FRAME_READ_BYTES), 0);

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
        ASSERT_TRUE(compress_file_arch_d(raw_lsrec, p_d, 1, TEST_TARGET_CHUNK_BYTES, 2, true, st));
        ArchDReader rd;
        ASSERT_TRUE(rd.open(p_d));
        EXPECT_TRUE(rd.session_meta().has_value());
        EXPECT_GE(rd.checkpoints_found(), 1U);
        EXPECT_EQ(rd.total_samples_per_channel(), 30ULL * 300ULL);
        size_t rec_c = 0, lost_c = 0;
        ASSERT_TRUE(rd.recover_to_lsrec(p_dec, rec_c, lost_c));
        EXPECT_EQ(lost_c, 0U);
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
        opts.target_chunk_bytes = TEST_TARGET_CHUNK_BYTES;
        ASSERT_TRUE(compress_file_arch_e(raw_lsrec, p_e, opts, st));

        ArchEReader re;
        ASSERT_TRUE(re.open(p_e));
        EXPECT_TRUE(re.used_footer());
        EXPECT_EQ(re.total_blocks(), 30U);
        EXPECT_EQ(re.total_samples_per_channel(), 30ULL * 300ULL);

        size_t rec_c = 0, lost_c = 0;
        ASSERT_TRUE(re.reconstruct_lsrec(p_dec, rec_c, lost_c));
        EXPECT_EQ(lost_c, 0U);
        // ArchE reconstructs identical LSREC bytes (exact BlockHeaders, CRCs, trailing_adc_words, trailer!)
        EXPECT_EQ(read_bytes(p_dec), orig_bytes);

        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(p_dec));
        const auto audit = cr.audit_integrity();
        EXPECT_EQ(audit.status, recording::CaptureIntegrityStatus::Complete);
        EXPECT_EQ(audit.total_blocks_found, 30U);
    }
}

TEST(LsrecCompressionTest, CalibratedHeadersSurviveCompressionAndWindowReads) {
    using namespace recording;
    struct HeaderCase {
        uint32_t version;
        bool multipoint;
        bool rotated;
    };
    constexpr std::array cases{
        HeaderCase{CAPTURE_FORMAT_VERSION_4, false, false},
        HeaderCase{CAPTURE_FORMAT_VERSION_5, false, true},
        HeaderCase{CAPTURE_FORMAT_VERSION_6, true, false},
        HeaderCase{CAPTURE_FORMAT_VERSION_6, true, true},
    };
    const test::TempDirectory directory;
    constexpr double sample_rate = 200'000.0;
    constexpr uint8_t mask = 1;
    constexpr size_t points = 3;
    core::SampleBatch batch;
    batch.raw_channels[0] = {1848, 2048, 2148};

    for (const auto& layout : cases) {
        SCOPED_TRACE(::testing::Message() << "LSREC version " << layout.version << ", rotated " << layout.rotated);
        const auto stem = directory.path() / (std::to_string(layout.version) + (layout.rotated ? "-rotated" : ""));
        const auto file = [&](const char* suffix) { return std::filesystem::path(stem.string() + suffix); };
        const auto source = file(".lsrec");
        const auto identity = layout.rotated
            ? std::optional{CaptureSegmentIdentity{{1}, 2}} : std::nullopt;
        CaptureTransformExtension extension;
        extension.channels[0].cal_gain = 1.25F;
        if (layout.multipoint) {
            extension.curves[0].size = 3;
            extension.curves[0].points[0] = {-400.0F, -0.3F};
            extension.curves[0].points[2] = {200.0F, 0.5F};
        }
        CaptureWriter writer;
        ASSERT_TRUE(writer.open(source, sample_rate, mask, SampleStorageFormat::RawAdc12_Int16,
                                0, std::nullopt, CaptureCreation::Exclusive, std::nullopt,
                                false, extension, identity));
        ASSERT_TRUE(writer.write_batch(batch));
        ASSERT_TRUE(writer.close());

        CaptureReader original;
        ASSERT_TRUE(original.open(source));
        ASSERT_EQ(original.header().version, layout.version);
        ASSERT_EQ(original.segment_identity(), identity);
        const auto expected = original.raw_transform(0);
        const auto expected_bytes = read_bytes(source);
        const auto check_batches = [&](const std::vector<core::SampleBatch>& batches) {
            ASSERT_EQ(batches.size(), 1U);
            EXPECT_EQ(batches.front().raw_channels[0], batch.raw_channels[0]);
            for (auto code : batch.raw_channels[0]) {
                EXPECT_FLOAT_EQ(batches.front().transforms[0].raw_to_physical(code), expected.raw_to_physical(code));
            }
        };

        ContainerBuildStats stats;
        const auto arch_c = file("-c.zst");
        constexpr int chunk_bytes = 16 * 1024;
        ASSERT_TRUE(compress_file_arch_c(source, arch_c, 1, chunk_bytes, true, stats));
        ArchCReader seekable;
        ASSERT_TRUE(seekable.open(arch_c, false));
        ASSERT_TRUE(seekable.build_lsrec_block_index());
        std::vector<core::SampleBatch> batches;
        ASSERT_TRUE(seekable.read_sample_window_blocks(0, points, batches));
        check_batches(batches);

        const auto arch_e = file("-e.lsrecx");
        ASSERT_TRUE(compress_file_arch_e(source, arch_e, ArchEOptions{}, stats));
        ArchEReader legacy;
        ASSERT_TRUE(legacy.open(arch_e));
        EXPECT_EQ(legacy.lsrec_header().identity, identity);
        ASSERT_TRUE(legacy.read_sample_window(0, points, batches));
        check_batches(batches);
        size_t recovered{}, lost{};
        const auto restored = file("-e-restored.lsrec");
        ASSERT_TRUE(legacy.reconstruct_lsrec(restored, recovered, lost));
        EXPECT_EQ(lost, 0U);
        EXPECT_EQ(read_bytes(restored), expected_bytes);

        const auto arch_v2 = file("-v2.lsrecx");
        WriterTimingBreakdown timing;
        ASSERT_TRUE(compress_file_arch_e_v2(source, arch_v2, ArchEV2Options{}, timing));
        ArchEV2Reader reader;
        ASSERT_TRUE(reader.open(arch_v2));
        EXPECT_EQ(reader.lsrec_header().identity, identity);
        ASSERT_TRUE(reader.read_sample_window(0, points, batches));
        check_batches(batches);
        RecoveryReport report;
        const auto v2_restored = file("-v2-restored.lsrec");
        ASSERT_TRUE(reader.reconstruct_lsrec(v2_restored, report));
        EXPECT_EQ(read_bytes(v2_restored), expected_bytes);

        auto corrupt = expected_bytes;
        const size_t extension_offset = sizeof(CaptureFileHeader) +
            (layout.multipoint ? CAPTURE_AFFINE_TRANSFORM_BYTES : 0);
        corrupt[extension_offset] ^= uint8_t{1};
        const auto invalid = file("-corrupt.lsrec");
        write_bytes(invalid, corrupt);
        RawLsrecHeaderInfo invalid_header;
        EXPECT_FALSE(stream_lsrec_raw_blocks(invalid, invalid_header, [](const auto&, auto) { return true; }));
    }
}

TEST(LsrecCompressionTest, IncompressibleChunkFallbackAndRawRleBlocks) {
    const auto dir = make_temp_subdir("incomp");
    const auto rand_lsrec = dir / "rand.lsrec";

    constexpr int CORPUS_BLOCKS = 12;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 1000;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::UniformAdc12;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = CONTIGUOUS_FOUR_CHANNEL_MASK;
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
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
    constexpr int FALLBACK_TARGET_CHUNK_BYTES = 32 * 1024;
    opts.target_chunk_bytes = FALLBACK_TARGET_CHUNK_BYTES;
    opts.allow_raw_fallback = true;
    // Note: Pack12 shrinks 16-bit -> 12-bit (0.75x) BEFORE Zstd, so Zstd(Pack12) is ~0.75x < raw_sample_bytes!
    // Use RawFilter::None with CodecId::Zlib level 0 or Zstd on a uniform-byte stream directly to verify Raw_Block,
    // and test allow_raw_fallback by packing incompressible random 12-bit words with LZ4 on RawFilter::None?
    // Even simpler: test ArchE with CodecId::Zlib level 0 (stored uncompressed expansion) or Zstd on full-bit Float32 NaN/random words!
    ASSERT_TRUE(compress_file_arch_e(rand_lsrec, p_e, opts, st));

    // Full-entropy random uint32_t payloads inside Float32 LSREC guarantees Zstd expands (+frame header) -> raw fallback!
    const auto full_rand_lsrec = dir / "full_rand.lsrec";
    {
        constexpr int FLOAT_FIXTURE_BLOCKS = 8;
        constexpr int FLOAT_FIXTURE_SAMPLES_PER_CHANNEL = 500;
        constexpr double FLOAT_FIXTURE_RATE_HZ = 200'000.0;
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(full_rand_lsrec, FLOAT_FIXTURE_RATE_HZ, 0x0F,
                           recording::SampleStorageFormat::Float32_Volts, FLOAT_FIXTURE_RATE_HZ));
        uint64_t rng = 0xDEADBEEFCAFEBABEULL;
        for (size_t b = 0; b < FLOAT_FIXTURE_BLOCKS; ++b) {
            core::SampleBatch batch{};
            batch.sequence_id = b;
            batch.sample_rate_hz = FLOAT_FIXTURE_RATE_HZ;
            for (size_t ch = 0; ch < 4; ++ch) {
                batch.channels[ch].resize(FLOAT_FIXTURE_SAMPLES_PER_CHANNEL);
                for (auto& sample : batch.channels[ch]) {
                    // Keep the exact bit pattern, including any non-finite values.
                    const uint32_t word = static_cast<uint32_t>(next_fixture_random_word(rng)) & 0x7FBFFFFFU;
                    std::memcpy(&sample, &word, sizeof(word));
                }
            }
            ASSERT_TRUE(w.write_batch(batch));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }
    opts.raw_filter = RawFilter::None;
    opts.float_filter = FloatFilter::None;
    ASSERT_TRUE(compress_file_arch_e(full_rand_lsrec, p_e, opts, st));
    EXPECT_GT(st.uncompressed_fallback_chunks, 0U);

    ArchEReader re;
    ASSERT_TRUE(re.open(p_e));
    const auto p_dec = dir / "incomp_dec.lsrec";
    size_t rec_c = 0, lost_c = 0;
    ASSERT_TRUE(re.reconstruct_lsrec(p_dec, rec_c, lost_c));
    EXPECT_EQ(read_bytes(p_dec), read_bytes(full_rand_lsrec));

    // Inspect RFC 8878 internal blocks on full-entropy random bytes -> Zstd emits Raw_Block!
    constexpr int RAW_ENTROPY_FIXTURE_BYTES = 32 * 1024;
    std::vector<uint8_t> raw_bytes(RAW_ENTROPY_FIXTURE_BYTES);
    uint64_t rng = 0x123456789ABCDEF0ULL;
    for (auto& byte : raw_bytes) {
        byte = static_cast<uint8_t>(next_fixture_random_word(rng) >> 24);
    }
    CodecContext ctx;
    std::vector<uint8_t> comp;
    ASSERT_TRUE(ctx.compress(CodecId::Zstd, 1, raw_bytes, comp, 1, true));
    ZstdInternalBlockStats ibs{};
    ASSERT_TRUE(inspect_zstd_stream_blocks(comp, ibs));
    EXPECT_GE(ibs.raw_blocks, 1U);
}

TEST(LsrecCompressionTest, CorruptionTruncationAndRecovery) {
    const auto dir = make_temp_subdir("recovery");
    const auto src_lsrec = dir / "src.lsrec";

    constexpr int CORPUS_BLOCKS = 60;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 500;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::Sine;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = CONTIGUOUS_FOUR_CHANNEL_MASK;
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
    ASSERT_TRUE(generate_synthetic_lsrec(src_lsrec, spec));

    ContainerBuildStats st{};
    constexpr int RECOVERY_TARGET_CHUNK_BYTES = 32 * 1024;

    // 1. Arch C: Truncated EOF / Missing Seek Table -> fallback scan recovers prefix frames
    {
        const auto p_c = dir / "c.zst";
        ASSERT_TRUE(compress_file_arch_c(src_lsrec, p_c, 1, RECOVERY_TARGET_CHUNK_BYTES, true, st));
        auto bytes = read_bytes(p_c);
        ASSERT_GE(st.chunk_count, 4U);
        // Truncate last 30% (destroys seek table + truncates final frame)
        bytes.resize(bytes.size() * 7 / 10);
        const auto p_trunc = dir / "c_trunc.zst";
        write_bytes(p_trunc, bytes);

        ArchCReader rc_strict;
        EXPECT_FALSE(rc_strict.open(p_trunc, false)); // strict requires seek table

        ArchCReader rc_fb;
        ASSERT_TRUE(rc_fb.open(p_trunc, true));
        EXPECT_FALSE(rc_fb.used_seek_table());
        EXPECT_GE(rc_fb.frame_count(), 1U);
        EXPECT_LT(rc_fb.frame_count(), st.chunk_count);

        const auto rec_lsrec = dir / "c_rec.lsrec";
        uint64_t valid_b = 0;
        ASSERT_TRUE(rc_fb.decompress_all_to_file(rec_lsrec, &valid_b));
        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(rec_lsrec));
        auto batches = cr.read_all_batches();
        ASSERT_TRUE(batches.has_value());
        EXPECT_GT(batches->size(), 0U);
    }

    // 2. Arch D: Mid-frame corruption -> prefix AND posterior chunks remain recoverable
    {
        const auto p_d = dir / "d.zst";
        ASSERT_TRUE(compress_file_arch_d(src_lsrec, p_d, 1, RECOVERY_TARGET_CHUNK_BYTES, 2, true, st));
        ArchDReader rd_orig;
        ASSERT_TRUE(rd_orig.open(p_d));
        ASSERT_GE(rd_orig.chunks().size(), 4U);

        auto bytes = read_bytes(p_d);
        // Corrupt middle of chunk 1's Zstd payload
        const uint64_t off = rd_orig.chunks()[1].zstd_frame_offset + 16;
        bytes[off] ^= 0xFFU;
        bytes[off + 1] ^= 0x55U;
        const auto p_corrupt = dir / "d_corrupt.zst";
        write_bytes(p_corrupt, bytes);

        ArchDReader rd_corrupt;
        ASSERT_TRUE(rd_corrupt.open(p_corrupt));
        const auto rec_lsrec = dir / "d_rec.lsrec";
        size_t rec_c = 0, lost_c = 0;
        ASSERT_TRUE(rd_corrupt.recover_to_lsrec(rec_lsrec, rec_c, lost_c));
        EXPECT_EQ(lost_c, 1U);
        EXPECT_EQ(rec_c, rd_orig.chunks().size() - 1);
    }

    // 3. Arch E: Truncated mid-chunk, corrupted mid-chunk, corrupted footer, oversized DoS guard
    {
        const auto p_e = dir / "e.lsrecx";
        ArchEOptions opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.target_chunk_bytes = RECOVERY_TARGET_CHUNK_BYTES;
        ASSERT_TRUE(compress_file_arch_e(src_lsrec, p_e, opts, st));

        ArchEReader re_orig;
        ASSERT_TRUE(re_orig.open(p_e));
        ASSERT_GE(re_orig.chunks().size(), 4U);

        // 3a. Corrupt chunk 1 payload -> chunks 0, 2, 3.. still recover!
        {
            auto bytes = read_bytes(p_e);
            const auto& c1 = re_orig.chunks()[1];
            const size_t pay_off = static_cast<size_t>(
                c1.file_offset + sizeof(ArchEChunkHeader) + c1.header.block_dir_stored_bytes + 4);
            bytes[pay_off] ^= 0xAAU;
            const auto p_bad = dir / "e_bad_c1.lsrecx";
            write_bytes(p_bad, bytes);

            ArchEReader re_bad;
            ASSERT_TRUE(re_bad.open(p_bad));
            const auto rec_lsrec = dir / "e_rec_c1.lsrec";
            size_t rec_c = 0, lost_c = 0;
            ASSERT_TRUE(re_bad.reconstruct_lsrec(rec_lsrec, rec_c, lost_c));
            EXPECT_EQ(lost_c, 1U);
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
            ch.payload_raw_bytes = 0x7FFFFFFFU; // 2 GiB claim!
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

TEST(LsrecCompressionTest, ColumnarMetadataNonMonotonicTsAndCrcReconstruct) {
    const auto dir = make_temp_subdir("col_meta");

    // Non-monotonic timestamps, extreme values, gaps, varying points, trailing scan words
    std::vector<ArchEV2BlockMeta> blocks{
        {10, 0, 12, 0x05, 0x20, 1, 2, 0x11111111U, BlockSplitState::Whole},
        {11, std::numeric_limits<uint64_t>::max() - 5, 12, 0x05, 0x20, 0, 0,
         0x22222222U, BlockSplitState::Whole},
        {15, 5000, 8, 0x05, 0x21, 1, 2, 0x33333333U,
         BlockSplitState::Whole}, // gap + ts regression!
        {14, 4900, 8, 0x07, 0x20, 0, 0, 0x44444444U,
         BlockSplitState::SplitStart},
        {14, 4900, 4, 0x07, 0x20, 1, 3, 0x44444444U, BlockSplitState::SplitEnd},
    };
    std::vector<uint16_t> tw{123, 456, 789};

    std::vector<uint8_t> enc;
    std::vector<ArchEV2BlockMeta> dec;
    std::vector<uint16_t> dec_tw;
    for (auto layout : {DirLayout::AoS, DirLayout::SoA, DirLayout::SoAFiltered, DirLayout::SoAConstHoisted}) {
        for (auto crc_s : {CrcStrategy::KeepInline, CrcStrategy::SeparateColumn, CrcStrategy::OmitVerifiedReconstruct}) {
            ASSERT_TRUE(encode_block_directory(layout, crc_s, blocks, tw, enc));
            ASSERT_TRUE(decode_block_directory(layout, crc_s, enc, blocks.size(), 32, dec, dec_tw));
            EXPECT_EQ(dec_tw, tw);
            for (size_t i = 0; i < blocks.size(); ++i) {
                EXPECT_EQ(dec[i].seq_id, blocks[i].seq_id);
                EXPECT_EQ(dec[i].timestamp_ns, blocks[i].timestamp_ns);
                EXPECT_EQ(dec[i].points_per_channel, blocks[i].points_per_channel);
                EXPECT_EQ(dec[i].channel_mask, blocks[i].channel_mask);
                EXPECT_EQ(dec[i].flags, blocks[i].flags);
                EXPECT_EQ(dec[i].trailing_adc_words, blocks[i].trailing_adc_words);
                EXPECT_EQ(dec[i].physical_scan_width, blocks[i].physical_scan_width);
                EXPECT_EQ(dec[i].split_state, blocks[i].split_state);
                if (crc_s != CrcStrategy::OmitVerifiedReconstruct) {
                    EXPECT_EQ(dec[i].block_crc32, blocks[i].block_crc32);
                }
            }
        }
    }

    // Rule §8: Pre-existing corrupt CRC must NEVER be silently hidden under OmitVerifiedReconstruct
    const auto bad_src = dir / "precorrupt.lsrec";
    constexpr int CORPUS_BLOCKS = 8;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 200;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::Sine;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = CONTIGUOUS_FOUR_CHANNEL_MASK;
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
    ASSERT_TRUE(generate_synthetic_lsrec(bad_src, spec));
    auto bad_bytes = read_bytes(bad_src);
    bad_bytes[bad_bytes.size() - 120] ^=
        0xFFU; // Corrupt sample payload in last block
    const auto corrupt_in = dir / "precorrupt_bad.lsrec";
    write_bytes(corrupt_in, bad_bytes);

    ArchEV2Options omit_opts;
    omit_opts.dir_layout = DirLayout::SoAConstHoisted;
    omit_opts.crc_strategy = CrcStrategy::OmitVerifiedReconstruct;
    omit_opts.sync_on_close = false;
    WriterTimingBreakdown wst{};
    EXPECT_FALSE(compress_file_arch_e_v2(corrupt_in, dir / "should_fail.lsrecx", omit_opts, wst));

    // KeepInline stores the stale block CRC as it was. The container is then
    // internally consistent, but the audit must still report that the original
    // block CRCs do not hold, and the rebuild must give back the damaged bytes
    // unchanged instead of a "repaired" file.
    ArchEV2Options keep_opts = omit_opts;
    keep_opts.crc_strategy = CrcStrategy::KeepInline;
    const auto keep_out = dir / "keep_bad.lsrecx";
    ASSERT_TRUE(compress_file_arch_e_v2(corrupt_in, keep_out, keep_opts, wst));
    {
        ArchEV2Reader kr;
        ASSERT_TRUE(kr.open(keep_out, true));
        RecoveryReport audit{};
        (void)kr.audit_integrity(audit);
        EXPECT_FALSE(audit.original_crcs_verified);
        EXPECT_NE(audit.classification, RecoveryClassification::ByteExactComplete);
        const auto keep_rec = dir / "keep_bad.lsrec";
        RecoveryReport rebuilt{};
        (void)kr.reconstruct_lsrec(keep_rec, rebuilt);
        EXPECT_EQ(read_bytes(keep_rec), bad_bytes);
        EXPECT_NE(rebuilt.classification, RecoveryClassification::ByteExactComplete);
    }

    // Valid source reconstructs EXACT original CRC32 bytes byte-for-byte
    const auto valid_out = dir / "omit_ok.lsrecx";
    const auto valid_rec = dir / "omit_ok.lsrec";
    ASSERT_TRUE(compress_file_arch_e_v2(bad_src, valid_out, omit_opts, wst));
    ArchEV2Reader rd;
    RecoveryReport rep{};
    ASSERT_TRUE(rd.open(valid_out, true));
    ASSERT_TRUE(rd.reconstruct_lsrec(valid_rec, rep));
    EXPECT_EQ(rep.classification, RecoveryClassification::ByteExactComplete);
    EXPECT_EQ(read_bytes(valid_rec), read_bytes(bad_src));
}

TEST(LsrecCompressionTest, ChannelGroupingAndSelectiveReplay) {
    const auto dir = make_temp_subdir("ch_sel");
    const auto src = dir / "noncontig.lsrec";

    constexpr int CORPUS_BLOCKS = 16;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 400;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::MixedChannels;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = SPARSE_CHANNEL_MASK; // CH1(0), CH3(2), CH6(5), CH8(7)
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
    spec.include_trailing_adc_words = true;
    ASSERT_TRUE(generate_synthetic_lsrec(src, spec));
    const auto orig_bytes = read_bytes(src);
    constexpr int GROUPED_TARGET_CHUNK_BYTES = 16 * 1024;

    for (auto grp : {ChannelGrouping::Combined, ChannelGrouping::PerChannel, ChannelGrouping::Group2, ChannelGrouping::Group4}) {
        ArchEV2Options opts;
        opts.codec = CodecId::Zstd;
        opts.level = 1;
        opts.raw_filter = RawFilter::Delta1ByteShuffle;
        opts.dir_layout = DirLayout::SoAConstHoisted;
        opts.channel_grouping = grp;
        opts.target_chunk_bytes = GROUPED_TARGET_CHUNK_BYTES;
        opts.sync_on_close = false;

        const auto v2p = dir / ("grp_" + std::to_string(int(grp)) + ".lsrecx");
        const auto recp = dir / ("grp_" + std::to_string(int(grp)) + ".lsrec");
        WriterTimingBreakdown st{};
        ASSERT_TRUE(compress_file_arch_e_v2(src, v2p, opts, st));

        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(v2p, true));

        // Selective 1-channel replay on CH3 (bit 2 = 0x04)
        std::vector<core::SampleBatch> ch3_batches;
        ChunkReadSummary sum{};
        ASSERT_TRUE(rd.read_sample_window(500, 1000, ch3_batches, 0x04, &sum));
        ASSERT_FALSE(ch3_batches.empty());
        EXPECT_TRUE(sum.verification.read_channels_crc_ok);
        EXPECT_TRUE((sum.verification.verified_mask & 0x04) == 0x04);
        EXPECT_FALSE(ch3_batches[0].raw_channels[2].empty());
        EXPECT_TRUE(ch3_batches[0].raw_channels[0].empty());

        if (grp == ChannelGrouping::PerChannel) {
            EXPECT_FALSE(sum.verification.all_channels_crc_ok);
            EXPECT_EQ(sum.verification.verified_mask, 0x04U);
        }

        RecoveryReport rep{};
        ASSERT_TRUE(rd.reconstruct_lsrec(recp, rep));
        EXPECT_EQ(read_bytes(recp), orig_bytes);
    }

    // Corrupt ONLY CH8 (last group) in PerChannel mode -> CH1 selective read still passes & validates,
    // while full audit catches the CH8 corruption!
    ArchEV2Options per_opts;
    per_opts.channel_grouping = ChannelGrouping::PerChannel;
    per_opts.dir_layout = DirLayout::SoAConstHoisted;
    per_opts.sync_on_close = false;
    const auto p_per = dir / "per_ch_corrupt.lsrecx";
    WriterTimingBreakdown st{};
    ASSERT_TRUE(compress_file_arch_e_v2(src, p_per, per_opts, st));
    auto raw = read_bytes(p_per);
    ArchEV2Reader r_orig;
    ASSERT_TRUE(r_orig.open(p_per));
    const size_t flip_off = static_cast<size_t>(
        r_orig.index_entries()[0].file_offset + r_orig.index_entries()[0].chunk_total_bytes - 5);
    raw[flip_off] ^= 0xFFU;
    const auto p_bad = dir / "per_ch_bad_ch8.lsrecx";
    write_bytes(p_bad, raw);

    ArchEV2Reader r_bad;
    ASSERT_TRUE(r_bad.open(p_bad));
    std::vector<core::SampleBatch> bt;
    ChunkReadSummary s1{};
    EXPECT_TRUE(r_bad.read_chunk_batches(0, bt, 0x01, nullptr, nullptr, &s1));
    EXPECT_TRUE(s1.verification.read_channels_crc_ok);
    EXPECT_FALSE(r_bad.read_chunk_batches(0, bt, 0xFF)); // All-ch read rejects corrupted CH8!
    RecoveryReport arep{};
    (void)r_bad.audit_integrity(arep);
    EXPECT_GT(arep.chunks_lost, 0U);
}

TEST(LsrecCompressionTest, BlockSplittingMonotonicDeadlinesCacheAndEnvelopes) {
    const auto dir = make_temp_subdir("split_deadline");
    const auto big_src = dir / "huge_blocks.lsrec";

    // Create 2 huge 128 KiB blocks (4ch Raw16 * 16384 pts = 128 KiB/blk) and split into 16 KiB target chunks!
    {
        constexpr int SPIKE_SAMPLE_INDEX = 7777;
        constexpr int SPIKE_ADC_COUNT = 4095;
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(big_src, 800'000.0, CONTIGUOUS_FOUR_CHANNEL_MASK, recording::SampleStorageFormat::RawAdc12_Int16, SPLIT_FIXTURE_SAMPLE_RATE_HZ));
        w.enable_completion_trailer(true);
        std::vector<uint16_t> tmp;
        for (size_t b = 0; b < 2; ++b) {
            auto batch = make_split_fixture_batch(b, tmp);
            if (b == 0) {
                batch.raw_channels[0][SPIKE_SAMPLE_INDEX] =
                    SPIKE_ADC_COUNT; // Narrow 1-sample spike transient!
            }
            if (b == 1) {
                batch.trailing_adc_words = {111, 222};
                batch.physical_scan_width = SPLIT_FIXTURE_CHANNELS;
            }
            ASSERT_TRUE(w.write_batch(batch));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }

    ArchEV2Options split_opts;
    split_opts.codec = CodecId::Zstd;
    split_opts.level = 1;
    split_opts.raw_filter = RawFilter::Delta1ByteShuffle;
    split_opts.dir_layout = DirLayout::SoAConstHoisted;
    split_opts.target_chunk_bytes = SPLIT_FIXTURE_TARGET_CHUNK_BYTES;
    split_opts.oversized_policy = OversizedPolicy::SplitLogicalBlock;
    split_opts.write_envelopes = true;
    split_opts.sync_on_close = false;

    const auto split_v2 = dir / "split.lsrecx";
    const auto split_rec = dir / "split_rec.lsrec";
    WriterTimingBreakdown st{};
    ASSERT_TRUE(compress_file_arch_e_v2(big_src, split_v2, split_opts, st));
    EXPECT_GE(st.chunks_written, 10U);
    EXPECT_GT(st.split_slices_written, 2U);

    ArchEV2Reader rd;
    ASSERT_TRUE(rd.open(split_v2, true));
    EXPECT_TRUE(rd.footer_has_envelopes());
    std::vector<float> emin, emax;
    ASSERT_TRUE(rd.get_overview_envelope(0, 4, emin, emax));
    float max_seen = 0.0F;
    for (float v : emax) {
        max_seen = std::max(max_seen, v);
    }
    EXPECT_GE(max_seen,
              4094.5F); // Narrow spike preserved in overview envelope!

    // Exercise every byte-budgeted CacheUnit under tight budget
    constexpr int CACHE_BUDGET_BYTES = 32 * 1024;
    for (auto cu : {CacheUnit::CompressedChunk, CacheUnit::DecompressedChunk,
                    CacheUnit::BlockDirectory, CacheUnit::ChannelGroupFrames, CacheUnit::SampleWindow}) {
        rd.set_cache_policy(cu, CACHE_BUDGET_BYTES);
        std::vector<core::SampleBatch> sb;
        for (int q = 0; q < 4; ++q) {
            EXPECT_TRUE(rd.read_sample_window((q % 2) * 4096ULL, 2000, sb));
            EXPECT_LE(rd.cache_bytes_used(), 32U * 1024U);
        }
        EXPECT_GT(rd.cache_hits(), 0U);
    }

    RecoveryReport rep{};
    ASSERT_TRUE(rd.reconstruct_lsrec(split_rec, rep));
    EXPECT_EQ(read_bytes(split_rec), read_bytes(big_src));
    // Stored CRCs are checked over the joined fragments, in rebuild and in audit.
    EXPECT_EQ(rep.source_crc_mismatches, 0U);
    EXPECT_EQ(rep.classification, RecoveryClassification::ByteExactComplete);
    RecoveryReport split_audit{};
    ASSERT_TRUE(rd.audit_integrity(split_audit));
    EXPECT_EQ(split_audit.source_crc_mismatches, 0U);
    EXPECT_TRUE(split_audit.original_crcs_verified);

    // Real monotonic host deadline test while idle (no new blocks arriving)
    constexpr auto IDLE_CHUNK_DEADLINE = std::chrono::milliseconds(50);
    constexpr auto WAIT_PAST_IDLE_DEADLINE = std::chrono::milliseconds(70);
    constexpr int IDLE_TARGET_CHUNK_BYTES = 64 * 1024;
    constexpr double IDLE_SAMPLE_RATE_HZ = 400.0;
    ArchEV2Options dl_opts;
    dl_opts.max_chunk_duration = IDLE_CHUNK_DEADLINE;
    dl_opts.target_chunk_bytes = IDLE_TARGET_CHUNK_BYTES;
    dl_opts.sync_on_close = false;
    ExperimentalChunkWriter ew;
    const auto dl_path = dir / "deadline.lsrecx";
    ASSERT_TRUE(ew.open(dl_path, IDLE_SAMPLE_RATE_HZ, 0x01, recording::SampleStorageFormat::RawAdc12_Int16,
                        IDLE_SAMPLE_RATE_HZ, 0, recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, dl_opts));
    core::SampleBatch b0{};
    b0.sequence_id = 0;
    b0.sample_rate_hz = IDLE_SAMPLE_RATE_HZ;
    b0.raw_channels[0] = {100, 101, 102, 103};
    ASSERT_TRUE(ew.append_batch(b0));
    EXPECT_EQ(ew.pending_blocks(), 1U);
    auto pol0 = ew.poll_deadline();
    ASSERT_TRUE(pol0.has_value());
    EXPECT_FALSE(*pol0);
    std::this_thread::sleep_for(WAIT_PAST_IDLE_DEADLINE);
    auto pol1 = ew.poll_deadline();
    ASSERT_TRUE(pol1.has_value());
    EXPECT_TRUE(*pol1);
    EXPECT_EQ(ew.pending_blocks(), 0U);
    EXPECT_EQ(ew.stats().deadline_flushes, 1U);
    ASSERT_TRUE(ew.finalize());
}

TEST(LsrecCompressionTest, IndependentMetadataIntegritySystematicRecoveryAndFaults) {
    const auto dir = make_temp_subdir("v2_recovery_faults");
    const auto src = dir / "src.lsrec";
    constexpr int CORPUS_BLOCKS = 24;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 600;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::MixedChannels;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = CONTIGUOUS_FOUR_CHANNEL_MASK;
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
    ASSERT_TRUE(generate_synthetic_lsrec(src, spec));
    constexpr int RECOVERY_TARGET_CHUNK_BYTES = 20 * 1024;

    ArchEV2Options opts;
    opts.codec = CodecId::Zstd;
    opts.level = 1;
    opts.raw_filter = RawFilter::Delta1ByteShuffle;
    opts.dir_layout = DirLayout::SoAConstHoisted;
    opts.channel_grouping = ChannelGrouping::PerChannel;
    opts.target_chunk_bytes = RECOVERY_TARGET_CHUNK_BYTES;
    opts.sync_on_close = false;
    const auto base_p = dir / "base.lsrecx";
    WriterTimingBreakdown st{};
    ASSERT_TRUE(compress_file_arch_e_v2(src, base_p, opts, st));
    const auto orig_bytes = read_bytes(base_p);

    ArchEV2Reader r_ok;
    ASSERT_TRUE(r_ok.open(base_p, true));
    ASSERT_GE(r_ok.index_entries().size(), 4U);

    // 1. Metadata integrity: corrupt compressed block dir while samples remain untouched -> detected!
    {
        auto b = orig_bytes;
        const auto& c0 = r_ok.index_entries()[0];
        const size_t dir_off = static_cast<size_t>(
            c0.file_offset + sizeof(ArchEV2ChunkHeader) + 4 * sizeof(ArchEV2GroupDesc) + 4 * sizeof(ArchEV2Envelope) + 2);
        b[dir_off] ^= 0xAAU;
        const auto p = dir / "bad_dir.lsrecx";
        write_bytes(p, b);
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(p));
        std::vector<core::SampleBatch> outb;
        EXPECT_FALSE(rd.read_chunk_batches(0, outb));
    }

    // 2. Corrupt footer -> reader falls back to chunk scan without failing open(), recovers all intact chunks,
    // and refuses to emit fake LSEND01 completion trailer!
    {
        auto b = orig_bytes;
        b[b.size() - 8] ^= 0x55U;
        const auto p = dir / "bad_footer.lsrecx";
        write_bytes(p, b);
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(p));
        EXPECT_FALSE(rd.used_footer());
        EXPECT_EQ(rd.index_entries().size(), r_ok.index_entries().size());
        const auto rec = dir / "rec_nofooter.lsrec";
        RecoveryReport rep{};
        ASSERT_TRUE(rd.reconstruct_lsrec(rec, rep));
        EXPECT_FALSE(rep.lsrec_trailer_restored);
        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(rec));
        EXPECT_EQ(cr.audit_integrity().status, recording::CaptureIntegrityStatus::InterruptedRecoverable);
    }

    // 3. Inject false chunk sync marker inside chunk 0 -> chunk 0 skipped, chunks 1..N recovered cleanly!
    {
        auto b = orig_bytes;
        const size_t c0_hdr = static_cast<size_t>(r_ok.index_entries()[0].file_offset);
        b[c0_hdr + 12] ^= 0x11U; // Break header CRC of chunk 0
        b[c0_hdr + 16] = '2'; b[c0_hdr + 17] = 'C'; b[c0_hdr + 18] = 'S'; b[c0_hdr + 19] = 'L';
        const auto p = dir / "bad_c0_false_sync.lsrecx";
        write_bytes(p, b);
        ArchEV2Reader rd_fast;
        ASSERT_TRUE(rd_fast.open(p, false));
        RecoveryReport rep{};
        ASSERT_TRUE(rd_fast.audit_integrity(rep));
        EXPECT_EQ(rep.chunks_recovered, r_ok.index_entries().size() - 1);
        EXPECT_EQ(rep.chunks_lost, 1U);

        ArchEV2Reader rd_strict;
        ASSERT_TRUE(rd_strict.open(p, true));
        EXPECT_EQ(rd_strict.index_entries().size(), r_ok.index_entries().size() - 1);
    }

    // 4. Writer fault injection matrix & ExperimentalRotatingWriter
    constexpr double FAULT_CHANNEL_RATE_HZ = 100'000.0;
    constexpr int FAULT_BLOCK_SAMPLES_PER_CHANNEL = 3000;
    constexpr int FAULT_BLOCKS = 6;
    for (auto fp : {WriterFaultPoint::WriteChunk, WriterFaultPoint::PartialWriteChunk,
                    WriterFaultPoint::DiskFullOnWrite, WriterFaultPoint::FlushError,
                    WriterFaultPoint::SyncError, WriterFaultPoint::WriteFooterError}) {
        ExperimentalChunkWriter ew;
        const auto p = dir / ("fault_" + std::to_string(int(fp)) + ".lsrecx");
        opts.sync_on_close = true;
        ASSERT_TRUE(ew.open(p, 400'000.0, CONTIGUOUS_FOUR_CHANNEL_MASK,
                            recording::SampleStorageFormat::RawAdc12_Int16, FAULT_CHANNEL_RATE_HZ, 0,
                            recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, opts));
        ew.set_fault_injection({fp, 1});
        core::SampleBatch bt{};
        bt.sample_rate_hz = FAULT_CHANNEL_RATE_HZ;
        for (size_t c = 0; c < 4; ++c) {
            bt.raw_channels[c].assign(FAULT_BLOCK_SAMPLES_PER_CHANNEL, static_cast<uint16_t>(1000 + c));
        }
        bool saw_err = false;
        for (uint64_t seq = 0; seq < FAULT_BLOCKS; ++seq) {
            bt.sequence_id = seq;
            if (!ew.append_batch(bt)) { saw_err = true; break; }
        }
        if (!saw_err) {
            if (fp == WriterFaultPoint::FlushError && !ew.flush(false)) {
                saw_err = true;
            } else if (!ew.finalize(recording::ClosureReason::Normal, true,
                                    false)) {
                saw_err = true;
            }
        }
        EXPECT_TRUE(saw_err) << "fault point " << int(fp);
        ew.abort_unclean();
        if (fp == WriterFaultPoint::PartialWriteChunk || fp == WriterFaultPoint::WriteFooterError) {
            ArchEV2Reader rf;
            EXPECT_TRUE(rf.open(p));
            EXPECT_GE(rf.index_entries().size(), 1U);
        }
    }

    // 5. ExperimentalRotatingWriter multi-segment test
    constexpr int ROTATION_SEGMENT_BUDGET_BYTES = 8 * 1024;
    constexpr double ROTATION_CHANNEL_RATE_HZ = 100'000.0;
    constexpr int ROTATION_BLOCKS = 16;
    constexpr int ROTATION_SAMPLES_PER_CHANNEL = 2500;
    constexpr int ROTATION_SIGNAL_SEED = 1234;
    recording::RotationPolicy rpol;
    rpol.max_segment_bytes = ROTATION_SEGMENT_BUDGET_BYTES;
    rpol.sync_segments = false;
    ExperimentalRotatingWriter rw;
    const auto rbase = dir / "rot_v2";
    ASSERT_TRUE(rw.open(rbase, 400'000.0, CONTIGUOUS_FOUR_CHANNEL_MASK, recording::SampleStorageFormat::RawAdc12_Int16,
                        ROTATION_CHANNEL_RATE_HZ, rpol, opts));
    core::SampleBatch bt{};
    bt.sample_rate_hz = ROTATION_CHANNEL_RATE_HZ;
    std::vector<uint16_t> rot_tmp;
    for (uint64_t seq = 0; seq < ROTATION_BLOCKS; ++seq) {
        bt.sequence_id = seq;
        generate_synthetic_samples_raw16(SyntheticSignalKind::UniformAdc12, 4, ROTATION_SAMPLES_PER_CHANNEL,
                                         seq * ROTATION_SAMPLES_PER_CHANNEL, ROTATION_SIGNAL_SEED + seq, rot_tmp);
        for (size_t c = 0; c < 4; ++c) {
            bt.raw_channels[c].assign(rot_tmp.data() + c * ROTATION_SAMPLES_PER_CHANNEL,
                                      rot_tmp.data() + (c + 1) * ROTATION_SAMPLES_PER_CHANNEL);
        }
        ASSERT_TRUE(rw.write_batch(bt));
    }
    ASSERT_TRUE(rw.close());
    EXPECT_GE(rw.segments().size(), 2U);
    EXPECT_TRUE(std::filesystem::exists(rw.manifest_path()));
}

TEST(LsrecCompressionTest, HardenedValidationMalformedIndexesAndPostRotationArchP) {
    const auto dir = make_temp_subdir("v2_hardened");
    const auto src = dir / "src.lsrec";
    constexpr int CORPUS_BLOCKS = 12;
    constexpr int CORPUS_SAMPLES_PER_CHANNEL = 500;
    SyntheticCorpusSpec spec{};
    spec.signal = SyntheticSignalKind::Sine;
    spec.cadence = SyntheticCadence::TriggeredMedium;
    spec.format = recording::SampleStorageFormat::RawAdc12_Int16;
    spec.channel_mask = CONTIGUOUS_FOUR_CHANNEL_MASK;
    spec.total_blocks = CORPUS_BLOCKS;
    spec.points_per_channel_override = CORPUS_SAMPLES_PER_CHANNEL;
    ASSERT_TRUE(generate_synthetic_lsrec(src, spec));

    constexpr int VALIDATION_TARGET_CHUNK_BYTES = 12 * 1024;
    ArchEV2Options opts;
    opts.codec = CodecId::Zstd;
    opts.level = 1;
    opts.compress_index = false;
    opts.write_envelopes = false;
    opts.sync_on_close = false;
    opts.target_chunk_bytes = VALIDATION_TARGET_CHUNK_BYTES;
    const auto base_p = dir / "valid.lsrecx";
    WriterTimingBreakdown st{};
    ASSERT_TRUE(compress_file_arch_e_v2(src, base_p, opts, st));
    const auto orig = read_bytes(base_p);

    ArchEV2Reader r_ok;
    ASSERT_TRUE(r_ok.open(base_p, true));
    ASSERT_GE(r_ok.index_entries().size(), 2U);

    auto write_tampered_index = [&](const std::filesystem::path& dst,
                                    std::vector<ArchEV2IndexEntry> entries,
                                    std::optional<uint64_t> override_blocks = std::nullopt) {
        ArchEV2Footer ft{};
        std::memcpy(&ft, orig.data() + orig.size() - sizeof(ft), sizeof(ft));
        std::vector<uint8_t> buf = orig;
        std::vector<uint8_t> raw_idx(ft.index_raw_bytes);
        std::memcpy(raw_idx.data(), orig.data() + ft.index_offset, ft.index_raw_bytes);
        std::memcpy(raw_idx.data(), entries.data(), entries.size() * sizeof(ArchEV2IndexEntry));
        std::memcpy(buf.data() + ft.index_offset, raw_idx.data(), raw_idx.size());
        ft.index_crc32 = recording::Crc32::calculate(raw_idx);
        if (override_blocks) {
            ft.total_blocks = *override_blocks;
        }
        ft.footer_crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&ft), offsetof(ArchEV2Footer, footer_crc32)});
        std::memcpy(buf.data() + buf.size() - sizeof(ft), &ft, sizeof(ft));
        write_bytes(dst, buf);
    };

    // 1. Overlapping / duplicate chunk offsets in forged valid-CRC index -> rejected by validate_index_consistency!
    {
        auto ents = r_ok.index_entries();
        ents[1].file_offset = ents[0].file_offset; // Duplicate offset!
        const auto p = dir / "dup_off.lsrecx";
        write_tampered_index(p, ents);
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(p)); // falls back cleanly to scanning valid on-disk chunks!
        EXPECT_FALSE(rd.used_footer());
    }

    // 2. Unknown codec inside chunk header -> rejected cleanly
    {
        auto b = orig;
        const size_t c0 = static_cast<size_t>(r_ok.index_entries()[0].file_offset);
        ArchEV2ChunkHeader ch{};
        std::memcpy(&ch, b.data() + c0, sizeof(ch));
        ch.codec = 99;
        ch.header_crc32 = recording::Crc32::calculate(
            {reinterpret_cast<const uint8_t*>(&ch), offsetof(ArchEV2ChunkHeader, header_crc32)});
        std::memcpy(b.data() + c0, &ch, sizeof(ch));
        const auto p = dir / "bad_codec.lsrecx";
        write_bytes(p, b);
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(p));
        std::vector<core::SampleBatch> bt;
        EXPECT_FALSE(rd.read_chunk_batches(0, bt));
    }

    // 3. Invalid header channel count mismatch
    {
        auto b = orig;
        b[sizeof(ArchEV2FilePreamble) + 2] ^=
            0xFFU; // Corrupt header -> rejected
        const auto p = dir / "bad_hdr.lsrecx";
        write_bytes(p, b);
        ArchEV2Reader rd;
        EXPECT_FALSE(rd.open(p));
    }

    // 4. AsyncPostRotationCompressor (Arch P) verified background conversion
    {
        const auto dst_p = dir / "post_rot.lsrecx";
        const auto src_size = std::filesystem::file_size(src);
        AsyncPostRotationCompressor comp(opts);
        comp.submit_closed_segment(src, dst_p);
        const auto pst = comp.wait_finish();
        EXPECT_EQ(pst.segments_submitted, 1U);
        EXPECT_EQ(pst.segments_verified, 1U); // reconstruction identical to src
        EXPECT_EQ(pst.failures, 0U);
        EXPECT_TRUE(std::filesystem::exists(dst_p));
        EXPECT_TRUE(std::filesystem::exists(src)); // Original preserved!
        EXPECT_EQ(std::filesystem::file_size(src), src_size);
        // No staging or reconstruction leftovers next to the output.
        for (const auto &e : std::filesystem::directory_iterator(dir)) {
            EXPECT_EQ(
                e.path().filename().string().rfind(".librescope-output-", 0),
                std::string::npos)
                << e.path();
        }
    }
    // 5. An existing destination is never replaced, and a broken source publishes nothing.
    {
        const auto taken = dir / "taken.lsrecx";
        write_bytes(taken, std::vector<uint8_t>{1, 2, 3});
        const auto broken_src = dir / "broken.lsrec";
        write_bytes(broken_src, std::vector<uint8_t>(100, 0xAB));
        const auto broken_dst = dir / "broken.lsrecx";
        AsyncPostRotationCompressor comp(opts);
        comp.submit_closed_segment(src, taken);
        comp.submit_closed_segment(broken_src, broken_dst);
        const auto pst = comp.wait_finish();
        EXPECT_EQ(pst.segments_submitted, 2U);
        EXPECT_EQ(pst.segments_verified, 0U);
        EXPECT_EQ(pst.destination_exists, 1U);
        EXPECT_EQ(pst.failures, 2U);
        EXPECT_EQ(std::filesystem::file_size(taken), 3U);
        EXPECT_FALSE(std::filesystem::exists(broken_dst));
        EXPECT_TRUE(std::filesystem::exists(src));
        EXPECT_TRUE(std::filesystem::exists(broken_src));
    }
}

TEST(LsrecCompressionTest, ChunkDeadlinePolicyAndFsyncCadence) {
    const auto dir = make_temp_subdir("v3_deadline_policy");
    constexpr double FIXTURE_SAMPLE_RATE_HZ = 400.0;
    constexpr auto FIXTURE_START_NS = 1'000'000'000ULL;
    constexpr auto FIXTURE_BLOCK_PERIOD_NS = 100'000'000ULL;
    auto make_block = [](uint64_t seq) {
        core::SampleBatch b{};
        b.sequence_id = seq;
        b.sample_rate_hz = FIXTURE_SAMPLE_RATE_HZ;
        b.host_timestamp_ns = FIXTURE_START_NS + seq * FIXTURE_BLOCK_PERIOD_NS; // 10 blocks/s
        b.raw_channels[0] = {static_cast<uint16_t>(seq % 4096), 7, 8, 9};
        return b;
    };

    // Block-timestamp clock: 25 blocks 100 ms apart, 1 s deadline -> spans [0,1.0] [1.1,2.1] [2.2,2.4].
    {
        constexpr auto TIMESTAMP_CHUNK_DEADLINE = std::chrono::milliseconds(1000);
        constexpr int TIMESTAMP_FIXTURE_BLOCKS = 25;
        ArchEV2Options o;
        o.deadline_clock = DeadlineClock::BlockTimestamp;
        o.max_chunk_duration = TIMESTAMP_CHUNK_DEADLINE;
        o.sync_on_close = false;
        ExperimentalChunkWriter ew;
        const auto p = dir / "ts_clock.lsrecx";
        ASSERT_TRUE(ew.open(p, FIXTURE_SAMPLE_RATE_HZ, 0x01, recording::SampleStorageFormat::RawAdc12_Int16,
                            FIXTURE_SAMPLE_RATE_HZ, 0,
                            recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, o));
        for (uint64_t s = 0; s < TIMESTAMP_FIXTURE_BLOCKS; ++s) {
            ASSERT_TRUE(ew.append_batch(make_block(s)));
        }
        EXPECT_FALSE(*ew.poll_deadline()); // The host clock plays no part.
        ASSERT_TRUE(ew.finalize());
        EXPECT_EQ(ew.stats().chunks_written, 3U);
        EXPECT_EQ(ew.stats().deadline_flushes, 2U);
        EXPECT_EQ(ew.stats().max_chunk_span_ns, 1'000'000'000U);
        ArchEV2Reader rd;
        RecoveryReport rep{};
        ASSERT_TRUE(rd.open(p));
        ASSERT_TRUE(rd.audit_integrity(rep));
        EXPECT_EQ(rep.blocks_recovered, 25U);
    }

    // Live: the open chunk reaches the file within deadline + flush interval although input stopped.
    {
        constexpr auto LIVE_CHUNK_DEADLINE = std::chrono::milliseconds(200);
        constexpr auto QUEUE_FLUSH_INTERVAL = std::chrono::milliseconds(50);
        constexpr auto WAIT_FOR_IDLE_FLUSH = std::chrono::milliseconds(600);
        constexpr int QUEUE_CAPACITY_BLOCKS = 64;
        ArchEV2Options o;
        o.max_chunk_duration = LIVE_CHUNK_DEADLINE;
        o.sync_on_close = false;
        ExperimentalChunkWriter ew;
        const auto p = dir / "idle.lsrecx";
        ASSERT_TRUE(ew.open(p, FIXTURE_SAMPLE_RATE_HZ, 0x01, recording::SampleStorageFormat::RawAdc12_Int16,
                            FIXTURE_SAMPLE_RATE_HZ, 0,
                            recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, o));
        // Query the open file itself. Windows path metadata can lag until the
        // writer closes, even when another stream can already read the bytes.
        const auto visible_file_size = [&] {
            return std::ifstream(p, std::ios::binary | std::ios::ate).tellg();
        };
        const auto size_after_open = visible_file_size();
        ASSERT_GE(size_after_open, std::streampos{0});
        {
            recording::RecordingQueue q(
                [&](const core::SampleBatch &b) { return ew.append_batch(b); },
                [&]() -> std::expected<void, core::DeviceError> {
                    if (auto d = ew.poll_deadline(); !d) {
                        return std::unexpected(d.error());
                    }
                    return ew.flush(false);
                },
                recording::QueueOverflowPolicy::StopOnOverflow, QUEUE_CAPACITY_BLOCKS,
                QUEUE_FLUSH_INTERVAL,
                [&] { return ew.pending_blocks() > 0; });
            for (uint64_t s = 0; s < 3; ++s) {
                ASSERT_TRUE(q.submit(make_block(s)));
            }
            std::this_thread::sleep_for(WAIT_FOR_IDLE_FLUSH);
            EXPECT_GT(visible_file_size(), size_after_open);
            q.finish();
        }
        EXPECT_EQ(ew.stats().deadline_flushes, 1U);
        ASSERT_TRUE(ew.finalize());
    }

    // fsync cadence: flush() fsyncs only once the interval elapsed and new bytes exist.
    constexpr int FSYNC_ENABLED_INTERVAL_MS = 20;
    constexpr auto FSYNC_TEST_WAIT = std::chrono::milliseconds{40};
    for (const int interval_ms : {0, FSYNC_ENABLED_INTERVAL_MS}) {
        ArchEV2Options o;
        o.fsync_interval = std::chrono::milliseconds(interval_ms);
        o.sync_on_close = false;
        ExperimentalChunkWriter ew;
        const auto p = dir / "fsync.lsrecx";
        ASSERT_TRUE(ew.open(p, FIXTURE_SAMPLE_RATE_HZ, 0x01, recording::SampleStorageFormat::RawAdc12_Int16,
                            FIXTURE_SAMPLE_RATE_HZ, 0,
                            recording::CaptureCreation::Replace, std::nullopt, std::nullopt, std::nullopt, o));
        ASSERT_TRUE(ew.append_batch(make_block(0)));
        ASSERT_TRUE(ew.flush(true));
        EXPECT_EQ(ew.stats().fsync_count,
                  0U); // Interval not yet elapsed (or disabled).
        std::this_thread::sleep_for(FSYNC_TEST_WAIT);
        ASSERT_TRUE(ew.flush(false));
        EXPECT_EQ(ew.stats().fsync_count, interval_ms ? 1U : 0U);
        std::this_thread::sleep_for(FSYNC_TEST_WAIT);
        ASSERT_TRUE(ew.flush(false)); // Nothing new since the last fsync.
        EXPECT_EQ(ew.stats().fsync_count, interval_ms ? 1U : 0U);
        ASSERT_TRUE(ew.finalize());
    }
}

// A split logical block whose middle fragment is corrupted must never come back
// as a complete, valid block: reconstruction drops it and says so, and a sample
// window across it must not silently return the block with a hole closed up.
TEST(LsrecCompressionTest, CorruptedSplitFragmentIsNeverReassembledAsValid) {
    const auto dir = make_temp_subdir("split_corrupt_mid");
    const auto src = dir / "two_big.lsrec";
    constexpr size_t pts = 16384;
    {
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(src, 800'000.0, 0x0F, recording::SampleStorageFormat::RawAdc12_Int16, 200'000.0));
        w.enable_completion_trailer(true);
        std::vector<uint16_t> tmp;
        for (size_t b = 0; b < 2; ++b) {
            ASSERT_TRUE(w.write_batch(make_split_fixture_batch(b, tmp)));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }
    ArchEV2Options o;
    o.codec = CodecId::Zstd;
    o.level = 1;
    o.raw_filter = RawFilter::Delta1ByteShuffle;
    o.dir_layout = DirLayout::SoAConstHoisted;
    o.target_chunk_bytes = SPLIT_FIXTURE_TARGET_CHUNK_BYTES;
    o.oversized_policy = OversizedPolicy::SplitLogicalBlock;
    o.sync_on_close = false;
    const auto packed = dir / "split.lsrecx";
    WriterTimingBreakdown st{};
    ASSERT_TRUE(compress_file_arch_e_v2(src, packed, o, st));
    ASSERT_GT(st.split_slices_written, 2U);

    std::vector<ArchEV2IndexEntry> idx;
    {
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(packed));
        idx = rd.index_entries();
    }
    // A middle fragment of block 0: its chunk starts after sample 0 and ends before the block end.
    size_t victim = idx.size();
    for (size_t i = 0; i < idx.size(); ++i) {
        if (idx[i].first_sample_offset > 0 && idx[i].first_sample_offset + idx[i].total_samples_per_ch < pts) { victim = i; break;
        }
    }
    ASSERT_LT(victim, idx.size());
    auto bytes = read_bytes(packed);
    const auto off = idx[victim].file_offset + idx[victim].chunk_total_bytes - 16; // inside the payload
    bytes[off] ^= 0x5AU;
    const auto damaged = dir / "split_damaged.lsrecx";
    write_bytes(damaged, bytes);

    ArchEV2Reader rd;
    ASSERT_TRUE(rd.open(damaged));
    RecoveryReport rep{};
    const auto rebuilt = dir / "rebuilt.lsrec";
    (void)rd.reconstruct_lsrec(rebuilt, rep);
    EXPECT_GE(rep.chunks_lost, 1U);
    EXPECT_TRUE(rep.truncated_incomplete_blocks_dropped);
    {
        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(rebuilt).has_value());
        std::vector<uint64_t> seqs;
        auto all = cr.read_all_batches();
        ASSERT_TRUE(all.has_value());
        for (const auto& b : *all) {
            seqs.push_back(b.sequence_id);
            EXPECT_EQ(b.raw_channels[0].size(), pts) << "seq " << b.sequence_id;
        }
        EXPECT_EQ(seqs, std::vector<uint64_t>{1}); // block 0 dropped, block 1 intact
    }

    std::vector<core::SampleBatch> win;
    const bool ok = rd.read_sample_window(0, pts, win);
    size_t returned = 0;
    for (const auto &b : win) {
        returned += b.raw_channels[0].size();
    }
    EXPECT_FALSE(ok && returned == pts) << "a damaged block came back as " << returned << " contiguous samples";
}

// Roll chunks hold thousands of tiny blocks: the cache budget must count each
// cached batch's struct and allocations, not only its sample bytes, or a
// "32 MiB" cache can hold several times that in heap.
TEST(LsrecCompressionTest, CacheBudgetCountsPerBatchOverheadOfSmallBlocks) {
    const auto dir = make_temp_subdir("cache_small_blocks");
    const auto src = dir / "roll_like.lsrec";
    constexpr size_t blocks = 3000;
    {
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(src, 800.0, 0xFF, recording::SampleStorageFormat::RawAdc12_Int16, 100.0));
        for (size_t b = 0; b < blocks; ++b) {
            core::SampleBatch batch{};
            batch.sequence_id = b;
            batch.sample_rate_hz = 100.0;
            for (size_t c = 0; c < batch.raw_channels.size(); ++c) {
                batch.raw_channels[c].assign(
                    2, static_cast<uint16_t>(2048 + b % 7 + c));
            }
            ASSERT_TRUE(w.write_batch(batch));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }
    ArchEV2Options o;
    o.codec = CodecId::Zstd;
    o.level = 1;
    o.raw_filter = RawFilter::Delta1ByteShuffle;
    o.dir_layout = DirLayout::SoAConstHoisted;
    o.sync_on_close = false;
    const auto packed = dir / "roll_like.lsrecx";
    WriterTimingBreakdown st{};
    ASSERT_TRUE(compress_file_arch_e_v2(src, packed, o, st));

    constexpr unsigned CACHE_BUDGET_BYTES = 256U << 20;
    for (const auto unit : {CacheUnit::DecompressedChunk, CacheUnit::SampleWindow}) {
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(packed));
        rd.set_cache_policy(unit, CACHE_BUDGET_BYTES);
        size_t batches = 0;
        if (unit == CacheUnit::DecompressedChunk) {
            for (size_t i = 0; i < rd.index_entries().size(); ++i) {
                std::vector<core::SampleBatch> b;
                ASSERT_TRUE(rd.read_chunk_batches(i, b));
                batches += b.size();
            }
        } else {
            std::vector<core::SampleBatch> b;
            ASSERT_TRUE(rd.read_sample_window(0, rd.total_samples_per_channel(), b));
            batches = b.size();
        }
        ASSERT_EQ(batches, blocks);
        EXPECT_GE(rd.cache_bytes_used(), batches * sizeof(core::SampleBatch))
            << "cache unit " << static_cast<int>(unit) << " undercounts retained batches";
    }
}

namespace {
ArchEV2BlockMeta slice(uint64_t seq, BlockSplitState state, uint32_t pts = 4, uint8_t tw = 0) {
    ArchEV2BlockMeta m{};
    m.seq_id = seq;
    m.timestamp_ns = 1000 + seq;
    m.points_per_channel = pts;
    m.channel_mask = 0x03;
    m.trailing_adc_words = tw;
    m.block_crc32 = 0xC0FFEE00U + static_cast<uint32_t>(seq);
    m.split_state = state;
    return m;
}

core::SampleBatch slice_batch(const ArchEV2BlockMeta& m) {
    core::SampleBatch b{};
    b.sequence_id = m.seq_id;
    for (size_t c = 0; c < 2; ++c) {
        b.raw_channels[c].assign(m.points_per_channel,
                                 static_cast<uint16_t>(c + 1));
    }
    b.trailing_adc_words.assign(m.trailing_adc_words, 7);
    return b;
}

// Feeds slices; returns the sequences of the blocks delivered.
std::vector<uint64_t> feed(SplitReassembler& r, const std::vector<ArchEV2BlockMeta>& slices) {
    std::vector<uint64_t> out;
    for (const auto &m : slices) {
        if (r.push(m, slice_batch(m))) {
            out.push_back(r.meta().seq_id);
        }
    }
    return out;
}
} // namespace

// Audit and reconstruction share one state machine for split blocks: any
// invalid transition drops the block, counts it once, and keeps the container
// from being called complete.
TEST(LsrecCompressionTest, SplitReassemblerStateMachine) {
    using S = BlockSplitState;
    {
        SplitReassembler r(true);
        EXPECT_EQ(feed(r, {slice(1, S::Whole), slice(2, S::SplitStart), slice(2, S::SplitMid),
                           slice(2, S::SplitEnd, 4, 2), slice(3, S::Whole)}),
                  (std::vector<uint64_t>{1, 2, 3}));
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 0U);
        EXPECT_EQ(r.fragments(), 5U);
    }
    {
        // The joined block: points of all slices, trailing words of the last.
        SplitReassembler r(true);
        ASSERT_FALSE(r.push(slice(5, S::SplitStart, 3), slice_batch(slice(5, S::SplitStart, 3))));
        ASSERT_TRUE(r.push(slice(5, S::SplitEnd, 2, 1), slice_batch(slice(5, S::SplitEnd, 2, 1))));
        EXPECT_EQ(r.meta().points_per_channel, 5U);
        EXPECT_EQ(r.meta().split_state, S::Whole);
        EXPECT_EQ(r.channel_bytes()[0].size(), 5U * sizeof(uint16_t));
        EXPECT_EQ(r.trailing_words().size(), 1U);
    }
    {
        // Orphan continuation: its start is missing. One loss, however many slices.
        SplitReassembler r(true);
        EXPECT_EQ(feed(r, {slice(1, S::SplitMid), slice(1, S::SplitMid), slice(1, S::SplitEnd), slice(2, S::Whole)}),
                  (std::vector<uint64_t>{2}));
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 1U);
    }
    {
        // A new start, or a whole block, while one is open abandons it.
        SplitReassembler r(true);
        EXPECT_EQ(feed(r, {slice(1, S::SplitStart), slice(2, S::SplitStart), slice(2, S::SplitEnd),
                           slice(3, S::SplitStart), slice(4, S::Whole)}),
                  (std::vector<uint64_t>{2, 4}));
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 2U);
    }
    {
        // Same sequence, other identity: the same logical block, counted once.
        SplitReassembler r(true);
        auto end = slice(1, S::SplitEnd);
        end.channel_mask = 0x01;
        EXPECT_TRUE(feed(r, {slice(1, S::SplitStart), end}).empty());
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 1U);
    }
    {
        // Trailing words belong to the last slice only.
        SplitReassembler r(true);
        EXPECT_TRUE(feed(r, {slice(1, S::SplitStart, 4, 1), slice(1, S::SplitEnd)}).empty());
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 1U);
    }
    {
        // A lost chunk drops the open block; its later slices are not a new loss.
        SplitReassembler r(true);
        EXPECT_TRUE(feed(r, {slice(1, S::SplitStart)}).empty());
        r.interrupt();
        EXPECT_EQ(feed(r, {slice(1, S::SplitMid), slice(1, S::SplitEnd), slice(2, S::Whole)}),
                  (std::vector<uint64_t>{2}));
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 1U);
    }
    {
        // An endless run of SplitMid cannot grow past the payload limit.
        SplitReassembler r(true, 64);  // 2 channels * 4 points * 2 bytes = 16 bytes per slice
        std::vector<ArchEV2BlockMeta> run{slice(1, S::SplitStart)};
        for (int i = 0; i < 100; ++i) {
            run.push_back(slice(1, S::SplitMid));
        }
        run.push_back(slice(1, S::SplitEnd));
        EXPECT_TRUE(feed(r, run).empty());
        EXPECT_LE(r.channel_bytes()[0].size(), 64U);
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 1U);
    }
    {
        // Unfinished at the end of the container.
        SplitReassembler r(true);
        EXPECT_TRUE(feed(r, {slice(1, S::SplitStart), slice(1, S::SplitMid)}).empty());
        r.finish();
        EXPECT_EQ(r.blocks_dropped(), 1U);
    }
}

// Chunks that are each valid but carry a block without its SplitStart: the
// audit and the reconstruction both drop it, neither restores the source's
// LSEND01 trailer, and nothing is classified as complete.
TEST(LsrecCompressionTest, MissingSplitStartKeepsTrailerOutAndClassification) {
    const auto dir = make_temp_subdir("split_missing_start");
    const auto src = dir / "big.lsrec";
    {
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(src, 800'000.0, 0x0F, recording::SampleStorageFormat::RawAdc12_Int16, 200'000.0));
        w.enable_completion_trailer(true);
        std::vector<uint16_t> tmp;
        for (size_t b = 0; b < 3; ++b) {
            ASSERT_TRUE(w.write_batch(make_split_fixture_batch(b, tmp)));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }
    for (const auto crc : {CrcStrategy::KeepInline, CrcStrategy::OmitVerifiedReconstruct}) {
        ArchEV2Options o;
        o.codec = CodecId::Zstd;
        o.level = 1;
        o.raw_filter = RawFilter::Delta1ByteShuffle;
        o.dir_layout = DirLayout::SoAConstHoisted;
        o.target_chunk_bytes = SPLIT_FIXTURE_TARGET_CHUNK_BYTES;
        o.oversized_policy = OversizedPolicy::SplitLogicalBlock;
        o.crc_strategy = crc;
        o.sync_on_close = false;
        const auto packed = dir / ("malformed_" + std::to_string(static_cast<int>(crc)) + ".lsrecx");
        {
            RawLsrecHeaderInfo hdr;
            std::vector<uint8_t> trailer;
            ExperimentalChunkWriter w;
            bool opened = false;
            ASSERT_TRUE(stream_lsrec_raw_blocks(src, hdr, [&](const recording::BlockHeader& bh, std::span<const uint8_t> p) {
                if (!opened) {
                    if (!w.open_from_lsrec_header(packed, hdr, o, true)) return false;
                    w.set_fault_injection({WriterFaultPoint::SkipSplitStartSlice, 0});
                    opened = true;
                }
                return w.append_raw_block(bh, p, crc != CrcStrategy::OmitVerifiedReconstruct).has_value();
            }, &trailer));
            ASSERT_FALSE(trailer.empty());
            ASSERT_TRUE(w.finalize(recording::ClosureReason::Normal, true, false, trailer));
        }
        SCOPED_TRACE(static_cast<int>(crc));
        ArchEV2Reader rd;
        ASSERT_TRUE(rd.open(packed, true));

        RecoveryReport audit{};
        ASSERT_TRUE(rd.audit_integrity(audit));
        EXPECT_EQ(audit.chunks_lost, 0U) << "every chunk is valid on its own";
        EXPECT_EQ(audit.blocks_dropped, 1U);
        EXPECT_EQ(audit.blocks_recovered, 2U);
        EXPECT_GT(audit.fragments_read, audit.blocks_recovered);
        EXPECT_EQ(audit.source_crc_mismatches, 0U)
            << "an orphan must not be checked as a block";
        EXPECT_FALSE(audit.original_crcs_verified);
        EXPECT_EQ(audit.classification, RecoveryClassification::ContainerCorruptedRecovered);

        RecoveryReport rep{};
        const auto rebuilt = dir / "rebuilt.lsrec";
        ASSERT_TRUE(rd.reconstruct_lsrec(rebuilt, rep));
        EXPECT_EQ(rep.blocks_dropped, 1U);
        EXPECT_TRUE(rep.truncated_incomplete_blocks_dropped);
        EXPECT_FALSE(rep.lsrec_trailer_restored);
        EXPECT_EQ(rep.classification, RecoveryClassification::ContainerCorruptedRecovered);
        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(rebuilt).has_value());
        EXPECT_EQ(cr.audit_integrity().status, recording::CaptureIntegrityStatus::InterruptedRecoverable);

        ComparingByteSink compare(src);
        RecoveryReport cmp_rep{};
        EXPECT_FALSE(rd.reconstruct_lsrec(compare, cmp_rep));
        EXPECT_TRUE(compare.mismatch());
    }
}

TEST(LsrecCompressionTest, ComparingByteSinkChecksBytesAndLength) {
    const auto dir = make_temp_subdir("comparing_sink");
    const auto file = dir / "expected.bin";
    constexpr int REFERENCE_BYTES = 200'000;
    constexpr int FIRST_WRITE_BYTES = 100'000;
    constexpr int MISMATCH_BYTE_INDEX = 123'456;
    std::vector<uint8_t> data(REFERENCE_BYTES);
    for (size_t i = 0; i < data.size(); ++i) {
        data[i] = static_cast<uint8_t>(i * 31U);
    }
    write_bytes(file, data);
    const std::span<const uint8_t> all(data);
    {
        ComparingByteSink s(file);
        EXPECT_TRUE(s.write(all.first(FIRST_WRITE_BYTES)));
        EXPECT_TRUE(s.write(all.subspan(FIRST_WRITE_BYTES)));
        EXPECT_TRUE(s.finish());
        EXPECT_EQ(s.bytes_compared(), data.size());
    }
    {
        ComparingByteSink s(file);  // The reconstruction is shorter.
        EXPECT_TRUE(s.write(all.first(150'000)));
        EXPECT_FALSE(s.finish());
        EXPECT_TRUE(s.mismatch());
    }
    {
        ComparingByteSink s(file);  // The reconstruction is longer.
        EXPECT_TRUE(s.write(all));
        const uint8_t extra = 0;
        EXPECT_FALSE(s.write({&extra, 1}));
        EXPECT_TRUE(s.mismatch());
    }
    {
        auto changed = data;
        changed[MISMATCH_BYTE_INDEX] ^= 1U;
        ComparingByteSink s(file);
        EXPECT_FALSE(s.write(changed));
        EXPECT_TRUE(s.mismatch());
    }
    {
        ComparingByteSink s(dir / "missing.bin");
        EXPECT_FALSE(s.write(all.first(1)));
        EXPECT_TRUE(s.read_error());
        EXPECT_FALSE(s.mismatch());
    }
}

TEST(LsrecCompressionTest, TerminalUsbGapRoundTripsByteForByte) {
    const auto dir = make_temp_subdir("terminal_usb_gap");
    const auto source = dir / "gap.lsrec";
    const auto compressed = dir / "gap.lsrecx";
    recording::CaptureWriter writer;
    ASSERT_TRUE(writer.open(source, 1'000.0, 0x01, recording::SampleStorageFormat::RawAdc12_Int16, 1'000.0));
    core::SampleBatch batch{};
    batch.sample_rate_hz = 1'000.0;
    batch.raw_channels[0] = {1000, 1001, 1002};
    ASSERT_TRUE(writer.write_batch(batch));
    ASSERT_TRUE(writer.close(true, recording::ClosureReason::DeviceDisconnected, false));
    recording::CaptureReader original;
    ASSERT_TRUE(original.open(source));
    ASSERT_TRUE(original.audit_integrity().has_terminal_gap);

    ArchEV2Options options;
    options.sync_on_close = false;
    WriterTimingBreakdown stats;
    ASSERT_TRUE(compress_file_arch_e_v2(source, compressed, options, stats));
    ArchEV2Reader reader;
    ASSERT_TRUE(reader.open(compressed));
    RecoveryReport audit;
    ASSERT_TRUE(reader.audit_integrity(audit));
    EXPECT_EQ(audit.classification, RecoveryClassification::ValidIncompleteOrGaps);
    EXPECT_TRUE(audit.gaps_preserved);
    EXPECT_FALSE(audit.trailer_totals_mismatch);
    EXPECT_FALSE(audit.source_trailer_invalid);

    RecoveryReport reconstruction;
    ComparingByteSink comparison(source);
    ASSERT_TRUE(reader.reconstruct_lsrec(comparison, reconstruction));
    EXPECT_EQ(reconstruction.classification, audit.classification);
    EXPECT_TRUE(reconstruction.gaps_preserved);
    EXPECT_TRUE(reconstruction.lsrec_trailer_restored);

    AsyncPostRotationCompressor compressor(options);
    compressor.submit_closed_segment(source, dir / "published.lsrecx");
    const auto conversion = compressor.wait_finish();
    ASSERT_EQ(conversion.results.size(), 1U);
    EXPECT_TRUE(conversion.results.front().lossless);
    EXPECT_TRUE(conversion.results.front().published);
    EXPECT_EQ(conversion.sources_incomplete, 1U);
}

TEST(LsrecCompressionTest, CompletionTrailerWithWrongTotalsIsPreserved) {
    const auto dir = make_temp_subdir("wrong_trailer_totals");
    const auto source = dir / "source.lsrec";
    const auto compressed = dir / "source.lsrecx";
    recording::CaptureWriter writer;
    ASSERT_TRUE(writer.open(source, 1'000.0, 0x01, recording::SampleStorageFormat::RawAdc12_Int16, 1'000.0));
    core::SampleBatch batch{};
    batch.sample_rate_hz = 1'000.0;
    batch.raw_channels[0] = {1000, 1001, 1002};
    ASSERT_TRUE(writer.write_batch(batch));
    ASSERT_TRUE(writer.close(false, recording::ClosureReason::Normal, true));
    auto bytes = read_bytes(source);
    recording::CaptureCompletionTrailer trailer{};
    ASSERT_GE(bytes.size(), sizeof(trailer));
    auto* trailer_bytes = bytes.data() + bytes.size() - sizeof(trailer);
    std::memcpy(&trailer, trailer_bytes, sizeof(trailer));
    ASSERT_TRUE(recording::is_valid_trailer(trailer));
    ++trailer.total_blocks;
    trailer.trailer_crc32 = recording::calculate_trailer_crc32(trailer);
    std::memcpy(trailer_bytes, &trailer, sizeof(trailer));
    write_bytes(source, bytes);

    ArchEV2Options options;
    options.sync_on_close = false;
    AsyncPostRotationCompressor compressor(options);
    compressor.submit_closed_segment(source, compressed);
    const auto conversion = compressor.wait_finish();
    ASSERT_EQ(conversion.results.size(), 1U);
    EXPECT_EQ(conversion.sources_damaged, 1U);
    EXPECT_TRUE(conversion.results.front().lossless);
    ASSERT_TRUE(conversion.results.front().published);

    ArchEV2Reader reader;
    ASSERT_TRUE(reader.open(compressed, true));
    RecoveryReport audit;
    ASSERT_TRUE(reader.audit_integrity(audit));
    EXPECT_EQ(audit.classification, RecoveryClassification::SourceTrailerTotalsMismatchPreserved);
    EXPECT_EQ(audit.blocks_recovered, 1U);
    EXPECT_TRUE(audit.trailer_totals_mismatch);
    EXPECT_FALSE(audit.source_trailer_invalid);

    ComparingByteSink comparison(source);
    RecoveryReport reconstruction;
    ASSERT_TRUE(reader.reconstruct_lsrec(comparison, reconstruction));
    EXPECT_EQ(reconstruction.classification, audit.classification);
    EXPECT_TRUE(reconstruction.trailer_totals_mismatch);
    EXPECT_TRUE(reconstruction.lsrec_trailer_restored);
}

TEST(LsrecCompressionTest, RecordedIntermediateGapIsPreservedWithCompletionTrailer) {
    const auto dir = make_temp_subdir("intermediate_gap");
    const auto source = dir / "source.lsrec";
    const auto compressed = dir / "source.lsrecx";
    recording::CaptureWriter writer;
    ASSERT_TRUE(writer.open(source, 1'000.0, 0x01, recording::SampleStorageFormat::RawAdc12_Int16, 1'000.0));
    core::SampleBatch batch{};
    batch.sample_rate_hz = 1'000.0;
    batch.raw_channels[0] = {1000, 1001, 1002};
    for (const uint64_t sequence : {0, 2, 3}) {
        batch.sequence_id = sequence;
        ASSERT_TRUE(writer.write_batch(batch, sequence == 2 ? recording::Flag_GapDetected : 0));
    }
    ASSERT_TRUE(writer.close(false, recording::ClosureReason::Normal, true));

    ArchEV2Options options;
    options.sync_on_close = false;
    WriterTimingBreakdown stats;
    ASSERT_TRUE(compress_file_arch_e_v2(source, compressed, options, stats));
    ArchEV2Reader reader;
    ASSERT_TRUE(reader.open(compressed, true));
    RecoveryReport audit;
    ASSERT_TRUE(reader.audit_integrity(audit));
    EXPECT_EQ(audit.classification, RecoveryClassification::ValidIncompleteOrGaps);
    EXPECT_TRUE(audit.gaps_preserved);
    EXPECT_FALSE(audit.sequences_continuous);

    ComparingByteSink comparison(source);
    RecoveryReport reconstruction;
    ASSERT_TRUE(reader.reconstruct_lsrec(comparison, reconstruction));
    EXPECT_EQ(reconstruction.classification, audit.classification);
    EXPECT_TRUE(reconstruction.gaps_preserved);
    EXPECT_FALSE(reconstruction.sequences_continuous);
    EXPECT_TRUE(reconstruction.lsrec_trailer_restored);
}

// Arch P keeps apart what the production audit says about the source and what
// the conversion proves: a damaged LSEND01 trailer survives a lossless
// conversion, and the result says the source is damaged.
TEST(LsrecCompressionTest, PostRotationClassifiesSourceWithProductionAudit) {
    const auto dir = make_temp_subdir("archp_source_audit");
    const auto good = dir / "good.lsrec";
    {
        constexpr double AUDIT_CHANNEL_RATE_HZ = 100'000.0;
        constexpr int AUDIT_BLOCKS = 20;
        constexpr int AUDIT_SAMPLES_PER_CHANNEL = 500;
        recording::CaptureWriter w;
        ASSERT_TRUE(w.open(good, 400'000.0, CONTIGUOUS_FOUR_CHANNEL_MASK,
                           recording::SampleStorageFormat::RawAdc12_Int16, AUDIT_CHANNEL_RATE_HZ));
        w.enable_completion_trailer(true);
        for (uint64_t seq = 0; seq < AUDIT_BLOCKS; ++seq) {
            core::SampleBatch b{};
            b.sequence_id = seq;
            b.sample_rate_hz = AUDIT_CHANNEL_RATE_HZ;
            for (size_t c = 0; c < 4; ++c) {
                b.raw_channels[c].assign(AUDIT_SAMPLES_PER_CHANNEL,
                                        static_cast<uint16_t>(1000 + seq + c));
            }
            ASSERT_TRUE(w.write_batch(b));
        }
        ASSERT_TRUE(w.close(false, recording::ClosureReason::Normal, true, false));
    }
    auto bytes = read_bytes(good);
    bytes.back() ^=
        0xFFU; // trailer_crc32: every block valid, the trailer is not
    const auto bad_trailer = dir / "bad_trailer.lsrec";
    write_bytes(bad_trailer, bytes);
    {
        recording::CaptureReader cr;
        ASSERT_TRUE(cr.open(bad_trailer).has_value());
        ASSERT_NE(cr.audit_integrity().status, recording::CaptureIntegrityStatus::Complete);
    }

    ArchEV2Options o;
    o.codec = CodecId::Zstd;
    o.level = 1;
    o.sync_on_close = false;
    AsyncPostRotationCompressor comp(o);
    comp.submit_closed_segment(good, dir / "good.lsrecx");
    comp.submit_closed_segment(bad_trailer, dir / "bad_trailer.lsrecx");
    const auto pst = comp.wait_finish();
    ASSERT_EQ(pst.results.size(), 2U);
    EXPECT_EQ(pst.sources_complete, 1U);
    EXPECT_EQ(pst.sources_damaged, 1U);
    for (const auto& r : pst.results) {
        SCOPED_TRACE(r.source.filename().string());
        EXPECT_TRUE(r.lossless);
        EXPECT_TRUE(r.published);
        EXPECT_FALSE(r.durable);  // sync_on_close is off
        ASSERT_TRUE(r.source_status.has_value());
    }
    EXPECT_EQ(pst.results[0].source_status, recording::CaptureIntegrityStatus::Complete);
    EXPECT_NE(pst.results[1].source_status, recording::CaptureIntegrityStatus::Complete);
    ArchEV2Reader reader;
    ASSERT_TRUE(reader.open(dir / "bad_trailer.lsrecx"));
    RecoveryReport audit;
    ASSERT_TRUE(reader.audit_integrity(audit));
    EXPECT_EQ(audit.classification, RecoveryClassification::SourceCrcMismatchPreserved);
    EXPECT_TRUE(audit.source_trailer_invalid);
    EXPECT_EQ(audit.source_crc_mismatches, 0U);
    EXPECT_FALSE(audit.trailer_totals_mismatch);

    RecoveryReport reconstruction;
    ComparingByteSink comparison(bad_trailer);
    ASSERT_TRUE(reader.reconstruct_lsrec(comparison, reconstruction));
    EXPECT_EQ(reconstruction.classification, audit.classification);
    EXPECT_TRUE(reconstruction.source_trailer_invalid);
    EXPECT_TRUE(reconstruction.lsrec_trailer_restored);
    // No uncompressed reconstruction is left, or was needed, next to the output.
    for (const auto &e : std::filesystem::directory_iterator(dir)) {
        EXPECT_EQ(e.path().extension() == ".lsrec" &&
                      e.path().stem() == "reconstructed",
                  false)
            << e.path();
    }
}
