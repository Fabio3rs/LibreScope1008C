#pragma once
// Automotive diagnosis for QML (scopeController.automotive): the procedure and
// preset catalogs and the ignition, crankshaft, CKP/CMP and injector analyses
// of the displayed channels. Applying a preset or a procedure reconfigures the
// channels and stays on the controller.
#include "hantek/core/types.hpp"

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <vector>

namespace hantek::presentation {

class AutomotiveDiagnostics : public QObject {
    Q_OBJECT
public:
    // Samples of one or two displayed channels, read together.
    struct Traces {
        std::vector<float> first;
        std::vector<float> second;
        double sample_rate_hz{};                 // 0 when the clock is unknown
        core::PhysicalUnit first_unit{core::PhysicalUnit::Kilovolts};
    };
    // Channel 0..7; the second channel is -1 when not needed.
    using TraceSource = std::function<Traces(int first, int second)>;

    explicit AutomotiveDiagnostics(QObject* parent = nullptr) : QObject(parent) {}
    void set_traces(TraceSource source) { traces_ = std::move(source); }
    // Receives each analysis report (the controller's diagnostic text).
    void set_report_sink(std::function<void(const QString&)> sink) { report_ = std::move(sink); }

    Q_INVOKABLE QVariantList getPresetCategories() const;
    Q_INVOKABLE QVariantList getPresetsForCategory(int categoryIndex) const;
    Q_INVOKABLE QVariantList getDiagnosticCatalog(const QString& categoryFilter = "", const QString& searchQuery = "") const;
    Q_INVOKABLE QVariantMap getProcedureDetails(const QString& procedureId) const;
    Q_INVOKABLE QVariantMap getCatalogSummary() const;
    Q_INVOKABLE QVariantMap runIgnitionAnalysis(int channel = 0, int polarity = 0);
    Q_INVOKABLE QVariantMap runCrankshaftAnalysis(int channel = 0);
    Q_INVOKABLE QVariantMap runCkpCmpCorrelation(int ckp_channel = 0, int cmp_channel = 1);
    Q_INVOKABLE QVariantMap runInjectorAnalysis(int channel = 0, int current_channel = -1);

private:
    TraceSource traces_;
    std::function<void(const QString&)> report_;
};

} // namespace hantek::presentation
