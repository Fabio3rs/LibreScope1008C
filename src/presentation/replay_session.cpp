#include "hantek/presentation/replay_session.hpp"

#include <algorithm>
#include <limits>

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

} // namespace hantek::presentation
