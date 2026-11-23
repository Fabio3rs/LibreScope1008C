#include "local_transport.hpp"
#include <windows.h>
#include <sddl.h>
#include <shellapi.h>
#include <vector>
#include <stdexcept>
#include <system_error>

namespace hantek::service {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
Handle owned(HANDLE h) {
    if (!h || h == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category(), "Windows IPC");
    return Handle(h, CloseHandle);
}

struct Security {
    std::unique_ptr<void, decltype(&LocalFree)> descriptor{nullptr, LocalFree};
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
    Security() {
        HANDLE raw;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
            throw std::runtime_error("Cannot inspect service user");
        auto token = owned(raw);
        DWORD bytes{};
        GetTokenInformation(raw, TokenUser, nullptr, 0, &bytes);
        std::vector<unsigned char> user(bytes);
        if (!GetTokenInformation(raw, TokenUser, user.data(), bytes, &bytes))
            throw std::runtime_error("Cannot read service user");
        wchar_t* sid{};
        if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid))
            throw std::runtime_error("Cannot encode service user");
        std::unique_ptr<void, decltype(&LocalFree)> sid_owner(sid, LocalFree);
        std::wstring acl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")";
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(), SDDL_REVISION_1,
                &attributes.lpSecurityDescriptor, nullptr))
            throw std::runtime_error("Cannot restrict named pipe to service user");
        descriptor.reset(attributes.lpSecurityDescriptor);
    }
};

class Pipe {
    Handle pipe_, event_, interrupted_;
    template<class Started, class Keep>
    int transfer(Started start, Keep keep, bool connecting = false) {
        OVERLAPPED operation{};
        operation.hEvent = event_.get();
        ResetEvent(operation.hEvent);
        DWORD bytes{};
        if (start(operation, bytes)) return static_cast<int>(bytes);
        const auto error = GetLastError();
        if (connecting && error == ERROR_PIPE_CONNECTED) return 0;
        if (connecting && error == ERROR_NO_DATA) return -2;
        if (error != ERROR_IO_PENDING) return -1;
        while (keep()) {
            const HANDLE events[] = {operation.hEvent, interrupted_.get()};
            const auto result = WaitForMultipleObjects(2, events, FALSE, connecting ? 100 : INFINITE);
            if (result == WAIT_OBJECT_0)
                return GetOverlappedResult(pipe_.get(), &operation, &bytes, FALSE) ? static_cast<int>(bytes) : -1;
            if (result != WAIT_TIMEOUT) break;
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
                              PIPE_UNLIMITED_INSTANCES, 131072, 4096, 0, &security.attributes))),
          event_(owned(CreateEventW(nullptr, TRUE, FALSE, nullptr))),
          interrupted_(owned(CreateEventW(nullptr, TRUE, FALSE, nullptr))) {}
    void interrupt() { SetEvent(interrupted_.get()); }
    bool connect(const std::atomic_bool& running) {
        while (running) {
            auto result = transfer([&](auto& op, DWORD&) { return ConnectNamedPipe(pipe_.get(), &op); },
                                   [&]{ return running.load(); }, true);
            if (result != -2) return result >= 0;
            DisconnectNamedPipe(pipe_.get());
        }
        return false;
    }
    int read(char* data, size_t size) {
        return transfer([&](auto& op, DWORD& n){return ReadFile(pipe_.get(), data, DWORD(size), &n, &op);},
                        []{return true;});
    }
    bool write(const std::string& data) {
        return transfer([&](auto& op, DWORD& n){return WriteFile(pipe_.get(), data.data(), DWORD(data.size()), &n, &op);},
                        []{return true;}) == static_cast<int>(data.size());
    }
};
}

std::filesystem::path recording_directory(const char*) {
    int count{};
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    std::unique_ptr<void, decltype(&LocalFree)> owner(args, LocalFree);
    if (!args || count != 4) throw std::runtime_error("Invalid recording directory argument");
    return args[3];
}

void listen_local(const std::string& name, const std::atomic_bool& running, const RequestHandler& handle) {
    const auto path = "\\\\.\\pipe\\librescope-v1-" + name;
    Security security;
    Pipe listener(path, security, true);
    LocalPeers peers;
    std::cout << "Listening on " << path << std::endl;
    while (running) {
        if (!listener.connect(running)) {
            if (!running) break;
            throw std::runtime_error("Cannot accept local pipe");
        }
        Pipe next(path, security, false);
        peers.accept(std::move(listener), handle);
        listener = std::move(next);
    }
}
}
