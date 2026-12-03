#include "support/process_runner.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace hantek::test {

namespace {

constexpr int PIPE_READ_BUFFER_BYTES = 8192;

#ifdef _WIN32

constexpr int POST_TERMINATION_WAIT_MS = 5000;

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

void append_win32_arg(std::wstring& cmd, std::wstring_view arg) {
    if (!cmd.empty()) {
        cmd.push_back(L' ');
    }
    const bool needs_quotes = arg.empty() ||
        arg.find_first_of(L" \t\n\v\"") != std::wstring_view::npos;
    if (!needs_quotes) {
        cmd.append(arg);
        return;
    }
    cmd.push_back(L'"');
    for (std::size_t i = 0; i < arg.size(); ++i) {
        std::size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            cmd.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            cmd.append(backslashes * 2 + 1, L'\\');
            cmd.push_back(L'"');
        } else {
            cmd.append(backslashes, L'\\');
            cmd.push_back(arg[i]);
        }
    }
    cmd.push_back(L'"');
}

struct CaseInsensitiveLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};

std::wstring build_win32_env_block(const std::vector<std::pair<std::string, std::string>>& overrides) {
    if (overrides.empty()) {
        return {};
    }
    std::map<std::wstring, std::wstring, CaseInsensitiveLess> env_map;
    if (LPWCH raw = GetEnvironmentStringsW()) {
        const wchar_t* cur = raw;
        while (*cur != L'\0') {
            const std::wstring entry(cur);
            cur += entry.size() + 1;
            const auto eq = entry.find(L'=');
            if (eq != std::wstring::npos && eq > 0) {
                env_map[entry.substr(0, eq)] = entry.substr(eq + 1);
            }
        }
        FreeEnvironmentStringsW(raw);
    }
    for (const auto& [k, v] : overrides) {
        env_map[utf8_to_wide(k)] = utf8_to_wide(v);
    }
    std::wstring block;
    for (const auto& [k, v] : env_map) {
        block.append(k);
        block.push_back(L'=');
        block.append(v);
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

void ensure_hidden_console_for_ctrl_break() {
    static std::once_flag once;
    std::call_once(once, []() {
        if (GetConsoleWindow() != nullptr) {
            return;
        }
        const HANDLE saved_in = GetStdHandle(STD_INPUT_HANDLE);
        const HANDLE saved_out = GetStdHandle(STD_OUTPUT_HANDLE);
        const HANDLE saved_err = GetStdHandle(STD_ERROR_HANDLE);
        if (AllocConsole()) {
            if (HWND hwnd = GetConsoleWindow()) {
                ShowWindow(hwnd, SW_HIDE);
            }
            if (saved_in != nullptr && saved_in != INVALID_HANDLE_VALUE) {
                SetStdHandle(STD_INPUT_HANDLE, saved_in);
            }
            if (saved_out != nullptr && saved_out != INVALID_HANDLE_VALUE) {
                SetStdHandle(STD_OUTPUT_HANDLE, saved_out);
            }
            if (saved_err != nullptr && saved_err != INVALID_HANDLE_VALUE) {
                SetStdHandle(STD_ERROR_HANDLE, saved_err);
            }
        }
    });
}

void drain_pipe(HANDLE pipe, std::string& target) {
    if (pipe == nullptr || pipe == INVALID_HANDLE_VALUE) {
        return;
    }
    std::array<char, PIPE_READ_BUFFER_BYTES> buf{};
    DWORD read_bytes = 0;
    while (ReadFile(pipe, buf.data(), static_cast<DWORD>(buf.size()), &read_bytes, nullptr) && read_bytes > 0) {
        target.append(buf.data(), read_bytes);
    }
    CloseHandle(pipe);
}

#endif // _WIN32

} // namespace

#ifdef _WIN32

struct ChildProcess::Impl {
    HANDLE process = nullptr;
    HANDLE thread = nullptr;
    DWORD pid = 0;
    HANDLE stdout_read = nullptr;
    HANDLE stderr_read = nullptr;
    std::string stdout_buf;
    std::string stderr_buf;
    std::thread stdout_thread;
    std::thread stderr_thread;
    bool finished = false;
    ProcessResult result;

    void join_readers() {
        if (stdout_thread.joinable()) {
            stdout_thread.join();
        }
        if (stderr_thread.joinable()) {
            stderr_thread.join();
        }
    }
};

std::expected<ChildProcess, std::string> ChildProcess::start(const ProcessOptions& opts) {
    if (opts.args.empty()) {
        return std::unexpected("ProcessOptions::args cannot be empty");
    }
    if (opts.new_process_group) {
        ensure_hidden_console_for_ctrl_break();
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdout_read = nullptr, stdout_write = nullptr;
    HANDLE stderr_read = nullptr, stderr_write = nullptr;
    HANDLE log_handle = INVALID_HANDLE_VALUE;
    HANDLE dev_null = INVALID_HANDLE_VALUE;

    auto close_temp_handles = [&]() {
        if (stdout_read) {
            CloseHandle(stdout_read);
        }
        if (stdout_write) {
            CloseHandle(stdout_write);
        }
        if (stderr_read) {
            CloseHandle(stderr_read);
        }
        if (stderr_write) {
            CloseHandle(stderr_write);
        }
        if (log_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(log_handle);
        }
        if (dev_null != INVALID_HANDLE_VALUE) {
            CloseHandle(dev_null);
        }
    };

    dev_null = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (opts.combined_log_file.has_value()) {
        log_handle = CreateFileW(
            opts.combined_log_file->wstring().c_str(),
            FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            &sa, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (log_handle == INVALID_HANDLE_VALUE) {
            close_temp_handles();
            return std::unexpected("Failed to open combined log file");
        }
    } else if (opts.capture_output) {
        if (!CreatePipe(&stdout_read, &stdout_write, &sa, 0) ||
            !CreatePipe(&stderr_read, &stderr_write, &sa, 0)) {
            close_temp_handles();
            return std::unexpected("Failed to create stdout/stderr pipes");
        }
        SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(stderr_read, HANDLE_FLAG_INHERIT, 0);
    }

    std::wstring cmdline;
    for (const auto& a : opts.args) {
        append_win32_arg(cmdline, utf8_to_wide(a));
    }

    std::wstring env_block = build_win32_env_block(opts.env);
    std::wstring cwd_w = opts.working_dir ? opts.working_dir->wstring() : std::wstring{};

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = dev_null;
    if (log_handle != INVALID_HANDLE_VALUE) {
        si.hStdOutput = log_handle;
        si.hStdError = log_handle;
    } else if (opts.capture_output) {
        si.hStdOutput = stdout_write;
        si.hStdError = stderr_write;
    } else {
        si.hStdOutput = dev_null;
        si.hStdError = dev_null;
    }

    DWORD flags = CREATE_UNICODE_ENVIRONMENT;
    if (opts.new_process_group) {
        flags |= CREATE_NEW_PROCESS_GROUP;
    }

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(
        nullptr,
        cmdline.data(),
        nullptr,
        nullptr,
        TRUE,
        flags,
        env_block.empty() ? nullptr : env_block.data(),
        cwd_w.empty() ? nullptr : cwd_w.c_str(),
        &si,
        &pi);

    if (stdout_write) {
        CloseHandle(stdout_write);
    }
    if (stderr_write) {
        CloseHandle(stderr_write);
    }
    if (log_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(log_handle);
    }
    if (dev_null != INVALID_HANDLE_VALUE) {
        CloseHandle(dev_null);
    }

    if (!ok) {
        const DWORD err = GetLastError();
        if (stdout_read) {
            CloseHandle(stdout_read);
        }
        if (stderr_read) {
            CloseHandle(stderr_read);
        }
        return std::unexpected("CreateProcessW failed with error " + std::to_string(err));
    }

    auto* impl = new Impl();
    impl->process = pi.hProcess;
    impl->thread = pi.hThread;
    impl->pid = pi.dwProcessId;
    impl->stdout_read = stdout_read;
    impl->stderr_read = stderr_read;

    if (impl->stdout_read) {
        impl->stdout_thread = std::thread([impl]() {
            drain_pipe(impl->stdout_read, impl->stdout_buf);
            impl->stdout_read = nullptr;
        });
    }
    if (impl->stderr_read) {
        impl->stderr_thread = std::thread([impl]() {
            drain_pipe(impl->stderr_read, impl->stderr_buf);
            impl->stderr_read = nullptr;
        });
    }

    return ChildProcess(impl);
}

std::int64_t ChildProcess::pid() const noexcept {
    return impl_ ? static_cast<std::int64_t>(impl_->pid) : -1;
}

bool ChildProcess::is_running() {
    if (!impl_ || impl_->finished) {
        return false;
    }
    return WaitForSingleObject(impl_->process, 0) == WAIT_TIMEOUT;
}

std::optional<ProcessResult> ChildProcess::try_wait() {
    if (!impl_) {
        return std::nullopt;
    }
    if (impl_->finished) {
        return impl_->result;
    }
    if (WaitForSingleObject(impl_->process, 0) == WAIT_TIMEOUT) {
        return std::nullopt;
    }
    return wait(std::chrono::milliseconds(0));
}

ProcessResult ChildProcess::wait(std::chrono::milliseconds timeout) {
    if (!impl_) {
        return {};
    }
    if (impl_->finished) {
        return impl_->result;
    }
    const DWORD ms = timeout.count() < 0 ? INFINITE : static_cast<DWORD>(timeout.count());
    const DWORD wait_rc = WaitForSingleObject(impl_->process, ms);
    if (wait_rc == WAIT_TIMEOUT) {
        kill();
        WaitForSingleObject(impl_->process, POST_TERMINATION_WAIT_MS);
        impl_->result.timed_out = true;
    }
    DWORD exit_code = 1;
    GetExitCodeProcess(impl_->process, &exit_code);
    impl_->result.exit_code = static_cast<int>(exit_code);
    impl_->join_readers();
    impl_->result.stdout_bytes = std::move(impl_->stdout_buf);
    impl_->result.stderr_bytes = std::move(impl_->stderr_buf);
    impl_->finished = true;
    return impl_->result;
}

bool ChildProcess::terminate_graceful() {
    if (!impl_ || impl_->finished) {
        return false;
    }
    return GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, impl_->pid) != 0;
}

bool ChildProcess::kill() {
    if (!impl_ || impl_->finished) {
        return false;
    }
    return TerminateProcess(impl_->process, 1) != 0;
}

void ChildProcess::cleanup() noexcept {
    if (!impl_) {
        return;
    }
    if (!impl_->finished && impl_->process != nullptr) {
        if (WaitForSingleObject(impl_->process, 0) == WAIT_TIMEOUT) {
            TerminateProcess(impl_->process, 1);
            WaitForSingleObject(impl_->process, POST_TERMINATION_WAIT_MS);
        }
    }
    impl_->join_readers();
    if (impl_->thread) {
        CloseHandle(impl_->thread);
    }
    if (impl_->process) {
        CloseHandle(impl_->process);
    }
    delete impl_;
    impl_ = nullptr;
}

#else // POSIX

struct ChildProcess::Impl {
    pid_t pid = -1;
    int stdout_fd = -1;
    int stderr_fd = -1;
    bool finished = false;
    ProcessResult result;

    void drain_fds(std::chrono::steady_clock::time_point deadline) {
        std::array<char, PIPE_READ_BUFFER_BYTES> buf{};
        while (stdout_fd >= 0 || stderr_fd >= 0) {
            std::array<pollfd, 2> fds{};
            nfds_t nfds = 0;
            if (stdout_fd >= 0) {
                fds[nfds++] = {stdout_fd, POLLIN, 0};
            }
            if (stderr_fd >= 0) {
                fds[nfds++] = {stderr_fd, POLLIN, 0};
            }
            const auto now = std::chrono::steady_clock::now();
            int timeout_ms = 50;
            if (deadline != std::chrono::steady_clock::time_point::max()) {
                if (now >= deadline) {
                    break;
                }
                const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
                timeout_ms = static_cast<int>(std::min<long long>(rem, 50));
            }
            const int rc = ::poll(fds.data(), nfds, timeout_ms);
            if (rc < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (rc == 0) {
                continue;
            }
            for (nfds_t i = 0; i < nfds; ++i) {
                if (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    const ssize_t n = ::read(fds[i].fd, buf.data(), buf.size());
                    if (n > 0) {
                        if (fds[i].fd == stdout_fd) {
                            result.stdout_bytes.append(buf.data(), static_cast<std::size_t>(n));
                        } else {
                            result.stderr_bytes.append(buf.data(), static_cast<std::size_t>(n));
                        }
                    } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
                        ::close(fds[i].fd);
                        if (fds[i].fd == stdout_fd) {
                            stdout_fd = -1;
                        } else {
                            stderr_fd = -1;
                        }
                    }
                }
            }
        }
    }

    void decode_status(int status) {
        if (WIFEXITED(status)) {
            result.exit_code = WEXITSTATUS(status);
            result.signal = 0;
        } else if (WIFSIGNALED(status)) {
            result.signal = WTERMSIG(status);
            result.exit_code = -result.signal;
        }
    }
};

std::expected<ChildProcess, std::string> ChildProcess::start(const ProcessOptions& opts) {
    if (opts.args.empty()) {
        return std::unexpected("ProcessOptions::args cannot be empty");
    }

    int stdout_pipe[2] = {-1, -1};
    int stderr_pipe[2] = {-1, -1};
    if (!opts.combined_log_file.has_value() && opts.capture_output) {
        if (::pipe(stdout_pipe) != 0 || ::pipe(stderr_pipe) != 0) {
            if (stdout_pipe[0] >= 0) { ::close(stdout_pipe[0]); ::close(stdout_pipe[1]); }
            if (stderr_pipe[0] >= 0) { ::close(stderr_pipe[0]); ::close(stderr_pipe[1]); }
            return std::unexpected("pipe() failed");
        }
    }

    std::vector<std::string> env_storage;
    std::map<std::string, std::string> env_map;
    if (!opts.env.empty()) {
        for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
            const std::string entry(*e);
            const auto eq = entry.find('=');
            if (eq != std::string::npos) {
                env_map[entry.substr(0, eq)] = entry.substr(eq + 1);
            }
        }
        for (const auto& [k, v] : opts.env) {
            env_map[k] = v;
        }
        for (const auto& [k, v] : env_map) {
            env_storage.push_back(k + "=" + v);
        }
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        if (stdout_pipe[0] >= 0) { ::close(stdout_pipe[0]); ::close(stdout_pipe[1]); }
        if (stderr_pipe[0] >= 0) { ::close(stderr_pipe[0]); ::close(stderr_pipe[1]); }
        return std::unexpected("fork() failed");
    }

    if (pid == 0) {
        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            if (devnull > STDERR_FILENO) {
                ::close(devnull);
            }
        }

        if (opts.combined_log_file.has_value()) {
            const int log_fd = ::open(
                opts.combined_log_file->c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
            if (log_fd >= 0) {
                ::dup2(log_fd, STDOUT_FILENO);
                ::dup2(log_fd, STDERR_FILENO);
                if (log_fd > STDERR_FILENO) {
                    ::close(log_fd);
                }
            }
        } else if (opts.capture_output) {
            ::close(stdout_pipe[0]);
            ::close(stderr_pipe[0]);
            ::dup2(stdout_pipe[1], STDOUT_FILENO);
            ::dup2(stderr_pipe[1], STDERR_FILENO);
            ::close(stdout_pipe[1]);
            ::close(stderr_pipe[1]);
        } else {
            const int outnull = ::open("/dev/null", O_WRONLY);
            if (outnull >= 0) {
                ::dup2(outnull, STDOUT_FILENO);
                ::dup2(outnull, STDERR_FILENO);
                if (outnull > STDERR_FILENO) {
                    ::close(outnull);
                }
            }
        }

        if (opts.working_dir.has_value()) {
            if (::chdir(opts.working_dir->c_str()) != 0) {
                _exit(127);
            }
        }

        if (opts.posix_pre_exec) {
            opts.posix_pre_exec();
        }

        std::vector<char*> argv;
#ifdef LIBRESCOPE_TEST_EMULATOR
        const std::string emulator = LIBRESCOPE_TEST_EMULATOR;
        if (!emulator.empty() && opts.args[0] != emulator) {
            argv.push_back(const_cast<char*>(emulator.c_str()));
        }
#endif
        argv.reserve(argv.size() + opts.args.size() + 1);
        for (const auto& a : opts.args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);

        if (!env_storage.empty()) {
            std::vector<char*> envp;
            envp.reserve(env_storage.size() + 1);
            for (const auto& e : env_storage) {
                envp.push_back(const_cast<char*>(e.c_str()));
            }
            envp.push_back(nullptr);
            environ = envp.data();
            ::execvp(argv[0], argv.data());
        } else {
            ::execvp(argv[0], argv.data());
        }
        _exit(127);
    }

    if (stdout_pipe[1] >= 0) ::close(stdout_pipe[1]);
    if (stderr_pipe[1] >= 0) ::close(stderr_pipe[1]);
    if (stdout_pipe[0] >= 0) {
        ::fcntl(stdout_pipe[0], F_SETFL, O_NONBLOCK);
    }
    if (stderr_pipe[0] >= 0) {
        ::fcntl(stderr_pipe[0], F_SETFL, O_NONBLOCK);
    }

    auto* impl = new Impl();
    impl->pid = pid;
    impl->stdout_fd = stdout_pipe[0];
    impl->stderr_fd = stderr_pipe[0];
    return ChildProcess(impl);
}

std::int64_t ChildProcess::pid() const noexcept {
    return impl_ ? static_cast<std::int64_t>(impl_->pid) : -1;
}

bool ChildProcess::is_running() {
    if (!impl_ || impl_->finished) {
        return false;
    }
    int status = 0;
    const pid_t rc = ::waitpid(impl_->pid, &status, WNOHANG);
    if (rc == 0) {
        return true;
    }
    if (rc == impl_->pid) {
        impl_->drain_fds(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
        impl_->decode_status(status);
        impl_->finished = true;
    }
    return false;
}

std::optional<ProcessResult> ChildProcess::try_wait() {
    if (!impl_) {
        return std::nullopt;
    }
    if (impl_->finished) {
        return impl_->result;
    }
    int status = 0;
    const pid_t rc = ::waitpid(impl_->pid, &status, WNOHANG);
    if (rc == 0) {
        return std::nullopt;
    }
    if (rc == impl_->pid) {
        impl_->drain_fds(std::chrono::steady_clock::now() + std::chrono::milliseconds(200));
        impl_->decode_status(status);
        impl_->finished = true;
        return impl_->result;
    }
    return std::nullopt;
}

ProcessResult ChildProcess::wait(std::chrono::milliseconds timeout) {
    if (!impl_) {
        return {};
    }
    if (impl_->finished) {
        return impl_->result;
    }
    const auto deadline = timeout.count() < 0
        ? std::chrono::steady_clock::time_point::max()
        : std::chrono::steady_clock::now() + timeout;

    impl_->drain_fds(deadline);

    int status = 0;
    while (true) {
        const pid_t rc = ::waitpid(impl_->pid, &status, WNOHANG);
        if (rc == impl_->pid) {
            impl_->decode_status(status);
            break;
        }
        if (rc < 0 && errno != EINTR) {
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            impl_->result.timed_out = true;
            ::kill(impl_->pid, SIGKILL);
            ::waitpid(impl_->pid, &status, 0);
            impl_->decode_status(status);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    impl_->drain_fds(std::chrono::steady_clock::now() + std::chrono::milliseconds(100));
    if (impl_->stdout_fd >= 0) { ::close(impl_->stdout_fd); impl_->stdout_fd = -1; }
    if (impl_->stderr_fd >= 0) { ::close(impl_->stderr_fd); impl_->stderr_fd = -1; }
    impl_->finished = true;
    return impl_->result;
}

bool ChildProcess::terminate_graceful() {
    if (!impl_ || impl_->finished) {
        return false;
    }
    return ::kill(impl_->pid, SIGTERM) == 0;
}

bool ChildProcess::kill() {
    if (!impl_ || impl_->finished) {
        return false;
    }
    return ::kill(impl_->pid, SIGKILL) == 0;
}

void ChildProcess::cleanup() noexcept {
    if (!impl_) {
        return;
    }
    if (!impl_->finished && impl_->pid > 0) {
        int status = 0;
        if (::waitpid(impl_->pid, &status, WNOHANG) == 0) {
            ::kill(impl_->pid, SIGKILL);
            ::waitpid(impl_->pid, &status, 0);
        }
    }
    if (impl_->stdout_fd >= 0) ::close(impl_->stdout_fd);
    if (impl_->stderr_fd >= 0) ::close(impl_->stderr_fd);
    delete impl_;
    impl_ = nullptr;
}

#endif

ChildProcess::~ChildProcess() {
    cleanup();
}

ChildProcess::ChildProcess(ChildProcess&& other) noexcept : impl_(other.impl_) {
    other.impl_ = nullptr;
}

ChildProcess& ChildProcess::operator=(ChildProcess&& other) noexcept {
    if (this != &other) {
        cleanup();
        impl_ = other.impl_;
        other.impl_ = nullptr;
    }
    return *this;
}

ProcessResult run_process(const ProcessOptions& opts) {
    auto started = ChildProcess::start(opts);
    if (!started) {
        ProcessResult r;
        r.exit_code = -1;
        r.stderr_bytes = started.error();
        return r;
    }
    return started->wait(opts.timeout);
}

} // namespace hantek::test
