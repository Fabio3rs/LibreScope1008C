#pragma once

#include <cstdio>

#ifdef _WIN32
#include <io.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace hantek::recording {

// The caller must flush the C stream before requesting filesystem sync.
inline bool sync_flushed_file(std::FILE* file) {
#ifdef _WIN32
    return _commit(_fileno(file)) == 0;
#else
    int result;
    do {
        result = fsync(fileno(file));
    } while (result < 0 && errno == EINTR);
    return result == 0;
#endif
}

} // namespace hantek::recording
