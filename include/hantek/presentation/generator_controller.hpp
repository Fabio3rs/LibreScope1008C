#pragma once
// QML side of the digital generator editor.
//
// Edits the pattern owned by the scope's PatternEditor (the single copy that
// uploads, sessions and reports read) and exposes the editor cursors and
// readout. Output control (start, stop, upload, read-back) stays on
// OscilloscopeController, which owns the device or service attachment.
#include "hantek/generator/digital_pattern_model.hpp"

#include <QList>
#include <QObject>
#include <QString>
#include <QVariantMap>

namespace hantek::generator { class PatternEditor; }

namespace hantek::presentation {

class OscilloscopeController;

class GeneratorController : public QObject {
    Q_OBJECT

    Q_PROPERTY(double cursor1Percent READ cursor1_percent WRITE set_cursor1_percent NOTIFY cursorChanged)
    Q_PROPERTY(double cursor2Percent READ cursor2_percent WRITE set_cursor2_percent NOTIFY cursorChanged)
    Q_PROPERTY(QString readoutText READ readout_text NOTIFY readoutTextChanged)
    Q_PROPERTY(int pointCount READ point_count NOTIFY patternDataUpdated)
    Q_PROPERTY(int trackCount READ track_count NOTIFY patternDataUpdated)
    Q_PROPERTY(double stepUs READ step_us NOTIFY patternDataUpdated)
    Q_PROPERTY(double frequencyHz READ frequency_hz NOTIFY patternDataUpdated)
    Q_PROPERTY(double rpm READ rpm NOTIFY patternDataUpdated)
    Q_PROPERTY(QString presetName READ preset_name NOTIFY patternDataUpdated)

public:
    explicit GeneratorController(OscilloscopeController& scope);

    [[nodiscard]] double cursor1_percent() const noexcept { return cursor1_percent_; }
    void set_cursor1_percent(double p);
    [[nodiscard]] double cursor2_percent() const noexcept { return cursor2_percent_; }
    void set_cursor2_percent(double p);
    [[nodiscard]] QString readout_text() const { return readout_text_; }
    // The pattern as of the last change notification.
    [[nodiscard]] const generator::DigitalPatternModel& pattern() const noexcept { return pattern_; }

    [[nodiscard]] int point_count() const noexcept { return static_cast<int>(pattern_.point_count()); }
    [[nodiscard]] int track_count() const noexcept { return static_cast<int>(pattern_.track_count()); }
    [[nodiscard]] double step_us() const noexcept { return pattern_.step_us(); }
    [[nodiscard]] double frequency_hz() const noexcept { return pattern_.frequency_hz(); }
    [[nodiscard]] double rpm() const noexcept { return pattern_.rpm(true); }
    [[nodiscard]] QString preset_name() const { return QString::fromStdString(pattern_.name()); }

    Q_INVOKABLE bool loadSqu(const QString& path);
    Q_INVOKABLE bool saveSqu(const QString& path) const;
    Q_INVOKABLE bool applyPreset(const QString& name);
    Q_INVOKABLE bool setPointCount(int points);
    Q_INVOKABLE bool setStepUs(double stepUs);
    Q_INVOKABLE bool setFrequency(double hz);
    Q_INVOKABLE bool setRpm(double rpm, bool degrees720 = true);
    Q_INVOKABLE bool setBit(int point, int track, bool high);
    Q_INVOKABLE bool setRange(int first, int last, int track, bool high);
    Q_INVOKABLE bool toggleBit(int point, int track);
    Q_INVOKABLE void invertTrack(int track);
    Q_INVOKABLE void clear();
    Q_INVOKABLE int pointMask(int point) const;
    Q_INVOKABLE QList<int> trackSamples(int track) const;
    Q_INVOKABLE QVariantMap summary() const;

signals:
    void cursorChanged();
    void readoutTextChanged(const QString& text);
    void patternDataUpdated();

private:
    static constexpr double DEFAULT_CURSOR_1_FRACTION = 0.20;
    static constexpr double DEFAULT_CURSOR_2_FRACTION = 0.80;

    bool edited(bool changed);
    void refresh();
    void update_readout();

    OscilloscopeController& scope_;
    generator::PatternEditor& editor_;
    generator::DigitalPatternModel pattern_;
    double cursor1_percent_{DEFAULT_CURSOR_1_FRACTION};
    double cursor2_percent_{DEFAULT_CURSOR_2_FRACTION};
    QString readout_text_;
};

} // namespace hantek::presentation
