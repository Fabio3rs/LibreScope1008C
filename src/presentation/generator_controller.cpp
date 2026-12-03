#include "hantek/presentation/generator_controller.hpp"

#include "hantek/generator/pattern_editor.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

#include <QFileInfo>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace hantek::presentation {

namespace {
std::filesystem::path local_path(const QString& path) {
    const QString local = QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path;
    return QFileInfo(local).filesystemFilePath();
}
} // namespace

GeneratorController::GeneratorController(OscilloscopeController& scope)
    : scope_(scope), editor_(scope.generator_editor()), pattern_(editor_.snapshot()) {
    // Pattern changes made here, by device read-back or by a restored session
    // all arrive through the scope's notification.
    connect(&scope, &OscilloscopeController::generatorPatternChanged, this, &GeneratorController::refresh);
    update_readout();
}

void GeneratorController::refresh() {
    pattern_ = editor_.snapshot();
    update_readout();
    emit patternDataUpdated();
}

bool GeneratorController::edited(bool changed) {
    if (changed) {
        scope_.generator_pattern_edited();
    }
    return changed;
}

bool GeneratorController::loadSqu(const QString& path) {
    if (auto loaded = editor_.load_squ(local_path(path)); !loaded) {
        scope_.generator_output().report_error(QString::fromStdString(loaded.error()));
        return false;
    }
    scope_.generator_output().report_error({});
    return edited(true);
}

bool GeneratorController::saveSqu(const QString& path) const { return editor_.save_squ(local_path(path)); }
bool GeneratorController::applyPreset(const QString& name) { return edited(editor_.apply_preset(name.toStdString())); }
bool GeneratorController::setPointCount(int points) { return edited(editor_.set_point_count(points)); }
bool GeneratorController::setStepUs(double stepUs) { return edited(editor_.set_step_us(stepUs)); }
bool GeneratorController::setFrequency(double hz) { return edited(editor_.set_frequency_hz(hz)); }
bool GeneratorController::setRpm(double rpm, bool degrees720) { return edited(editor_.set_rpm(rpm, degrees720)); }
bool GeneratorController::setBit(int point, int track, bool high) { return edited(editor_.set_bit(point, track, high)); }
bool GeneratorController::setRange(int first, int last, int track, bool high) {
    return edited(editor_.set_range(first, last, track, high));
}
bool GeneratorController::toggleBit(int point, int track) { return edited(editor_.toggle_bit(point, track)); }
void GeneratorController::invertTrack(int track) {
    editor_.invert_track(track);
    edited(true);
}
void GeneratorController::clear() {
    editor_.clear();
    edited(true);
}

int GeneratorController::pointMask(int point) const {
    if (point < 0) {
        return 0;
    }
    return editor_.read([&](const auto& p) { return static_cast<int>(p.get_point_mask(static_cast<std::size_t>(point))); });
}

QList<int> GeneratorController::trackSamples(int track) const {
    if (track < 0) {
        return {};
    }
    const auto raw = editor_.read([&](const auto& p) { return p.get_track_samples(static_cast<std::size_t>(track)); });
    QList<int> result;
    result.reserve(static_cast<qsizetype>(raw.size()));
    for (const auto v : raw) {
        result.append(v ? 1 : 0);
    }
    return result;
}

QVariantMap GeneratorController::summary() const {
    const auto pattern = editor_.snapshot();
    QVariantMap map;
    map["name"] = QString::fromStdString(pattern.name());
    map["running"] = scope_.generator_output().running();
    map["points"] = static_cast<qulonglong>(pattern.point_count());
    map["tracks"] = static_cast<int>(pattern.track_count());
    map["step_us"] = pattern.step_us();
    map["period_us"] = pattern.total_period_us();
    map["frequency_hz"] = pattern.frequency_hz();
    map["rpm"] = pattern.rpm(true);
    map["valid"] = pattern.is_valid();
    map["error"] = QString::fromStdString(pattern.validation_error());
    return map;
}

void GeneratorController::set_cursor1_percent(double p) {
    cursor1_percent_ = std::clamp(p, 0.0, 1.0);
    emit cursorChanged();
    update_readout();
}

void GeneratorController::set_cursor2_percent(double p) {
    cursor2_percent_ = std::clamp(p, 0.0, 1.0);
    emit cursorChanged();
    update_readout();
}

void GeneratorController::update_readout() {
    constexpr double MICROSECONDS_PER_SECOND = 1'000'000.0;
    constexpr double MILLISECONDS_PER_SECOND = 1000.0;
    constexpr double HERTZ_PER_KILOHERTZ = 1000.0;
    constexpr double PATTERN_AXIS_SPAN_DEGREES = 720.0;
    const double period_s = pattern_.total_period_us() / MICROSECONDS_PER_SECOND;
    const double t1_deg = cursor1_percent_ * PATTERN_AXIS_SPAN_DEGREES;
    const double t1_ms = cursor1_percent_ * period_s * MILLISECONDS_PER_SECOND;
    const double t2_deg = cursor2_percent_ * PATTERN_AXIS_SPAN_DEGREES;
    const double t2_ms = cursor2_percent_ * period_s * MILLISECONDS_PER_SECOND;
    readout_text_ = QString("Freq = %1 kHz   T1 = %2° (%3 ms)   T2 = %4° (%5 ms)   ΔT = %6° (%7 ms)")
        .arg(pattern_.frequency_hz() / HERTZ_PER_KILOHERTZ, 0, 'f', 3)
        .arg(t1_deg, 0, 'f', 0)
        .arg(t1_ms, 0, 'f', 3)
        .arg(t2_deg, 0, 'f', 0)
        .arg(t2_ms, 0, 'f', 3)
        .arg(std::abs(t2_deg - t1_deg), 0, 'f', 0)
        .arg(std::abs(t2_ms - t1_ms), 0, 'f', 3);
    emit readoutTextChanged(readout_text_);
}

} // namespace hantek::presentation
