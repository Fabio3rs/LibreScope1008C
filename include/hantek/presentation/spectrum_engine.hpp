#pragma once
// FFT of one channel of the displayed data, computed off the GUI thread.
//
// The engine owns the spectrum settings and the latest result and is exposed
// to QML as scopeController.spectrum. It asks its source for the current
// window when a calculation is due, keeps at most one calculation running,
// and recomputes once more when newer samples arrived meanwhile. Results of a
// superseded configuration are discarded.
#include "hantek/dsp/fft_processor.hpp"

#include <QObject>
#include <QString>
#include <QVariantList>

#include <cstdint>
#include <expected>
#include <functional>
#include <mutex>
#include <vector>

namespace hantek::presentation {

class SpectrumEngine : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE set_enabled NOTIFY configChanged)
    Q_PROPERTY(int channel READ channel WRITE set_channel NOTIFY configChanged)
    Q_PROPERTY(int window READ window WRITE set_window NOTIFY configChanged)
    Q_PROPERTY(int scale READ scale WRITE set_scale NOTIFY configChanged)
    Q_PROPERTY(int size READ size WRITE set_size NOTIFY configChanged)
    Q_PROPERTY(double peakFrequency READ peak_frequency NOTIFY resultUpdated)
    Q_PROPERTY(double peakMagnitude READ peak_magnitude NOTIFY resultUpdated)
    Q_PROPERTY(double frequencyStep READ frequency_step NOTIFY resultUpdated)
    Q_PROPERTY(double windowDuration READ window_duration NOTIFY resultUpdated)
    Q_PROPERTY(double nyquistFrequency READ nyquist_frequency NOTIFY resultUpdated)
    Q_PROPERTY(bool valid READ valid NOTIFY resultUpdated)
    Q_PROPERTY(QString statusText READ status_text NOTIFY statusChanged)
public:
    struct Input {
        std::vector<float> samples;
        double sample_rate_hz{};
    };
    // Up to `points` samples of `channel`, or why there are none to transform.
    using Source = std::function<std::expected<Input, QString>(int channel, std::size_t points)>;

    explicit SpectrumEngine(QObject* parent = nullptr) : QObject(parent) {}
    template <class F> decltype(auto) read(F&& f) const {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(result_);
    }
    void set_source(Source source) { source_ = std::move(source); }

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] int channel() const noexcept { return channel_; }
    [[nodiscard]] int window() const noexcept { return window_; }
    [[nodiscard]] int scale() const noexcept { return scale_; }
    [[nodiscard]] int size() const noexcept { return size_; }
    // Setters validate, recompute and emit configChanged when the setting changed.
    void set_enabled(bool enabled);
    void set_channel(int channel);
    void set_window(int window);
    void set_scale(int scale);
    void set_size(int size);

    [[nodiscard]] double peak_frequency() const { return read([](const auto& r) { return r.peak_frequency; }); }
    [[nodiscard]] double peak_magnitude() const { return read([](const auto& r) { return r.peak_magnitude; }); }
    [[nodiscard]] double frequency_step() const { return read([](const auto& r) { return r.frequency_step; }); }
    [[nodiscard]] double window_duration() const { return read([](const auto& r) { return r.window_duration; }); }
    [[nodiscard]] double nyquist_frequency() const { return read([](const auto& r) { return r.nyquist_frequency; }); }
    [[nodiscard]] bool valid() const { return read([](const auto& r) { return r.valid; }); }
    [[nodiscard]] QString status_text() const;

    Q_INVOKABLE QVariantList magnitudes() const;
    Q_INVOKABLE QVariantList phases() const;
    Q_INVOKABLE QVariantList frequencies() const;
    // Min/max envelope of the magnitudes for `columns` plot columns (cached).
    Q_INVOKABLE QVariantList envelope(int columns) const;

    // New samples (true) or a changed configuration (false): schedule a calculation.
    void request(bool new_samples = false);
    // Drops the current result, for data that no longer matches it.
    void clear();

    [[nodiscard]] bool pending() const noexcept { return pending_; }
    [[nodiscard]] dsp::FftResult result() const;

signals:
    void configChanged();
    void resultUpdated();
    void statusChanged();

private:
    void changed();

    Source source_;
    bool enabled_{false};
    int channel_{0};
    int window_{1}; // Hanning
    int scale_{1};  // dB
    int size_{dsp::FftProcessor::DEFAULT_FFT_SAMPLES};

    mutable std::mutex mutex_;
    dsp::FftResult result_{};
    mutable QVariantList envelope_cache_;
    mutable std::size_t envelope_buckets_{};
    std::uint64_t request_{};
    std::uint64_t configuration_{};
    bool pending_{false};
};

} // namespace hantek::presentation
