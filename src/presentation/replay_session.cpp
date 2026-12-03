#include "hantek/presentation/replay_session.hpp"

#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/service/acquisition.hpp"
#include "hantek/storage/scope_csv.hpp"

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

namespace {

constexpr int DRC_DISPLAY_FRAME_MAX_SAMPLES = 1'048'576;

} // namespace

int ReplaySession::block_count() const {
    constexpr auto max = static_cast<size_t>(std::numeric_limits<int>::max());
    if (drc) {
        return static_cast<int>(std::min(drc->frame_count(), max));
    }
    if (!index) {
        return 0;
    }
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
    if (!gap_neighbor) {
        return {};
    }
    if (!gap_neighbor->showing_before) {
        return tr("Antes da lacuna");
    }
    return eof ? tr("Fim da captura") : tr("Após a lacuna");
}

void ReplaySession::cancel_indexing() {
    if (index_cancel) {
        index_cancel->store(true);
    }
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
        if (cancel != index_cancel) {
            return;
        }
        index_cancel.reset();
        if (!index) {
            position = tr("Falha ao abrir o segmento DRC.");
            emit positionChanged();
            return;
        }
        auto first = index->read_display_frame(0, DRC_DISPLAY_FRAME_MAX_SAMPLES);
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
    watcher->setFuture(QtConcurrent::run(
        [cancel, source = QFileInfo(local).filesystemFilePath()]() -> Index {
            if (cancel->load()) {
                return {};
            }
            auto index =
                storage::IndexedScopeDrcSession::open(source, cancel.get());
            return index && !cancel->load()
                       ? std::make_shared<storage::IndexedScopeDrcSession>(
                             std::move(*index))
                       : Index{};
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
        if (cancel != index_cancel) {
            return;
        }
        index_cancel.reset();
        if (overview.error != core::DeviceError::None) {
            position = tr("Falha ao abrir sessão: %1").arg(QString::fromLatin1(core::to_string(overview.error).data()));
            if (overview.error != core::DeviceError::OperationCancelled) {
                position += " | " + tr("Abra Funções → Ferramentas da captura para tentar recuperar a sessão.");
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
        if (!mask) {
            return result;
        }
        const auto channel = std::countr_zero(mask);
        result.channel = channel + 1;
        std::vector<float> minimum, maximum;
        std::vector<bool> gaps;
        std::vector<size_t> targets;
        constexpr int REPLAY_OVERVIEW_MAX_BINS = 256;
        index->get_session_envelope(channel, minimum, maximum, REPLAY_OVERVIEW_MAX_BINS, &gaps, &targets);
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
        export_busy() || filePath.isEmpty()) {
        return false;
    }
    if (is_drc && (displayedBlockOnly || !timeReference.isEmpty())) {
        return false;
    }
    auto reference = recording::TimeReference::RelativeSeconds;
    if (timeReference == "sample") {
        reference = recording::TimeReference::SampleIndex;
    } else if (timeReference == "absolute") {
        reference = recording::TimeReference::AbsoluteTimestamp;
    } else if (!timeReference.isEmpty()) {
        return false;
    }
    const bool is_manifest = bool(index);
    recording::ExportOptions options;
    options.time_reference = reference;
    if (displayedBlockOnly) {
        const auto number = block_number();
        if (!is_manifest || indexing() || pending || context.running ||
            !context.analysis_window || number < 1) {
            return false;
        }
        const auto entry = index->index_entry(static_cast<size_t>(number - 1));
        options.start_sample = entry.global_sample_offset;
        options.sample_count = entry.points_per_channel;
        if (options.time_reference ==
                recording::TimeReference::RelativeSeconds &&
            !context.timing_available) {
            options.time_reference = recording::TimeReference::SampleIndex;
        }
    } else {
        // Bounded streaming batch measured on both NTFS and ext4.
        constexpr int FULL_REPLAY_EXPORT_CHUNK_SAMPLES = 16'384;
        options.chunk_samples = FULL_REPLAY_EXPORT_CHUNK_SAMPLES;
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
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this,
            [this](int progress) {
                if (progress <= 0 || !export_cancel || export_cancel->load()) {
                    return;
                }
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
        constexpr int EXPORT_PROGRESS_MAX_PERCENT = 100;
        promise.setProgressRange(0, EXPORT_PROGRESS_MAX_PERCENT);
        if (is_drc) {
            const auto result = storage::export_scope_drc_csv(source, output, true, cancel.get(),
                [&](std::size_t frames_written, std::size_t total_frames) {
                    promise.setProgressValue(1 + static_cast<int>(
                        static_cast<double>(EXPORT_PROGRESS_MAX_PERCENT) * frames_written / total_frames));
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
        if (!block_index &&
            options.time_reference ==
                recording::TimeReference::RelativeSeconds &&
            reader->total_duration_seconds() <= 0) {
            options.time_reference = recording::TimeReference::SampleIndex;
        }
        const auto result = exporter.export_to_file(*reader, output, options, [&](const recording::ExportProgress& progress) {
            const auto percent = static_cast<int>(EXPORT_PROGRESS_MAX_PERCENT *
                                                 std::clamp(progress.progress_fraction, 0.0, 0.99));
            promise.setProgressValue(percent + 1);
            return !cancel->load();
        }, cancel.get());
        promise.addResult(result);
    }));
    return true;
}

void ReplaySession::cancelExport() {
    if (!export_cancel || export_cancel->exchange(true)) {
        return;
    }
    export_status = tr("Cancelando exportação");
    emit exportChanged();
}

// ---------------------------------------------------------------------------
// Loading, seeking and stepping. Frames reach the screen through Display.

bool ReplaySession::loadScopeCsv(const QString& file) {
    const QUrl url(file);
    const auto local = url.isLocalFile() ? url.toLocalFile() : file;
    auto capture = storage::read_scope_csv(QFileInfo(local).filesystemFilePath());
    if (!capture) {
        using storage::ScopeCsvError;
        switch (capture.error()) {
        case ScopeCsvError::OpenFailed: position = tr("Não foi possível abrir o CSV."); break;
        case ScopeCsvError::InvalidHeader:
            position = tr("Cabeçalho inválido. Selecione um CSV nativo do Scope.exe.");
            break;
        case ScopeCsvError::InvalidSample: position = tr("O CSV contém uma amostra inválida."); break;
        case ScopeCsvError::SampleCountMismatch: position = tr("A contagem de amostras do CSV difere de #SIZE."); break;
        case ScopeCsvError::ReadFailed: position = tr("Falha durante a leitura do CSV."); break;
        case ScopeCsvError::TooFewSamples: position = tr("O CSV de compatibilidade requer pelo menos duas amostras."); break;
        case ScopeCsvError::IncompatibleScale: position = tr("Amostra ou escala fora da faixa do Scope.exe."); break;
        case ScopeCsvError::IncompatibleClock: position = tr("Base de tempo fora da tabela do Scope.exe."); break;
        }
        emit positionChanged();
        return false;
    }
    display_.enter();
    stop.request_stop();
    cancel_indexing();
    reader.reset();
    index.reset();
    gap_neighbor.reset();
    drc.reset();
    scope_csv_loaded = true;
    display_.name_source(QFileInfo(local).fileName());
    display_.show_channels(0x01);
    core::SampleBatch batch;
    batch.source = core::SignalSource::RecordingReplay;
    batch.time_quality = core::TimeQuality::Unknown;
    batch.channels[0] = std::move(capture->samples);
    const auto samples = batch.channels[0].size();
    display_.show_csv(batch);   // a loaded CSV starts a new local history
    position = tr("CSV Scope.exe · %1 amostras · Tempo desconhecido").arg(samples);
    emit positionChanged();
    emit overviewChanged();
    display_.notify();
    return true;
}

bool ReplaySession::loadScopeDrc(const QString& file) {
    const QUrl url(file);
    const auto local = url.isLocalFile() ? url.toLocalFile() : file;
    if (local.isEmpty()) {
        return false;
    }
    display_.enter();
    index_drc(local, [this, local](core::SampleBatch first) {
        display_.reset_rate();
        display_.name_source(QFileInfo(local).fileName());
        show_drc_frame(std::move(first));
    });
    return true;
}

void ReplaySession::show_drc_frame(core::SampleBatch batch) {
    const bool gap = batch.has_gap_before();
    block = batch.sequence_id;
    Display::Statistics statistics{};
    uint8_t mask = 0;
    for (std::size_t ch = 0; ch < statistics.size(); ++ch) {
        if (!batch.channels[ch].empty()) {
            mask |= static_cast<uint8_t>(1U << ch);
        }
        statistics[ch] = batch.calculate_statistics(ch);
    }
    display_.show_channels(mask);
    display_.show(std::move(batch), statistics);
    display_.refresh(true);
    position = tr("DRC · Quadro %1 · Tempo desconhecido").arg(block);
    if (gap) {
        position += tr(" · Lacuna antes deste quadro");
    }
    if (drc->has_terminal_gap() && block == drc->frame_count()) {
        position += tr(" · Lacuna após o último quadro legível");
    }
    if (drc->damaged_segment_count()) {
        position += tr(" · Segmentos com erro de leitura: %1")
                        .arg(drc->damaged_segment_count());
    }
    emit positionChanged();
    display_.notify();
}

bool ReplaySession::loadLsrec(const QString& file) {
    const QString local = QUrl(file).isLocalFile() ? QUrl(file).toLocalFile() : file;
    auto opened_reader = std::make_shared<recording::CaptureReader>();
    if (auto opened = opened_reader->open(service::argument_path(local.toUtf8().toStdString())); !opened) {
        position = tr("Falha ao abrir captura: %1").arg(QString::fromLatin1(recording::to_string(opened.error()).data()));
        emit positionChanged();
        return false;
    }
    display_.enter();
    cancel_indexing();
    index.reset();
    reader = std::move(opened_reader);
    begin(local, reader->header().active_channels_mask);
    return true;
}

bool ReplaySession::loadManifest(const QString& file) {
    const QUrl url(file);
    const auto local = url.isLocalFile() ? url.toLocalFile() : file;
    if (local.isEmpty()) {
        return false;
    }
    display_.enter();
    index_manifest(local, [this, local] {
        display_.halt();
        begin(local, index->channel_mask());
    });
    return true;
}

void ReplaySession::begin(const QString& local, uint8_t mask) {
    scope_csv_loaded = false;
    drc.reset();
    stop.request_stop();
    stop = std::stop_source{};
    block = 0;
    cache_bytes = 0;
    if (!export_busy()) {
        export_status.clear();
        emit exportChanged();
    }
    path = local;
    pending = eof = false;
    gap_neighbor.reset();
    position = tr("Lendo captura");
    display_.clear();
    display_.name_source(QFileInfo(local).fileName());
    display_.show_channels(mask);
    display_.refresh(false);
    emit positionChanged();
    emit overviewChanged();
    display_.notify();
    advance();
}

void ReplaySession::showGapNeighbor() {
    if (!gap_neighbor || pending || indexing()) {
        return;
    }
    if (display_.stepping()) {
        display_.halt();
    }
    display_.swap(*gap_neighbor);
    position.swap(gap_neighbor->position);
    gap_neighbor->showing_before = !gap_neighbor->showing_before;
    display_.refresh(true);
    emit positionChanged();
    display_.notify();
}

bool ReplaySession::seekBlock(int number) {
    if (index_cancel || pending || number < 1 || number > block_count()) {
        return false;
    }
    if (drc) {
        auto frame = drc->read_display_frame(static_cast<size_t>(number - 1), DRC_DISPLAY_FRAME_MAX_SAMPLES);
        if (!frame) {
            position = tr("Falha ao ler o quadro DRC %1.").arg(number);
            emit positionChanged();
            return false;
        }
        show_drc_frame(std::move(*frame));
        return true;
    }
    display_.halt();
    block = static_cast<size_t>(number - 1);
    eof = false;
    display_.clear();
    advance();
    return true;
}

bool ReplaySession::seekTime(double seconds) {
    if (!index || index_cancel || pending) {
        return false;
    }
    const auto target = index->seek_by_elapsed_seconds(seconds);
    if (!target || *target >= static_cast<size_t>(block_count())) {
        return false;
    }
    return seekBlock(static_cast<int>(*target + 1));
}

bool ReplaySession::seekOverviewBin(int bin) {
    if (!index || bin < 0 || bin >= overview.size()) {
        return false;
    }
    const auto target = overview[bin].toList().value(3).toULongLong();
    if (target >= static_cast<size_t>(std::numeric_limits<int>::max())) {
        return false;
    }
    return seekBlock(static_cast<int>(target + 1));
}

void ReplaySession::advance() {
    if (!can_export(display_.replay_mode()) || index_cancel || pending || eof) {
        return;
    }
    if (gap_neighbor) {
        gap_neighbor.reset();
        emit positionChanged();
    }
    const auto current_reader = reader;
    const auto current_index = index;
    const auto current_block = block;
    pending = true;
    auto* watcher = new QFutureWatcher<std::shared_ptr<ReplayFrame>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, current_reader, current_index] {
        const auto frame = watcher->result();
        watcher->deleteLater();
        if (current_reader != reader || current_index != index) {
            return;
        }
        pending = false;
        if (frame->cache_bytes) {
            cache_bytes = *frame->cache_bytes;
        }
        gap_neighbor.reset();
        if (frame->previous) {
            gap_neighbor = std::move(frame->previous);
        } else if (!current_index && frame->batch && !frame->gap.isEmpty()) {
            if (auto shown = display_.take()) {
                shown->position = position.section(" | ", 0, 0) + " | " + frame->gap;
                gap_neighbor = std::move(shown);
            }
        }
        if (frame->batch) {
            auto& batch = *frame->batch;
            position = tr("Bloco %1").arg(batch.sequence_id);
            if (current_index) {
                ++block;
            }
            if (current_reader &&
                recording::has_extended_capture_header(
                    current_reader->header().version) &&
                current_reader->header().sample_format ==
                    static_cast<uint8_t>(
                        recording::SampleStorageFormat::RawAdc12_Int16) &&
                !(current_reader->header().reserved_flags &
                  recording::HAS_CHANNEL_RANGES) &&
                !current_reader->transform_extension()) {
                position += tr(" (escala nominal presumida ±20 V)");
            }
            display_.show(std::move(batch), frame->stats);
        } else {
            // Indexed reads leave the cursor on the failed block so Step can retry it.
            eof = !current_index || frame->error.isEmpty();
            display_.halt();
            if (!frame->error.isEmpty() ||
                frame->batch.error() != recording::ReadError::EndOfFile) {
                display_.clear();
            }
            position = frame->batch.error() == recording::ReadError::EndOfFile ? tr("Fim da captura") :
                QString::fromLatin1(recording::to_string(frame->batch.error()).data());
        }
        if (!frame->gap.isEmpty()) {
            position += " | " + frame->gap;
        }
        if (frame->terminal_gap) {
            position += " | " + tr("Lacuna no fim da sessão");
        }
        if (!frame->gap.isEmpty() || frame->terminal_gap) {
            position += " | " + tr("Duração da lacuna desconhecida");
        }
        if (!frame->error.isEmpty()) {
            position = frame->error;
        }
        display_.refresh(true);
        emit positionChanged();
        display_.notify();
    });
    watcher->setFuture(QtConcurrent::run([current_reader, current_index, current_block, token = stop.get_token()] {
        return std::make_shared<ReplayFrame>(read_replay_frame(current_reader, current_index, current_block, token));
    }));
}

void ReplaySession::reset_for_amr() {
    stop.request_stop();
    cancel_indexing();
    reader.reset();
    index.reset();
    drc.reset();
    emit overviewChanged();
    gap_neighbor.reset();
    position.clear();
    emit positionChanged();
}

} // namespace hantek::presentation
