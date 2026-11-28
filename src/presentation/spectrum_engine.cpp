#include "hantek/presentation/spectrum_engine.hpp"

#include <QFutureWatcher>
#include <QPointF>
#include <QtConcurrentRun>

#include <algorithm>

namespace hantek::presentation {

bool SpectrumEngine::changed(bool value) {
    if (value) request();
    return value;
}

bool SpectrumEngine::set_enabled(bool enabled) {
    if (enabled_ == enabled) return false;
    enabled_ = enabled;
    return changed(true);
}
bool SpectrumEngine::set_channel(int channel) {
    if (channel_ == channel || channel < 0 || channel >= 8) return false;
    channel_ = channel;
    return changed(true);
}
bool SpectrumEngine::set_window(int window) {
    if (window_ == window || window < 0 || window > 5) return false;
    window_ = window;
    return changed(true);
}
bool SpectrumEngine::set_scale(int scale) {
    if (scale_ == scale || scale < 0 || scale > 3) return false;
    scale_ = scale;
    return changed(true);
}
bool SpectrumEngine::set_size(int size) {
    if (size_ == size || !dsp::FftProcessor::valid_configured_size(size)) return false;
    size_ = size;
    return changed(true);
}

dsp::FftResult SpectrumEngine::result() const {
    std::lock_guard lock(mutex_);
    return result_;
}

void SpectrumEngine::clear() {
    {
        std::lock_guard lock(mutex_);
        result_ = {};
        envelope_cache_.clear();
    }
    emit resultUpdated();
}

void SpectrumEngine::request(bool new_samples) {
    const auto request = ++request_;
    if (!new_samples) {
        // A configuration change invalidates any running calculation's result.
        ++configuration_;
        bool invalidated = false;
        {
            std::lock_guard lock(mutex_);
            invalidated = result_.valid;
            result_ = {};
            envelope_cache_.clear();
        }
        if (invalidated) emit resultUpdated();
    }
    if (!enabled_) {
        if (!new_samples) emit statusChanged();
        return;
    }
    // A running calculation picks this request up when it finishes.
    if (pending_) return;
    const auto points = static_cast<std::size_t>(size_ > 0 ? size_ : 1024);
    auto input = source_ ? source_(channel_, points) : std::nullopt;
    if (!input || input->samples.size() < 16 || input->sample_rate_hz <= 0.0) {
        ++configuration_;
        {
            std::lock_guard lock(mutex_);
            result_ = {};
            envelope_cache_.clear();
        }
        emit resultUpdated();
        emit statusChanged();
        return;
    }
    const auto window = static_cast<dsp::FftWindowType>(std::clamp(window_, 0, 5));
    const auto scale = static_cast<dsp::FftScaleType>(std::clamp(scale_, 0, 3));
    const auto configuration = configuration_;
    pending_ = true;
    auto* watcher = new QFutureWatcher<dsp::FftResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, request, configuration] {
        watcher->deleteLater();
        pending_ = false;
        if (enabled_ && configuration == configuration_) {
            {
                std::lock_guard lock(mutex_);
                result_ = watcher->result();
                envelope_cache_.clear();
            }
            emit resultUpdated();
            emit statusChanged();
        }
        if (enabled_ && request != request_) this->request(true);
    });
    watcher->setFuture(QtConcurrent::run([input = std::move(*input), window, scale, points] {
        return dsp::FftProcessor::compute(input.samples, input.sample_rate_hz, window, scale, points);
    }));
    bool valid;
    {
        std::lock_guard lock(mutex_);
        valid = result_.valid;
    }
    if (!valid) emit statusChanged();
}

QVariantList SpectrumEngine::envelope(int columns) const {
    std::lock_guard lock(mutex_);
    const auto& bins = result_.magnitudes;
    if (columns <= 0 || bins.size() < 2) return {};
    const auto buckets = std::min(bins.size(), static_cast<std::size_t>(std::min(columns, 4096)));
    if (envelope_buckets_ == buckets && !envelope_cache_.isEmpty()) return envelope_cache_;
    QVariantList points;
    points.reserve(static_cast<qsizetype>(2 * buckets + 2));
    const auto append = [&](std::size_t index) {
        const double x = static_cast<double>(index) / static_cast<double>(bins.size() - 1);
        points.append(QPointF(x, bins[index]));
    };
    append(0);
    for (std::size_t bucket = 0; bucket < buckets; ++bucket) {
        const auto begin = bins.begin() + static_cast<std::ptrdiff_t>(bucket * bins.size() / buckets);
        const auto end = bins.begin() + static_cast<std::ptrdiff_t>((bucket + 1) * bins.size() / buckets);
        const auto [minimum, maximum] = std::minmax_element(begin, end);
        const auto [first, last] = std::minmax(minimum, maximum);
        if (first != bins.begin() && first != bins.end() - 1) append(static_cast<std::size_t>(first - bins.begin()));
        if (last != first && last != bins.end() - 1) append(static_cast<std::size_t>(last - bins.begin()));
    }
    append(bins.size() - 1);
    envelope_buckets_ = buckets;
    envelope_cache_ = std::move(points);
    return envelope_cache_;
}

} // namespace hantek::presentation
