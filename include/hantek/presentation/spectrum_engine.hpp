#pragma once
// FFT of one channel of the displayed data, computed off the GUI thread.
//
// The engine owns the spectrum settings and the latest result. It asks its
// source for the current window when a calculation is due, keeps at most one
// calculation running, and recomputes once more when newer samples arrived
// meanwhile. Results of a superseded configuration are discarded.
#include "hantek/dsp/fft_processor.hpp"

#include <QObject>
#include <QVariantList>

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <vector>

namespace hantek::presentation {

class SpectrumEngine : public QObject {
    Q_OBJECT
public:
    struct Input {
        std::vector<float> samples;
        double sample_rate_hz{};
    };
    // Returns up to `points` samples of `channel`, or nullopt when unavailable.
    using Source = std::function<std::optional<Input>(int channel, std::size_t points)>;

    explicit SpectrumEngine(QObject* parent = nullptr) : QObject(parent) {}
    void set_source(Source source) { source_ = std::move(source); }

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] int channel() const noexcept { return channel_; }
    [[nodiscard]] int window() const noexcept { return window_; }
    [[nodiscard]] int scale() const noexcept { return scale_; }
    [[nodiscard]] int size() const noexcept { return size_; }
    // Setters validate, recompute and return whether the setting changed.
    bool set_enabled(bool enabled);
    bool set_channel(int channel);
    bool set_window(int window);
    bool set_scale(int scale);
    bool set_size(int size);

    // New samples (true) or a changed configuration (false): schedule a calculation.
    void request(bool new_samples = false);
    // Drops the current result, for data that no longer matches it.
    void clear();

    [[nodiscard]] bool pending() const noexcept { return pending_; }
    [[nodiscard]] dsp::FftResult result() const;
    template <class F> decltype(auto) read(F&& f) const {
        std::lock_guard lock(mutex_);
        return std::forward<F>(f)(result_);
    }
    // Min/max envelope of the magnitudes for `columns` plot columns (cached).
    [[nodiscard]] QVariantList envelope(int columns) const;

signals:
    void resultUpdated();
    void statusChanged();

private:
    bool changed(bool value);

    Source source_;
    bool enabled_{false};
    int channel_{0};
    int window_{1}; // Hanning
    int scale_{1};  // dB
    int size_{1024};

    mutable std::mutex mutex_;
    dsp::FftResult result_{};
    mutable QVariantList envelope_cache_;
    mutable std::size_t envelope_buckets_{};
    std::uint64_t request_{};
    std::uint64_t configuration_{};
    bool pending_{false};
};

} // namespace hantek::presentation
