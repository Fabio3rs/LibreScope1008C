#include "temp_directory.hpp"
#include <iostream>
#include <vector>
#include <filesystem>
#include <chrono>
#include <thread>
#include <cassert>
#include <fstream>
#include <cmath>

#include "hantek/core/errors.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/recording/capture_format.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/rotating_capture_writer.hpp"
#include "vendor/json11/json11.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

core::SampleBatch make_batch(uint64_t seq, size_t points = 200, uint8_t channel_mask = 0xFF) {
    core::SampleBatch b;
    b.sequence_id = seq;
    b.timestamp_seconds = static_cast<double>(seq) * 0.01;
    b.host_timestamp_ns = 1'000'000'000ULL + seq * 10'000'000ULL;
    b.sample_rate_hz = 50'000.0;
    b.source = core::SignalSource::UsbHardware;
    b.time_quality = core::TimeQuality::HostMonotonic;
    for (size_t ch = 0; ch < 8; ++ch) {
        if (channel_mask & (1u << ch)) {
            b.channels[ch].resize(points);
            b.raw_channels[ch].resize(points);
            for (size_t i = 0; i < points; ++i) {
                b.channels[ch][i] = static_cast<float>(std::sin(i * 0.05 + seq));
                b.raw_channels[ch][i] = static_cast<core::RawSample>((seq * 100 + i) % 4096);
            }
        }
    }
    return b;
}

// 1. Rotacao por tamanho em limite reduzido (ex: 8 KB) gerando múltiplos segmentos
void test_rotation_by_size() {
    const std::filesystem::path base = test::temp_directory() / "test_rot_size.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = 8 * 1024; // 8 KB por segmento para forçar rotação frequente
    policy.min_disk_free_bytes = 1024;   // 1 KB para não bloquear

    RotatingCaptureWriter writer;
    auto res = writer.open(base, 50'000.0, 0xFF, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy);
    TEST_ASSERT(res.has_value());
    TEST_ASSERT(writer.max_rotation_ns() == 0);

    // 15 blocos com 200 amostras em 8 canais (~6.4 KB por bloco)
    for (uint64_t i = 0; i < 15; ++i) {
        auto w_res = writer.write_batch(make_batch(i, 200, 0xFF));
        TEST_ASSERT(w_res.has_value());
    }

    auto close_res = writer.close(ClosureReason::Normal);
    TEST_ASSERT(close_res.has_value());

    auto segs = writer.segments();
    TEST_ASSERT(segs.size() > 1);
    TEST_ASSERT(writer.max_rotation_ns() > 0);
    TEST_ASSERT(writer.total_blocks() == 15);
    TEST_ASSERT(writer.total_samples_per_channel() == 15 * 200);

    // Verifica continuidade de sequência entre segmentos
    for (size_t i = 0; i + 1 < segs.size(); ++i) {
        TEST_ASSERT(segs[i].last_sequence + 1 == segs[i + 1].first_sequence);
        TEST_ASSERT(segs[i].file_size_bytes > 0);
        TEST_ASSERT(std::filesystem::exists(segs[i].file_path));
    }

    // Limpeza
    for (const auto& s : segs) {
        safe_remove(s.file_path);
    }
    safe_remove(writer.manifest_path());
}

// 2. Rotacao por tempo decorrido
void test_rotation_preserves_raw_transforms() {
    const auto base = test::temp_directory() / "v4-rotated.lsrec";
    CaptureTransformExtension transforms{};
    transforms.channels[0].probe_attenuation = 10;
    transforms.channels[0].inverted = 1;
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    RotatingCaptureWriter writer;
    TEST_ASSERT(writer.open(base, 50'000, 1, SampleStorageFormat::RawAdc12_Int16,
                            50'000, 0, CaptureCreation::Exclusive, {}, policy, transforms));
    for (uint64_t i = 0; i < 3; ++i)
        TEST_ASSERT(writer.write_batch(make_batch(i, 200, 1)));
    TEST_ASSERT(writer.close());
    const auto segments = writer.segments();
    TEST_ASSERT(segments.size() == 3);
    for (const auto& segment : segments) {
        CaptureReader reader;
        TEST_ASSERT(reader.open(segment.file_path));
        TEST_ASSERT(reader.header().version == CAPTURE_FORMAT_VERSION_5);
        TEST_ASSERT(reader.segment_identity() && reader.segment_identity()->index == segment.index);
        TEST_ASSERT(std::abs(reader.raw_transform(0).raw_to_physical(2548) + 50.0f) < 1e-5f);
        TEST_ASSERT(reader.audit_integrity().status == CaptureIntegrityStatus::Complete);
    }
    IndexedCaptureReader indexed;
    TEST_ASSERT(indexed.open_session(writer.manifest_path()));
    TEST_ASSERT(indexed.total_samples_per_channel() == 600);

    std::ifstream input(writer.manifest_path());
    const std::string manifest_text((std::istreambuf_iterator<char>(input)), {});
    std::string error;
    auto manifest = json11::Json::parse(manifest_text, error).object_items();
    TEST_ASSERT(error.empty());
    const auto across_rotation = indexed.read_window(195, 10);
    TEST_ASSERT(across_rotation && across_rotation->sample_count(0) == 10);
    TEST_ASSERT(across_rotation->session_id == manifest.at("session_uuid").string_value());
    TEST_ASSERT(!across_rotation->is_sample_rate_valid());
    indexed.set_cache_memory_limit(0);
    const auto uncached = indexed.read_window(195, 10);
    TEST_ASSERT(uncached && uncached->session_id == across_rotation->session_id &&
                uncached->channels[0] == across_rotation->channels[0]);
    const auto legacy = base.parent_path() / "legacy.manifest.json";
    manifest["manifest_version"] = 1;
    manifest.erase("session_uuid");
    {
        std::ofstream output(legacy);
        output << json11::Json(std::move(manifest)).dump();
        TEST_ASSERT(output.good());
    }
    const auto opened = indexed.open_session(legacy);
    TEST_ASSERT(!opened && opened.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(!indexed.is_open());
}

void test_manifest_rejects_a_segment_from_another_session() {
    const auto directory = test::temp_directory();
    const auto record = [&](const char* filename) {
        RotatingCaptureWriter writer;
        TEST_ASSERT(writer.open(directory / filename, 50'000, 1));
        TEST_ASSERT(writer.write_batch(make_batch(0, 200, 1)));
        TEST_ASSERT(writer.close());
        std::ifstream input(writer.manifest_path());
        const std::string text((std::istreambuf_iterator<char>(input)), {});
        std::string error;
        auto manifest = json11::Json::parse(text, error).object_items();
        TEST_ASSERT(error.empty());
        return manifest;
    };
    auto original = record("original.lsrec");
    auto other = record("other.lsrec");
    TEST_ASSERT(original["session_uuid"] != other["session_uuid"]);
    // Keep the original session UUID, but take the foreign segment and its valid CRC.
    original["segments"] = other["segments"];
    const auto mixed = directory / "mixed.manifest.json";
    {
        std::ofstream output(mixed);
        output << json11::Json(std::move(original)).dump();
        TEST_ASSERT(output.good());
    }
    IndexedCaptureReader indexed;
    const auto opened = indexed.open_session(mixed);
    TEST_ASSERT(!opened && opened.error() == core::DeviceError::InvalidParameter);
    TEST_ASSERT(!indexed.is_open());
}

void test_rotation_by_duration() {
    const std::filesystem::path base = test::temp_directory() / "test_rot_time.lsrec";

    RotationPolicy policy;
    policy.max_segment_duration = std::chrono::seconds(1); // 1 segundo
    policy.min_disk_free_bytes = 1024;

    RotatingCaptureWriter writer;
    auto res = writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy);
    TEST_ASSERT(res.has_value());

    // Escreve lote 0
    TEST_ASSERT(writer.write_batch(make_batch(0, 100, 0x01)));

    // Aguarda 1.1s para ultrapassar o limite de tempo
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));

    // Escreve lote 1 (deve disparar rotação para part0002)
    TEST_ASSERT(writer.write_batch(make_batch(1, 100, 0x01)));

    writer.close(ClosureReason::Normal);

    auto segs = writer.segments();
    TEST_ASSERT(segs.size() == 2);
    TEST_ASSERT(segs[0].total_blocks == 1);
    TEST_ASSERT(segs[1].total_blocks == 1);
    TEST_ASSERT(segs[0].last_sequence == 0);
    TEST_ASSERT(segs[1].first_sequence == 1);

    for (const auto& s : segs) {
        safe_remove(s.file_path);
    }
    safe_remove(writer.manifest_path());
}

// 3. Geracao e validacao rigorosa do session_manifest.json
void test_manifest_generation_and_validation() {
    const std::filesystem::path base = test::temp_directory() / "test_manifest_session.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = 4 * 1024; // 4 KB para gerar pelo menos 3 segmentos
    policy.min_disk_free_bytes = 1024;

    RotatingCaptureWriter writer;
    auto res = writer.open(base, 50'000.0, 0x03, SampleStorageFormat::Float32_Volts, 50'000.0, 100, CaptureCreation::Replace, std::nullopt, policy);
    TEST_ASSERT(res.has_value());

    for (uint64_t i = 100; i < 112; ++i) {
        auto batch = make_batch(i, 200, 0x03);
        if (i == 111) {
            batch.host_timestamp_ns.reset();
            batch.timestamp_seconds = std::numeric_limits<double>::quiet_NaN();
        }
        TEST_ASSERT(writer.write_batch(batch));
    }

    writer.close(ClosureReason::Normal);

    const auto manifest_file = writer.manifest_path();
    TEST_ASSERT(std::filesystem::exists(manifest_file));

    // Lê e analisa JSON com json11
    std::ifstream is(manifest_file);
    std::string json_text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    std::string err;
    auto json = json11::Json::parse(json_text, err);
    TEST_ASSERT(err.empty());

    TEST_ASSERT(json["manifest_version"].int_value() == 2);
    TEST_ASSERT(json["session_uuid"].string_value().size() == 36);
    TEST_ASSERT(json["total_blocks"].string_value() == "12");
    TEST_ASSERT(json["total_samples_per_channel"].string_value() == std::to_string(12 * 200));
    TEST_ASSERT(json["closure_reason"].string_value() == "Normal");

    auto segs_array = json["segments"].array_items();
    TEST_ASSERT(segs_array.size() >= 2);

    for (size_t i = 0; i < segs_array.size(); ++i) {
        const auto& seg_json = segs_array[i];
        TEST_ASSERT(seg_json["index"].int_value() == static_cast<int>(i + 1));
        std::filesystem::path seg_path = seg_json["file_path"].string_value();
        TEST_ASSERT(std::filesystem::exists(seg_path));
        CaptureReader reader;
        TEST_ASSERT(reader.open(seg_path));
        TEST_ASSERT(reader.segment_identity());
        TEST_ASSERT(format_session_uuid(reader.segment_identity()->session_uuid) == json["session_uuid"].string_value());
        const auto first = reader.read_next_block();
        TEST_ASSERT(first && first->host_timestamp_ns);
        TEST_ASSERT(first->session_id == json["session_uuid"].string_value());
        auto last_stamp = *first->host_timestamp_ns;
        for (;;) {
            const auto next = reader.read_next_block();
            if (!next) {
                TEST_ASSERT(next.error() == ReadError::EndOfFile);
                break;
            }
            TEST_ASSERT(next->host_timestamp_ns);
            last_stamp = *next->host_timestamp_ns;
        }
        TEST_ASSERT(seg_json["start_timestamp_ns"].string_value() == std::to_string(*first->host_timestamp_ns));
        TEST_ASSERT(seg_json["end_timestamp_ns"].string_value() == std::to_string(last_stamp));

        // Valida que o tamanho do arquivo coincide
        const auto on_disk_size = std::filesystem::file_size(seg_path);
        TEST_ASSERT(std::to_string(on_disk_size) == seg_json["file_size_bytes"].string_value());

        // Valida que o checksum do manifesto confere com o arquivo em disco
        std::ifstream seg_is(seg_path, std::ios::binary);
        std::vector<uint8_t> seg_data((std::istreambuf_iterator<char>(seg_is)), std::istreambuf_iterator<char>());
        uint32_t calc_crc = Crc32::calculate(seg_data);

        std::ostringstream oss;
        oss << "0x" << std::hex << std::setfill('0') << std::setw(8) << calc_crc;
        TEST_ASSERT(oss.str() == seg_json["file_crc32"].string_value());
    }

    for (const auto& s : writer.segments()) {
        safe_remove(s.file_path);
    }
    safe_remove(manifest_file);
}

// 4. Parada preventiva e limpa sob espaco em disco insuficiente (< 100 MB livres)
void test_low_disk_space_clean_stop() {
    const std::filesystem::path base = test::temp_directory() / "test_disk_low.lsrec";

    uint64_t simulated_free_bytes = 200 * 1024 * 1024; // 200 MB inicial (ok)

    RotationPolicy policy;
    policy.min_disk_free_bytes = 100 * 1024 * 1024; // Teto de 100 MB

    RotatingCaptureWriter writer;
    writer.set_disk_space_provider([&](const std::filesystem::path&) -> uint64_t {
        return simulated_free_bytes;
    });

    auto res = writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy);
    TEST_ASSERT(res.has_value());

    // Escreve lote 0 com espaço disponível suficiente
    TEST_ASSERT(writer.write_batch(make_batch(0, 100, 0x01)));

    // Simula queda brusca no espaço livre para 50 MB (< 100 MB)
    simulated_free_bytes = 50 * 1024 * 1024;

    // Próximo write_batch deve detectar espaço insuficiente e parar preventivamente
    auto w_res = writer.write_batch(make_batch(1, 100, 0x01));
    TEST_ASSERT(!w_res && w_res.error() == core::DeviceError::DiskSpaceLow);
    TEST_ASSERT(!writer.is_open()); // Sessão fechada de forma limpa

    // Verifica que o arquivo gerado está íntegro e possui o trailer com ClosureReason::DiskSpaceLow
    auto segs = writer.segments();
    TEST_ASSERT(segs.size() == 1);
    TEST_ASSERT(segs[0].closure_reason == ClosureReason::DiskSpaceLow);

    CaptureReader reader;
    auto rd_open = reader.open(segs[0].file_path);
    TEST_ASSERT(rd_open.has_value());

    auto audit = reader.audit_integrity();
    TEST_ASSERT(audit.status == CaptureIntegrityStatus::Complete);
    TEST_ASSERT(audit.closure_reason == ClosureReason::DiskSpaceLow);
    TEST_ASSERT(reader.has_completion_trailer());

    reader.close();

    // Manifesto deve registrar DiskSpaceLow
    std::ifstream is(writer.manifest_path());
    std::string json_text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    std::string err;
    auto json = json11::Json::parse(json_text, err);
    TEST_ASSERT(json["closure_reason"].string_value() == "DiskSpaceLow");

    safe_remove(segs[0].file_path);
    safe_remove(writer.manifest_path());
}

// 5. Continuidade temporal e integridade de amostras entre segmentos adjacentes
void test_adjacent_segments_data_continuity() {
    const std::filesystem::path base = test::temp_directory() / "test_continuity.lsrec";

    RotationPolicy policy;
    policy.max_segment_bytes = 2 * 1024; // Força particionamento em >= 3 segmentos
    policy.min_disk_free_bytes = 1024;

    RotatingCaptureWriter writer;
    auto res = writer.open(base, 50'000.0, 0x01, SampleStorageFormat::Float32_Volts, 50'000.0, 0, CaptureCreation::Replace, std::nullopt, policy);
    TEST_ASSERT(res.has_value());

    constexpr uint64_t total_blocks = 20;
    for (uint64_t i = 0; i < total_blocks; ++i) {
        TEST_ASSERT(writer.write_batch(make_batch(i, 100, 0x01)));
    }
    writer.close(ClosureReason::Normal);

    auto segs = writer.segments();
    TEST_ASSERT(segs.size() >= 3);

    // Lê todos os blocos sequencialmente através de todos os segmentos
    uint64_t expected_seq = 0;
    uint64_t total_samples_verified = 0;

    for (const auto& seg : segs) {
        CaptureReader reader;
        TEST_ASSERT(reader.open(seg.file_path).has_value());

        auto batches = reader.read_all_batches();
        TEST_ASSERT(batches.has_value());

        for (const auto& b : *batches) {
            TEST_ASSERT(b.sequence_id == expected_seq);
            total_samples_verified += b.channels[0].size();
            ++expected_seq;
        }
        reader.close();
    }

    TEST_ASSERT(expected_seq == total_blocks);
    TEST_ASSERT(total_samples_verified == total_blocks * 100);

    for (const auto& s : segs) {
        safe_remove(s.file_path);
    }
    safe_remove(writer.manifest_path());
}

} // namespace

void test_session_manifest_checkpoints_do_not_collide() {
    const auto directory = test::temp_directory();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.min_disk_free_bytes = 0;
    RotatingCaptureWriter a, b;
    auto begin = [&](RotatingCaptureWriter& writer, const char* name) {
        return writer.open(directory / name, 50'000, 1, SampleStorageFormat::Float32_Volts, 50'000,
                           0, CaptureCreation::Exclusive, std::nullopt, policy);
    };
    auto manifest = [](const RotatingCaptureWriter& writer) {
        std::ifstream stream(writer.manifest_path(), std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(stream)), {});
        std::string error;
        const auto parsed = json11::Json::parse(data, error);
        TEST_ASSERT(error.empty());
        return parsed;
    };
    TEST_ASSERT(begin(a, "checkpoint_a.lsrec") && begin(b, "checkpoint_b.lsrec"));
    TEST_ASSERT(a.manifest_path() != b.manifest_path());
    TEST_ASSERT(a.write_batch(make_batch(0, 4, 1)) && b.write_batch(make_batch(0, 4, 1)));
    TEST_ASSERT(a.write_batch(make_batch(1, 4, 1)));
    const auto checkpoint = manifest(a);
    TEST_ASSERT(!checkpoint["final"].bool_value() && checkpoint["total_blocks"].string_value() == "1");
    TEST_ASSERT(checkpoint["segments"].array_items().size() == 1);
    TEST_ASSERT(b.close());
    TEST_ASSERT(manifest(b)["final"].bool_value());
    TEST_ASSERT(manifest(a) == checkpoint);
    TEST_ASSERT(a.close());
    TEST_ASSERT(manifest(a)["final"].bool_value() && manifest(a)["total_blocks"].string_value() == "2");

    RotatingCaptureWriter rejected;
    TEST_ASSERT(!begin(rejected, "checkpoint_a.lsrec"));
    TEST_ASSERT(manifest(a)["total_blocks"].string_value() == "2");
}

#ifdef _WIN32
void test_manifest_replacement_failure_keeps_checkpoint() {
    const auto directory = test::temp_directory();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.min_disk_free_bytes = 0;
    RotatingCaptureWriter writer;
    TEST_ASSERT(writer.open(directory / "locked.lsrec", 50'000, 1,
                           SampleStorageFormat::Float32_Volts, 50'000,
                           0, CaptureCreation::Exclusive, std::nullopt, policy));
    TEST_ASSERT(writer.write_batch(make_batch(0, 4, 1)));
    TEST_ASSERT(writer.write_batch(make_batch(1, 4, 1)));
    const auto path = writer.manifest_path();
    const auto read_checkpoint = [&] {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const auto checkpoint = read_checkpoint();
    TEST_ASSERT(!checkpoint.empty());

    // Omitting FILE_SHARE_DELETE makes the atomic replacement fail.
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    TEST_ASSERT(handle != INVALID_HANDLE_VALUE);
    const auto closed = writer.close();
    CloseHandle(handle);
    TEST_ASSERT(!closed && closed.error() == core::DeviceError::IoError);
    TEST_ASSERT(!writer.is_open() && read_checkpoint() == checkpoint);

    for (const auto* name : {"locked_part0001.lsrec", "locked_part0002.lsrec"}) {
        CaptureReader reader;
        TEST_ASSERT(reader.open(directory / name));
        TEST_ASSERT(reader.audit_integrity().status == CaptureIntegrityStatus::Complete);
    }
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        TEST_ASSERT(!entry.path().filename().string().starts_with(".librescope-output-"));
}
#endif

void test_disk_reserve_during_segment_switch() {
    const auto directory = test::temp_directory();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    policy.min_disk_free_bytes = 100;
    RotatingCaptureWriter writer;
    unsigned checks = 0;
    writer.set_disk_space_provider([&](const auto&) { return ++checks < 4 ? 200u : 50u; });
    const auto open = [&](const char* name) {
        return writer.open(directory / name, 50'000, 1, SampleStorageFormat::Float32_Volts, 50'000,
                           0, CaptureCreation::Exclusive, std::nullopt, policy);
    };
    TEST_ASSERT(open("reserve.lsrec"));
    TEST_ASSERT(writer.write_batch(make_batch(0, 4, 1)));
    const auto stopped = writer.write_batch(make_batch(1, 4, 1));
    TEST_ASSERT(!stopped && stopped.error() == core::DeviceError::DiskSpaceLow && checks == 4);
    TEST_ASSERT(!std::filesystem::exists(directory / "reserve_part0002.lsrec"));
    std::ifstream stream(writer.manifest_path(), std::ios::binary);
    const std::string data(std::istreambuf_iterator<char>(stream), {});
    std::string error;
    const auto manifest = json11::Json::parse(data, error);
    TEST_ASSERT(error.empty() && manifest["final"].bool_value());
    TEST_ASSERT(manifest["closure_reason"].string_value() == "DiskSpaceLow");
    TEST_ASSERT(manifest["total_segments"].int_value() == 1);

    policy.min_disk_free_bytes = 0;
    TEST_ASSERT(open("disabled.lsrec"));
    TEST_ASSERT(writer.write_batch(make_batch(0, 4, 1)));
    TEST_ASSERT(writer.write_batch(make_batch(1, 4, 1)));
    TEST_ASSERT(writer.close() && checks == 4);

    policy.min_disk_free_bytes = 100;
    bool probe_failed = false;
    writer.set_disk_space_provider([&](const auto&) -> std::optional<uint64_t> {
        if (probe_failed) return std::nullopt;
        return 200;
    });
    TEST_ASSERT(open("probe-failure.lsrec"));
    TEST_ASSERT(writer.write_batch(make_batch(0, 4, 1)));
    probe_failed = true;
    const auto failed = writer.write_batch(make_batch(1, 4, 1));
    TEST_ASSERT(!failed && failed.error() == core::DeviceError::IoError);
    TEST_ASSERT(!writer.is_open() && writer.segments().size() == 1);
    TEST_ASSERT(writer.segments().front().closure_reason == ClosureReason::IoError);
}

void test_rotation_counts_acquisition_error_as_one_gap() {
    const auto directory = test::temp_directory();
    RotationPolicy policy;
    policy.max_segment_bytes = 1;
    RotatingCaptureWriter writer;
    TEST_ASSERT(writer.open(directory / "rotation-acquisition-gap.lsrec", 50'000, 1,
                            SampleStorageFormat::Float32_Volts, 50'000,
                            0, CaptureCreation::Exclusive, std::nullopt, policy));
    TEST_ASSERT(writer.write_batch(make_batch(0, 4, 1), Flag_BufferOverrun));
    auto marked = make_batch(1, 4, 1);
    marked.has_discontinuity = true;
    TEST_ASSERT(writer.write_batch(marked, Flag_HardwareError));
    TEST_ASSERT(writer.close(ClosureReason::Normal));
    TEST_ASSERT(writer.telemetry().gap_count() == 2);
    const auto segments = writer.segments();
    TEST_ASSERT(segments.size() == 2);
    IndexedCaptureReader indexed;
    TEST_ASSERT(indexed.open_session(writer.manifest_path()));
    for (size_t i = 0; i < segments.size(); ++i) {
        TEST_ASSERT(segments[i].gaps == 1);
        CaptureReader reader;
        TEST_ASSERT(reader.open(segments[i].file_path));
        const auto batch = reader.read_next_block();
        TEST_ASSERT(batch && batch->has_gap_before() && batch->sample_count(0) == 4);
        const auto indexed_batch = indexed.read_block(i);
        TEST_ASSERT(indexed_batch && indexed_batch->has_gap_before() &&
                    indexed_batch->channels[0] == batch->channels[0]);
        const auto report = reader.audit_integrity();
        TEST_ASSERT(report.status == CaptureIntegrityStatus::RecordedGaps);
        TEST_ASSERT(report.gaps_detected == 1 && report.trailer_overruns == (i == 0 ? 1 : 0));
    }
}

int main(int argc, char** argv) {
    const bool adjacent_gaps = argc == 3 && std::string_view(argv[2]) == "--adjacent-gaps";
    if (argc == 2 || adjacent_gaps) {
        RotationPolicy policy;
        policy.max_segment_bytes = 1;
        RotatingCaptureWriter writer;
        if (!writer.open(argv[1], 50'000, 1, SampleStorageFormat::Float32_Volts, 50'000,
                         0, CaptureCreation::Exclusive, std::nullopt, policy)) return 1;
        for (const auto sequence : {0u, 2u, adjacent_gaps ? 4u : 3u}) {
            auto batch = make_batch(sequence, adjacent_gaps ? 1 : 4, 1);
            if (sequence == 3) batch.host_timestamp_ns = 1'020'030'000ULL;
            if (!writer.write_batch(batch)) return 1;
        }
        return writer.close(ClosureReason::Normal) ? 0 : 1;
    }
    std::cout << "=== TestCaptureRotation (G16) ===\n";
    run_test("test_rotation_counts_acquisition_error_as_one_gap", test_rotation_counts_acquisition_error_as_one_gap);
    run_test("test_session_manifest_checkpoints_do_not_collide", test_session_manifest_checkpoints_do_not_collide);
#ifdef _WIN32
    run_test("test_manifest_replacement_failure_keeps_checkpoint", test_manifest_replacement_failure_keeps_checkpoint);
#endif
    run_test("test_rotation_by_size", test_rotation_by_size);
    run_test("test_rotation_preserves_raw_transforms", test_rotation_preserves_raw_transforms);
    run_test("test_manifest_rejects_a_segment_from_another_session", test_manifest_rejects_a_segment_from_another_session);
    run_test("test_rotation_by_duration", test_rotation_by_duration);
    run_test("test_manifest_generation_and_validation", test_manifest_generation_and_validation);
    run_test("test_low_disk_space_clean_stop", test_low_disk_space_clean_stop);
    run_test("test_disk_reserve_during_segment_switch", test_disk_reserve_during_segment_switch);
    run_test("test_adjacent_segments_data_continuity", test_adjacent_segments_data_continuity);

    std::cout << "\nResultado: " << passed_tests << "/" << total_tests << " testes passaram com sucesso.\n";
    return (passed_tests == total_tests) ? 0 : 1;
}
