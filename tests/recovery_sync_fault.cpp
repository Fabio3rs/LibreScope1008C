#include <cerrno>
#include <cstdlib>
#include <string_view>

#include <dlfcn.h>
#include <sys/stat.h>

extern "C" int fsync(int fd) {
    static const auto real_fsync = reinterpret_cast<int (*)(int)>(dlsym(RTLD_NEXT, "fsync"));
    if (!real_fsync) {
        errno = ENOSYS;
        return -1;
    }
    const auto* mode_env = std::getenv("LIBRESCOPE_TEST_SYNC_FAILURE");
    if (mode_env) {
        const std::string_view mode(mode_env);
        struct stat info{};
        if (fstat(fd, &info) == 0 && ((mode == "file" && S_ISREG(info.st_mode)) ||
                                    (mode == "directory" && S_ISDIR(info.st_mode)))) {
            errno = EIO;
            return -1;
        }
    }
    return real_fsync(fd);
}
