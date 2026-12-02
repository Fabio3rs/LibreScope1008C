#include "hantek/presentation/replay_frames.hpp"

#include "hantek/core/errors.hpp"

#include <QCoreApplication>

namespace hantek::presentation {
namespace {
// Same translation context as the controller that used to build these texts.
QString tr(const char* text) {
    return QCoreApplication::translate("hantek::presentation::OscilloscopeController", text);
}
} // namespace

void prepare_replay_batch(core::SampleBatch& batch, std::array<core::ChannelStatistics, 8>& stats) {
    batch.source = core::SignalSource::RecordingReplay;
    for (std::size_t ch = 0; ch < 8; ++ch) {
        if (!batch.raw_channels[ch].empty() && batch.channels[ch].empty()) {
            core::convert_adc_to_physical(batch.raw_channels[ch],
                                          batch.transforms[ch],
                                          batch.channels[ch]);
        }
        stats[ch] = batch.calculate_statistics(ch);
    }
}

ReplayFrame read_replay_frame(const std::shared_ptr<recording::CaptureReader>& reader,
                              const std::shared_ptr<recording::IndexedCaptureReader>& index, std::size_t block,
                              std::stop_token stop) {
    ReplayFrame frame;
    if (index) {
        const auto blocks = index->total_blocks();
        if (block < blocks) {
            const auto& entry = index->index_entry(block);
            if (entry.gap_before) {
                frame.gap =
                    tr("Lacuna antes da sequência %1").arg(entry.seq_id);
            }
            auto batch = index->read_block(block);
            if (batch) {
                frame.batch = std::move(*batch);
                if (entry.gap_before && block > 0 && !stop.stop_requested()) {
                    if (auto previous = index->read_block(block - 1)) {
                        const auto position = tr("Bloco %1 | %2").arg(previous->sequence_id).arg(frame.gap);
                        auto& neighbor = frame.previous.emplace(ReplayNeighbor{std::move(*previous), {}, position});
                        prepare_replay_batch(neighbor.batch, neighbor.stats);
                    }
                }
            } else {
                frame.error = tr("Falha ao ler sessão na sequência %1: %2")
                                  .arg(entry.seq_id)
                                  .arg(QString::fromLatin1(core::to_string(batch.error()).data()));
            }
            frame.cache_bytes = index->cache_memory_bytes();
            if (block + 1 == blocks) {
                frame.terminal_gap = index->has_terminal_gap_at_end();
            }
        } else if (index->has_terminal_gap_at_end()) {
            frame.terminal_gap = true;
        }
    } else {
        frame.batch = reader->read_next_recovering([&](const recording::CaptureGap& gap) {
            frame.terminal_gap = !gap.resumed_sequence;
            QString cause;
            using recording::ReadError;
            switch (gap.reason) {
            case ReadError::ChecksumMismatch: cause = tr("CRC inválido"); break;
            case ReadError::AcquisitionError: cause = tr("falha de aquisição"); break;
            case ReadError::PayloadTruncated: cause = tr("bloco incompleto"); break;
            case ReadError::InvalidBlock: cause = tr("bloco inválido"); break;
            case ReadError::ExtraData: cause = tr("dados inesperados"); break;
            case ReadError::SequenceGap: cause = tr("sequência interrompida"); break;
            default: cause = QString::fromLatin1(recording::to_string(gap.reason).data()); break;
            }
            frame.gap = tr("Lacuna (%1), esperada %2, retomada %3 (bytes %4–%5)")
                            .arg(cause)
                            .arg(gap.expected_sequence ? QString::number(*gap.expected_sequence) : QStringLiteral("?"))
                            .arg(gap.resumed_sequence ? QString::number(*gap.resumed_sequence) : tr("indisponível"))
                            .arg(gap.begin_offset)
                            .arg(gap.end_offset);
        }, stop);
    }
    if (frame.batch) {
        prepare_replay_batch(*frame.batch, frame.stats);
    }
    return frame;
}

} // namespace hantek::presentation
