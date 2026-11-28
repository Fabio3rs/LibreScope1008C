#pragma once
// One private scratch directory per test process.
//
// Uniqueness comes from create_directory(), which fails when the path already
// exists; the random name only makes collisions unlikely. The directory is
// created by this process, so it is the only thing removed at exit: nothing
// is deleted by pattern or by age.
//
// LIBRESCOPE_TEST_KEEP_ARTIFACTS=1 keeps the directory (and prints its path)
// so a failing run can be inspected.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace test {

inline bool keep_artifacts() {
    const char* keep = std::getenv("LIBRESCOPE_TEST_KEEP_ARTIFACTS");
    return keep && *keep && std::string(keep) != "0";
}

inline const std::filesystem::path& temp_directory() {
    struct Directory {
        std::filesystem::path path;
        bool keep = keep_artifacts();

        Directory() {
            namespace fs = std::filesystem;
            const auto root = fs::temp_directory_path();
            std::random_device random;
            std::uniform_int_distribution<unsigned long long> word;
            static constexpr char hex[] = "0123456789abcdef";
            for (int attempt = 0; attempt < 16; ++attempt) {
                std::string id;
                for (int half = 0; half < 2; ++half)
                    for (auto value = word(random), i = 0ull; i < 16; ++i, value >>= 4) id += hex[value & 15];
                path = root / ("librescope-test-" + id);
                std::error_code error;
                if (fs::create_directory(path, error)) {
                    fs::permissions(path, fs::perms::owner_all, fs::perm_options::replace, error);
                    if (keep) std::fprintf(stderr, "[sandbox] %s\n", path.string().c_str());
                    return;
                }
                if (error && error != std::errc::file_exists)
                    throw std::system_error(error, "Could not create a test directory in " + root.string());
            }
            throw std::runtime_error("Could not reserve a test directory in " + root.string());
        }

        ~Directory() {
            if (keep) return;
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    };
    static const Directory directory;
    return directory.path;
}

} // namespace test
