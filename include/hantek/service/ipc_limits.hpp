#pragma once

#include <cstddef>

namespace hantek::service {

// Frames are bounded by rpc::max_payload_size (8 MiB): eight channels of
// 65,536 float32 analysis samples take 2 MiB plus preview and metadata.
inline constexpr int max_analysis_blocks = 128;

inline constexpr unsigned MAX_HISTORY_BYTES = 512U * 1024 * 1024;

} // namespace hantek::service
