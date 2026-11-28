#pragma once
// The recording being replayed (ReplayState) as QML sees it:
// scopeController.replay. Position, indexing, overview and export progress
// are properties here; loading, seeking and exporting stay on the controller
// because they change what the display shows.
#include "hantek/presentation/replay_state.hpp"

#include <QObject>
#include <QString>
#include <QVariantList>

namespace hantek::presentation {

class ReplaySession : public QObject, public ReplayState {
    Q_OBJECT
    Q_PROPERTY(QString position READ position_text NOTIFY positionChanged)
    Q_PROPERTY(bool indexing READ indexing NOTIFY positionChanged)
    Q_PROPERTY(int blockCount READ block_count NOTIFY positionChanged)
    Q_PROPERTY(double durationSeconds READ duration_seconds NOTIFY positionChanged)
    Q_PROPERTY(int blockNumber READ block_number NOTIFY positionChanged)
    Q_PROPERTY(qulonglong cacheBytes READ cache_size NOTIFY positionChanged)
    Q_PROPERTY(QVariantList overview READ overview_bins NOTIFY overviewChanged)
    Q_PROPERTY(int overviewChannel READ overview_source NOTIFY overviewChanged)
    Q_PROPERTY(bool csvLoaded READ csv_loaded NOTIFY positionChanged)
    Q_PROPERTY(bool drcLoaded READ drc_loaded NOTIFY positionChanged)
    Q_PROPERTY(bool exportBusy READ export_busy NOTIFY exportChanged)
    Q_PROPERTY(QString exportStatus READ export_text NOTIFY exportChanged)
    Q_PROPERTY(QString gapNeighborAction READ gap_neighbor_action NOTIFY positionChanged)
public:
    explicit ReplaySession(QObject* parent = nullptr) : QObject(parent) {}

    [[nodiscard]] QString position_text() const { return position; }
    [[nodiscard]] bool indexing() const noexcept { return bool(index_cancel); }
    [[nodiscard]] int block_count() const;
    [[nodiscard]] double duration_seconds() const;
    [[nodiscard]] int block_number() const;   // the block on screen, 1-based
    [[nodiscard]] qulonglong cache_size() const noexcept { return index ? cache_bytes : 0; }
    [[nodiscard]] QVariantList overview_bins() const { return index ? overview : QVariantList{}; }
    [[nodiscard]] int overview_source() const { return index ? overview_channel : 0; }
    [[nodiscard]] bool csv_loaded() const noexcept { return scope_csv_loaded; }
    [[nodiscard]] bool drc_loaded() const noexcept { return bool(drc); }
    [[nodiscard]] bool export_busy() const { return bool(export_cancel); }
    [[nodiscard]] QString export_text() const { return export_status; }
    [[nodiscard]] QString gap_neighbor_action() const;   // label of the gap-neighbour button

signals:
    void positionChanged();
    void overviewChanged();
    void exportChanged();
};

} // namespace hantek::presentation
