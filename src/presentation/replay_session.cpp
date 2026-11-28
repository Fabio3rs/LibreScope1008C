#include "hantek/presentation/replay_session.hpp"

#include "hantek/recording/streaming_exporter.hpp"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QPromise>
#include <QUrl>
#include <QtConcurrentRun>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>

namespace hantek::presentation {

int ReplaySession::block_count() const {
    constexpr auto max = static_cast<size_t>(std::numeric_limits<int>::max());
    if (drc) return static_cast<int>(std::min(drc->frame_count(), max));
    if (!index) return 0;
    return static_cast<int>(std::min(index->total_blocks(), max));
}

double ReplaySession::duration_seconds() const {
    return index ? index->total_duration_seconds() : 0.0;
}

int ReplaySession::block_number() const {
    const auto displayed = block > 0 && gap_neighbor && gap_neighbor->showing_before ? block - 1 : block;
    return static_cast<int>(std::min(displayed, static_cast<size_t>(block_count())));
}

QString ReplaySession::gap_neighbor_action() const {
    if (!gap_neighbor) return {};
    if (!gap_neighbor->showing_before) return tr("Antes da lacuna");
    return eof ? tr("Fim da captura") : tr("Após a lacuna");
}

void ReplaySession::cancel_indexing() {
    if (index_cancel) index_cancel->store(true);
    index_cancel.reset();
}

void ReplaySession::index_drc(const QString& local, DrcReady ready) {
    cancel_indexing();
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    index_cancel = cancel;
    position = tr("Indexando DRC");
    emit positionChanged();
    using Index = std::shared_ptr<storage::IndexedScopeDrcSession>;
    auto* watcher = new QFutureWatcher<Index>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, local, ready = std::move(ready)] {
        auto index = watcher->result();
        watcher->deleteLater();
        if (cancel != index_cancel) return;
        index_cancel.reset();
        if (!index) {
            position = tr("Falha ao abrir o segmento DRC.");
            emit positionChanged();
            return;
        }
        auto first = index->read_display_frame(0, 1'048'576);
        if (!first) {
            position = tr("Falha ao ler o primeiro quadro DRC.");
            emit positionChanged();
            return;
        }
        stop.request_stop();
        reader.reset();
        this->index.reset();
        drc = std::move(index);
        path = local;
        pending = eof = false;
        gap_neighbor.reset();
        scope_csv_loaded = false;
        emit overviewChanged();
        ready(std::move(*first));
    });
    watcher->setFuture(QtConcurrent::run([cancel, source = QFileInfo(local).filesystemFilePath()]() -> Index {
        if (cancel->load()) return {};
        auto index = storage::IndexedScopeDrcSession::open(source, cancel.get());
        return index && !cancel->load() ? std::make_shared<storage::IndexedScopeDrcSession>(std::move(*index)) : Index{};
    }));
}

void ReplaySession::index_manifest(const QString& local, IndexReady ready) {
    cancel_indexing();
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    index_cancel = cancel;
    position = tr("Indexando sessão");
    emit positionChanged();
    const auto index = std::make_shared<recording::IndexedCaptureReader>(
        recording::IndexedCaptureReader::EnvelopeMode::Overview);
    struct Overview {
        core::DeviceError error = core::DeviceError::None;
        int channel = 0;
        QVariantList bins;
    };
    auto* watcher = new QFutureWatcher<Overview>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, index, cancel, ready = std::move(ready)] {
        auto overview = watcher->result();
        watcher->deleteLater();
        if (cancel != index_cancel) return;
        index_cancel.reset();
        if (overview.error != core::DeviceError::None) {
            position = tr("Falha ao abrir sessão: %1").arg(QString::fromLatin1(core::to_string(overview.error).data()));
            if (overview.error != core::DeviceError::OperationCancelled) {
                position += " | " + tr("Para reconstruir o manifesto, use librescope_recovery --rebuild-manifest.");
            }
            emit positionChanged();
            return;
        }
        reader.reset();
        this->index = index;
        this->overview = std::move(overview.bins);
        overview_channel = overview.channel;
        ready();
    });
    watcher->setFuture(QtConcurrent::run([index, cancel, source = QFileInfo(local).filesystemFilePath()] {
        const auto opened = index->open_session(source, cancel.get());
        Overview result;
        if (!opened) {
            result.error = opened.error();
            return result;
        }
        const auto mask = index->channel_mask(0, 1);
        if (!mask) return result;
        const auto channel = std::countr_zero(mask);
        result.channel = channel + 1;
        std::vector<float> minimum, maximum;
        std::vector<bool> gaps;
        std::vector<size_t> targets;
        index->get_session_envelope(channel, minimum, maximum, 256, &gaps, &targets);
        result.bins.reserve(static_cast<qsizetype>(minimum.size()));
        for (size_t i = 0; i < minimum.size(); ++i) {
            QVariantList bin{QVariant{}, QVariant{}, static_cast<bool>(gaps[i]),
                             QVariant::fromValue(static_cast<qulonglong>(targets[i]))};
            if (std::isfinite(minimum[i]) && std::isfinite(maximum[i])) {
                bin[0] = minimum[i];
                bin[1] = maximum[i];
            }
            result.bins.append(QVariant::fromValue(std::move(bin)));
        }
        return result;
    }));
}

bool ReplaySession::exportCsv(const QString& filePath, const QString& timeReference, bool displayedBlockOnly) {
    const auto context = export_context_ ? export_context_() : ExportContext{};
    const bool is_drc = bool(drc);
    if ((!can_export(context.replay_mode) && !is_drc) || indexing() ||
        export_busy() || filePath.isEmpty()) return false;
    if (is_drc && (displayedBlockOnly || !timeReference.isEmpty())) return false;
    auto reference = recording::TimeReference::RelativeSeconds;
    if (timeReference == "sample") reference = recording::TimeReference::SampleIndex;
    else if (timeReference == "absolute") reference = recording::TimeReference::AbsoluteTimestamp;
    else if (!timeReference.isEmpty()) return false;
    const bool is_manifest = bool(index);
    recording::ExportOptions options;
    options.time_reference = reference;
    if (displayedBlockOnly) {
        const auto number = block_number();
        if (!is_manifest || indexing() || pending || context.running ||
            !context.analysis_window || number < 1) return false;
        const auto entry = index->index_entry(static_cast<size_t>(number - 1));
        options.start_sample = entry.global_sample_offset;
        options.sample_count = entry.points_per_channel;
        if (options.time_reference == recording::TimeReference::RelativeSeconds && !context.timing_available)
            options.time_reference = recording::TimeReference::SampleIndex;
    } else {
        // Bounded streaming batch measured on both NTFS and ext4.
        options.chunk_samples = 16'384;
    }
    const auto source = QFileInfo(path).filesystemFilePath();
    const QUrl url(filePath);
    const auto output = QFileInfo(url.isLocalFile() ? url.toLocalFile() : filePath).filesystemFilePath();
    const auto block_index = displayedBlockOnly ? index : nullptr;
    export_cancel = std::make_shared<std::atomic<bool>>(false);
    export_status = block_index ? tr("Escrevendo CSV (0%)") : tr("Indexando para exportação");
    emit exportChanged();
    using ReplayExportResult = std::expected<recording::ExportSummary, core::DeviceError>;
    auto* watcher = new QFutureWatcher<ReplayExportResult>(this);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, [this](int progress) {
        if (progress <= 0 || !export_cancel || export_cancel->load()) return;
        export_status = tr("Escrevendo CSV (%1%)").arg(progress - 1);
        emit exportChanged();
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        export_cancel.reset();
        if (!result && result.error() == core::DeviceError::OperationCancelled) {
            export_status = tr("Exportação cancelada");
        } else if (!result) {
            export_status = tr("Exportação interrompida: %1")
                .arg(QString::fromLatin1(core::to_string(result.error()).data()));
        } else if (result->gaps_recorded == 1) {
            export_status = tr("Captura exportada com uma lacuna");
        } else if (result->gaps_recorded > 1) {
            export_status = tr("Captura exportada com %1 lacunas").arg(result->gaps_recorded);
        } else {
            export_status = tr("Captura exportada");
        }
        if (result && result->host_time_regressions) {
            export_status += tr(" | Retrocessos no tempo do host (%1)").arg(result->host_time_regressions);
        }
        emit exportChanged();
    });
    watcher->setFuture(QtConcurrent::run([source, output, options, is_manifest, is_drc, block_index, cancel = export_cancel]
                                       (QPromise<ReplayExportResult>& promise) mutable {
        promise.setProgressRange(0, 100);
        if (is_drc) {
            const auto result = storage::export_scope_drc_csv(source, output, true, cancel.get(),
                [&](std::size_t frames_written, std::size_t total_frames) {
                    promise.setProgressValue(1 + static_cast<int>(100.0 * frames_written / total_frames));
                });
            if (!result) {
                const auto error = result.error();
                promise.addResult(std::unexpected(
                    error == storage::ScopeDrcError::Cancelled ? core::DeviceError::OperationCancelled :
                    error == storage::ScopeDrcError::UnsupportedProbe ? core::DeviceError::NotSupported :
                    core::DeviceError::IoError));
            } else {
                recording::ExportSummary summary;
                summary.gaps_recorded = result->gaps;
                promise.addResult(std::move(summary));
            }
            return;
        }
        std::optional<recording::IndexedCaptureReader> standalone;
        auto* reader = block_index.get();
        if (!reader) {
            reader = &standalone.emplace(recording::IndexedCaptureReader::EnvelopeMode::Skip);
            reader->set_cache_memory_limit(0);
            const auto opened = is_manifest ? reader->open_session(source, cancel.get())
                                            : reader->open_file(source, cancel.get());
            if (!opened) {
                promise.addResult(std::unexpected(opened.error()));
                return;
            }
        }
        promise.setProgressValue(1);
        recording::StreamingExporter exporter;
        if (!block_index && options.time_reference == recording::TimeReference::RelativeSeconds &&
            reader->total_duration_seconds() <= 0)
            options.time_reference = recording::TimeReference::SampleIndex;
        const auto result = exporter.export_to_file(*reader, output, options, [&](const recording::ExportProgress& progress) {
            const auto percent = static_cast<int>(100 * std::clamp(progress.progress_fraction, 0.0, 0.99));
            promise.setProgressValue(percent + 1);
            return !cancel->load();
        }, cancel.get());
        promise.addResult(result);
    }));
    return true;
}

void ReplaySession::cancelExport() {
    if (!export_cancel || export_cancel->exchange(true)) return;
    export_status = tr("Cancelando exportação");
    emit exportChanged();
}

} // namespace hantek::presentation
