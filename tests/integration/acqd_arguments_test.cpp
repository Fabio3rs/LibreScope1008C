#include <gtest/gtest.h>

#include "hantek/recording/capture_format.hpp"
#include "hantek/service/usb_calibration.hpp"
#include "support/process_runner.hpp"
#include "support/temp_directory.hpp"
#include "vendor/json11/json11.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

hantek::test::ProcessResult run_acqd(const std::filesystem::path& cwd,
                                     std::vector<std::string> args,
                                     std::chrono::milliseconds timeout = std::chrono::milliseconds(10000)) {
    args.insert(args.begin(), LIBRESCOPE_TEST_ACQD_PATH);
    return hantek::test::run_process({
        .args = std::move(args),
        .working_dir = cwd,
        .timeout = timeout,
    });
}

std::vector<uint8_t> read_bytes(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

void write_bytes(const std::filesystem::path& p, const std::vector<uint8_t>& data) {
    std::ofstream os(p, std::ios::binary | std::ios::trunc);
    os.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

void write_str(const std::filesystem::path& p, std::string_view data) {
    std::ofstream os(p, std::ios::binary | std::ios::trunc);
    os.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string read_str(const std::filesystem::path& p) {
    std::ifstream is(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
}

uint32_t read_u32_le(const std::vector<uint8_t>& b, std::size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + off, sizeof(v));
    return v;
}

void write_u32_le(std::vector<uint8_t>& b, std::size_t off, uint32_t v) {
    std::memcpy(b.data() + off, &v, sizeof(v));
}

void write_u64_le(std::vector<uint8_t>& b, std::size_t off, uint64_t v) {
    std::memcpy(b.data() + off, &v, sizeof(v));
}

json11::Json parse_json(const std::string& text) {
    std::string err;
    auto j = json11::Json::parse(text, err);
    EXPECT_TRUE(err.empty()) << err << "\n" << text;
    return j;
}

std::vector<std::string> split_lines_strip_crlf(std::string_view s) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= s.size()) {
        const auto pos = s.find('\n', start);
        std::string_view line = (pos == std::string_view::npos)
            ? s.substr(start)
            : s.substr(start, pos - start);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        lines.emplace_back(line);
        if (pos == std::string_view::npos) {
            break;
        }
        start = pos + 1;
    }
    return lines;
}

// Fixture offsets pin the on-disk layout independently of the reader's structs.
constexpr int LEGACY_FILE_HEADER_BYTES = 64;
constexpr int BLOCK_HEADER_BYTES = 36;
constexpr int BLOCK_PAYLOAD_LENGTH_OFFSET_BYTES = 24;

void refresh_block_crc(std::vector<uint8_t>& data, std::size_t offset) {
    constexpr int BLOCK_CRC_OFFSET_BYTES = 32;
    const uint32_t size = read_u32_le(data, offset + BLOCK_PAYLOAD_LENGTH_OFFSET_BYTES);
    const uint32_t c1 = hantek::recording::Crc32::calculate({data.data() + offset, BLOCK_CRC_OFFSET_BYTES});
    const uint32_t crc = hantek::recording::Crc32::calculate({data.data() + offset + BLOCK_HEADER_BYTES, size}, ~c1);
    write_u32_le(data, offset + BLOCK_CRC_OFFSET_BYTES, crc);
}

std::vector<std::string> dir_filenames(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
        names.push_back(e.path().filename().string());
    }
    return names;
}

TEST(AcqdArgumentsTest, SingleShotFlushIntervalAndInvert) {
    test::TempDirectory tmp("acqd_args_single");
    const auto& dir = tmp.path();
    const auto single = dir / "single.lsrec";

    auto res = run_acqd(dir, {"--device", "sim", "--mode", "triggered", "--single", "--channels", "1",
                              "--output", single.string(), "--verify", "--flush-ms", "60000"});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;

    auto audit = run_acqd(dir, {"--audit", single.string()});
    ASSERT_TRUE(audit.ok()) << audit.stderr_bytes;
    auto audit_json = parse_json(audit.stdout_bytes);
    EXPECT_EQ(audit_json["status"].string_value(), "Complete");
    EXPECT_EQ(audit_json["closure_reason"].string_value(), "SingleCompleted");
    EXPECT_EQ(audit_json["trailer_total_blocks"].string_value(), "1");
    std::filesystem::remove(single);

    for (const char* value : {"0", "60001", "-1", "abc"}) {
        res = run_acqd(dir, {"--output", single.string(), "--flush-ms", value});
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_NE(res.stderr_bytes.find("--flush-ms"), std::string::npos);
        EXPECT_FALSE(std::filesystem::exists(single));
    }
    for (const char* value : {"0", "86401", "-1", "abc"}) {
        res = run_acqd(dir, {"--output", single.string(), "--status-interval", value});
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_NE(res.stderr_bytes.find("--status-interval"), std::string::npos);
        EXPECT_FALSE(std::filesystem::exists(single));
    }

    res = run_acqd(dir, {"--device", "sim", "--channels", "1", "--duration", "2.5",
                         "--status-interval", "1", "--output", single.string()});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    int status_count = 0;
    for (const auto& line : split_lines_strip_crlf(res.stdout_bytes)) {
        if (line.find("Fila pico:") != std::string::npos) {
            ++status_count;
            EXPECT_EQ(line.find('\r'), std::string::npos) << line;
        }
    }
    EXPECT_EQ(status_count, 2) << res.stdout_bytes;
    std::filesystem::remove(single);

    for (const auto& [backend, mode] : std::vector<std::pair<std::string, std::string>>{
             {"sim", "roll"}, {"usb", "roll"}, {"usb", "scan"}}) {
        res = run_acqd(dir, {"--device", backend, "--mode", mode, "--single", "--output", single.string()});
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_NE(res.stderr_bytes.find("--single requer --mode triggered"), std::string::npos);
        EXPECT_FALSE(std::filesystem::exists(single));
    }

    constexpr int INVERSION_CAPTURE_SAMPLES = 16;
    std::array<std::array<float, INVERSION_CAPTURE_SAMPLES>, 2> waveforms{};
    for (int idx = 0; idx < 2; ++idx) {
        const auto capture = dir / (idx == 0 ? "normal-volts.lsrec" : "inverted-volts.lsrec");
        std::vector<std::string> args = {"--device", "sim", "--channels", "1", "--samples", "16",
                                         "--output", capture.string(), "--verify"};
        if (idx == 1) {
            args.push_back("--invert");
            args.push_back("1");
        }
        res = run_acqd(dir, std::move(args));
        ASSERT_TRUE(res.ok()) << res.stderr_bytes;
        const auto bytes = read_bytes(capture);
        ASSERT_GE(bytes.size(), 64U + 36U + 16U * sizeof(float));
        std::memcpy(waveforms[idx].data(), bytes.data() + LEGACY_FILE_HEADER_BYTES + BLOCK_HEADER_BYTES,
                    INVERSION_CAPTURE_SAMPLES * sizeof(float));
        std::filesystem::remove(capture);
    }
    bool any_nonzero = false;
    for (int i = 0; i < INVERSION_CAPTURE_SAMPLES; ++i) {
        if (waveforms[0][i] != 0.0F) {
            any_nonzero = true;
        }
        EXPECT_FLOAT_EQ(waveforms[1][i], -waveforms[0][i]);
    }
    EXPECT_TRUE(any_nonzero);
}

TEST(AcqdArgumentsTest, CalibratedTriggerUsesEffectiveRangeBeforeOpeningRecording) {
    constexpr float PROFILE_ZERO_COUNTS = 1977.0F;
    test::TempDirectory tmp("acqd_calibrated_trigger");
    const auto& dir = tmp.path();
    const auto profile_file = dir / "zero.json";
    hantek::calibration::UsbProfile profile;
    profile.device_id = "serial:test";
    for (auto& range : profile.zero) range.fill(PROFILE_ZERO_COUNTS);
    for (auto& range : profile.gain) range.fill(1.0F);
    ASSERT_TRUE(hantek::service::write_usb_calibration(profile_file, profile));
    const auto rejected = run_acqd(dir, {"--device", "usb", "--usb-calibration", "zero.json",
        "--channel-mask", "1", "--trigger-level", "-20", "--output", "rejected.lsrec"});
    EXPECT_FALSE(rejected.ok());
    EXPECT_NE(rejected.stderr_bytes.find("--trigger-level fora da faixa"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(dir / "rejected.lsrec"));
    const auto valid = run_acqd(dir, {"--describe-rate", "--device", "usb", "--usb-calibration", "zero.json",
        "--channel-mask", "1", "--trigger-level", "21"});
    EXPECT_TRUE(valid.ok()) << valid.stderr_bytes;
}

TEST(AcqdArgumentsTest, DescribeRateAndInvalidArguments) {
    test::TempDirectory tmp("acqd_args_rate");
    const auto& dir = tmp.path();
    const auto sentinel = dir / "protected.lsrec";
    write_str(sentinel, "keep existing recording");

    struct RateCase {
        std::vector<std::string> args;
        int index;
        double per_channel;
        std::string agg_key;
        double agg_val;
        int row_words;
        bool has_window;
        int win_words;
        int win_samples;
        int win_trailing;
    };

    const std::vector<RateCase> cases = {
        {{"--device", "usb", "--rate", "0", "--channel-mask", "31"},
         0, 400000.0, "window_aggregate_samples_per_second", 2400000.0, 6, true, 4000, 666, 4},
        {{"--device", "usb", "--rate", "4", "--channels", "5"},
         4, 12500.0, "window_aggregate_samples_per_second", 75000.0, 6, true, 3750, 625, 0},
        {{"--device", "usb", "--mode", "roll", "--channels", "3"},
         10, 802.0 / 5.0, "aggregate_words_per_second", 802.0, 5, false, 0, 0, 0},
        {{"--device", "usb", "--mode", "scan", "--channels", "8"},
         10, 100.0, "aggregate_words_per_second", 800.0, 8, false, 0, 0, 0},
        {{"--device", "sim", "--channels", "8"},
         3, 200000.0, "", 0.0, -1, false, 0, 0, 0},
    };

    for (const auto& c : cases) {
        std::vector<std::string> args = {"--describe-rate", "--overwrite", "--output", sentinel.string()};
        args.insert(args.end(), c.args.begin(), c.args.end());
        auto query = run_acqd(dir, std::move(args));
        ASSERT_TRUE(query.ok()) << query.stderr_bytes;
        auto rate = parse_json(query.stdout_bytes);
        EXPECT_EQ(rate["rate_index"].int_value(), c.index);
        EXPECT_NEAR(rate["channel_rate_hz"].number_value(), c.per_channel, 1e-9);
        if (!c.agg_key.empty()) {
            EXPECT_DOUBLE_EQ(rate[c.agg_key].number_value(), c.agg_val);
        }
        if (c.row_words >= 0) {
            EXPECT_EQ(rate["wire_words_per_row"].int_value(), c.row_words);
        } else {
            EXPECT_TRUE(rate["wire_words_per_row"].is_null());
        }
        if (c.has_window) {
            EXPECT_EQ(rate["nominal_timing_window_words"].int_value(), c.win_words);
            EXPECT_EQ(rate["nominal_timing_window_samples_per_channel"].int_value(), c.win_samples);
            EXPECT_EQ(rate["nominal_timing_window_trailing_words"].int_value(), c.win_trailing);
            EXPECT_DOUBLE_EQ(rate["nominal_timing_window_duration_seconds"].number_value(),
                             static_cast<double>(c.win_words) / c.agg_val);
        } else {
            EXPECT_TRUE(rate["nominal_timing_window_words"].is_null());
        }
        EXPECT_EQ(!rate["note"].is_null(), c.index == 0);
    }

    EXPECT_EQ(dir_filenames(dir), std::vector<std::string>{"protected.lsrec"});
    EXPECT_EQ(read_str(sentinel), "keep existing recording");

    std::vector<std::vector<std::string>> errors;
    for (const char *v : {"nan", "inf", "-1", "1second", "1e99999", ""}) {
        errors.push_back({"--duration", v});
    }
    for (const char *v : {"-1", "12.3", "2abc", "18446744073709551616"}) {
        errors.push_back({"--samples", v});
    }
    for (const char *v : {"0", "9", "-2", "2foo", "1.5"}) {
        errors.push_back({"--channels", v});
    }
    for (const char *v : {"0", "1", "4097", "-8", "8x", ""}) {
        errors.push_back({"--queue-blocks", v});
    }

    const std::vector<std::vector<std::string>> fixed_errors = {
        {"--rate", "-1"}, {"--rate", "1000"}, {"--rate", "2x"},
        {"--range", "1=2.5V"}, {"--device", "usb", "--range", "0=20V"},
        {"--trigger-level", "0"}, {"--device", "usb", "--trigger-level", "nan"},
        {"--device", "usb", "--trigger-level", "+-1"}, {"--device", "usb", "--trigger-level", "1V"},
        {"--device", "usb", "--mode", "roll", "--trigger-level", "0"},
        {"--device", "usb", "--trigger-channel", "2", "--range", "2=400mV", "--trigger-level", "-0.5"},
        {"--device", "usb", "--range", "1=5V"}, {"--device", "usb", "--channels", "1", "--range", "2=400mV"},
        {"--mode", "scan"}, {"--rate", "10"},
        {"--device", "sim", "--mode", "roll", "--usb-timing"},
        {"--device", "usb", "--mode", "roll", "--rate", "0"},
        {"--device", "usb", "--mode", "scan", "--rate", "9"},
        {"--device", "usb", "--mode", "triggered", "--rate", "10"},
        {"--device", "usb", "--trigger", "invalid"}, {"--trigger", "normal"},
        {"--device", "usb", "--sim-ch1-hz", "1000"},
        {"--device", "sim", "--sim-ch1-hz", "1e9"},
        {"--device", "usb", "--trigger-edge", "both"}, {"--trigger-edge", "rising"},
        {"--trigger-channel", "1"}, {"--device", "usb", "--trigger-channel", "0"},
        {"--device", "usb", "--trigger-channel", "9"}, {"--device", "usb", "--channel-mask", "9", "--trigger-channel", "2"},
        {"--device", "usb", "--mode", "roll", "--rate", "10", "--trigger-edge", "falling"},
        {"--channel-mask", "0"}, {"--channel-mask", "256"}, {"--channel-mask", "1.5"},
        {"--channel-mask", "2", "--channels", "1"}, {"--channels", "1", "--channel-mask", "2"},
        {"--pre-trigger", "0"}, {"--device", "usb", "--pre-trigger", "101"},
        {"--device", "usb", "--rate", "0", "--pre-trigger", "25"},
        {"--device", "usb", "--mode", "scan", "--pre-trigger", "50"},
        {"--device", "usb", "--mode", "scan", "--trigger", "normal"},
        {"--mode", "mystery"}, {"--device", "external"}, {"--storage", "int8"},
        {"--wrong"}, {"unexpected"}, {"--output", ""}, {"--output", "--verify"},
        {"--duration", "--verify"}, {"--device", "sim", "--storage", "raw"},
    };
    errors.insert(errors.end(), fixed_errors.begin(), fixed_errors.end());
    for (const char* opt : {"--device", "--output", "--duration", "--samples", "--channels",
                            "--rate", "--mode", "--storage", "--trigger", "--pre-trigger",
                            "--trigger-edge", "--trigger-channel"}) {
        errors.push_back({opt});
    }

    for (const auto& invalid : errors) {
        std::vector<std::string> args = {"--output", sentinel.string()};
        args.insert(args.end(), invalid.begin(), invalid.end());
        auto res = run_acqd(dir, std::move(args));
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_FALSE(res.stderr_bytes.empty());
        EXPECT_EQ(res.stdout_bytes.find("Backend:"), std::string::npos);
        EXPECT_EQ(read_str(sentinel), "keep existing recording");
        EXPECT_EQ(dir_filenames(dir), std::vector<std::string>{"protected.lsrec"});
    }

    for (const auto& invalid : std::vector<std::vector<std::string>>{
             {"--calibraton"}, {"--calibration", "--output", sentinel.string()}}) {
        std::vector<std::string> args = {"--inspect-usb"};
        args.insert(args.end(), invalid.begin(), invalid.end());
        auto res = run_acqd(dir, std::move(args));
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_EQ(res.stderr_bytes.rfind("Uso: --inspect-usb", 0), 0U);
        EXPECT_TRUE(res.stdout_bytes.empty());
        EXPECT_EQ(dir_filenames(dir), std::vector<std::string>{"protected.lsrec"});
    }
}

TEST(AcqdArgumentsTest, ScopeCsvInspectAndConvert) {
    test::TempDirectory tmp("acqd_args_csv");
    const auto& dir = tmp.path();

    const auto scope_csv = dir / std::filesystem::path(u8"scope-\u03a9.csv");
    const std::string valid_scope_csv =
        "#CLOCK=0.0005\r\n#SIZE=2\r\n#PROBE=0\r\n#VOLTDIV=6\r\n-1,0,0\r\n2,0,0\r\n";
    write_str(scope_csv, valid_scope_csv);

    auto res = run_acqd(dir, {"--inspect-scope-csv", scope_csv.string()});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    auto info = parse_json(res.stdout_bytes);
    EXPECT_EQ(info["format"].string_value(), "scope_csv");
    EXPECT_DOUBLE_EQ(info["clock_setting_seconds_per_division"].number_value(), 0.0005);
    EXPECT_TRUE(info["sample_rate_hz"].is_null());
    EXPECT_EQ(info["probe_index"].int_value(), 0);
    EXPECT_EQ(info["volt_div_index"].int_value(), 6);
    EXPECT_EQ(info["samples"].string_value(), "2");
    EXPECT_DOUBLE_EQ(info["minimum_volts"].number_value(), -1.0);
    EXPECT_DOUBLE_EQ(info["maximum_volts"].number_value(), 2.0);
    const std::string original_report = res.stdout_bytes;

    const auto compatible_csv = dir / std::filesystem::path(u8"compativel-\u03a9.csv");
    res = run_acqd(dir, {"--convert-scope-csv", scope_csv.string(), compatible_csv.string()});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    const std::string compatible_bytes = "#CLOCK=0.0005\r\n#SIZE=2\r\n-1,#PROBE=0\r\n2,#VOLTDIV=6\r\n";
    EXPECT_EQ(read_str(compatible_csv), compatible_bytes);
    EXPECT_EQ(read_str(scope_csv), valid_scope_csv);

    res = run_acqd(dir, {"--inspect-scope-csv", compatible_csv.string()});
    EXPECT_TRUE(res.ok());
    EXPECT_EQ(res.stdout_bytes, original_report);

    res = run_acqd(dir, {"--convert-scope-csv", scope_csv.string(), compatible_csv.string()});
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_EQ(read_str(compatible_csv), compatible_bytes);

    auto replace_once = [](std::string s, std::string_view from, std::string_view to) {
        const auto pos = s.find(from);
        if (pos != std::string::npos) {
            s.replace(pos, from.size(), to);
        }
        return s;
    };

    write_str(scope_csv, replace_once(replace_once(valid_scope_csv, "#SIZE=2", "#SIZE=1"), "2,0,0\r\n", ""));
    const auto rejected_csv = dir / "not-created.csv";
    res = run_acqd(dir, {"--convert-scope-csv", scope_csv.string(), rejected_csv.string()});
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_NE(res.stderr_bytes.find("duas ou mais"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(rejected_csv));

    for (const auto& normal : {valid_scope_csv, compatible_bytes}) {
        write_str(scope_csv, replace_once(normal, "#VOLTDIV=6", "#VOLTDIV=0"));
        res = run_acqd(dir, {"--convert-scope-csv", scope_csv.string(), rejected_csv.string()});
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_NE(res.stderr_bytes.find("faixa de representacao"), std::string::npos);
        EXPECT_FALSE(std::filesystem::exists(rejected_csv));
        EXPECT_EQ(run_acqd(dir, {"--inspect-scope-csv", scope_csv.string()}).exit_code, 0);
    }

    write_str(scope_csv, replace_once(valid_scope_csv, "0.0005", "0.00055"));
    res = run_acqd(dir, {"--convert-scope-csv", scope_csv.string(), rejected_csv.string()});
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_NE(res.stderr_bytes.find("tabela de bases de tempo"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(rejected_csv));
    EXPECT_EQ(run_acqd(dir, {"--inspect-scope-csv", scope_csv.string()}).exit_code, 0);

    for (const auto& [old_s, new_s, diag] : std::vector<std::tuple<std::string, std::string, std::string>>{
             {"#SIZE=2", "#SIZE=3", "difere de #SIZE"},
             {"#SIZE=2", "#SIZE=1", "difere de #SIZE"},
             {"#CLOCK=0.0005", "#CLOCK=nan", "Cabecalho CSV"},
             {"2,0,0", "inf,0,0", "Amostra CSV"},
         }) {
        write_str(scope_csv, replace_once(valid_scope_csv, old_s, new_s));
        res = run_acqd(dir, {"--inspect-scope-csv", scope_csv.string()});
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_TRUE(res.stdout_bytes.empty());
        EXPECT_NE(res.stderr_bytes.find(diag), std::string::npos);
        res = run_acqd(dir, {"--convert-scope-csv", scope_csv.string(), rejected_csv.string()});
        EXPECT_EQ(res.exit_code, 1);
        EXPECT_FALSE(std::filesystem::exists(rejected_csv));
    }
}

TEST(AcqdArgumentsTest, RotationCheckpointAndTimedManifest) {
    test::TempDirectory tmp("acqd_args_rot");
    const auto& dir = tmp.path();

    const auto sparse = dir / "sparse.lsrec";
    auto res = run_acqd(dir, {"--channel-mask", "138", "--samples", "7", "--duration", "0",
                              "--verify", "--output", sparse.string()});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    EXPECT_NE(res.stdout_bytes.find("Amostras por canal: 7"), std::string::npos);
    const auto sparse_bytes = read_bytes(sparse);
    ASSERT_EQ(sparse_bytes.size(), 64U + 36U + 7U * 3U * 4U + 64U);
    EXPECT_EQ(sparse_bytes[32], 138);
    EXPECT_EQ(sparse_bytes[64 + 28], 138);
    EXPECT_EQ(sparse_bytes[34], 3);
    EXPECT_EQ(read_u32_le(sparse_bytes, 64 + 20), 7U);
    EXPECT_EQ(read_u32_le(sparse_bytes, 64 + 24), 7U * 3U * 4U);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(sparse_bytes.data() + sparse_bytes.size() - 64), 8),
              std::string_view("LSEND01\0", 8));

    for (const auto& [points, blocks] : std::vector<std::pair<int, int>>{{4000, 1}, {4001, 2}}) {
        const auto p = dir / ("limit-" + std::to_string(points) + ".lsrec");
        res = run_acqd(dir, {"--samples", std::to_string(points), "--channels", "1", "--duration", "0",
                             "--verify", "--output", p.string()});
        ASSERT_TRUE(res.ok());
        EXPECT_NE(res.stdout_bytes.find("[VALIDACAO OK]"), std::string::npos);
        EXPECT_EQ(std::filesystem::file_size(p), static_cast<uintmax_t>(64 + blocks * 36 + points * 4 + 64));
    }

    const auto rotated = dir / std::filesystem::path(u8"rota\u00e7\u00e3o-\u6ce2\u5f62.lsrec");
    res = run_acqd(dir, {"--channels", "1", "--samples", "8001", "--rotate-bytes", "1",
                         "--output", rotated.string(), "--verify", "--sync-on-close"});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    auto manifest_path = rotated;
    manifest_path.replace_extension(".lsrec.manifest.json");
    auto manifest = parse_json(read_str(manifest_path));
    EXPECT_TRUE(manifest["final"].bool_value());
    EXPECT_EQ(manifest["total_blocks"].string_value(), "3");
    EXPECT_EQ(manifest["total_samples_per_channel"].string_value(), "8001");
    EXPECT_FALSE(std::filesystem::exists(rotated));
    const auto& segs = manifest["segments"].array_items();
    ASSERT_EQ(segs.size(), 3U);
    for (std::size_t i = 0; i < segs.size(); ++i) {
        const auto seg_path = dir / std::filesystem::path(reinterpret_cast<const char8_t*>(
            segs[i]["file_name"].string_value().c_str()));
        EXPECT_EQ(segs[i]["first_sequence"].string_value(), std::to_string(i));
        EXPECT_EQ(segs[i]["last_sequence"].string_value(), std::to_string(i));
        auto ver = run_acqd(dir, {"--verify-file", seg_path.string(), "--expect-blocks", "1"});
        EXPECT_TRUE(ver.ok());
    }

    const auto interrupted = dir / "interrupted.lsrec";
    const auto checkpoint = dir / "interrupted.lsrec.manifest.json";
    const auto second = dir / "interrupted_part0002.lsrec";
    auto child = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--device", "sim", "--channels", "1", "--duration", "0",
                 "--rotate-bytes", "1", "--output", interrupted.string()},
        .working_dir = dir,
        .capture_output = false,
    });
    ASSERT_TRUE(child.has_value()) << child.error();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!(std::filesystem::exists(checkpoint) && std::filesystem::exists(second))) {
        ASSERT_TRUE(child->is_running());
        ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "No rotation checkpoint";
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    child->kill();
    const auto child_res = child->wait(std::chrono::seconds(5));
    EXPECT_NE(child_res.exit_code, 0);

    auto partial = parse_json(read_str(checkpoint));
    EXPECT_FALSE(partial["final"].bool_value());
    EXPECT_EQ(partial["closure_reason"].string_value(), "Interrupted");
    for (const auto& seg : partial["segments"].array_items()) {
        const auto seg_path = dir / seg["file_name"].string_value();
        auto audit = run_acqd(dir, {"--audit", seg_path.string()});
        ASSERT_TRUE(audit.ok()) << audit.stderr_bytes;
        auto aj = parse_json(audit.stdout_bytes);
        EXPECT_EQ(aj["status"].string_value(), "Complete");
        EXPECT_EQ(aj["first_verified_sequence"].string_value(), seg["first_sequence"].string_value());
        EXPECT_EQ(aj["last_verified_sequence"].string_value(), seg["last_sequence"].string_value());
    }

    const auto timed = dir / "timed.lsrec";
    res = run_acqd(dir, {"--device", "sim", "--channels", "1", "--duration", "2",
                         "--rotate-seconds", "1", "--output", timed.string(), "--verify"});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    auto timed_manifest = parse_json(read_str(dir / "timed.lsrec.manifest.json"));
    EXPECT_TRUE(timed_manifest["final"].bool_value());
    EXPECT_GE(timed_manifest["total_segments"].int_value(), 2);

    const auto reserved = dir / "reserved.lsrec";
    res = run_acqd(dir, {"--device", "sim", "--samples", "1", "--disk-reserve-bytes",
                         "18446744073709551615", "--output", reserved.string()});
    EXPECT_NE(res.exit_code, 0);
    EXPECT_NE(res.stderr_bytes.find("Espaco livre abaixo da reserva"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(reserved));
    EXPECT_FALSE(std::filesystem::exists(dir / "reserved.lsrec.manifest.json"));

    res = run_acqd(dir, {"--device", "sim", "--samples", "1", "--disk-reserve-bytes", "0",
                         "--output", reserved.string(), "--verify"});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    EXPECT_TRUE(std::filesystem::exists(reserved));
}

TEST(AcqdArgumentsTest, VerificationContentionAndGapScanning) {
    test::TempDirectory tmp("acqd_args_scan");
    const auto& dir = tmp.path();
    const auto output = dir / std::filesystem::path(u8"valid-\u03a9.lsrec");
    const auto sentinel = dir / "sentinel.lsrec";
    write_str(sentinel, "keep");

    auto res = run_acqd(dir, {"--device", "sim", "--duration", "0", "--channels", "8", "--rate", "0",
                              "--mode", "triggered", "--storage", "volts", "--samples", "1",
                              "--output", output.string(), "--verify"});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    const auto original = read_bytes(output);

    res = run_acqd(dir, {"--output", output.string(), "--samples", "3"});
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_NE(res.stderr_bytes.find("--overwrite"), std::string::npos);
    EXPECT_EQ(read_bytes(output), original);

    res = run_acqd(dir, {"--output", sentinel.string(), "--samples", "3", "--overwrite", "--verify"});
    EXPECT_TRUE(res.ok());

    const auto contested = dir / "concurrent.lsrec";
    auto p1 = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--output", contested.string(), "--channels", "1", "--samples", "3", "--verify"},
        .working_dir = dir,
    });
    auto p2 = hantek::test::ChildProcess::start({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--output", contested.string(), "--channels", "2", "--samples", "3", "--verify"},
        .working_dir = dir,
    });
    ASSERT_TRUE(p1.has_value() && p2.has_value());
    constexpr auto CONTESTED_CAPTURE_TIMEOUT = std::chrono::seconds(5);
    auto r1 = p1->wait(CONTESTED_CAPTURE_TIMEOUT);
    auto r2 = p2->wait(CONTESTED_CAPTURE_TIMEOUT);
    std::vector<int> codes = {r1.exit_code, r2.exit_code};
    std::vector<int> sorted = codes;
    std::ranges::sort(sorted);
    EXPECT_EQ(sorted, (std::vector<int>{0, 1}));
    const int winner = (codes[0] == 0) ? 1 : 2;
    EXPECT_EQ(read_bytes(contested)[34], static_cast<uint8_t>(winner));
    EXPECT_TRUE(run_acqd(dir, {"--verify-file", contested.string(), "--expect-blocks", "1"}).ok());

    const auto damaged = dir / "truncated.lsrec";
    write_bytes(damaged, std::vector<uint8_t>(original.begin(), original.begin() + LEGACY_FILE_HEADER_BYTES));
    auto inspected = run_acqd(dir, {"--inspect-file", damaged.string()});
    ASSERT_TRUE(inspected.ok());
    auto meta = parse_json(inspected.stdout_bytes);
    EXPECT_GT(meta["channel_rate_hz"].number_value(), 0.0);
    EXPECT_EQ(meta["channel_mask"].int_value(), 255);
    EXPECT_EQ(meta["storage"].string_value(), "volts");
    EXPECT_TRUE(meta["channel_ranges"].is_null());
    EXPECT_EQ(meta["first_sequence"].string_value(), "0");

    constexpr int FILE_SAMPLE_FORMAT_OFFSET_BYTES = 33;
    constexpr int FILE_EXTENSION_FLAGS_OFFSET_BYTES = 35;
    constexpr int FILE_CHANNEL_RANGES_OFFSET_BYTES = 52;
    constexpr int FILE_HEADER_CRC_OFFSET_BYTES = 60;
    auto raw_header = std::vector<uint8_t>(original.begin(), original.begin() + LEGACY_FILE_HEADER_BYTES);
    raw_header[FILE_SAMPLE_FORMAT_OFFSET_BYTES] = 1;
    const auto raw_path = dir / "raw-header.lsrec";
    for (const auto& [has_ranges, conv] : std::vector<std::pair<bool, std::string>>{
             {false, "legacy_nominal_20v"}, {true, "nominal_channel_ranges"}}) {
        if (has_ranges) {
            raw_header[FILE_EXTENSION_FLAGS_OFFSET_BYTES] |= 4;
            std::fill(raw_header.begin() + FILE_CHANNEL_RANGES_OFFSET_BYTES,
                      raw_header.begin() + FILE_HEADER_CRC_OFFSET_BYTES, uint8_t{3});
        }
        const uint32_t hcrc = hantek::recording::Crc32::calculate({raw_header.data(), FILE_HEADER_CRC_OFFSET_BYTES});
        write_u32_le(raw_header, FILE_HEADER_CRC_OFFSET_BYTES, hcrc);
        write_bytes(raw_path, raw_header);
        auto raw_info = parse_json(run_acqd(dir, {"--inspect-file", raw_path.string()}).stdout_bytes);
        EXPECT_EQ(raw_info["storage"].string_value(), "raw");
        EXPECT_EQ(raw_info["raw_conversion"].string_value(), conv);
    }

    const auto multi_path = dir / "multi.lsrec";
    res = run_acqd(dir, {"--mode", "roll", "--samples", "3001", "--duration", "0",
                         "--output", multi_path.string(), "--verify", "--no-trailer"});
    ASSERT_TRUE(res.ok()) << res.stderr_bytes;
    const auto multi = read_bytes(multi_path);
    std::vector<std::size_t> offsets;
    for (std::size_t pos = LEGACY_FILE_HEADER_BYTES; pos < multi.size();) {
        offsets.push_back(pos);
        pos += BLOCK_HEADER_BYTES + read_u32_le(multi, pos + BLOCK_PAYLOAD_LENGTH_OFFSET_BYTES);
    }
    ASSERT_GE(offsets.size(), 3U);

    auto scan = [&](const std::vector<uint8_t>& data) {
        write_bytes(damaged, data);
        auto s = run_acqd(dir, {"--scan-gaps", damaged.string()});
        EXPECT_TRUE(s.ok()) << s.stderr_bytes;
        EXPECT_EQ(read_bytes(damaged), data);
        std::vector<json11::Json> events;
        for (const auto& line : split_lines_strip_crlf(s.stdout_bytes)) {
            if (!line.empty()) {
                events.push_back(parse_json(line));
            }
        }
        return events;
    };

    auto summary_only = scan(multi);
    ASSERT_EQ(summary_only.size(), 1U);
    EXPECT_EQ(summary_only[0]["event"].string_value(), "summary");
    EXPECT_EQ(summary_only[0]["readable_blocks"].string_value(), std::to_string(offsets.size()));
    EXPECT_EQ(summary_only[0]["gap_regions"].string_value(), "0");

    auto stamps = multi;
    const uint64_t base_ns = 1'760'000'000'000'000'001ULL;
    constexpr int BLOCK_TIMESTAMP_OFFSET_BYTES = 12;
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        write_u64_le(stamps, offsets[i] + BLOCK_TIMESTAMP_OFFSET_BYTES, base_ns + i);
        refresh_block_crc(stamps, offsets[i]);
    }
    auto bad = stamps;
    bad[offsets[0] + BLOCK_HEADER_BYTES] ^= 1;
    bad[offsets[1] + BLOCK_HEADER_BYTES] ^= 1;
    bad[offsets.back() + BLOCK_HEADER_BYTES] ^= 1;
    auto ev = scan(bad);
    ASSERT_EQ(ev.size(), 3U);
    EXPECT_EQ(ev[0]["expected_sequence"].string_value(), "0");
    EXPECT_EQ(ev[0]["resumed_sequence"].string_value(), "2");
    EXPECT_EQ(ev[1]["begin_offset"].string_value(), std::to_string(offsets.back()));
    EXPECT_TRUE(ev[1]["resumed_sequence"].is_null());
    EXPECT_EQ(ev[2]["gap_regions"].string_value(), "2");

    auto flagged = multi;
    constexpr int BLOCK_FLAGS_OFFSET_BYTES = 29;
    flagged[offsets[0] + BLOCK_FLAGS_OFFSET_BYTES] |= 0x0a;
    flagged[offsets[1] + BLOCK_FLAGS_OFFSET_BYTES] |= 0x06;
    refresh_block_crc(flagged, offsets[0]);
    refresh_block_crc(flagged, offsets[1]);
    write_bytes(damaged, flagged);
    res = run_acqd(dir, {"--verify-file", damaged.string()});
    EXPECT_EQ(res.exit_code, 1);
    EXPECT_NE(res.stderr_bytes.find("Acquisition error"), std::string::npos);
    EXPECT_NE(res.stderr_bytes.find("primeira sequencia 0, overruns: 2, blocos marcados como truncados: 1, erros de hardware: 1"),
              std::string::npos);
}

} // namespace
