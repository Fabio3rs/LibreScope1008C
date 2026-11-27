#pragma once

#include <QObject>
#include <QString>
#include "hantek/generator/digital_pattern_model.hpp"

namespace hantek::presentation {

class OscilloscopeController;

class GeneratorController : public QObject {
    Q_OBJECT

    Q_PROPERTY(double cursor1Percent READ cursor1_percent WRITE set_cursor1_percent NOTIFY cursorChanged)
    Q_PROPERTY(double cursor2Percent READ cursor2_percent WRITE set_cursor2_percent NOTIFY cursorChanged)
    Q_PROPERTY(QString readoutText READ readout_text NOTIFY readoutTextChanged)

public:
    explicit GeneratorController(OscilloscopeController& scope);

    [[nodiscard]] double cursor1_percent() const noexcept { return cursor1_percent_; }
    void set_cursor1_percent(double p);
    [[nodiscard]] double cursor2_percent() const noexcept { return cursor2_percent_; }
    void set_cursor2_percent(double p);
    [[nodiscard]] QString readout_text() const { return readout_text_; }
    [[nodiscard]] const generator::DigitalPatternModel& pattern() const noexcept { return pattern_; }

signals:
    void cursorChanged();
    void readoutTextChanged(const QString& text);
    void patternDataUpdated();

private:
    void update_readout();

    generator::DigitalPatternModel pattern_;
    double cursor1_percent_{0.20};
    double cursor2_percent_{0.80};
    QString readout_text_;
};

} // namespace hantek::presentation
