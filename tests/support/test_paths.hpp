#pragma once

#include <filesystem>

namespace test {

inline std::filesystem::path source_dir() {
#ifdef LIBRESCOPE_SOURCE_DIR
    return std::filesystem::path(LIBRESCOPE_SOURCE_DIR);
#else
    return std::filesystem::current_path();
#endif
}

inline std::filesystem::path replay_test_dir() {
#ifdef LIBRESCOPE_REPLAY_TEST_DIR
    return std::filesystem::path(LIBRESCOPE_REPLAY_TEST_DIR);
#else
    return std::filesystem::current_path();
#endif
}

inline std::filesystem::path binary_path(const char* env_or_macro_path) {
    return std::filesystem::path(env_or_macro_path);
}

} // namespace test
