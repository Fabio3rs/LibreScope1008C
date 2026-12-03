#include "support/rpc_client.hpp"

#include <array>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace hantek::test {

namespace {

#ifdef _WIN32
std::wstring pipe_path(std::string_view endpoint) {
    const std::string full = std::string(R"(\\.\pipe\librescope-v1-)") + std::string(endpoint);
    const int n = MultiByteToWideChar(CP_UTF8, 0, full.data(), static_cast<int>(full.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, full.data(), static_cast<int>(full.size()), w.data(), n);
    return w;
}
#else
std::filesystem::path unix_socket_path(const std::filesystem::path& runtime_dir, std::string_view endpoint) {
    return runtime_dir / "librescope-v1" / std::string(endpoint);
}
#endif

} // namespace

struct RpcClient::Impl {
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
#else
    int fd = -1;
#endif
    rpc::FrameAssembler assembler;
};

std::expected<RpcClient, std::string> RpcClient::connect(
    const std::filesystem::path& runtime_dir,
    std::string_view endpoint,
    std::chrono::milliseconds timeout) {
    constexpr auto CONNECT_RETRY_INTERVAL = std::chrono::milliseconds(30);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
#ifdef _WIN32
        const std::wstring name = pipe_path(endpoint);
        HANDLE h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            auto* impl = new Impl();
            impl->handle = h;
            return RpcClient(impl);
        }
        const DWORD err = GetLastError();
        if (std::chrono::steady_clock::now() >= deadline) {
            return std::unexpected("CreateFileW pipe failed with error " + std::to_string(err));
        }
#else
        const auto sock_path = unix_socket_path(runtime_dir, endpoint);
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd >= 0) {
            sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            const std::string p = sock_path.string();
            if (p.size() < sizeof(addr.sun_path)) {
                std::copy(p.begin(), p.end(), addr.sun_path);
                if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
                    auto* impl = new Impl();
                    impl->fd = fd;
                    return RpcClient(impl);
                }
            }
            ::close(fd);
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return std::unexpected("connect(" + sock_path.string() + ") timed out");
        }
#endif
        std::this_thread::sleep_for(CONNECT_RETRY_INTERVAL);
    }
}

bool RpcClient::endpoint_exists(
    const std::filesystem::path& runtime_dir,
    std::string_view endpoint) {
#ifdef _WIN32
    const std::wstring name = pipe_path(endpoint);
    HANDLE h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    const DWORD err = GetLastError();
    return err != ERROR_FILE_NOT_FOUND;
#else
    struct stat st{};
    const auto p = unix_socket_path(runtime_dir, endpoint);
    return ::lstat(p.c_str(), &st) == 0 && S_ISSOCK(st.st_mode);
#endif
}

RpcClient::~RpcClient() {
    close();
}

RpcClient::RpcClient(RpcClient&& other) noexcept
    : impl_(other.impl_), next_request_id_(other.next_request_id_) {
    other.impl_ = nullptr;
}

RpcClient& RpcClient::operator=(RpcClient&& other) noexcept {
    if (this != &other) {
        close();
        impl_ = other.impl_;
        next_request_id_ = other.next_request_id_;
        other.impl_ = nullptr;
    }
    return *this;
}

void RpcClient::close() noexcept {
    if (!impl_) {
        return;
    }
#ifdef _WIN32
    if (impl_->handle != INVALID_HANDLE_VALUE) {
        CloseHandle(impl_->handle);
    }
#else
    if (impl_->fd >= 0) {
        ::close(impl_->fd);
    }
#endif
    delete impl_;
    impl_ = nullptr;
}

bool RpcClient::is_open() const noexcept {
    return impl_ != nullptr;
}

bool RpcClient::write_raw(std::span<const std::uint8_t> bytes) {
    if (!impl_) {
        return false;
    }
    std::size_t written = 0;
    while (written < bytes.size()) {
#ifdef _WIN32
        DWORD n = 0;
        if (!WriteFile(impl_->handle, bytes.data() + written,
                       static_cast<DWORD>(bytes.size() - written), &n, nullptr) || n == 0) {
            return false;
        }
        written += n;
#else
        const ssize_t n = ::write(impl_->fd, bytes.data() + written, bytes.size() - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        written += static_cast<std::size_t>(n);
#endif
    }
    return true;
}

std::expected<RpcClient::RawFrame, std::string> RpcClient::read_next_frame() {
    constexpr int READ_BUFFER_BYTES = 16384;
    if (!impl_) {
        return std::unexpected("RPC client not connected");
    }
    std::array<std::uint8_t, READ_BUFFER_BYTES> buf{};
    while (true) {
        if (auto next = impl_->assembler.next()) {
            RawFrame rf;
            rf.kind = next->header.kind;
            rf.flags = next->header.flags;
            rf.id = next->header.id;
            rf.request_id = next->header.request_id;
            rf.payload.assign(next->payload.begin(), next->payload.end());
            return rf;
        }
        if (impl_->assembler.failed()) {
            return std::unexpected(impl_->assembler.error());
        }
#ifdef _WIN32
        DWORD n = 0;
        if (!ReadFile(impl_->handle, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr) || n == 0) {
            return std::unexpected("EOF reading RPC pipe");
        }
        impl_->assembler.feed(std::span<const std::uint8_t>(buf.data(), n));
#else
        const ssize_t n = ::read(impl_->fd, buf.data(), buf.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            return std::unexpected("read() failed on RPC socket");
        }
        if (n == 0) {
            return std::unexpected("EOF reading RPC socket");
        }
        impl_->assembler.feed(std::span<const std::uint8_t>(buf.data(), static_cast<std::size_t>(n)));
#endif
    }
}

} // namespace hantek::test
