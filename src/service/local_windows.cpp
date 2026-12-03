#include "local_transport.hpp"
#include <windows.h>
#include <sddl.h>
#include <vector>
#include <stdexcept>
#include <system_error>

namespace hantek::service {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
Handle owned(HANDLE h) {
    if (!h || h == INVALID_HANDLE_VALUE) {
        throw std::system_error(GetLastError(), std::system_category(),
                                "Windows IPC");
    }
    return Handle(h, CloseHandle);
}

struct Security {
    std::unique_ptr<void, decltype(&LocalFree)> descriptor{nullptr, LocalFree};
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
    Security() {
        HANDLE raw;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) {
            throw std::runtime_error("Cannot inspect service user");
        }
        auto token = owned(raw);
        DWORD bytes{};
        GetTokenInformation(raw, TokenUser, nullptr, 0, &bytes);
        std::vector<unsigned char> user(bytes);
        if (!GetTokenInformation(raw, TokenUser, user.data(), bytes, &bytes)) {
            throw std::runtime_error("Cannot read service user");
        }
        wchar_t* sid{};
        if (!ConvertSidToStringSidW(
                reinterpret_cast<TOKEN_USER *>(user.data())->User.Sid, &sid)) {
            throw std::runtime_error("Cannot encode service user");
        }
        std::unique_ptr<void, decltype(&LocalFree)> sid_owner(sid, LocalFree);
        std::wstring acl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")";
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                acl.c_str(), SDDL_REVISION_1, &attributes.lpSecurityDescriptor,
                nullptr)) {
            throw std::runtime_error(
                "Cannot restrict named pipe to service user");
        }
        descriptor.reset(attributes.lpSecurityDescriptor);
    }
};

// Reads and writes run on different threads, so each direction owns its
// OVERLAPPED event; the interrupt event cancels both.
class Pipe {
    static constexpr int PIPE_OUTBOUND_BUFFER_BYTES = 131072;
    static constexpr int PIPE_INBOUND_BUFFER_BYTES = 4096;
    static constexpr int CONNECT_POLL_INTERVAL_MS = 100;

    Handle pipe_, read_event_, write_event_, interrupted_;
    template<class Started, class Keep>
    int transfer(HANDLE event, Started start, Keep keep, bool connecting = false) {
        OVERLAPPED operation{};
        operation.hEvent = event;
        ResetEvent(operation.hEvent);
        DWORD bytes{};
        if (start(operation, bytes)) {
            return static_cast<int>(bytes);
        }
        const auto error = GetLastError();
        if (connecting && error == ERROR_PIPE_CONNECTED) {
            return 0;
        }
        if (connecting && error == ERROR_NO_DATA) {
            return -2;
        }
        if (error != ERROR_IO_PENDING) {
            return -1;
        }
        while (keep()) {
            const HANDLE events[] = {operation.hEvent, interrupted_.get()};
            const auto result = WaitForMultipleObjects(2, events, FALSE, connecting ? CONNECT_POLL_INTERVAL_MS : INFINITE);
            if (result == WAIT_OBJECT_0) {
                return GetOverlappedResult(pipe_.get(), &operation, &bytes,
                                           FALSE)
                           ? static_cast<int>(bytes)
                           : -1;
            }
            if (result != WAIT_TIMEOUT) {
                break;
            }
        }
        CancelIoEx(pipe_.get(), &operation);
        GetOverlappedResult(pipe_.get(), &operation, &bytes, TRUE);
        return -1;
    }
public:
    Pipe(const std::string& path, Security& security, bool first)
        : pipe_(owned(CreateNamedPipeA(path.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                              (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                              PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                              PIPE_UNLIMITED_INSTANCES, PIPE_OUTBOUND_BUFFER_BYTES,
                              PIPE_INBOUND_BUFFER_BYTES, 0, &security.attributes))),
          read_event_(owned(CreateEventW(nullptr, TRUE, FALSE, nullptr))),
          write_event_(owned(CreateEventW(nullptr, TRUE, FALSE, nullptr))),
          interrupted_(owned(CreateEventW(nullptr, TRUE, FALSE, nullptr))) {}
    void interrupt() { SetEvent(interrupted_.get()); }
    bool connect(const std::atomic_bool& running) {
        while (running) {
            auto result = transfer(read_event_.get(), [&](auto& op, DWORD&) { return ConnectNamedPipe(pipe_.get(), &op); },
                                   [&]{ return running.load(); }, true);
            if (result != -2) {
                return result >= 0;
            }
            DisconnectNamedPipe(pipe_.get());
        }
        return false;
    }
    int read(char* data, size_t size) {
        return transfer(read_event_.get(), [&](auto& op, DWORD& n){return ReadFile(pipe_.get(), data, DWORD(size), &n, &op);},
                        []{return true;});
    }
    bool write(std::span<const std::uint8_t> data) {
        // WriteFile on a byte pipe may complete partially; finish the buffer.
        while (!data.empty()) {
            const auto chunk = static_cast<DWORD>(
                std::min<std::size_t>(data.size(), 1U << 20));
            const int n = transfer(write_event_.get(),
                [&](auto& op, DWORD& written){return WriteFile(pipe_.get(), data.data(), chunk, &written, &op);},
                []{return true;});
            if (n <= 0) {
                return false;
            }
            data = data.subspan(static_cast<std::size_t>(n));
        }
        return true;
    }
};
}

void listen_local(const std::string& name, const std::atomic_bool& running, const PeerFactory& factory) {
    const auto path = "\\\\.\\pipe\\librescope-v1-" + name;
    Security security;
    Pipe listener(path, security, true);
    LocalPeers peers;
    std::cout << "Listening on " << path << std::endl;
    while (running) {
        if (!listener.connect(running)) {
            if (!running) {
                break;
            }
            throw std::runtime_error("Cannot accept local pipe");
        }
        Pipe next(path, security, false);
        peers.accept(std::move(listener), factory);
        listener = std::move(next);
    }
}
}
