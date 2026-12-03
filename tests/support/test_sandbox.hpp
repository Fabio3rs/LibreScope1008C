#pragma once

#include "support/temp_directory.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace hantek::test {

class TestSandbox {
public:
    explicit TestSandbox(std::string_view label = "integration")
        : root_dir_("librescope_" + std::string(label)),
          id_(next_id()) {
        ipc_ = make_dir("ipc");
        recordings_ = make_dir("recordings");
        logs_ = make_dir("logs");
        config_ = make_dir("config");
    }

    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_dir_.path(); }
    [[nodiscard]] const std::filesystem::path& ipc() const noexcept { return ipc_; }
    [[nodiscard]] const std::filesystem::path& recordings() const noexcept { return recordings_; }
    [[nodiscard]] const std::filesystem::path& logs() const noexcept { return logs_; }
    [[nodiscard]] const std::filesystem::path& config() const noexcept { return config_; }

    [[nodiscard]] std::string endpoint(std::string_view label) const {
        return "ls-" + std::string(label) + "-" + id_;
    }

    [[nodiscard]] std::vector<std::pair<std::string, std::string>> env() const {
        return {{"XDG_RUNTIME_DIR", ipc_.string()}};
    }

private:
    ::test::TempDirectory root_dir_;
    std::string id_;
    std::filesystem::path ipc_;
    std::filesystem::path recordings_;
    std::filesystem::path logs_;
    std::filesystem::path config_;

    std::filesystem::path make_dir(std::string_view name) {
        const auto p = root_dir_.path() / std::string(name);
        std::filesystem::create_directories(p);
#ifndef _WIN32
        ::chmod(p.c_str(), 0700);
#endif
        return p;
    }

    static std::string next_id() {
        constexpr int CLOCK_HEX_DIGITS = 8;
        constexpr int COUNTER_HEX_DIGITS = 4;
        static std::atomic<unsigned long long> counter{0};
        const auto now = static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        std::ostringstream oss;
        oss << std::hex << std::setw(CLOCK_HEX_DIGITS) << std::setfill('0') << (now & 0xFFFFFFFFULL)
            << std::setw(COUNTER_HEX_DIGITS) << std::setfill('0') << (++counter & 0xFFFFULL);
        return oss.str();
    }
};

} // namespace hantek::test
