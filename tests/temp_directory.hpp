#pragma once

#include <chrono>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>

namespace test {

inline const std::filesystem::path& temp_directory() {
    struct Directory {
        std::filesystem::path path;

        Directory() {
            const auto root = std::filesystem::temp_directory_path();
            const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
            std::random_device random;
            for (int attempt = 0; attempt < 10; ++attempt) {
                path = root / ("librescope-test-" + std::to_string(timestamp) + "-" +
                               std::to_string(random()));
                if (std::filesystem::create_directory(path)) {
                    return;
                }
            }
            throw std::runtime_error("Could not reserve a test directory in " + root.string());
        }

        ~Directory() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    };
    static const Directory directory;
    return directory.path;
}

} // namespace test
