#pragma once
// The recording being replayed (ReplayState) as QML sees it:
// scopeController.replay. Loads, seeks and steps through LSREC captures,
// indexed sessions, Scope.exe DRC sessions and CSV files, exports them to CSV,
// and publishes position, indexing, overview and export progress. Frames reach
// the screen through Display, which the controller implements over its
// display state (batch, statistics, channels, analyses).
#include "hantek/presentation/replay_state.hpp"

#include <QObject>
#include <QString>
#include <QVariantList>

#include <array>
#include <functional>
#include <memory>
#include <optional>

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
    // What the export needs to know about the display.
    struct ExportContext {
        bool replay_mode{false};       // the controller is in replay mode
        bool running{false};           // the replay timer is stepping
        bool analysis_window{false};   // a displayed block exists to export
        bool timing_available{false};  // the displayed samples have a valid clock
    };
    // The display a replay drives.
    struct Display {
        using Statistics = std::array<core::ChannelStatistics, 8>;
        std::function<bool()> replay_mode;                     // the controller is in replay mode
        std::function<void()> enter;                           // switch to replay mode (or stop stepping)
        std::function<void()> halt;                            // stop stepping
        std::function<bool()> stepping;                        // the replay timer is running
        std::function<void(const QString& name)> name_source;  // the file shown as the current source
        std::function<void(uint8_t mask)> show_channels;       // exactly these channels are active
        std::function<void()> clear;                           // no frame displayed; local history restarts
        std::function<void(core::SampleBatch, const Statistics&)> show;  // display and record a frame
        std::function<std::optional<ReplayNeighbor>()> take;   // the displayed frame, moved out, if it has samples
        std::function<void(ReplayNeighbor&)> swap;             // exchange the displayed frame with this one
        std::function<void(const core::SampleBatch&)> show_csv;  // a Scope.exe CSV capture
        std::function<void()> reset_rate;                      // the display rate is unknown
        std::function<void(bool automotive)> refresh;          // recompute the analyses of the displayed frame
        std::function<void()> notify;                          // data and measurements changed
    };
    using DrcReady = std::function<void(core::SampleBatch first_frame)>;
    using IndexReady = std::function<void()>;

    explicit ReplaySession(QObject* parent = nullptr) : QObject(parent) {}
    void set_export_context(std::function<ExportContext()> context) { export_context_ = std::move(context); }
    void set_display(Display display) { display_ = std::move(display); }

    Q_INVOKABLE bool loadLsrec(const QString& file);
    Q_INVOKABLE bool loadManifest(const QString& file);
    Q_INVOKABLE bool loadScopeCsv(const QString& file);
    Q_INVOKABLE bool loadScopeDrc(const QString& file);
    Q_INVOKABLE bool seekBlock(int number);           // 1-based
    Q_INVOKABLE bool seekTime(double seconds);
    Q_INVOKABLE bool seekOverviewBin(int bin);
    Q_INVOKABLE void showGapNeighbor();               // toggles the frames on either side of a gap
    // Reads and shows the next frame (the controller's Step and replay timer).
    void advance();
    // Forgets the open capture before an AMR replay, which the simulator plays.
    void reset_for_amr();

    // Background opening. Each call cancels the indexing in progress; `ready`
    // runs on the GUI thread once the result is the current session, after this
    // state already points at it. Failures are reported through `position`.
    void index_drc(const QString& local_path, DrcReady ready);
    void index_manifest(const QString& local_path, IndexReady ready);
    void cancel_indexing();
    // Whether the open capture can be exported or stepped (sequential or indexed).
    [[nodiscard]] bool can_export(bool replay_mode) const { return replay_mode && (reader || index); }

    Q_INVOKABLE bool exportCsv(const QString& filePath, const QString& timeReference = QString(),
                               bool displayedBlockOnly = false);
    Q_INVOKABLE void cancelExport();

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

private:
    void begin(const QString& local_path, uint8_t channel_mask);
    void show_drc_frame(core::SampleBatch batch);

    std::function<ExportContext()> export_context_;
    Display display_;
};

} // namespace hantek::presentation
