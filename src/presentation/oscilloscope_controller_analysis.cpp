// OscilloscopeController: FFT, MATH, X-Y, cursors and reference traces computed from the displayed data.
#include "hantek/presentation/oscilloscope_controller.hpp"
#include "hantek/dsp/measurements.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QFutureWatcher>
#include <QPromise>
#include <QUrl>
#include <QtConcurrentRun>
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/storage/scope_csv.hpp"
#include <QJsonDocument>
#include <QJsonArray>
#include "hantek/service/socket_name.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/service/ipc_limits.hpp"
#include "hantek/protocol/packets.hpp"
#include <QLocale>
#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include "hantek/storage/scope_set.hpp"
#include <cmath>
#include <filesystem>
#include <tuple>
#include "hantek/core/amr_parser.hpp"
#include "hantek/automotive/preset_database.hpp"
#include "hantek/automotive/catalog.hpp"
#include "hantek/automotive/ignition_analyzer.hpp"

namespace hantek::presentation {

// The spectrum is computed by SpectrumEngine from the channel window this
// controller currently displays.
void OscilloscopeController::setup_spectrum() {
    spectrum_.set_source([this](int channel, std::size_t points)
                             -> std::expected<SpectrumEngine::Input, QString> {
        std::scoped_lock lock(data_mutex_);
        if (channel < 0 || channel >= ANALOG_CHANNEL_COUNT ||
            !latest_batch_.has_voltage_samples(channel)) {
            return std::unexpected(
                tr("Canal selecionado sem amostras para FFT."));
        }
        if (!latest_batch_.is_sample_rate_valid()) {
            return std::unexpected(
                tr("Taxa de amostragem indisponível para FFT."));
        }
        const auto& samples = latest_batch_.channels[channel];
        if (samples.size() < dsp::FftProcessor::MIN_INPUT_SAMPLES) {
            return std::unexpected(
                tr("FFT requer pelo menos 16 amostras. Trecho atual: %1.")
                    .arg(samples.size()));
        }
        return SpectrumEngine::Input{
            std::vector<float>(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(std::min(samples.size(), points))),
            latest_batch_.sample_rate_hz};
    });
    // Deep Roll FFTs change what the service sends.
    connect(&spectrum_, &SpectrumEngine::configChanged, this, [this] { update_service_subscription(); });
}

void OscilloscopeController::refresh_replay_analysis() {
    int points;
    {
        std::scoped_lock lock(data_mutex_);
        points = static_cast<int>(latest_batch_.max_voltage_sample_count());
    }
    if (analysis_window_points_ != points) {
        analysis_window_points_ = points;
        emit historyTelemetryChanged();
    }
    spectrum_.clear();
    spectrum_.request();
    trigger_math_calculation();
    trigger_xy_calculation();
    trigger_cursor_calculation();
}

void OscilloscopeController::trigger_fft_calculation(bool new_samples) {
    spectrum_.request(new_samples);
}

// The displayed window of a channel, for MATH and X-Y.
std::optional<ChannelWindow> OscilloscopeController::channel_window(int channel) const {
    std::scoped_lock lock(data_mutex_);
    if (!latest_batch_.is_sample_rate_valid() || channel < 0 || channel >= ANALOG_CHANNEL_COUNT ||
        !latest_batch_.has_voltage_samples(channel)) {
        return std::nullopt;
    }
    return ChannelWindow{latest_batch_.channels[channel], latest_batch_.sample_rate_hz,
                         latest_batch_.transforms[channel].unit};
}

// X-Y is computed by XyEngine from the same windows.
void OscilloscopeController::setup_xy() {
    xy_.set_source([this](int channel) { return channel_window(channel); });
}

// MATH is computed by MathEngine from the displayed channel windows.
void OscilloscopeController::setup_math() {
    math_.set_source([this](int channel) { return channel_window(channel); });
}







void OscilloscopeController::trigger_math_calculation() { math_.compute(); }





void OscilloscopeController::trigger_xy_calculation() { xy_.compute(); }

// Cursor readouts are computed by CursorEngine from the selected source.
void OscilloscopeController::setup_cursors() {
    cursors_.set_input([this](int source) -> std::optional<CursorEngine::Input> {
        if (source >= 0 && source < CursorEngine::MATH_SOURCE_INDEX) {
            std::scoped_lock lock(data_mutex_);
            if (!latest_batch_.has_voltage_samples(source)) {
                return std::nullopt;
            }
            const bool time_available = latest_batch_.is_sample_rate_valid();
            return CursorEngine::Input{latest_batch_.transforms[source].unit, latest_batch_.channels[source],
                                       latest_batch_.sample_rate_hz, time_available};
        }
        if (source == CursorEngine::MATH_SOURCE_INDEX) {
            return math_.read(
                [](const auto &r) -> std::optional<CursorEngine::Input> {
                    if (!r.valid) {
                        return std::nullopt;
                    }
                    return CursorEngine::Input{r.unit, r.samples,
                                               r.sample_rate_hz, true};
                });
        }
        if (source == CursorEngine::REFERENCE_SOURCE_INDEX) {
            return reference_.read([](const auto &ref)
                                       -> std::optional<CursorEngine::Input> {
                if (ref.empty()) {
                    return std::nullopt;
                }
                const auto rate = ref.sample_rate_hz;
                return CursorEngine::Input{ref.unit, ref.samples, rate, std::isfinite(rate) && rate > 0.0};
            });
        }
        return std::nullopt;
    });
    connect(&cursors_, &CursorEngine::readoutsChanged, this, &OscilloscopeController::cursorReadoutsChanged);
    reference_.set_capture([this](int channel) { return capture_reference(channel); });
    connect(&preferences_, &InterfacePreferences::themeChanged, this, [this] { emit channelConfigChanged(-1); });
    connect(&preferences_, &InterfacePreferences::languageChanged, this, &OscilloscopeController::measurementsUpdated);
    connect(&reference_, &ReferenceChannel::changed, this, [this] {
        if (cursors_.mode() > 0 && cursors_.source() == CursorEngine::REFERENCE_SOURCE_INDEX) {
            trigger_cursor_calculation();
        }
    });
}



void OscilloscopeController::trigger_cursor_calculation() { cursors_.compute(); }

std::expected<dsp::ReferenceTrace, QString> OscilloscopeController::capture_reference(int source_channel) {
    if (source_channel < 0 || source_channel >= ANALOG_CHANNEL_COUNT) {
        return std::unexpected(QString("Canal de referência inválido."));
    }
    core::SampleBatch batch_copy;
    bool has_acquisition_metadata;
    {
        std::scoped_lock lock(data_mutex_);
        batch_copy.copy_metadata_from(latest_batch_);
        batch_copy.channels[source_channel] = latest_batch_.channels[source_channel];
        has_acquisition_metadata = mode_ != 2 || service_analysis_has_transforms_;
    }
    auto ref = dsp::ReferenceManager::capture_from_channel(
        source_channel, batch_copy, batch_copy.transforms[source_channel], "REF");
    if (!has_acquisition_metadata) {
        ref.acquisition.reset();
    }
    if (ref.empty()) {
        return std::unexpected(QString(
            "O canal selecionado ainda não tem amostras para capturar."));
    }
    ref.display_volt_div = channels_[source_channel].volt_div;
    ref.display_offset_volts = channels_[source_channel].offset_volts;
    return ref;
}

} // namespace hantek::presentation
