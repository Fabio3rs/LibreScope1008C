#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace hantek::test {

struct ProcessResult {
    int exit_code = -1;
    int signal = 0;
    bool timed_out = false;
    std::string stdout_bytes;
    std::string stderr_bytes;

    [[nodiscard]] bool ok() const noexcept {
        return !timed_out && signal == 0 && exit_code == 0;
    }
};

struct ProcessOptions {
    static constexpr int DEFAULT_TIMEOUT_MS = 15000;

    std::vector<std::string> args;
    std::optional<std::filesystem::path> working_dir;
    std::vector<std::pair<std::string, std::string>> env;
    std::optional<std::filesystem::path> combined_log_file;
    bool new_process_group = false;
    bool capture_output = true;
    std::chrono::milliseconds timeout{DEFAULT_TIMEOUT_MS};
    std::function<void()> posix_pre_exec;
};

class ChildProcess {
public:
    ChildProcess() = default;
    ~ChildProcess();

    ChildProcess(ChildProcess&& other) noexcept;
    ChildProcess& operator=(ChildProcess&& other) noexcept;
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    static std::expected<ChildProcess, std::string> start(const ProcessOptions& opts);

    [[nodiscard]] std::int64_t pid() const noexcept;
    [[nodiscard]] bool is_running();
    [[nodiscard]] std::optional<ProcessResult> try_wait();
    ProcessResult wait(std::chrono::milliseconds timeout);
    bool terminate_graceful();
    bool kill();

private:
    struct Impl;
    Impl* impl_ = nullptr;

    explicit ChildProcess(Impl* impl) noexcept : impl_(impl) {}
    void cleanup() noexcept;
};

ProcessResult run_process(const ProcessOptions& opts);

} // namespace hantek::test
