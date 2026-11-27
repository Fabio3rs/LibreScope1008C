#pragma once

#include <cstdio>

#ifdef _WIN32
#include <io.h>
#else
#include <cerrno>
#include <filesystem>
#include <fcntl.h>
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

#ifndef _WIN32
inline bool sync_parent_directory(const std::filesystem::path& path) {
    const auto parent = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
    int fd;
    do {
        fd = open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) return false;
    int result;
    do {
        result = fsync(fd);
    } while (result < 0 && errno == EINTR);
    const int sync_error = errno;
    const int closed = close(fd);
    if (result < 0) errno = sync_error;
    return result == 0 && closed == 0;
}
#endif

} // namespace hantek::recording
