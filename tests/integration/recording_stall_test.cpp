#include <gtest/gtest.h>

#include "support/process_runner.hpp"
#include "support/temp_directory.hpp"
#include "vendor/json11/json11.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

#ifdef _WIN32
std::wstring utf8_to_wide(std::string_view s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
#endif

void run_stall_scenario(bool resume) {
    constexpr int DRAIN_READ_BUFFER_BYTES = 65536;
    test::TempDirectory tmp(resume ? "rec_stall_resume" : "rec_stall");
    const auto capture = tmp.path() / "stall.lsrec";

#ifdef _WIN32
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string sink = R"(\\.\pipe\lsrec-stall-)" + std::to_string(now);
    const double base_duration = 0.4;
#else
    const auto fifo_path = tmp.path() / "sink";
    ASSERT_EQ(::mkfifo(fifo_path.c_str(), 0600), 0);
    const std::string sink = fifo_path.string();
    const double base_duration = 2.0;
#endif

    const double stall = 2.0 * base_duration;
    const double duration = resume ? 4.0 * stall : base_duration;
    std::string reader_error;

    std::jthread reader([&]() {
        try {
            std::ofstream out(capture, std::ios::binary | std::ios::trunc);
            if (!out) {
                reader_error = "Failed to open capture output";
                return;
            }
#ifdef _WIN32
            constexpr int PIPE_BUFFER_BYTES = 65536;
            const std::wstring pipe_w = utf8_to_wide(sink);
            HANDLE pipe = CreateNamedPipeW(
                pipe_w.c_str(),
                PIPE_ACCESS_INBOUND,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                1, PIPE_BUFFER_BYTES, PIPE_BUFFER_BYTES, 0, nullptr);
            if (pipe == INVALID_HANDLE_VALUE) {
                reader_error = "CreateNamedPipeW failed";
                return;
            }
            if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
                std::array<char, DRAIN_READ_BUFFER_BYTES> buf{};
                DWORD got = 0;
                if (ReadFile(pipe, buf.data(), 1, &got, nullptr) && got > 0) {
                    out.write(buf.data(), got);
                }
                std::this_thread::sleep_for(std::chrono::duration<double>(stall));
                while (ReadFile(pipe, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr) && got > 0) {
                    out.write(buf.data(), got);
                }
                DisconnectNamedPipe(pipe);
            }
            CloseHandle(pipe);
#else
            const int fd = ::open(sink.c_str(), O_RDONLY);
            if (fd < 0) {
                reader_error = "open(fifo) failed";
                return;
            }
            std::array<char, DRAIN_READ_BUFFER_BYTES> buf{};
            ssize_t n = ::read(fd, buf.data(), 1);
            if (n > 0) {
                out.write(buf.data(), n);
            }
            std::this_thread::sleep_for(std::chrono::duration<double>(stall));
            while ((n = ::read(fd, buf.data(), buf.size())) > 0) {
                out.write(buf.data(), n);
            }
            ::close(fd);
#endif
        } catch (const std::exception& ex) {
            reader_error = ex.what();
        }
    });

    std::ostringstream dur_ss;
    dur_ss << duration;
    const auto result = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--device", "sim", "--channel-mask", "255", "--rate", "3",
                 "--output", sink, "--overwrite", "--duration", dur_ss.str(),
                 "--queue-policy", "drop", "--queue-blocks", "8"},
        .timeout = std::chrono::seconds(resume ? 30 : 15),
    });
    reader.join();
    ASSERT_TRUE(reader_error.empty()) << reader_error;
    ASSERT_TRUE(result.ok()) << result.stdout_bytes << "\n" << result.stderr_bytes;

    std::smatch m;
    const std::regex counters_re(R"(Blocos recusados pela fila: (\d+), abandonados na fila: (\d+))");
    ASSERT_TRUE(std::regex_search(result.stdout_bytes, m, counters_re)) << result.stdout_bytes;
    const unsigned long long rejected = std::stoull(m[1].str());
    const unsigned long long abandoned = std::stoull(m[2].str());
    EXPECT_GT(rejected, 0ULL);
    EXPECT_EQ(abandoned, 0ULL);

    if (resume) {
        const std::regex prog_re(R"(Fila pico: (\d+)/8 \| Fila recusados: (\d+) \| Fila abandonados: (\d+))");
        bool saw_saturated = false;
        auto begin = std::sregex_iterator(result.stdout_bytes.begin(), result.stdout_bytes.end(), prog_re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            if ((*it)[1].str() == "8" && std::stoull((*it)[2].str()) > 0 && (*it)[3].str() == "0") {
                saw_saturated = true;
                break;
            }
        }
        EXPECT_TRUE(saw_saturated) << result.stdout_bytes;
    }

    const auto timeout = std::chrono::seconds(resume ? 30 : 10);
    const auto scan = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--scan-gaps", capture.string()},
        .timeout = timeout,
    });
    ASSERT_TRUE(scan.ok()) << scan.stderr_bytes;

    std::vector<json11::Json> events;
    std::istringstream iss(scan.stdout_bytes);
    for (std::string line; std::getline(iss, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            std::string err;
            auto j = json11::Json::parse(line, err);
            ASSERT_TRUE(err.empty()) << err << "\n" << line;
            events.push_back(std::move(j));
        }
    }
    ASSERT_FALSE(events.empty());
    std::vector<json11::Json> gaps;
    for (const auto& ev : events) {
        if (ev["event"].string_value() == "gap") {
            gaps.push_back(ev);
        }
    }

    if (resume) {
        ASSERT_FALSE(gaps.empty());
        unsigned long long missing_sum = 0;
        for (const auto& g : gaps) {
            ASSERT_FALSE(g["resumed_sequence"].is_null());
            ASSERT_FALSE(g["expected_sequence"].is_null());
            const auto missing = std::stoull(g["resumed_sequence"].string_value()) -
                                 std::stoull(g["expected_sequence"].string_value());
            EXPECT_GT(missing, 0ULL);
            EXPECT_EQ(g["missing_sequence_count"].string_value(), std::to_string(missing));
            missing_sum += missing;
        }
        EXPECT_EQ(missing_sum, rejected);
    } else {
        ASSERT_EQ(gaps.size(), 1U);
        EXPECT_TRUE(gaps[0]["resumed_sequence"].is_null());
        EXPECT_TRUE(gaps[0]["missing_sequence_count"].is_null());
    }

    const auto& summary = events.back();
    EXPECT_EQ(summary["gap_regions"].string_value(), std::to_string(gaps.size()));
    EXPECT_GT(std::stoull(summary["readable_blocks"].string_value()), 0ULL);

    const auto strict = hantek::test::run_process({
        .args = {LIBRESCOPE_TEST_ACQD_PATH, "--verify-file", capture.string()},
        .timeout = timeout,
    });
    EXPECT_EQ(strict.exit_code, 1);
}

TEST(RecordingStallTest, StallDropsTerminalGap) {
    run_stall_scenario(false);
}

TEST(RecordingStallTest, StallResumesWithSequenceGaps) {
    run_stall_scenario(true);
}

} // namespace
