#pragma once
// RAII scratch directory for tests.
//
// Each TempDirectory instance owns its own unique directory under the system
// temp root, so multiple Google Test cases running in the same process or in
// parallel CTest processes never collide.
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

class TempDirectory {
public:
    explicit TempDirectory(std::string_view prefix = "librescope-test-")
        : keep_(keep_artifacts()) {
        namespace fs = std::filesystem;
        const auto root = fs::temp_directory_path();
        std::random_device random;
        std::uniform_int_distribution<unsigned long long> word;
        static constexpr char hex[] = "0123456789abcdef";
        constexpr int MAX_DIRECTORY_ATTEMPTS = 16;
        constexpr int ID_WORDS = 2;
        constexpr int HEX_DIGITS_PER_WORD = 16;
        constexpr int ID_HEX_DIGITS = ID_WORDS * HEX_DIGITS_PER_WORD;
        for (int attempt = 0; attempt < MAX_DIRECTORY_ATTEMPTS; ++attempt) {
            std::string id;
            id.reserve(ID_HEX_DIGITS);
            for (int half = 0; half < ID_WORDS; ++half) {
                for (auto value = word(random), i = 0ULL; i < HEX_DIGITS_PER_WORD;
                     ++i, value >>= 4) {
                    id += hex[value & 15];
                }
            }
            path_ = root / (std::string(prefix) + id);
            std::error_code error;
            if (fs::create_directory(path_, error)) {
                fs::permissions(path_, fs::perms::owner_all, fs::perm_options::replace, error);
                if (keep_) {
                    std::fprintf(stderr, "[sandbox] %s\n",
                                 path_.string().c_str());
                }
                return;
            }
            if (error && error != std::errc::file_exists) {
                throw std::system_error(error, "Could not create a test directory in " + root.string());
            }
        }
        throw std::runtime_error("Could not reserve a test directory in " + root.string());
    }

    ~TempDirectory() {
        if (keep_ || path_.empty()) {
            return;
        }
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    TempDirectory(TempDirectory&& other) noexcept
        : path_(std::move(other.path_)), keep_(other.keep_) {
        other.path_.clear();
    }

    TempDirectory& operator=(TempDirectory&& other) noexcept {
        if (this != &other) {
            if (!keep_ && !path_.empty()) {
                std::error_code error;
                std::filesystem::remove_all(path_, error);
            }
            path_ = std::move(other.path_);
            keep_ = other.keep_;
            other.path_.clear();
        }
        return *this;
    }

    const std::filesystem::path& path() const noexcept { return path_; }
    operator const std::filesystem::path&() const noexcept { return path_; }

private:
    std::filesystem::path path_;
    bool keep_ = false;
};

inline const std::filesystem::path& temp_directory() {
    static const TempDirectory directory;
    return directory.path();
}

} // namespace test
