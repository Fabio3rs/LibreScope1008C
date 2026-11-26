#include "temp_directory.hpp"
#include <iostream>
#include <vector>
#include <filesystem>
#include <fstream>
#include <cassert>
#include <cmath>
#include <cstring>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_recovery.hpp"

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

std::vector<uint8_t> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream is(path, std::ios::binary);
    TEST_ASSERT(is.good());
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

void write_file_bytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    TEST_ASSERT(os.good());
    os.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

core::SampleBatch make_batch(uint64_t seq, size_t points = 100) {
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * 0.02;
    b.host_timestamp_ns = 1'000'000'000ULL + seq * 20'000'000ULL;
    b.sample_rate_hz = 50'000.0;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    for (size_t ch = 0; ch < 8; ++ch) {
        b.channels[ch].resize(points);
        for (size_t i = 0; i < points; ++i) {
            b.channels[ch][i] = static_cast<float>(std::sin(i * 0.1 + seq));
        }
    }
    return b;
}

// Cria arquivo base com N blocos válidos
void create_test_file(const std::filesystem::path& path, uint64_t block_count, bool trailer = true) {
    safe_remove(path);
    CaptureWriter writer;
    auto open_res = writer.open(path, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0);
    TEST_ASSERT(open_res.has_value());
    if (trailer) writer.enable_completion_trailer(true);

    for (uint64_t i = 0; i < block_count; ++i) {
        auto w = writer.write_batch(make_batch(i, 100));
        TEST_ASSERT(w.has_value());
    }
    auto c = writer.close(false, ClosureReason::Normal, trailer ? std::optional(true) : std::optional(false));
    TEST_ASSERT(c.has_value());
}

// 1. Cenário: Truncamento abrupto no meio de um cabeçalho de bloco (BlockHeader)
void test_fault_truncation_mid_block_header() {
    const std::filesystem::path original = test::temp_directory() / "fault_trunc_hdr_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_trunc_hdr_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 5, false); // 5 blocos sem trailer
    auto bytes = read_file_bytes(original);

    // Trunca cortando os últimos 15 bytes (meio do último cabeçalho de bloco de 36 bytes)
    bytes.resize(bytes.size() - 15);
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    TEST_ASSERT(rec_res->success);
    TEST_ASSERT(rec_res->valid_blocks_recovered == 4); // Os 4 blocos anteriores são preservados

    CaptureReader reader;
    TEST_ASSERT(reader.open(recovered).has_value());
    const auto verified = reader.verify_remaining();
    TEST_ASSERT(!verified && verified.error() == ReadError::SequenceGap);
    TEST_ASSERT(reader.valid_blocks_read() == 4);
    reader.close();

    safe_remove(original);
    safe_remove(recovered);
}

// 2. Cenário: Truncamento no meio do payload de amostras
void test_fault_truncation_mid_payload() {
    const std::filesystem::path original = test::temp_directory() / "fault_trunc_payload_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_trunc_payload_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 6, false);
    auto bytes = read_file_bytes(original);

    // Trunca cortando 500 bytes (meio do payload de 3200 bytes do último bloco)
    bytes.resize(bytes.size() - 500);
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    TEST_ASSERT(rec_res->success);
    TEST_ASSERT(rec_res->valid_blocks_recovered == 5);
    TEST_ASSERT(rec_res->gaps_detected == 1);
    TEST_ASSERT(read_file_bytes(original) == bytes);

    CaptureReader buffered(CaptureReader::sequential_buffer_bytes);
    TEST_ASSERT(buffered.open(recovered));
    CaptureReader moved(std::move(buffered));
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    reader = std::move(moved);
    const auto audit = reader.audit_integrity();
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::RecordedGaps);
    // The terminal gap marker occupies the footer instead of a completion trailer.
    TEST_ASSERT(audit.has_terminal_gap && !audit.has_completion_trailer && !audit.is_truncated);
    TEST_ASSERT(audit.total_blocks_found == 5 && audit.gaps_detected == 1);
    reader.close();

    safe_remove(original);
    safe_remove(recovered);
}

// 3. Cenário: Truncamento exatamente na borda de bloco
void test_fault_truncation_exact_block_boundary() {
    const std::filesystem::path original = test::temp_directory() / "fault_exact_boundary_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_exact_boundary_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 7, false); // Termina exatamente na borda do 7º bloco

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    TEST_ASSERT(rec_res->valid_blocks_recovered == 7);
    TEST_ASSERT(rec_res->original_status == CaptureIntegrityStatus::InterruptedRecoverable);

    CaptureReader reader;
    TEST_ASSERT(reader.open(recovered).has_value());
    auto audit = reader.audit_integrity();
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::Complete);
    TEST_ASSERT(audit.closure_reason == ClosureReason::Recovered);
    reader.close();

    safe_remove(original);
    safe_remove(recovered);
}

// 4. Cenário: Corrupção de 1 bit no payload de um bloco intermediário
void test_fault_single_bit_flip_in_payload() {
    const std::filesystem::path original = test::temp_directory() / "fault_bitflip_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_bitflip_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 8, true);
    auto bytes = read_file_bytes(original);

    // Cabeçalho = 64 bytes. Tamanho de cada bloco = 36 + 100*8*4 = 3236 bytes.
    // Inverte 1 bit no payload do bloco 2 (offset ~ 64 + 3236*2 + 100)
    const size_t flip_pos = 64 + 3236 * 2 + 100;
    TEST_ASSERT(flip_pos < bytes.size());
    bytes[flip_pos] ^= 0x01;
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    // Bloco 2 foi descartado; os demais 7 blocos foram recuperados
    TEST_ASSERT(rec_res->valid_blocks_recovered == 7);
    TEST_ASSERT(rec_res->corrupted_blocks_discarded >= 1);
    TEST_ASSERT(rec_res->gaps_detected >= 1);

    safe_remove(original);
    safe_remove(recovered);
}

// 5. Cenário: Corrupção do Sync Marker de um bloco (0xAA55BEEF)
void test_fault_corrupted_sync_marker() {
    const std::filesystem::path original = test::temp_directory() / "fault_sync_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_sync_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 5, true);
    auto bytes = read_file_bytes(original);

    // Corrompe sync marker do bloco 1 (offset 64 + 3236)
    const size_t sync_pos = 64 + 3236;
    bytes[sync_pos] = 0x00;
    bytes[sync_pos + 1] = 0x00;
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    TEST_ASSERT(rec_res->success);
    TEST_ASSERT(rec_res->valid_blocks_recovered >= 1);

    safe_remove(original);
    safe_remove(recovered);
}

// 6. Cenário: Corrupção do Completion Trailer (últimos 30 bytes corrompidos)
void test_fault_corrupted_completion_trailer() {
    const std::filesystem::path original = test::temp_directory() / "fault_trailer_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_trailer_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 6, true);
    auto bytes = read_file_bytes(original);

    // Corrompe os últimos 20 bytes do trailer
    for (size_t i = bytes.size() - 20; i < bytes.size(); ++i) {
        bytes[i] ^= 0xAA;
    }
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    // Recupera todos os 6 blocos que estavam íntegros
    TEST_ASSERT(rec_res->valid_blocks_recovered == 6);

    CaptureReader reader;
    TEST_ASSERT(reader.open(recovered).has_value());
    const auto verified = reader.verify_remaining();
    TEST_ASSERT(!verified && verified.error() == ReadError::SequenceGap);
    TEST_ASSERT(reader.valid_blocks_read() == rec_res->valid_blocks_recovered);
    reader.close();

    safe_remove(original);
    safe_remove(recovered);
}

// 7. Cenário: Múltiplos blocos corrompidos alternados
void test_fault_multiple_corrupted_blocks_interleaved() {
    const std::filesystem::path original = test::temp_directory() / "fault_interleaved_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_interleaved_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 10, false);
    auto bytes = read_file_bytes(original);

    // Corrompe CRC dos dois primeiros blocos e de um bloco intermediário.
    // Bloco 1 CRC offset: 64 + 3236*1 + 32 (últimos 4 bytes do BlockHeader)
    bytes[64 + 32] ^= 0xFF;
    bytes[64 + 3236 * 1 + 32] ^= 0xFF;
    bytes[64 + 3236 * 4 + 32] ^= 0xFF;
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    TEST_ASSERT(rec_res->valid_blocks_recovered == 7);
    TEST_ASSERT(rec_res->corrupted_blocks_discarded >= 3);
    TEST_ASSERT(rec_res->gaps_detected == 2);
    TEST_ASSERT(read_file_bytes(original) == bytes);

    CaptureReader reader;
    TEST_ASSERT(reader.open(recovered));
    for (const uint64_t sequence : {2, 3, 5, 6, 7, 8, 9}) {
        const auto block = reader.read_next_block();
        TEST_ASSERT(block && block->sequence_id == sequence);
        TEST_ASSERT(block->has_discontinuity == (sequence == 2 || sequence == 5));
    }
    const auto end = reader.read_next_block();
    TEST_ASSERT(!end && end.error() == ReadError::EndOfFile);
    reader.close();

    safe_remove(original);
    safe_remove(recovered);
}

// 8. Cenário: Inversão de timestamps e jitter temporal
void test_fault_timestamp_jitter_and_time_reversal() {
    const std::filesystem::path original = test::temp_directory() / "fault_time_reversal_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_time_reversal_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 5, true);
    auto bytes = read_file_bytes(original);

    // Altera timestamp_ns do bloco 2 para 0
    // BlockHeader: sync(4), seq(8), timestamp(8) -> offset + 12
    const size_t ts_pos = 64 + 3236 * 2 + 12;
    std::memset(&bytes[ts_pos], 0, sizeof(uint64_t));
    write_file_bytes(original, bytes);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    // Recuperação não trava e reporta o intervalo temporal
    TEST_ASSERT(rec_res->valid_blocks_recovered > 0);

    safe_remove(original);
    safe_remove(recovered);
}

// 9. Cenário: Garantia de durabilidade pós-flush (simulação de crash/SIGKILL do processo)
void test_durability_post_flush_resilience() {
    const std::filesystem::path crash_file = test::temp_directory() / "durability_crash.lsrec";
    safe_remove(crash_file);

    {
        CaptureWriter writer;
        TEST_ASSERT(writer.open(crash_file, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0).has_value());

        // Escreve 4 blocos e força flush para o sistema operacional
        for (uint64_t i = 0; i < 4; ++i) {
            TEST_ASSERT(writer.write_batch(make_batch(i, 100)).has_value());
        }
        auto flush_res = writer.flush();
        TEST_ASSERT(flush_res.has_value());

        // Simula crash súbito: o objeto writer é destruído sem chamar close()
    }

    // O arquivo físico existe e contém exatamente os 4 blocos confirmados por flush
    CaptureReader reader;
    auto open_res = reader.open(crash_file);
    TEST_ASSERT(open_res.has_value());

    auto audit = reader.audit_integrity();
    // Interrompido de forma recuperável (sem trailer, mas íntegro até a borda do 4º bloco)
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::InterruptedRecoverable);

    // Reabre para leitura dos lotes
    TEST_ASSERT(reader.open(crash_file).has_value());
    auto batches = reader.read_all_batches();
    TEST_ASSERT(batches.has_value());
    TEST_ASSERT(batches->size() == 4);
    for (uint64_t i = 0; i < 4; ++i) {
        TEST_ASSERT((*batches)[i].sequence_id == i);
    }
    reader.close();

    safe_remove(crash_file);
}

// 10. Cenário: Arquivo com cabeçalho truncado ou menor que 64 bytes
void test_fault_truncated_file_header() {
    const std::filesystem::path original = test::temp_directory() / "fault_short_hdr.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "fault_short_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    std::vector<uint8_t> short_bytes = { 'L', 'S', 'R', 'E', 'C', '0', '2', 0 };
    write_file_bytes(original, short_bytes); // Apenas 8 bytes

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    TEST_ASSERT(!rec_res->success); // Falha limpa com relatório apropriado
    TEST_ASSERT(rec_res->original_status == CaptureIntegrityStatus::Corrupted);

    safe_remove(original);
    safe_remove(recovered);
}

// 11. Cenário: Relatório quantitativo de diagnóstico e intervalo temporal recuperado
void test_recovery_cli_diagnostics() {
    const std::filesystem::path original = test::temp_directory() / "diag_orig.lsrec";
    const std::filesystem::path recovered = test::temp_directory() / "diag_rec.lsrec";
    safe_remove(original);
    safe_remove(recovered);

    create_test_file(original, 10, true);

    auto rec_res = recover_capture(original, recovered);
    TEST_ASSERT(rec_res.has_value());
    const auto& rep = *rec_res;

    TEST_ASSERT(rep.success);
    TEST_ASSERT(rep.valid_blocks_recovered == 10);
    TEST_ASSERT(rep.total_samples_per_channel == 10 * 100);
    TEST_ASSERT(rep.start_timestamp_ns > 0);
    TEST_ASSERT(rep.end_timestamp_ns >= rep.start_timestamp_ns);
    TEST_ASSERT(rep.time_span_seconds > 0.0);

    safe_remove(original);
    safe_remove(recovered);
}

} // namespace

int main() {
    std::cout << "=== TestCaptureDurabilityAndFaults (G17) ===\n";
    run_test("test_fault_truncation_mid_block_header", test_fault_truncation_mid_block_header);
    run_test("test_fault_truncation_mid_payload", test_fault_truncation_mid_payload);
    run_test("test_fault_truncation_exact_block_boundary", test_fault_truncation_exact_block_boundary);
    run_test("test_fault_single_bit_flip_in_payload", test_fault_single_bit_flip_in_payload);
    run_test("test_fault_corrupted_sync_marker", test_fault_corrupted_sync_marker);
    run_test("test_fault_corrupted_completion_trailer", test_fault_corrupted_completion_trailer);
    run_test("test_fault_multiple_corrupted_blocks_interleaved", test_fault_multiple_corrupted_blocks_interleaved);
    run_test("test_fault_timestamp_jitter_and_time_reversal", test_fault_timestamp_jitter_and_time_reversal);
    run_test("test_durability_post_flush_resilience", test_durability_post_flush_resilience);
    run_test("test_fault_truncated_file_header", test_fault_truncated_file_header);
    run_test("test_recovery_cli_diagnostics", test_recovery_cli_diagnostics);

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram com sucesso.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
