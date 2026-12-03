#include <gtest/gtest.h>

#include "support/process_runner.hpp"
#include "support/temp_directory.hpp"
#include "vendor/json11/json11.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__)
#include <signal.h>
#include <sys/resource.h>
#endif

namespace {

hantek::test::ProcessResult run_acqd_io(const std::string& output_target,
                                        std::function<void()> pre_exec = {}) {
    constexpr auto WRITE_FAILURE_TIMEOUT = std::chrono::seconds(10);
    return hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--device", "sim", "--output", output_target,
                 "--duration", "2", "--verify", "--overwrite"},
        .timeout = WRITE_FAILURE_TIMEOUT,
        .posix_pre_exec = std::move(pre_exec),
    });
}

#ifdef _WIN32
std::wstring utf8_to_wide(std::string_view s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
#endif

TEST(RecordingIoFailureTest, WriteFailureExitsNonZeroAndNeverVerifies) {
    hantek::test::ProcessResult result;

#ifdef _WIN32
    constexpr int PIPE_BUFFER_BYTES = 4096;
    constexpr int LSREC_MAGIC_BYTES = 8;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string pipe_name = R"(\\.\pipe\lsrec-io-fail-)" + std::to_string(now);
    const std::wstring pipe_w = utf8_to_wide(pipe_name);
    HANDLE pipe = CreateNamedPipeW(
        pipe_w.c_str(),
        PIPE_ACCESS_INBOUND,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        1, PIPE_BUFFER_BYTES, PIPE_BUFFER_BYTES, 0, nullptr);
    ASSERT_NE(pipe, INVALID_HANDLE_VALUE);

    std::string header_prefix;
    std::jthread reader([&]() {
        if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            char buf[LSREC_MAGIC_BYTES]{};
            DWORD got = 0;
            if (ReadFile(pipe, buf, sizeof(buf), &got, nullptr) && got > 0) {
                header_prefix.assign(buf, got);
            }
            DisconnectNamedPipe(pipe);
        }
        CloseHandle(pipe);
    });

    result = run_acqd_io(pipe_name);
    reader.join();

    EXPECT_EQ(header_prefix, std::string("LSREC03\0", 8));
    EXPECT_NE(result.stderr_bytes.find("Blocos confirmados por flush: 0,"), std::string::npos)
        << result.stderr_bytes;
    std::smatch m;
    const std::regex counts_re(R"(descartados: (\d+), recusados pela fila: (\d+), abandonados na fila: (\d+))");
    ASSERT_TRUE(std::regex_search(result.stderr_bytes, m, counts_re)) << result.stderr_bytes;
    EXPECT_EQ(std::stoull(m[1].str()), std::stoull(m[2].str()) + std::stoull(m[3].str()));
#elif defined(__linux__)
    test::TempDirectory tmp("rec_io_fail");
    const auto output = tmp.path() / "limited.lsrec";
    result = run_acqd_io(output.string(), []() {
        constexpr int HEADER_ONLY_FILE_LIMIT_BYTES = 64;
        ::signal(SIGXFSZ, SIG_IGN);
        struct rlimit rl{HEADER_ONLY_FILE_LIMIT_BYTES, HEADER_ONLY_FILE_LIMIT_BYTES};
        ::setrlimit(RLIMIT_FSIZE, &rl);
    });
    ASSERT_TRUE(std::filesystem::exists(output));
    std::ifstream is(output, std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    EXPECT_EQ(data.size(), 64u);
    EXPECT_EQ(data.substr(0, 8), std::string("LSREC03\0", 8));
    EXPECT_NE(result.stderr_bytes.find("Blocos confirmados por flush: 0,"), std::string::npos)
        << result.stderr_bytes;
#else
    if (!std::filesystem::is_character_file("/dev/full")) {
        GTEST_SKIP() << "/dev/full unavailable";
    }
    result = run_acqd_io("/dev/full");
#endif

    EXPECT_EQ(result.exit_code, 1) << result.stderr_bytes;
    EXPECT_NE(result.stderr_bytes.find("I/O error"), std::string::npos) << result.stderr_bytes;
    EXPECT_EQ(result.stdout_bytes.find("[VALIDACAO OK]"), std::string::npos);
    EXPECT_EQ(result.stderr_bytes.find("[SEM DADOS]"), std::string::npos);
}

#if defined(__linux__)
TEST(RecordingIoFailureTest, PartialBlockLimitRecoveryPreservesPrefix) {
    constexpr auto RECOVERY_COMMAND_TIMEOUT = std::chrono::seconds(5);
    test::TempDirectory tmp("rec_io_partial");
    const auto source = tmp.path() / "partial.lsrec";
    const auto recovered = tmp.path() / "recovered.lsrec";

    const auto failure = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--device", "sim", "--channels", "2",
                 "--samples", "12000", "--output", source.string(), "--verify"},
        .timeout = RECOVERY_COMMAND_TIMEOUT,
        .posix_pre_exec = []() {
            constexpr int PARTIAL_BLOCK_FILE_LIMIT_BYTES = 40000;
            ::signal(SIGXFSZ, SIG_IGN);
            struct rlimit rl{PARTIAL_BLOCK_FILE_LIMIT_BYTES, PARTIAL_BLOCK_FILE_LIMIT_BYTES};
            ::setrlimit(RLIMIT_FSIZE, &rl);
        },
    });
    EXPECT_EQ(failure.exit_code, 1);
    EXPECT_NE(failure.stderr_bytes.find("I/O error"), std::string::npos);
    ASSERT_EQ(std::filesystem::file_size(source), 40000u);

    std::ifstream is(source, std::ios::binary);
    std::string partial((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());

    auto audit_before = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--audit", source.string()},
        .timeout = RECOVERY_COMMAND_TIMEOUT,
    });
    std::string err;
    auto before_json = json11::Json::parse(audit_before.stdout_bytes, err);
    ASSERT_TRUE(err.empty());
    EXPECT_TRUE(before_json["is_truncated"].bool_value());
    EXPECT_EQ(before_json["total_blocks"].string_value(), "1");

    auto rec = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_RECOVERY_PATH, source.string(), recovered.string()},
        .timeout = RECOVERY_COMMAND_TIMEOUT,
    });
    ASSERT_TRUE(rec.ok()) << rec.stderr_bytes;

    auto audit_after = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--audit", recovered.string()},
        .timeout = RECOVERY_COMMAND_TIMEOUT,
    });
    auto after_json = json11::Json::parse(audit_after.stdout_bytes, err);
    ASSERT_TRUE(err.empty());
    EXPECT_EQ(after_json["status"].string_value(), "RecordedGaps");
    EXPECT_TRUE(after_json["has_terminal_gap"].bool_value());
    EXPECT_EQ(after_json["gaps_detected"].string_value(), "1");
    EXPECT_EQ(after_json["corrupted_blocks"].string_value(), "0");
    EXPECT_EQ(after_json["total_samples_per_channel"].string_value(),
              before_json["total_samples_per_channel"].string_value());
    EXPECT_EQ(after_json["last_verified_sequence"].string_value(),
              before_json["last_verified_sequence"].string_value());

    std::ifstream is2(source, std::ios::binary);
    std::string partial_after((std::istreambuf_iterator<char>(is2)), std::istreambuf_iterator<char>());
    EXPECT_EQ(partial_after, partial);
}
#endif

} // namespace
