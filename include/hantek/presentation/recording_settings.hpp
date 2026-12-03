#pragma once
// Recording options sent with each service acquisition start (segment
// rotation, disk reserve, sync and flush), edited in ServiceConfigDialog
// through scopeController.recording.
#include "hantek/presentation/service_link.hpp"

#include <QObject>

#include <cstdint>

namespace hantek::presentation {

class RecordingSettings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString directory MEMBER directory_ NOTIFY directoryChanged)
    Q_PROPERTY(int segmentMiB MEMBER segment_mib_)            // 0: no size rotation
    Q_PROPERTY(int segmentSeconds MEMBER segment_seconds_)    // 0: no time rotation
    Q_PROPERTY(int diskReserveMiB MEMBER disk_reserve_mib_)   // negative: service default
    Q_PROPERTY(bool syncOnClose MEMBER sync_on_close_)
    Q_PROPERTY(int flushMs MEMBER flush_ms_)                  // 0: service default
public:
    explicit RecordingSettings(QObject* parent = nullptr) : QObject(parent) {}

    [[nodiscard]] ServiceLink::RecordingOptions options() const {
        constexpr int BYTES_PER_MIB = 1024 * 1024;
        ServiceLink::RecordingOptions options;
        if (segment_mib_ > 0) {
            options.rotate_bytes = std::uint64_t(segment_mib_) * BYTES_PER_MIB;
        }
        if (segment_seconds_ > 0) {
            options.rotate_seconds = std::uint64_t(segment_seconds_);
        }
        if (disk_reserve_mib_ >= 0) {
            options.disk_reserve_bytes =
                std::uint64_t(disk_reserve_mib_) * BYTES_PER_MIB;
        }
        options.sync_on_close = sync_on_close_;
        if (flush_ms_ > 0) {
            options.flush_ms = static_cast<std::uint32_t>(flush_ms_);
        }
        options.directory = directory_;
        return options;
    }

signals:
    void directoryChanged();

private:
    QString directory_;
    int segment_mib_{0};
    int segment_seconds_{0};
    int disk_reserve_mib_{-1};
    bool sync_on_close_{false};
    int flush_ms_{0};
};

} // namespace hantek::presentation
