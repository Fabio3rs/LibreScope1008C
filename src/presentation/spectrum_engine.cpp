#include "hantek/presentation/spectrum_engine.hpp"
#include "hantek/core/samples.hpp"

#include <QFutureWatcher>
#include <QPointF>
#include <QtConcurrentRun>

#include <algorithm>

namespace hantek::presentation {

void SpectrumEngine::changed() {
    emit configChanged();
    request();
}

void SpectrumEngine::set_enabled(bool enabled) {
    if (enabled_ == enabled) {
        return;
    }
    enabled_ = enabled;
    changed();
}
void SpectrumEngine::set_channel(int channel) {
    if (channel_ == channel || channel < 0 || channel >= static_cast<int>(core::SampleBatch::CHANNEL_SLOTS)) {
        return;
    }
    channel_ = channel;
    changed();
}
void SpectrumEngine::set_window(int window) {
    if (window_ == window || window < static_cast<int>(dsp::FftWindowType::Rectangular) ||
        window > static_cast<int>(dsp::FftWindowType::Flattop)) {
        return;
    }
    window_ = window;
    changed();
}
void SpectrumEngine::set_scale(int scale) {
    if (scale_ == scale || scale < static_cast<int>(dsp::FftScaleType::Linear) ||
        scale > static_cast<int>(dsp::FftScaleType::LinearRms)) {
        return;
    }
    scale_ = scale;
    changed();
}
void SpectrumEngine::set_size(int size) {
    if (size_ == size || !dsp::FftProcessor::valid_configured_size(size)) {
        return;
    }
    size_ = size;
    changed();
}

dsp::FftResult SpectrumEngine::result() const {
    std::scoped_lock lock(mutex_);
    return result_;
}

QString SpectrumEngine::status_text() const {
    if (!enabled_) {
        return tr("FFT desativada.");
    }
    if (valid()) {
        return {};
    }
    // The source reports why the current window cannot be transformed.
    if (source_) {
        if (auto input = source_(channel_, dsp::FftProcessor::MIN_INPUT_SAMPLES); !input) {
            return input.error();
        }
    }
    if (pending_) {
        return tr("Calculando FFT…");
    }
    return tr("Trecho atual sem espectro válido.");
}

static QVariantList to_variant_list(const std::vector<double>& values) {
    QVariantList list;
    list.reserve(static_cast<qsizetype>(values.size()));
    for (const double v : values) {
        list.append(v);
    }
    return list;
}

QVariantList SpectrumEngine::magnitudes() const { return read([](const auto& r) { return to_variant_list(r.magnitudes); }); }
QVariantList SpectrumEngine::phases() const { return read([](const auto& r) { return to_variant_list(r.phases); }); }
QVariantList SpectrumEngine::frequencies() const {
    return read([](const auto& r) {
        QVariantList list;
        list.reserve(static_cast<qsizetype>(r.magnitudes.size()));
        for (std::size_t i = 0; i < r.magnitudes.size(); ++i) {
            list.append(static_cast<double>(i) * r.frequency_step);
        }
        return list;
    });
}

void SpectrumEngine::clear() {
    {
        std::scoped_lock lock(mutex_);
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
            std::scoped_lock lock(mutex_);
            invalidated = result_.valid;
            result_ = {};
            envelope_cache_.clear();
        }
        if (invalidated) {
            emit resultUpdated();
        }
    }
    if (!enabled_) {
        if (!new_samples) {
            emit statusChanged();
        }
        return;
    }
    const auto points = static_cast<std::size_t>(size_ > 0 ? size_ : dsp::FftProcessor::DEFAULT_FFT_SAMPLES);
    auto input = source_ ? source_(channel_, points) : std::unexpected(QString{});
    const bool transformable = input && input->samples.size() >= dsp::FftProcessor::MIN_INPUT_SAMPLES &&
                               input->sample_rate_hz > 0.0;
    // A running calculation picks this request up when it finishes. Samples
    // that cannot be transformed end it now: the result being computed (and
    // the one shown) belongs to older samples.
    if (pending_ && transformable) {
        return;
    }
    if (!transformable) {
        ++configuration_;
        {
            std::scoped_lock lock(mutex_);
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
                std::scoped_lock lock(mutex_);
                result_ = watcher->result();
                envelope_cache_.clear();
            }
            emit resultUpdated();
            emit statusChanged();
        }
        if (enabled_ && request != request_) {
            this->request(true);
        }
    });
    watcher->setFuture(QtConcurrent::run([input = std::move(*input), window, scale, points] {
        return dsp::FftProcessor::compute(input.samples, input.sample_rate_hz, window, scale, points);
    }));
    if (!valid()) {
        emit statusChanged();
    }
}

QVariantList SpectrumEngine::envelope(int columns) const {
    std::scoped_lock lock(mutex_);
    const auto& bins = result_.magnitudes;
    if (columns <= 0 || bins.size() < 2) {
        return {};
    }
    const auto buckets = std::min(bins.size(), static_cast<std::size_t>(std::min(columns, 4096)));
    if (envelope_buckets_ == buckets && !envelope_cache_.isEmpty()) {
        return envelope_cache_;
    }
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
        if (first != bins.begin() && first != bins.end() - 1) {
            append(static_cast<std::size_t>(first - bins.begin()));
        }
        if (last != first && last != bins.end() - 1) {
            append(static_cast<std::size_t>(last - bins.begin()));
        }
    }
    append(bins.size() - 1);
    envelope_buckets_ = buckets;
    envelope_cache_ = std::move(points);
    return envelope_cache_;
}

} // namespace hantek::presentation
