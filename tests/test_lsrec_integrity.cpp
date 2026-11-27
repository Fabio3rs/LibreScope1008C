#include <future>
#include "temp_directory.hpp"
#include <iostream>
#include <vector>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <cassert>
#include <cmath>

#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"

using namespace hantek;
using namespace hantek::recording;

namespace {

int total_tests = 0;
int passed_tests = 0;

void run_test(const char* name, void (*test_func)()) {
    ++total_tests;
    std::cout << "[RUN ] " << name << " ... ";
    try {
        test_func();
        std::cout << "OK\n";
        ++passed_tests;
    } catch (const std::exception& e) {
        std::cout << "FAILED: " << e.what() << "\n";
    } catch (...) {
        std::cout << "FAILED: unknown exception\n";
    }
}

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

void safe_remove(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

std::vector<uint8_t> read_entire_file(const std::filesystem::path& path) {
    std::ifstream is(path, std::ios::binary | std::ios::ate);
    TEST_ASSERT(is.good());
    auto size = is.tellg();
    std::vector<uint8_t> buffer(size);
    is.seekg(0, std::ios::beg);
    is.read(reinterpret_cast<char*>(buffer.data()), size);
    return buffer;
}

void write_entire_file(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    TEST_ASSERT(os.good());
    os.write(reinterpret_cast<const char*>(data.data()), data.size());
}

core::SampleBatch make_test_batch(uint64_t seq, uint64_t timestamp_ns, size_t points = 100, double rate = 100'000.0) {
    core::SampleBatch batch{};
    batch.sequence_id = seq;
    batch.host_timestamp_ns = timestamp_ns;
    batch.sample_rate_hz = rate;
    for (size_t ch = 0; ch < 4; ++ch) {
        batch.channels[ch].resize(points);
        for (size_t i = 0; i < points; ++i) {
            batch.channels[ch][i] = static_cast<float>(seq * 1000 + ch * 100 + i) * 0.01f;
        }
    }
    return batch;
}

} // namespace

// 1. Validação estrutural do layout e CRC32 do trailer de 64 bytes
void test_trailer_structure_and_crc() {
    static_assert(sizeof(CaptureCompletionTrailer) == 64, "Trailer must be exactly 64 bytes");

    CaptureCompletionTrailer tr{};
    tr.magic = CAPTURE_TRAILER_MAGIC;
    tr.version = 1;
    tr.trailer_size = sizeof(CaptureCompletionTrailer);
    tr.closure_reason = static_cast<uint32_t>(ClosureReason::Normal);
    tr.gaps_count = 0;
    tr.total_blocks = 42;
    tr.total_samples_per_channel = 42000;
    tr.end_timestamp_ns = 1760000000000000000ULL;
    tr.first_sequence = 0;
    tr.overruns_count = 0;
    tr.trailer_crc32 = calculate_trailer_crc32(tr);

    TEST_ASSERT(is_valid_trailer(tr));

    // Corrompe 1 bit
    tr.closure_reason = 999;
    TEST_ASSERT(!is_valid_trailer(tr));
}

// 2. Gravação completa com trailer verificável
void test_complete_recording_with_trailer() {
    std::filesystem::path path = test::temp_directory() / "temp_test_complete.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    auto wr_res = writer.open(path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts, 25'000.0, 0);
    TEST_ASSERT(wr_res.has_value());
    writer.enable_completion_trailer(true);

    const size_t num_blocks = 5;
    for (size_t i = 0; i < num_blocks; ++i) {
        auto batch = make_test_batch(i, 1000000000ULL + i * 10000000ULL, 200, 25'000.0);
        auto w_res = writer.write_batch(batch);
        TEST_ASSERT(w_res.has_value());
    }

    auto cl_res = writer.close(false, ClosureReason::Normal, true);
    TEST_ASSERT(cl_res.has_value());

    CaptureReader reader;
    auto rd_res = reader.open(path);
    TEST_ASSERT(rd_res.has_value());

    auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::Complete);
    TEST_ASSERT(report.has_completion_trailer == true);
    TEST_ASSERT(report.closure_reason.has_value() && *report.closure_reason == ClosureReason::Normal);
    TEST_ASSERT(report.total_blocks_found == 5);
    TEST_ASSERT(report.total_samples_per_channel == 1000);
    TEST_ASSERT(report.first_verified_timestamp_ns == 1'000'000'000ULL);
    TEST_ASSERT(report.last_verified_timestamp_ns == 1'040'000'000ULL);
    TEST_ASSERT(report.max_verified_block_interval_ns == 10'000'000ULL);
    TEST_ASSERT(report.max_interval_end_sequence == 1);
    TEST_ASSERT(report.max_interval_end_timestamp_ns == 1'010'000'000ULL);
    TEST_ASSERT(report.gaps_detected == 0);
    TEST_ASSERT(report.corrupted_blocks_count == 0);
    TEST_ASSERT(!report.is_truncated);

    reader.close();
    safe_remove(path);
}

// 3. Gravação interrompida terminando exatamente na borda de um bloco (ausência de conclusão identificável)
void test_interrupted_recoverable_at_block_boundary() {
    std::filesystem::path path = test::temp_directory() / "temp_test_unclosed.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    auto wr_res = writer.open(path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts, 25'000.0, 0);
    TEST_ASSERT(wr_res.has_value());
    writer.enable_completion_trailer(false);

    for (size_t i = 0; i < 4; ++i) {
        auto batch = make_test_batch(i, 1000000000ULL + i * 10000000ULL, 150, 25'000.0);
        auto w_res = writer.write_batch(batch);
        TEST_ASSERT(w_res.has_value());
    }

    // Fecha sem trailer
    auto cl_res = writer.close(false, ClosureReason::Normal, false);
    TEST_ASSERT(cl_res.has_value());

    CaptureReader reader;
    auto rd_res = reader.open(path);
    TEST_ASSERT(rd_res.has_value());

    auto report = reader.audit_integrity();
    // Ausência de conclusão identificável mesmo quando termina na borda de bloco!
    TEST_ASSERT(report.status == CaptureIntegrityStatus::InterruptedRecoverable);
    TEST_ASSERT(report.has_completion_trailer == false);
    TEST_ASSERT(report.total_blocks_found == 4);
    TEST_ASSERT(report.total_samples_per_channel == 600);
    TEST_ASSERT(report.corrupted_blocks_count == 0);
    TEST_ASSERT(!report.is_truncated);

    reader.close();
    safe_remove(path);
}

// 4. Detecção de adulteração de payload (CRC Mismatch)
void test_corrupted_payload_detection() {
    std::filesystem::path path = test::temp_directory() / "temp_test_bad_payload.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts).has_value());
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 3; ++i) {
        TEST_ASSERT(writer.write_batch(make_test_batch(i, 1000000000ULL + i * 10000000ULL, 100)).has_value());
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Adultera 1 byte de amostra no meio do arquivo
    bytes[64 + 36 + 50] ^= 0x5A;
    write_entire_file(path, bytes);

    CaptureReader reader;
    TEST_ASSERT(reader.open(path).has_value());
    auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::Corrupted);
    TEST_ASSERT(report.corrupted_blocks_count > 0);

    reader.close();
    safe_remove(path);
}

// 5. Detecção de inversão / adulteração temporal (timestamp inconsistente)
void test_timestamp_inversion_detection() {
    std::filesystem::path path = test::temp_directory() / "temp_test_bad_timestamp.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts).has_value());
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 3; ++i) {
        TEST_ASSERT(writer.write_batch(make_test_batch(i, 2000000000ULL + i * 10000000ULL, 100)).has_value());
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Cada bloco tem 36B header + 4*100*4B = 1600B payload = 1636B
    // Bloco 1 começa no offset 64 + 1636 = 1700
    // Campo timestamp_ns fica no offset 12..19 do cabeçalho do bloco (offset 1700 + 12 = 1712)
    BlockHeader block{};
    constexpr size_t block_offset = 1700;
    std::memcpy(&block, bytes.data() + block_offset, sizeof(block));
    block.timestamp_ns = 1000000000ULL;
    // Exercise timestamp ordering independently of block checksum validation.
    const auto payload = std::span(bytes).subspan(block_offset + sizeof(block), block.payload_bytes);
    block.block_crc32 = Crc32::calculate(payload, block_crc_seed(CAPTURE_FORMAT_VERSION_3, block));
    std::memcpy(bytes.data() + block_offset, &block, sizeof(block));
    write_entire_file(path, bytes);

    CaptureReader reader;
    TEST_ASSERT(reader.open(path).has_value());
    auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::Corrupted);
    TEST_ASSERT(report.diagnostic_message.find("timestamp inconsistente") != std::string::npos);
    TEST_ASSERT(report.block_timestamp_regressions == 1);
    TEST_ASSERT(report.max_block_timestamp_regression_ns == 1'000'000'000);
    TEST_ASSERT(report.corrupted_blocks_count == 0 && report.gaps_detected == 0);

    reader.close();
    safe_remove(path);
}

// 6. Detecção de bloco truncado no meio
void test_truncated_block_detection() {
    std::filesystem::path path = test::temp_directory() / "temp_test_trunc.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts).has_value());
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 3; ++i) {
        TEST_ASSERT(writer.write_batch(make_test_batch(i, 1000000000ULL + i * 10000000ULL, 100)).has_value());
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    // Trunca 100 bytes do final
    bytes.resize(bytes.size() - 100);
    write_entire_file(path, bytes);

    CaptureReader reader;
    TEST_ASSERT(reader.open(path).has_value());
    auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::Corrupted);

    reader.close();
    safe_remove(path);
}

// 7. Remoção de blocos inteiros com trailer presente detecta divergência
void test_removed_blocks_detection() {
    std::filesystem::path path = test::temp_directory() / "temp_test_removed_block.lsrec";
    safe_remove(path);

    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts).has_value());
    writer.enable_completion_trailer(true);

    for (size_t i = 0; i < 4; ++i) {
        TEST_ASSERT(writer.write_batch(make_test_batch(i, 1000000000ULL + i * 10000000ULL, 100)).has_value());
    }
    writer.close(false, ClosureReason::Normal, true);

    auto bytes = read_entire_file(path);
    const size_t block_size = 36 + 4 * 100 * sizeof(float); // 1636
    // Remove o bloco 2 (offset 64 + 2 * 1636 = 3336) mantendo o trailer final
    bytes.erase(bytes.begin() + 64 + 2 * block_size, bytes.begin() + 64 + 3 * block_size);
    write_entire_file(path, bytes);

    CaptureReader reader;
    TEST_ASSERT(reader.open(path).has_value());
    auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::Corrupted);

    reader.close();
    safe_remove(path);
}

void test_v3_metadata_crc_and_v2_compatibility() {
    const auto path = test::temp_directory() / "metadata_versions.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000, 0x0F));
    for (uint64_t seq = 0; seq < 3; ++seq)
        TEST_ASSERT(writer.write_batch(make_test_batch(seq, 2'000'000'000ULL + seq * 10'000'000ULL)));
    TEST_ASSERT(writer.close());

    const auto original = read_entire_file(path);
    for (const size_t field : {offsetof(BlockHeader, timestamp_ns), offsetof(BlockHeader, seq_id),
                               offsetof(BlockHeader, flags)}) {
        auto changed = original;
        changed[sizeof(CaptureFileHeader) + field] ^= 1;
        write_entire_file(path, changed);
        CaptureReader reader;
        TEST_ASSERT(reader.open(path));
        const auto batch = reader.read_next_block();
        TEST_ASSERT(!batch && batch.error() == ReadError::ChecksumMismatch);
    }

    auto legacy = original;
    CaptureFileHeader header{};
    std::memcpy(&header, legacy.data(), sizeof(header));
    header.version = CAPTURE_FORMAT_VERSION_2;
    header.magic = CAPTURE_FILE_MAGIC_V2;
    header.header_crc32 = Crc32::calculate({reinterpret_cast<const uint8_t*>(&header),
                                           offsetof(CaptureFileHeader, header_crc32)});
    std::memcpy(legacy.data(), &header, sizeof(header));

    size_t offset = sizeof(header);
    size_t middle_payload = 0;
    for (uint64_t seq = 0; seq < 3; ++seq) {
        BlockHeader block{};
        std::memcpy(&block, legacy.data() + offset, sizeof(block));
        TEST_ASSERT(block.seq_id == seq);
        const auto payload_offset = offset + sizeof(block);
        const auto payload = std::span(legacy).subspan(payload_offset, block.payload_bytes);
        block.block_crc32 = Crc32::calculate(payload);
        std::memcpy(legacy.data() + offset, &block, sizeof(block));
        if (seq == 1) middle_payload = payload_offset;
        offset = payload_offset + block.payload_bytes;
    }
    write_entire_file(path, legacy);
    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    const auto batch = reader.read_next_block();
    TEST_ASSERT(batch && batch->sequence_id == 0 && batch->host_timestamp_ns == 2'000'000'000ULL);
    TEST_ASSERT(reader.verify_remaining());
    reader.close();
    IndexedCaptureReader index;
    TEST_ASSERT(index.open_file(path) && index.total_blocks() == 3);
    const auto last = index.read_block(2);
    TEST_ASSERT(last && last->sequence_id == 2);
    index.close();

    legacy[middle_payload] ^= 1;
    write_entire_file(path, legacy);
    const auto target = test::temp_directory() / "recovered_legacy_v2.lsrec";
    const auto recovered = recover_capture(path, target);
    TEST_ASSERT(recovered && recovered->success && recovered->valid_blocks_recovered == 2 &&
                recovered->corrupted_blocks_discarded == 1 && recovered->gaps_detected == 1);
    TEST_ASSERT(read_entire_file(path) == legacy);
    TEST_ASSERT(index.open_file(target) && index.total_blocks() == 2 && !index.has_terminal_gap_at_end());
    const auto resumed = index.read_block(1);
    TEST_ASSERT(resumed && resumed->has_gap_before() && resumed->sequence_id == last->sequence_id &&
                resumed->host_timestamp_ns == last->host_timestamp_ns && resumed->channels == last->channels);
}

// 8. Arquivo legado V1 (LSREC01) e preservação de garantias
void test_legacy_v1_file_guarantees() {
    std::filesystem::path path = test::temp_directory() / "temp_test_legacy_v1.lsrec";
    safe_remove(path);

    // Cria arquivo V1 manualmente
    CaptureFileHeader h{};
    h.magic = CAPTURE_FILE_MAGIC;
    h.version = 1;
    h.header_size = sizeof(CaptureFileHeader);
    h.start_timestamp_ns = 1700000000000000000ULL;
    h.sample_rate_hz = 100'000.0;
    h.active_channels_mask = 0x03;
    h.sample_format = static_cast<uint8_t>(SampleStorageFormat::Float32_Volts);
    h.channel_count = 2;
    h.header_crc32 = Crc32::calculate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&h), 60));

    std::vector<uint8_t> data(sizeof(CaptureFileHeader));
    std::memcpy(data.data(), &h, sizeof(h));

    // Bloco 0
    BlockHeader bh{};
    bh.sync_marker = BLOCK_SYNC_MARKER;
    bh.seq_id = 0;
    bh.timestamp_ns = 1700000000000000000ULL;
    bh.points_per_channel = 10;
    bh.payload_bytes = 10 * 2 * sizeof(float);
    bh.channel_mask = 0x03;
    bh.flags = 0;
    std::vector<float> samples(20, 1.23f);
    bh.block_crc32 = Crc32::calculate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(samples.data()), bh.payload_bytes));

    data.resize(sizeof(CaptureFileHeader) + sizeof(BlockHeader) + bh.payload_bytes);
    std::memcpy(data.data() + sizeof(CaptureFileHeader), &bh, sizeof(bh));
    std::memcpy(data.data() + sizeof(CaptureFileHeader) + sizeof(bh), samples.data(), bh.payload_bytes);

    write_entire_file(path, data);

    CaptureReader reader;
    TEST_ASSERT(reader.open(path).has_value());
    auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::InterruptedRecoverable);
    TEST_ASSERT(report.demonstrated_guarantees.find("Versao 1 (legada)") != std::string::npos);

    reader.close();
    IndexedCaptureReader index;
    TEST_ASSERT(index.open_file(path) && index.total_blocks() == 1);
    const auto indexed = index.read_block(0);
    const std::vector<float> expected(10, 1.23f);
    TEST_ASSERT(indexed && indexed->sequence_id == 0 && indexed->channels[0] == expected &&
                indexed->channels[1] == expected);
    index.close();

    // A second V1 block was interrupted midway through its payload.
    const auto second_offset = data.size();
    bh.seq_id = 1;
    bh.timestamp_ns += 100'000;
    data.resize(second_offset + sizeof(bh) + bh.payload_bytes / 2);
    std::memcpy(data.data() + second_offset, &bh, sizeof(bh));
    std::memcpy(data.data() + second_offset + sizeof(bh), samples.data(), bh.payload_bytes / 2);
    write_entire_file(path, data);

    TEST_ASSERT(reader.open(path));
    const auto sequential = reader.read_next_block();
    TEST_ASSERT(sequential && sequential->sequence_id == indexed->sequence_id &&
                sequential->host_timestamp_ns == indexed->host_timestamp_ns &&
                sequential->channels == indexed->channels);
    TEST_ASSERT(!reader.read_next_block());
    reader.close();
    const auto recovered = test::temp_directory() / "recovered_legacy_v1.lsrec";
    const auto recovery = recover_capture(path, recovered);
    TEST_ASSERT(recovery && recovery->success && recovery->valid_blocks_recovered == 1 &&
                recovery->gaps_detected == 1);
    TEST_ASSERT(read_entire_file(path) == data);
    TEST_ASSERT(index.open_file(recovered) && index.total_blocks() == 1 && index.has_terminal_gap_at_end());
    const auto recovered_block = index.read_block(0);
    TEST_ASSERT(recovered_block && recovered_block->sequence_id == indexed->sequence_id &&
                recovered_block->host_timestamp_ns == indexed->host_timestamp_ns &&
                recovered_block->channels == indexed->channels);
    index.close();
    safe_remove(recovered);

    // Put a plausible header with a bad CRC between the damaged block and the valid one.
    const auto decoy_offset = second_offset + sizeof(bh) + bh.payload_bytes;
    const auto third_offset = decoy_offset + sizeof(bh) + bh.payload_bytes;
    data.resize(third_offset + sizeof(bh) + bh.payload_bytes);
    std::memcpy(data.data() + second_offset + sizeof(bh), samples.data(), bh.payload_bytes);
    data[second_offset + sizeof(bh)] ^= 1;
    bh.seq_id = 2;
    bh.timestamp_ns += 100'000;
    std::fill(samples.begin(), samples.end(), 2.5f);
    bh.block_crc32 = Crc32::calculate(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(samples.data()), bh.payload_bytes));
    auto decoy = bh;
    decoy.block_crc32 ^= 1;
    std::memcpy(data.data() + decoy_offset, &decoy, sizeof(decoy));
    std::memcpy(data.data() + decoy_offset + sizeof(decoy), samples.data(), bh.payload_bytes);
    std::memcpy(data.data() + third_offset, &bh, sizeof(bh));
    std::memcpy(data.data() + third_offset + sizeof(bh), samples.data(), bh.payload_bytes);
    write_entire_file(path, data);

    const auto resumed = recover_capture(path, recovered);
    TEST_ASSERT(resumed && resumed->success && resumed->valid_blocks_recovered == 2 &&
                resumed->corrupted_blocks_discarded == 2 && resumed->gaps_detected == 1);
    TEST_ASSERT(read_entire_file(path) == data);
    TEST_ASSERT(index.open_file(recovered) && index.total_blocks() == 2 && !index.has_terminal_gap_at_end());
    const auto final = index.read_block(1);
    const std::vector<float> final_expected(10, 2.5f);
    TEST_ASSERT(final && final->sequence_id == 2 && final->has_gap_before() &&
                final->host_timestamp_ns == bh.timestamp_ns &&
                final->channels[0] == final_expected && final->channels[1] == final_expected);
    index.close();
    safe_remove(recovered);
    safe_remove(path);
}

// 9. Versão não suportada
void test_unsupported_version_detection() {
    std::filesystem::path path = test::temp_directory() / "temp_test_unsupported.lsrec";
    safe_remove(path);

    CaptureFileHeader h{};
    h.magic = {'L','S','R','E','C','9','9',0};
    h.version = 99;
    h.header_size = 64;
    h.sample_rate_hz = 100000.0;
    h.active_channels_mask = 1;
    h.channel_count = 1;
    h.header_crc32 = Crc32::calculate(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&h), 60));

    std::vector<uint8_t> data(64);
    std::memcpy(data.data(), &h, 64);
    write_entire_file(path, data);

    CaptureReader reader;
    auto res = reader.open(path);
    // Mágica desconhecida rejeitada logo no open()
    TEST_ASSERT(!res.has_value());
    TEST_ASSERT(res.error() == ReadError::InvalidMagic);

    reader.close();
    safe_remove(path);
}

// 10. Recuperação não destrutiva: gera saída separada e conserva arquivo original intacto
void test_recovery_conserves_origin_and_produces_complete_output() {
    std::filesystem::path input_path = test::temp_directory() / "temp_recover_input.lsrec";
    std::filesystem::path output_path = test::temp_directory() / "temp_recover_output.lsrec";
    safe_remove(input_path);
    safe_remove(output_path);

    // Cria arquivo com 4 blocos, sem trailer
    CaptureWriter writer;
    TEST_ASSERT(writer.open(input_path, 100'000.0, 0x0F, SampleStorageFormat::Float32_Volts).has_value());
    writer.enable_completion_trailer(false);
    constexpr auto last_stamp = std::numeric_limits<uint64_t>::max();
    constexpr std::array qualities{core::TimeQuality::HardwareClock, core::TimeQuality::HostMonotonic,
                                  core::TimeQuality::InterpolatedOrInferred, core::TimeQuality::Unknown};
    for (size_t i = 0; i < 4; ++i) {
        const auto stamp = i == 3 ? last_stamp : 1'000'000'000ULL + i * 10'000'000ULL;
        auto batch = make_test_batch(i, stamp, 100);
        batch.time_quality = qualities[i];
        TEST_ASSERT(writer.write_batch(batch).has_value());
    }
    writer.close(false, ClosureReason::Normal, false);

    // Salva cópia exata do conteúdo de entrada
    auto original_bytes = read_entire_file(input_path);

    // Executa recuperação
    auto rec_res = recover_capture(input_path, output_path);
    TEST_ASSERT(rec_res.has_value());
    const auto& report = *rec_res;
    TEST_ASSERT(report.success);
    TEST_ASSERT(report.valid_blocks_recovered == 4);
    TEST_ASSERT(report.total_samples_per_channel == 400);
    TEST_ASSERT(report.start_timestamp_ns == 1'000'000'000ULL);
    TEST_ASSERT(report.end_timestamp_ns == last_stamp);

    // 1. Conservação da origem: input_path não foi alterado em nenhum byte!
    auto current_input_bytes = read_entire_file(input_path);
    TEST_ASSERT(current_input_bytes == original_bytes);

    // 2. Arquivo recuperado possui status Complete e trailer com ClosureReason::Recovered
    CaptureReader rec_reader;
    TEST_ASSERT(rec_reader.open(output_path).has_value());
    for (const auto quality : qualities) {
        const auto recovered = rec_reader.read_next_block();
        TEST_ASSERT(recovered && recovered->time_quality == quality);
    }
    auto audit = rec_reader.audit_integrity();
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::Complete);
    TEST_ASSERT(audit.has_completion_trailer);
    TEST_ASSERT(audit.closure_reason.has_value() && *audit.closure_reason == ClosureReason::Recovered);
    TEST_ASSERT(audit.total_blocks_found == 4);
    TEST_ASSERT(audit.total_samples_per_channel == 400);

    rec_reader.close();
    safe_remove(input_path);
    safe_remove(output_path);
}

void test_recovery_refuses_aliases_and_existing_destinations() {
    const auto directory = test::temp_directory();
    const auto source = directory / "protected_source.lsrec";
    const auto destination = directory / "protected_destination.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 100'000, 0x04));
    auto batch = make_test_batch(0, 2'000'000'000ULL);
    for (const auto ch : {0, 1, 3}) batch.channels[ch].clear();
    TEST_ASSERT(writer.write_batch(batch));
    TEST_ASSERT(writer.close(true));
    const auto original = read_entire_file(source);
    TEST_ASSERT(!recover_capture(source, directory / "." / source.filename()));
    TEST_ASSERT(read_entire_file(source) == original);

    const auto hardlink = directory / "source_hardlink.lsrec";
    std::error_code link_error;
    std::filesystem::create_hard_link(source, hardlink, link_error);
    if (!link_error) {
        TEST_ASSERT(!recover_capture(source, hardlink));
        TEST_ASSERT(read_entire_file(hardlink) == original);
    }
    const auto symlink = directory / "source_symlink.lsrec";
    std::filesystem::create_symlink(source, symlink, link_error);
    if (!link_error) {
        TEST_ASSERT(!recover_capture(source, symlink));
        TEST_ASSERT(read_entire_file(symlink) == original);
    }

    auto recover = [&] { return recover_capture(source, destination); };
    auto competing = std::async(std::launch::async, recover);
    const auto first = recover();
    const auto second = competing.get();
    TEST_ASSERT(first.has_value() != second.has_value());
    const auto& successful = first ? *first : *second;
    TEST_ASSERT(successful.success && successful.total_samples_per_channel == batch.channels[2].size());
    TEST_ASSERT(successful.gaps_detected == 1);
    CaptureReader reader;
    TEST_ASSERT(reader.open(destination));
    const auto decoded = reader.read_next_block();
    TEST_ASSERT(decoded && decoded->channels[2] == batch.channels[2]);
    const auto final = reader.read_next_block();
    TEST_ASSERT(!final && final.error() == ReadError::SequenceGap);
    reader.close();
    const auto recovered = read_entire_file(destination);
    TEST_ASSERT(!recover_capture(source, destination));
    TEST_ASSERT(read_entire_file(destination) == recovered);
    TEST_ASSERT(read_entire_file(source) == original);
}

void test_recovery_does_not_publish_empty_output() {
    const auto directory = test::temp_directory();
    const auto source = directory / "empty_recovery_source.lsrec";
    const auto destination = directory / "empty_recovery_output.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 100'000, 1));
    TEST_ASSERT(writer.close());
    const auto report = recover_capture(source, destination);
    TEST_ASSERT(report && !report->success && report->valid_blocks_recovered == 0);
    TEST_ASSERT(!std::filesystem::exists(destination));
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        TEST_ASSERT(!entry.path().filename().string().starts_with(".librescope-output-"));
}

void test_crc32_unaligned_and_incremental() {
    std::array<uint8_t, 128> bytes{};
    uint32_t random = 1;
    for (auto& byte : bytes) {
        random = random * 1664525u + 1013904223u;
        byte = static_cast<uint8_t>(random >> 24);
    }
    const auto reference = [](std::span<const uint8_t> data, uint32_t crc) {
        for (uint8_t byte : data) {
            crc ^= byte;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0u);
        }
        return ~crc;
    };
    for (size_t offset = 0; offset < 8; ++offset) {
        for (size_t size = 0; size <= 64; ++size) {
            const auto data = std::span(bytes).subspan(offset, size);
            constexpr uint32_t seed = 0x12345678u;
            const auto expected = reference(data, seed);
            TEST_ASSERT(Crc32::calculate(data, seed) == expected);
            const auto split = size / 2;
            const auto prefix = Crc32::calculate(data.first(split), seed);
            TEST_ASSERT(Crc32::calculate(data.subspan(split), ~prefix) == expected);
        }
    }
}

void test_audit_counts_each_gap_once_on_repeat() {
    const auto path = test::temp_directory() / "audit_gap.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000, 0x0F, SampleStorageFormat::Float32_Volts, 0, 0));
    TEST_ASSERT(writer.write_batch(make_test_batch(0, 1'000'000'000ULL)));
    TEST_ASSERT(writer.write_batch(make_test_batch(2, 1'020'000'000ULL), Flag_BufferOverrun));
    TEST_ASSERT(writer.close(true));
    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto report = reader.audit_integrity();
        TEST_ASSERT(report.gaps_detected == 2 && report.total_blocks_found == 2);
        TEST_ASSERT(report.status == CaptureIntegrityStatus::RecordedGaps);
        TEST_ASSERT(reader.acquisition_errors().overruns == 1);
    }
    reader.close();
    TEST_ASSERT(writer.open(path, 100'000, 0x0F));
    TEST_ASSERT(writer.write_batch(make_test_batch(0, 1'000'000'000ULL)));
    TEST_ASSERT(writer.write_batch(make_test_batch(2, 1'020'000'000ULL)));
    TEST_ASSERT(writer.close(false, ClosureReason::DiskSpaceLow, true));
    TEST_ASSERT(reader.open(path));
    const auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::RecordedGaps && report.gaps_detected == 1);
    TEST_ASSERT(report.has_completion_trailer && report.closure_reason == ClosureReason::DiskSpaceLow);
    TEST_ASSERT(report.trailer_total_blocks == 2);
    reader.close();
    TEST_ASSERT(writer.open(path, 100'000, 0x0F));
    TEST_ASSERT(writer.write_batch(make_test_batch(0, 1'000'000'000ULL), Flag_HardwareError));
    TEST_ASSERT(writer.close(false, ClosureReason::Normal, true));
    TEST_ASSERT(reader.open(path));
    const auto failed_acquisition = reader.audit_integrity();
    TEST_ASSERT(failed_acquisition.status == CaptureIntegrityStatus::RecordedGaps);
    TEST_ASSERT(failed_acquisition.gaps_detected == 1 && failed_acquisition.has_completion_trailer);
}

void test_audit_detects_evicted_first_block() {
    const auto path = test::temp_directory() / "missing_initial_block.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000, 0x0F, SampleStorageFormat::Float32_Volts, 0, 10));
    constexpr size_t points = 100;
    TEST_ASSERT(writer.write_batch(make_test_batch(10, 1'000'000'000ULL, points)));
    TEST_ASSERT(writer.write_batch(make_test_batch(11, 1'010'000'000ULL, points)));
    TEST_ASSERT(writer.close(false, ClosureReason::Normal, false));

    auto bytes = read_entire_file(path);
    const auto first = bytes.begin() + sizeof(CaptureFileHeader);
    bytes.erase(first, first + sizeof(BlockHeader) + 4 * points * sizeof(float));
    write_entire_file(path, bytes);

    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    const auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == CaptureIntegrityStatus::Corrupted);
    TEST_ASSERT(report.gaps_detected == 1 && report.total_blocks_found == 1);
    TEST_ASSERT(report.first_verified_sequence == 11 && report.last_verified_sequence == 11);
}

void check_integrity_across_byte_boundaries(bool raw,
        std::optional<CaptureSegmentIdentity> identity = std::nullopt) {
    const auto original = test::temp_directory() / "byte_boundary_original.lsrec";
    const auto candidate = test::temp_directory() / "byte_boundary_candidate.lsrec";
    const auto recovered = test::temp_directory() / "byte_boundary_recovered.lsrec";
    constexpr size_t points = 4;
    constexpr size_t block_count = 2;
    const size_t header_bytes = sizeof(CaptureFileHeader) + (raw ? sizeof(CaptureTransformExtension) : 0) +
                                (identity ? sizeof(CaptureSegmentExtension) : 0);
    const size_t block_bytes = sizeof(BlockHeader) + points * 4 * (raw ? sizeof(core::RawSample) : sizeof(float));
    const bool check_index = raw || identity.has_value();
    auto check_candidate = [&](const std::vector<uint8_t>& bytes, size_t complete_blocks,
                               bool header_valid, bool indexable, const std::string& context) {
        write_entire_file(candidate, bytes);
        CaptureReader reader;
        if (reader.open(candidate).has_value() != header_valid)
            throw std::runtime_error(context + ": unexpected file header verdict");
        if (!header_valid) {
            if (check_index) {
                IndexedCaptureReader index;
                TEST_ASSERT(!index.open_file(candidate));
                const auto result = recover_capture(candidate, recovered);
                TEST_ASSERT(result && !result->success && !std::filesystem::exists(recovered));
            }
            return;
        }
        const auto report = reader.audit_integrity();
        if (report.status == CaptureIntegrityStatus::Complete || report.total_blocks_found > complete_blocks)
            throw std::runtime_error(context + ": audit accepted more data than the file can verify");
        if (check_index) {
            IndexedCaptureReader index;
            if (index.open_file(candidate).has_value() != indexable ||
                (indexable && index.total_blocks() != complete_blocks))
                throw std::runtime_error(context + ": index disagrees with the verified block boundary");
        }
    };

    safe_remove(original);
    CaptureWriter writer;
    const auto format = raw ? SampleStorageFormat::RawAdc12_Int16 : SampleStorageFormat::Float32_Volts;
    std::optional<CaptureTransformExtension> extension;
    if (raw) extension.emplace();
    TEST_ASSERT(writer.open(original, 100'000.0, 0x0F, format, 0, {}, CaptureCreation::Exclusive,
                            {}, false, extension, identity));
    writer.enable_completion_trailer(true);
    for (size_t i = 0; i < block_count; ++i) {
        auto batch = make_test_batch(i, 1'000'000'000ULL + i * 10'000'000ULL, points);
        if (raw) {
            for (size_t ch = 0; ch < 4; ++ch)
                batch.raw_channels[ch].assign(points, static_cast<core::RawSample>(2048 + ch + i));
        }
        TEST_ASSERT(writer.write_batch(batch));
    }
    TEST_ASSERT(writer.close(false, ClosureReason::Normal, true));
    const auto valid = read_entire_file(original);
    TEST_ASSERT(valid.size() == header_bytes + block_count * block_bytes + sizeof(CaptureCompletionTrailer));
    {
        CaptureReader reader;
        TEST_ASSERT(reader.open(original));
        const auto report = reader.audit_integrity();
        TEST_ASSERT(report.status == CaptureIntegrityStatus::Complete && report.total_blocks_found == block_count);
    }

    for (size_t cut = 0; cut < valid.size(); ++cut) {
        const bool header_valid = cut >= header_bytes;
        const size_t complete = header_valid ? std::min(block_count, (cut - header_bytes) / block_bytes) : 0;
        const bool indexable = header_valid && cut == header_bytes + complete * block_bytes;
        check_candidate({valid.begin(), valid.begin() + cut}, complete, header_valid, indexable,
                        "truncation at byte " + std::to_string(cut));
    }

    auto changed = valid;
    for (size_t offset = check_index ? 0 : header_bytes; offset < changed.size(); ++offset) {
        changed[offset] ^= 1;
        check_candidate(changed, block_count, offset >= header_bytes, false,
                        "single-bit change at byte " + std::to_string(offset));
        changed[offset] ^= 1;
    }
    if (identity) {
        CaptureReader baseline;
        TEST_ASSERT(baseline.open(original));
        const auto expected = baseline.read_next_block();
        TEST_ASSERT(expected);
        auto damaged_payload = valid;
        damaged_payload[header_bytes + block_bytes + sizeof(BlockHeader)] ^= 1;
        const auto recover_prefix = [&](const std::vector<uint8_t>& damaged) {
            write_entire_file(candidate, damaged);
            const auto result = recover_capture(candidate, recovered);
            TEST_ASSERT(result && result->success && result->valid_blocks_recovered == 1);
            TEST_ASSERT(read_entire_file(candidate) == damaged);
            CaptureReader sequential;
            TEST_ASSERT(sequential.open(recovered));
            TEST_ASSERT(sequential.header().version == CAPTURE_FORMAT_VERSION_5 &&
                        sequential.segment_identity() == identity);
            const auto audit = sequential.audit_integrity();
            TEST_ASSERT(audit.status == CaptureIntegrityStatus::RecordedGaps &&
                        audit.total_blocks_found == 1 && audit.has_terminal_gap &&
                        !audit.has_completion_trailer);
            TEST_ASSERT(sequential.open(recovered));
            const auto actual = sequential.read_next_block();
            TEST_ASSERT(actual && actual->sequence_id == expected->sequence_id &&
                        actual->host_timestamp_ns == expected->host_timestamp_ns &&
                        actual->time_quality == expected->time_quality &&
                        actual->session_id == expected->session_id);
            TEST_ASSERT(actual->channels == expected->channels && actual->raw_channels == expected->raw_channels);
            IndexedCaptureReader index;
            TEST_ASSERT(index.open_file(recovered) && index.total_blocks() == 1);
            TEST_ASSERT(index.terminal_gap_offsets().size() == 1);
            const auto indexed = index.read_block(0);
            TEST_ASSERT(indexed && indexed->sequence_id == actual->sequence_id &&
                        indexed->session_id == expected->session_id);
            if (raw) {
                for (size_t ch = 0; ch < 4; ++ch) {
                    std::vector<float> physical;
                    core::convert_adc_to_physical(actual->raw_channels[ch], actual->transforms[ch], physical);
                    TEST_ASSERT(indexed->channels[ch] == physical);
                }
            } else {
                TEST_ASSERT(indexed->channels == actual->channels);
            }
            sequential.close();
            index.close();
            safe_remove(recovered);
        };
        recover_prefix({valid.begin(), valid.begin() + header_bytes + block_bytes + sizeof(BlockHeader) + 1});
        recover_prefix(damaged_payload);
    }
    if (raw) {
        constexpr float largest = std::numeric_limits<float>::max();
        const std::array invalid_channels{
            CaptureChannelTransform{.v_per_lsb = largest, .cal_gain = 2.0f},
            CaptureChannelTransform{.cal_zero = std::numeric_limits<float>::quiet_NaN()},
            CaptureChannelTransform{.probe_attenuation = 0.0f},
            CaptureChannelTransform{.unit = 255},
            CaptureChannelTransform{.inverted = 2},
            CaptureChannelTransform{.reserved = 1}
        };
        for (size_t i = 0; i < invalid_channels.size(); ++i) {
            extension->channels[0] = invalid_channels[i];
            const auto bytes = std::span(reinterpret_cast<const uint8_t*>(&*extension),
                                         offsetof(CaptureTransformExtension, crc32));
            extension->crc32 = Crc32::calculate(bytes);
            std::memcpy(changed.data() + sizeof(CaptureFileHeader), &*extension, sizeof(*extension));
            check_candidate(changed, 0, false, false, "invalid transform with valid CRC " + std::to_string(i));
            const auto opened = writer.open(recovered, 100'000.0, 0x0F, format, 0, {}, CaptureCreation::Exclusive,
                                            {}, false, extension);
            TEST_ASSERT(!opened && opened.error() == core::DeviceError::InvalidParameter);
            TEST_ASSERT(!std::filesystem::exists(recovered));
        }
    }
    safe_remove(candidate);
    safe_remove(original);
}

void test_v3_integrity_across_byte_boundaries() {
    check_integrity_across_byte_boundaries(false);
}

void test_v4_integrity_across_byte_boundaries() {
    check_integrity_across_byte_boundaries(true);
}

void test_v5_integrity_across_byte_boundaries() {
    check_integrity_across_byte_boundaries(true, CaptureSegmentIdentity{{1}, 1});
    check_integrity_across_byte_boundaries(false, CaptureSegmentIdentity{{2}, 1});
}

void check_recovery_with_intact_final_block_and_trailer(bool raw,
        std::optional<CaptureSegmentIdentity> identity) {
    const auto directory = test::temp_directory();
    const std::string suffix = identity ? (raw ? "-v5-raw.lsrec" : "-v5-volts.lsrec")
                                        : (raw ? "-v4.lsrec" : "-v3.lsrec");
    const auto source = directory / ("damaged-middle" + suffix);
    const auto target = directory / ("recovered-middle" + suffix);
    constexpr size_t points = 4;
    const size_t block_bytes = sizeof(BlockHeader) + points * 4 * (raw ? sizeof(core::RawSample) : sizeof(float));
    const auto format = raw ? SampleStorageFormat::RawAdc12_Int16 : SampleStorageFormat::Float32_Volts;
    std::optional<CaptureTransformExtension> extension;
    if (raw) extension.emplace();
    CaptureWriter writer;
    TEST_ASSERT(writer.open(source, 100'000, 0x0F, format,
                            0, 10, CaptureCreation::Exclusive, {}, false, extension, identity));
    for (uint64_t seq = 10; seq < 13; ++seq) {
        auto batch = make_test_batch(seq, 1'000'000'000 + seq * 10'000'000, points);
        if (raw)
            for (size_t ch = 0; ch < 4; ++ch)
                batch.raw_channels[ch].assign(points, static_cast<core::RawSample>(2048 + ch + seq));
        TEST_ASSERT(writer.write_batch(batch));
    }
    TEST_ASSERT(writer.close(false, ClosureReason::Normal, true));
    IndexedCaptureReader index;
    TEST_ASSERT(index.open_file(source) && index.total_blocks() == 3);
    const auto final_block = index.read_block(2);
    TEST_ASSERT(final_block);
    index.close();
    auto damaged = read_entire_file(source);
    const auto header_bytes = sizeof(CaptureFileHeader) + (extension ? sizeof(CaptureTransformExtension) : 0) +
                              (identity ? sizeof(CaptureSegmentExtension) : 0);
    damaged[header_bytes + block_bytes + sizeof(BlockHeader)] ^= 1;
    write_entire_file(source, damaged);

    const auto result = recover_capture(source, target);
    TEST_ASSERT(result && result->success && result->valid_blocks_recovered == 2 &&
                result->corrupted_blocks_discarded == 1 && result->gaps_detected == 1);
    TEST_ASSERT(read_entire_file(source) == damaged);
    CaptureReader reader;
    TEST_ASSERT(reader.open(target) && reader.segment_identity() == identity);
    const auto audit = reader.audit_integrity();
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::RecordedGaps && audit.gaps_detected == 1 &&
                audit.first_verified_sequence == 10 && audit.last_verified_sequence == 12 &&
                !audit.has_terminal_gap && audit.closure_reason == ClosureReason::Recovered);
    TEST_ASSERT(index.open_file(target) && index.total_blocks() == 2 && index.terminal_gap_offsets().empty());
    const auto resumed = index.read_block(1);
    TEST_ASSERT(resumed && resumed->sequence_id == 12 && resumed->has_gap_before() &&
                resumed->host_timestamp_ns == final_block->host_timestamp_ns &&
                resumed->channels == final_block->channels && resumed->raw_channels == final_block->raw_channels);
}

void test_recovery_with_intact_final_block_and_trailer() {
    check_recovery_with_intact_final_block_and_trailer(false, std::nullopt);
    check_recovery_with_intact_final_block_and_trailer(true, std::nullopt);
    check_recovery_with_intact_final_block_and_trailer(false, CaptureSegmentIdentity{{1}, 1});
    check_recovery_with_intact_final_block_and_trailer(true, CaptureSegmentIdentity{{2}, 1});
}

void test_segment_identity_encoding() {
    const CaptureSegmentIdentity identity{
        .session_uuid = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16},
        .index = 0x01020304,
    };
    const CaptureSegmentExtension expected{
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        4, 3, 2, 1, 0xe9, 0x76, 0xae, 0x13,
    };
    TEST_ASSERT(encode_segment_identity(identity) == expected);
    TEST_ASSERT(decode_segment_identity(expected) == identity);
    for (size_t i = 0; i < expected.size(); ++i) {
        auto damaged = expected;
        damaged[i] ^= 1;
        TEST_ASSERT(!decode_segment_identity(damaged));
    }
    TEST_ASSERT(!decode_segment_identity(encode_segment_identity({identity.session_uuid, 0})));
    TEST_ASSERT(!decode_segment_identity(encode_segment_identity({{}, 1})));

    const auto path = test::temp_directory() / "identified-segment.lsrec";
    CaptureWriter writer;
    TEST_ASSERT(writer.open(path, 100'000.0, 0x0f, SampleStorageFormat::Float32_Volts,
                            25'000.0, 0, CaptureCreation::Exclusive, std::nullopt, false,
                            std::nullopt, identity));
    TEST_ASSERT(writer.write_batch(make_test_batch(0, 1'000'000'000, 200, 25'000.0)));
    TEST_ASSERT(writer.close(false, ClosureReason::Normal, true));
    CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    TEST_ASSERT(reader.header().version == CAPTURE_FORMAT_VERSION_5);
    TEST_ASSERT(reader.segment_identity() == identity);
    CaptureReader moved(std::move(reader));
    auto batch = moved.read_next_block();
    TEST_ASSERT(batch && batch->session_id == format_session_uuid(identity.session_uuid));
    TEST_ASSERT(moved.audit_integrity().status == CaptureIntegrityStatus::Complete);
    moved.close();
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(sizeof(CaptureFileHeader));
        file.put(0);
        TEST_ASSERT(file.good());
    }
    TEST_ASSERT(!reader.open(path));
}

int main() {
    std::cout << "=== Bateria de Testes G14: Integridade LSREC v2 e Encerramento Verificavel ===\n";

    run_test("test_crc32_unaligned_and_incremental", test_crc32_unaligned_and_incremental);
    run_test("test_segment_identity_encoding", test_segment_identity_encoding);
    run_test("test_audit_counts_each_gap_once_on_repeat", test_audit_counts_each_gap_once_on_repeat);
    run_test("test_audit_detects_evicted_first_block", test_audit_detects_evicted_first_block);
    run_test("test_recovery_does_not_publish_empty_output", test_recovery_does_not_publish_empty_output);
    run_test("test_recovery_refuses_aliases_and_existing_destinations", test_recovery_refuses_aliases_and_existing_destinations);
    run_test("test_v3_metadata_crc_and_v2_compatibility", test_v3_metadata_crc_and_v2_compatibility);
    run_test("test_trailer_structure_and_crc", test_trailer_structure_and_crc);
    run_test("test_complete_recording_with_trailer", test_complete_recording_with_trailer);
    run_test("test_interrupted_recoverable_at_block_boundary", test_interrupted_recoverable_at_block_boundary);
    run_test("test_corrupted_payload_detection", test_corrupted_payload_detection);
    run_test("test_timestamp_inversion_detection", test_timestamp_inversion_detection);
    run_test("test_truncated_block_detection", test_truncated_block_detection);
    run_test("test_v3_integrity_across_byte_boundaries", test_v3_integrity_across_byte_boundaries);
    run_test("test_v4_integrity_across_byte_boundaries", test_v4_integrity_across_byte_boundaries);
    run_test("test_v5_integrity_across_byte_boundaries", test_v5_integrity_across_byte_boundaries);
    run_test("test_recovery_with_intact_final_block_and_trailer", test_recovery_with_intact_final_block_and_trailer);
    run_test("test_removed_blocks_detection", test_removed_blocks_detection);
    run_test("test_legacy_v1_file_guarantees", test_legacy_v1_file_guarantees);
    run_test("test_unsupported_version_detection", test_unsupported_version_detection);
    run_test("test_recovery_conserves_origin_and_produces_complete_output", test_recovery_conserves_origin_and_produces_complete_output);

    std::cout << "\nResultado: " << passed_tests << " de " << total_tests << " testes passaram.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
