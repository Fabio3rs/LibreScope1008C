#pragma once
// Minimal case runner for the standalone test executables.
//
// With no arguments every case runs. Arguments select cases by exact name; a
// leading '-' excludes one instead. CTest uses this to run slow cases as their
// own tests, so they proceed in parallel with the rest. An unknown name is an
// error, so a renamed case cannot silently drop out of the suite.

#include <algorithm>
#include <chrono>
#include <exception>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

namespace test {

struct Case {
    std::string_view name;
    void (*run)();
};

inline int run_cases(std::span<const Case> cases, int argc, char** argv) {
    std::vector<std::string_view> include, exclude;
    for (int i = 1; i < argc; ++i) {
        std::string_view name = argv[i];
        const bool excluded = name.starts_with('-');
        if (excluded) name.remove_prefix(1);
        if (std::ranges::find(cases, name, &Case::name) == cases.end()) {
            std::cerr << "Unknown test case: " << name << '\n';
            return 2;
        }
        (excluded ? exclude : include).push_back(name);
    }
    int total = 0, passed = 0;
    for (const auto& item : cases) {
        if (!include.empty() && std::ranges::find(include, item.name) == include.end()) continue;
        if (std::ranges::find(exclude, item.name) != exclude.end()) continue;
        ++total;
        std::cout << "[RUN ] " << item.name << " ... " << std::flush;
        const auto started = std::chrono::steady_clock::now();
        const auto seconds = [&] {
            return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        };
        try {
            item.run();
            ++passed;
            std::cout << "OK (" << seconds() << " s)" << std::endl;
        } catch (const std::exception& e) {
            std::cout << "FAILED: " << e.what() << " (" << seconds() << " s)" << std::endl;
        } catch (...) {
            std::cout << "FAILED: unknown exception" << std::endl;
        }
    }
    std::cout << "\nResultado: " << passed << "/" << total << " testes passaram.\n";
    return total > 0 && passed == total ? 0 : 1;
}

} // namespace test
