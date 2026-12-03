#pragma once

#include <filesystem>
#include <random>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace hantek::core {

class StagedOutput {
public:
    StagedOutput() = default;
    StagedOutput(const StagedOutput&) = delete;
    StagedOutput& operator=(const StagedOutput&) = delete;

    ~StagedOutput() {
        if (directory_.empty()) {
            return;
        }
        std::error_code error;
        std::filesystem::remove(file_, error);
        std::filesystem::remove(directory_, error);
    }

    bool prepare(const std::filesystem::path& destination, bool replace = false) {
        const auto parent = destination.has_parent_path() ? destination.parent_path()
                                                          : std::filesystem::path(".");
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        if (error) {
            return false;
        }
        if (!replace &&
            (std::filesystem::exists(destination, error) || error)) {
            return false;
        }

        std::random_device random;
        constexpr int STAGING_NAME_ATTEMPTS = 8;
        for (int attempt = 0; attempt < STAGING_NAME_ATTEMPTS; ++attempt) {
            const auto candidate = parent / (".librescope-output-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate, error)) {
                directory_ = candidate;
                file_ = directory_ / "payload";
                return true;
            }
            if (error) {
                return false;
            }
        }
        return false;
    }

    const std::filesystem::path& file() const noexcept { return file_; }

    bool publish(const std::filesystem::path& destination, bool replace = false) const {
#ifdef _WIN32
        return MoveFileExW(file_.c_str(), destination.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0) != 0;
#else
        std::error_code error;
        if (replace) std::filesystem::rename(file_, destination, error);
        else std::filesystem::create_hard_link(file_, destination, error);
        return !error;
#endif
    }

private:
    std::filesystem::path directory_;
    std::filesystem::path file_;
};

} // namespace hantek::core
