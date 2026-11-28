#pragma once
// The reference trace (REF) as QML sees it: scopeController.reference.
//
// Holds the trace in a thread-safe ReferenceStore (cursor readouts, session
// export and report generation read it off the GUI thread), loads and saves
// RFC/AMR files, and captures a displayed channel through the controller.
#include "hantek/dsp/reference_trace.hpp"
#include "hantek/presentation/reference_store.hpp"

#include <QList>
#include <QObject>
#include <QString>

#include <expected>
#include <functional>
#include <utility>
#include <vector>

namespace hantek::presentation {

class ReferenceChannel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE set_enabled NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString sourceDescription READ source_description NOTIFY changed)
    Q_PROPERTY(int sampleCount READ sample_count NOTIFY changed)
    Q_PROPERTY(double sampleRate READ sample_rate NOTIFY changed)
    Q_PROPERTY(QString fileError READ file_error NOTIFY fileErrorChanged)
    Q_PROPERTY(double voltDiv READ volt_div WRITE set_volt_div NOTIFY changed)
    Q_PROPERTY(double offsetVolts READ offset_volts WRITE set_offset_volts NOTIFY changed)
    Q_PROPERTY(QString unit READ unit NOTIFY changed)
    Q_PROPERTY(bool valid READ valid NOTIFY changed)
public:
    // Captures a displayed channel (0..7) with its scale, or says why it cannot.
    using Capture = std::function<std::expected<dsp::ReferenceTrace, QString>(int channel)>;

    explicit ReferenceChannel(QObject* parent = nullptr) : QObject(parent) {}
    void set_capture(Capture capture) { capture_ = std::move(capture); }

    [[nodiscard]] dsp::ReferenceTrace snapshot() const { return store_.snapshot(); }
    template <class F> decltype(auto) read(F&& f) const { return store_.read(std::forward<F>(f)); }
    [[nodiscard]] std::vector<float> samples_copy() const {
        return read([](const auto& r) { return r.samples; });
    }
    // Replaces the trace; enabled shows it.
    void set(dsp::ReferenceTrace trace, bool enabled = true);

    [[nodiscard]] bool enabled() const { return store_.enabled(); }
    void set_enabled(bool enabled);
    [[nodiscard]] QString name() const;
    [[nodiscard]] QString source_description() const;
    [[nodiscard]] int sample_count() const;
    [[nodiscard]] double sample_rate() const;
    [[nodiscard]] QString file_error() const { return file_error_; }
    [[nodiscard]] double volt_div() const;
    void set_volt_div(double volts_per_div);
    [[nodiscard]] double offset_volts() const;
    void set_offset_volts(double offset);
    [[nodiscard]] QString unit() const;
    [[nodiscard]] bool valid() const;

    Q_INVOKABLE void capture(int channel);
    Q_INVOKABLE bool loadRfc(const QString& path, double sampleRate = 0.0);
    Q_INVOKABLE bool saveRfc(const QString& path);
    Q_INVOKABLE bool loadAmr(const QString& path, int channel, double sampleRate = 0.0);
    Q_INVOKABLE void clear();
    Q_INVOKABLE QList<double> samples() const;
    Q_INVOKABLE QString measurement(const QString& param) const;

signals:
    void changed();
    void fileErrorChanged();

private:
    void set_file_error(QString error);

    ReferenceStore store_;
    Capture capture_;
    QString file_error_;
};

} // namespace hantek::presentation
