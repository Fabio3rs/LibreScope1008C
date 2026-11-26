#pragma once

#include <cstddef>

namespace hantek::service {

// Eight channels of 65,536 float32 samples occupy about 2.67 MiB in
// base64, leaving room for the JSON envelope and preview data.
inline constexpr std::size_t max_reply_bytes = 4 * 1024 * 1024;
inline constexpr int max_analysis_blocks = 128;

} // namespace hantek::service
