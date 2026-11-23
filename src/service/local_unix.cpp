#include "local_transport.hpp"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace hantek::service {
namespace {
struct Descriptor {
    int fd;
    explicit Descriptor(int value) : fd(value) {
        if (fd < 0) throw std::system_error(errno, std::generic_category(), "Local IPC");
    }
    Descriptor(Descriptor&& other) noexcept : fd(std::exchange(other.fd, -1)) {}
    ~Descriptor() { if (fd >= 0) ::close(fd); }
};
bool private_dir(const std::filesystem::path& path) {
    struct stat info{};
    return path.is_absolute() && lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode)
        && info.st_uid == geteuid() && (info.st_mode & 0777) == 0700;
}
template<class Keep>
bool wait_fd(int fd, short events, Keep keep) {
    pollfd descriptor{fd, events, 0};
    while (keep()) {
        const int ready = poll(&descriptor, 1, 100);
        if (ready > 0) return descriptor.revents & events;
        if (ready < 0 && errno != EINTR) break;
    }
    return false;
}
struct Stream : Descriptor {
    using Descriptor::Descriptor;
    void interrupt() { shutdown(fd, SHUT_RDWR); }
    int read(char* data, size_t size) {
        ssize_t n;
        do { n = recv(fd, data, size, 0); } while (n < 0 && errno == EINTR);
        return static_cast<int>(n);
    }
    bool write(const std::string& data) {
        size_t offset = 0;
        while (offset < data.size()) {
            const auto n = send(fd, data.data() + offset, data.size() - offset, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            offset += static_cast<size_t>(n);
        }
        return true;
    }
};
}

std::filesystem::path recording_directory(const char* argument) {
    return argument;
}

void listen_local(const std::string& name, const std::atomic_bool& running, const RequestHandler& handle) {
    namespace fs = std::filesystem;
    const char* xdg = std::getenv("XDG_RUNTIME_DIR");
    fs::path runtime;
    if (xdg && *xdg) runtime = xdg;
    else {
        const auto* user = getpwuid(geteuid());
        std::string account = user ? user->pw_name : std::to_string(geteuid());
        runtime = fs::temp_directory_path() / ("runtime-" + account);
        mkdir(runtime.c_str(), 0700);
    }
    auto dir = runtime / "librescope-v1";
    if (!private_dir(runtime) || (mkdir(dir.c_str(), 0700) && errno != EEXIST) || !private_dir(dir))
        throw std::runtime_error("Private local socket directory unavailable");
    auto path = dir / name;
    Descriptor lock(open((path.string()+".lock").c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (flock(lock.fd, LOCK_EX | LOCK_NB)) throw std::runtime_error("Endpoint already in use");
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.native().size() >= sizeof(addr.sun_path)) throw std::runtime_error("Socket path too long");
    std::memcpy(addr.sun_path, path.c_str(), path.native().size()+1);
    auto address = reinterpret_cast<const sockaddr*>(&addr);
    struct stat previous{};
    if (lstat(path.c_str(), &previous) == 0) {
        Descriptor probe(socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0));
        if (!S_ISSOCK(previous.st_mode) || previous.st_uid != geteuid() ||
            connect(probe.fd, address, sizeof(addr)) == 0 || errno != ECONNREFUSED || unlink(path.c_str()))
            throw std::runtime_error("Existing endpoint is active or unavailable");
    } else if (errno != ENOENT) throw std::runtime_error("Cannot inspect socket path");
    Descriptor server(socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0));
    if (bind(server.fd, address, sizeof(addr))) throw std::runtime_error("Cannot bind local socket");
    struct Cleanup { fs::path path; ~Cleanup(){ unlink(path.c_str()); } } cleanup{path};
    if (listen(server.fd, 32)) throw std::runtime_error("Cannot listen on socket");
    LocalPeers peers;
    std::cout << "Listening on " << path << std::endl;
    while (wait_fd(server.fd, POLLIN, [&]{return running.load();})) {
        const int client = accept(server.fd, nullptr, nullptr);
        if (client < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        peers.accept(Stream(client), handle);
    }
}
}
