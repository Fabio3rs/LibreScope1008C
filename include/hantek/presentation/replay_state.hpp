#pragma once
// State of the recording being replayed in the viewer: the open reader or
// indexed session, the cursor, the gap neighbor, the overview and the
// pending read/export operations. OscilloscopeController owns one instance.
#include "hantek/presentation/replay_frames.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/storage/scope_drc.hpp"

#include <QString>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <optional>
#include <stop_token>

namespace hantek::presentation {

struct ReplayState {
    std::shared_ptr<recording::CaptureReader> reader;          // sequential LSREC
    std::shared_ptr<recording::IndexedCaptureReader> index;    // indexed session or LSREC
    std::shared_ptr<storage::IndexedScopeDrcSession> drc;      // Scope.exe DRC session
    std::shared_ptr<std::atomic<bool>> index_cancel;           // index build in progress
    std::size_t block = 0;                                     // next indexed block
    qulonglong cache_bytes = 0;
    QVariantList overview;
    int overview_channel = 0;
    std::stop_source stop;                                     // cancels background reads
    QString position;                                          // text shown for the current frame
    QString path;
    bool scope_csv_loaded{false};
    QString export_status;
    std::shared_ptr<std::atomic<bool>> export_cancel;
    std::optional<ReplayNeighbor> gap_neighbor;                // block before a gap
    bool pending{false};                                       // a background read is running
    bool eof{false};
};

} // namespace hantek::presentation
