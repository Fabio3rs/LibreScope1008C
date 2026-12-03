#include "hantek/generator/pattern_editor.hpp"

#include <algorithm>
#include <cmath>

namespace hantek::generator {

void PatternEditor::assign_points(const std::vector<std::uint8_t>& masks) {
    std::scoped_lock lock(mutex_);
    pattern_.set_point_count(masks.size());
    for (std::size_t i = 0; i < masks.size(); ++i) {
        pattern_.set_point_mask(i, masks[i]);
    }
}

std::expected<void, std::string> PatternEditor::load_squ(const std::filesystem::path& path) {
    auto loaded = DigitalPatternModel::load_squ_file(path);
    if (!loaded) {
        return std::unexpected(loaded.error());
    }
    replace(std::move(*loaded));
    return {};
}

bool PatternEditor::save_squ(const std::filesystem::path& path) const {
    std::scoped_lock lock(mutex_);
    return pattern_.save_squ_file(path).has_value();
}

bool PatternEditor::apply_preset(std::string_view name) {
    constexpr double HALF_STEP_RATE_HZ = 400.0;
    DigitalPatternModel pattern;
    if (name == "Default" || name == "Padrao") {
        pattern = DigitalPatternModel::make_default();
    } else if (name == "SquareWave" || name == "OndaQuadrada") {
        pattern = DigitalPatternModel::make_square_wave();
    } else if (name == "CKP_60_2" || name == "CKP60_2") {
        pattern = DigitalPatternModel::make_ckp_60_2();
    } else if (name == "CKP_36_1" || name == "CKP36_1") {
        pattern = DigitalPatternModel::make_ckp_36_1();
    } else if (name == "StepperFull" || name == "PassoFull") {
        pattern = DigitalPatternModel::make_stepper_motor();
    } else if (name == "StepperWave" || name == "PassoWave") {
        pattern = DigitalPatternModel::make_stepper_motor(
            DigitalPatternModel::DEFAULT_STEPPER_RATE_HZ, StepperMode::WaveDrive);
    } else if (name == "StepperHalf" || name == "PassoHalf") {
        pattern = DigitalPatternModel::make_stepper_motor(HALF_STEP_RATE_HZ, StepperMode::HalfStep);
    } else {
        return false;
    }
    replace(std::move(pattern));
    return true;
}

bool PatternEditor::set_point_count(int points) {
    if (points <= 0 ||
        points > static_cast<int>(DigitalPatternModel::kMaxPoints)) {
        return false;
    }
    std::scoped_lock lock(mutex_);
    return pattern_.set_point_count(static_cast<std::size_t>(points));
}

bool PatternEditor::set_step_us(double step_us) {
    std::scoped_lock lock(mutex_);
    return pattern_.set_step_us(step_us);
}

bool PatternEditor::set_frequency_hz(double hz) {
    std::scoped_lock lock(mutex_);
    return pattern_.set_frequency_hz(hz);
}

bool PatternEditor::set_rpm(double rpm, bool degrees720) {
    std::scoped_lock lock(mutex_);
    return pattern_.set_rpm(rpm, degrees720);
}

bool PatternEditor::set_bit(int point, int track, bool high) {
    if (point < 0 || track < 0) {
        return false;
    }
    std::scoped_lock lock(mutex_);
    return pattern_.set_bit(static_cast<std::size_t>(point), static_cast<std::size_t>(track), high);
}

bool PatternEditor::set_range(int first, int last, int track, bool high) {
    std::scoped_lock lock(mutex_);
    if (first < 0 || last < first ||
        last >= static_cast<int>(pattern_.point_count()) || track < 0 ||
        track >= pattern_.track_count()) {
        return false;
    }
    pattern_.set_track_pulse(track, first, last - first + 1, high);
    return true;
}

bool PatternEditor::toggle_bit(int point, int track) {
    if (point < 0 || track < 0) {
        return false;
    }
    std::scoped_lock lock(mutex_);
    return pattern_.toggle_bit(static_cast<std::size_t>(point), static_cast<std::size_t>(track));
}

void PatternEditor::invert_track(int track) {
    if (track < 0) {
        return;
    }
    std::scoped_lock lock(mutex_);
    pattern_.invert_track(static_cast<std::size_t>(track));
}

void PatternEditor::clear() {
    std::scoped_lock lock(mutex_);
    pattern_.clear_all();
}

PatternEditor::Upload PatternEditor::upload() const {
    std::scoped_lock lock(mutex_);
    return {static_cast<std::uint32_t>(std::clamp(std::round(pattern_.step_us()), DigitalPatternModel::kMinSpeedUs,
                                                  DigitalPatternModel::kMaxSpeedUs)),
            pattern_.to_byte_positions()};
}

} // namespace hantek::generator
