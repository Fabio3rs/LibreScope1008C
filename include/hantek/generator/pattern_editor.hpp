#pragma once
// Thread-safe owner of the digital generator pattern being edited.
//
// The presentation layer edits the pattern from the GUI thread while preview
// observers, session export and report generation read it; every access goes
// through this class, so no caller handles the mutex.
#include "hantek/generator/digital_pattern_model.hpp"

#include <expected>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hantek::generator {

class PatternEditor {
public:
    // A copy of the current pattern.
    [[nodiscard]] DigitalPatternModel snapshot() const {
        std::scoped_lock lock(mutex_);
        return pattern_;
    }
    template <class F> decltype(auto) read(F&& f) const {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(std::as_const(pattern_));
    }
    template <class F> decltype(auto) update(F&& f) {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(pattern_);
    }

    void replace(DigitalPatternModel pattern) {
        std::scoped_lock lock(mutex_);
        pattern_ = std::move(pattern);
    }
    // Replaces the positions with bytes read back from a device.
    void assign_points(const std::vector<std::uint8_t>& masks);

    std::expected<void, std::string> load_squ(const std::filesystem::path& path);
    [[nodiscard]] bool save_squ(const std::filesystem::path& path) const;
    // Named presets: Default/Padrao, SquareWave/OndaQuadrada, CKP_60_2, CKP_36_1,
    // StepperFull/PassoFull, StepperWave/PassoWave, StepperHalf/PassoHalf.
    bool apply_preset(std::string_view name);

    bool set_point_count(int points);
    bool set_step_us(double step_us);
    bool set_frequency_hz(double hz);
    bool set_rpm(double rpm, bool degrees720);
    bool set_bit(int point, int track, bool high);
    bool set_range(int first, int last, int track, bool high);
    bool toggle_bit(int point, int track);
    void invert_track(int track);
    void clear();

    // The period and positions to upload; empty positions when there is nothing to send.
    struct Upload {
        std::uint32_t period_us{};
        std::vector<std::uint8_t> positions;
    };
    [[nodiscard]] Upload upload() const;

private:
    mutable std::mutex mutex_;
    DigitalPatternModel pattern_{};
};

} // namespace hantek::generator
