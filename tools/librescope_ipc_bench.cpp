// IPC benchmark for the acquisition service.
//
// Starts librescope_acqd --serve, configures a simulated acquisition and
// repeats the request the Qt client issues for each displayed frame. It reports
// round-trip latency, reply bytes, decode time, daemon/client CPU and peak RSS,
// and the latency of a small status command issued on a second connection
// while frames stream.
//
// Usage: librescope_ipc_bench ACQD [--channels N] [--rate CODE] [--seconds S]
//        [--interval-ms MS] [--no-analysis] [--record] [--fft-points N] [--push [HZ]] [--history-mib N]
//
// --push subscribes to preview frames (at most HZ per second, default 20)
// instead of requesting them. It reports the interval between pushes and, for
// frames with a host arrival timestamp, age at client decoding.
#include "hantek/service/ipc_limits.hpp"
#include "hantek/service/socket_name.hpp"
#include "bench_ipc_client.hpp"
#include "benchmark_units.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cstdio>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <fstream>
#include <sstream>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace {

struct ProcessUsage {
    double cpu_seconds{};
    double peak_rss_mib{};
};

ProcessUsage process_usage(qint64 pid) {
    ProcessUsage usage;
#ifdef _WIN32
    HANDLE process = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid))
                         : GetCurrentProcess();
    if (!process) {
        return usage;
    }
    FILETIME created, exited, kernel, user;
    if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        const auto ticks = [](FILETIME t) {
            return (static_cast<unsigned long long>(t.dwHighDateTime) << bench::FILETIME_HIGH_WORD_BITS) |
                t.dwLowDateTime;
        };
        usage.cpu_seconds = static_cast<double>(ticks(kernel) + ticks(user)) / bench::FILETIME_TICKS_PER_SECOND;
    }
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(process, &memory, sizeof(memory))) {
        usage.peak_rss_mib = static_cast<double>(memory.PeakWorkingSetSize) / bench::BYTES_PER_MIB;
    }
    if (pid) {
        CloseHandle(process);
    }
#else
    const auto path = pid ? "/proc/" + std::to_string(pid) : std::string("/proc/self");
    std::ifstream stat(path + "/stat");
    std::string text((std::istreambuf_iterator<char>(stat)), {});
    const auto close = text.rfind(')');
    if (close != std::string::npos) {
        std::istringstream fields(text.substr(close + 2));
        std::string skip;
        for (int i = 0; i < 11; ++i) fields >> skip;
        double user = 0, system = 0;
        fields >> user >> system;
        usage.cpu_seconds = (user + system) / static_cast<double>(sysconf(_SC_CLK_TCK));
    }
    std::ifstream status(path + "/status");
    for (std::string line; std::getline(status, line);)
        if (line.rfind("VmHWM:", 0) == 0) usage.peak_rss_mib = std::stod(line.substr(6)) / 1024.0;
#endif
    return usage;
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) {
        return 0;
    }
    std::ranges::sort(values);
    const auto index = static_cast<size_t>(fraction * static_cast<double>(values.size() - 1) + 0.5);
    return values[std::min(index, values.size() - 1)];
}

void print_latency(const char* name, const std::vector<double>& ms) {
    if (ms.empty()) {
        std::printf("%-26s n=0 unavailable\n", name);
        return;
    }
    constexpr double P50_FRACTION = 0.50;
    constexpr double P95_FRACTION = 0.95;
    constexpr double P99_FRACTION = 0.99;
    std::printf("%-26s n=%zu p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n", name,
                ms.size(), percentile(ms, P50_FRACTION), percentile(ms, P95_FRACTION),
                percentile(ms, P99_FRACTION),
                *std::ranges::max_element(ms));
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc < 2) {
        std::cerr << "Usage: librescope_ipc_bench ACQD [--channels N] [--rate CODE] [--seconds S] "
                     "[--interval-ms MS] [--no-analysis] [--record] [--fft-points N] "
                     "[--push [HZ]] [--history-mib N] [--device sim|usb] [--mode triggered|roll|scan]\n";
        return 2;
    }
    bench::Load load;
    constexpr int DEFAULT_BENCHMARK_DURATION_SECONDS = 10;
    constexpr int DEFAULT_POLL_INTERVAL_MS = 50;
    constexpr double MILLISECONDS_PER_SECOND = 1000.0;
    double seconds = DEFAULT_BENCHMARK_DURATION_SECONDS;
    int interval_ms = DEFAULT_POLL_INTERVAL_MS;
    int push_hz = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto next = [&] { return i + 1 < argc ? std::atof(argv[++i]) : 0.0; };
        if (arg == "--channels") {
            load.channels = static_cast<int>(next());
        } else if (arg == "--rate") {
            load.rate = static_cast<int>(next());
        } else if (arg == "--seconds") {
            seconds = next();
        } else if (arg == "--interval-ms") {
            interval_ms = static_cast<int>(next());
        } else if (arg == "--no-analysis") {
            load.analysis = false;
        } else if (arg == "--record") {
            load.record = true;
        } else if (arg == "--device" && i + 1 < argc) {
            load.device = argv[++i];
        } else if (arg == "--mode" && i + 1 < argc) {
            load.mode = argv[++i];
        } else if (arg == "--fft-points") {
            load.analysis_points = static_cast<int>(next());
        } else if (arg == "--history-mib" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            uint64_t mib{};
            constexpr auto bytes_per_mib = static_cast<uint64_t>(bench::BYTES_PER_MIB);
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), mib);
            if (error != std::errc{} || end != value.data() + value.size() ||
                mib > hantek::service::MAX_HISTORY_BYTES / bytes_per_mib) {
                std::cerr << "Invalid history budget in MiB\n";
                return 2;
            }
            load.history_bytes = mib * bytes_per_mib;
        } else if (arg == "--push") {
            constexpr int DEFAULT_PUSH_FREQUENCY_HZ = 20;
            push_hz = (i + 1 < argc && argv[i + 1][0] != '-')
                          ? static_cast<int>(next())
                          : DEFAULT_PUSH_FREQUENCY_HZ;
        } else {
            std::cerr << "unknown argument " << arg << '\n';
            return 2;
        }
    }
    if (load.channels < 1 || load.channels > hantek::service::api::ANALOG_CHANNEL_SLOTS) {
        return 2;
    }

    QTemporaryDir directory;
    if (!directory.isValid()) {
        return 2;
    }
#ifndef Q_OS_WIN
    QTemporaryDir runtime("/tmp/ls-bench-XXXXXX");
    if (!runtime.isValid() || !qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()))) return 2;
#endif
    const auto name = "ls-bench-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    QProcess daemon;
    daemon.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    daemon.setStandardOutputFile(QProcess::nullDevice());
    daemon.start(QString::fromLocal8Bit(argv[1]), {"--serve", name, directory.path()});
    constexpr int DAEMON_START_TIMEOUT_MS = 5000;
    if (!daemon.waitForStarted(DAEMON_START_TIMEOUT_MS)) { std::cerr << "daemon start failed\n"; return 1; }

    const auto endpoint = hantek::service::socket_name(name);
    bench::Client stream;
    QElapsedTimer wait;
    wait.start();
    constexpr int STREAM_CONNECT_TIMEOUT_MS = 5000;
    constexpr int STREAM_CONNECT_RETRY_INTERVAL_MS = 20;
    while (!stream.connect(endpoint) && wait.elapsed() < STREAM_CONNECT_TIMEOUT_MS) {
        QThread::msleep(STREAM_CONNECT_RETRY_INTERVAL_MS);
    }
    if (!stream.connected()) { std::cerr << "connect failed\n"; return 1; }

    if (!stream.configure(load) || !stream.start(load)) {
        std::cerr << "configure/start failed: " << stream.last_error() << '\n';
        return 1;
    }
    // Let the acquisition fill the preview and history before measuring.
    constexpr int PREVIEW_AND_HISTORY_WARMUP_MS = 500;
    QThread::msleep(PREVIEW_AND_HISTORY_WARMUP_MS);

    std::atomic_bool running{true};
    std::vector<double> control_ms;
    std::thread commands([&] {
        // The control connection lives on this thread: Qt sockets are thread affine.
        bench::Client control;
        if (!control.connect(endpoint)) {
            return;
        }
        while (running) {
            const auto begin = std::chrono::steady_clock::now();
            if (!control.status()) {
                break;
            }
            control_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
            constexpr auto STATUS_PROBE_INTERVAL = std::chrono::milliseconds(100);
            std::this_thread::sleep_for(STATUS_PROBE_INTERVAL);
        }
        control.close();
    });

    const auto daemon_before = process_usage(daemon.processId());
    const auto client_before = process_usage(0);
    std::vector<double> frame_ms, decode_ms, push_interval_ms;
    std::optional<std::chrono::steady_clock::time_point> previous_push;
    size_t frames = 0, new_frames = 0;
    uint64_t bytes = 0, samples = 0;
    QElapsedTimer clock;
    clock.start();
    auto deadline = std::chrono::steady_clock::now();
    if (push_hz > 0) {
        stream.subscribe(load, push_hz, [&](const bench::FrameResult& result, std::optional<double> age_ms) {
            const auto now = std::chrono::steady_clock::now();
            if (previous_push) {
                push_interval_ms.push_back(std::chrono::duration<double, std::milli>(now - *previous_push).count());
            }
            previous_push = now;
            if (age_ms) {
                frame_ms.push_back(*age_ms);
            }
            decode_ms.push_back(result.decode_ms);
            ++frames;
            bytes += result.bytes;
            if (result.fresh) { ++new_frames; samples += result.samples; }
        });
        constexpr int PUSH_PUMP_WAIT_MS = 50;
        while (clock.elapsed() < seconds * MILLISECONDS_PER_SECOND && stream.connected()) {
            stream.pump(PUSH_PUMP_WAIT_MS);
        }
        interval_ms = 0;
    }
    while (push_hz == 0 && clock.elapsed() < seconds * MILLISECONDS_PER_SECOND) {
        bench::FrameResult result;
        const auto begin = std::chrono::steady_clock::now();
        if (!stream.frame(load, result)) { std::cerr << "frame failed: " << stream.last_error() << '\n'; break; }
        frame_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
        decode_ms.push_back(result.decode_ms);
        ++frames;
        bytes += result.bytes;
        if (result.fresh) { ++new_frames; samples += result.samples; }
        if (interval_ms > 0) {
            deadline += std::chrono::milliseconds(interval_ms);
            std::this_thread::sleep_until(deadline);
        }
    }
    const double elapsed = clock.elapsed() / MILLISECONDS_PER_SECOND;
    const auto daemon_after = process_usage(daemon.processId());
    const auto client_after = process_usage(0);
    running = false;
    commands.join();
    (void)stream.stop();

    std::printf("device=%s mode=%s ", load.device.c_str(), load.mode.c_str());
    std::printf("protocol=%s%s channels=%d rate=%d analysis=%d fft_points=%d record=%d interval_ms=%d seconds=%.1f\n",
                bench::protocol_name, push_hz ? "-push" : "", load.channels, load.rate, load.analysis, load.analysis_points, load.record,
                interval_ms, elapsed);
    if (load.history_bytes) {
        std::cout << "history_bytes=" << *load.history_bytes << '\n';
    }
    print_latency(push_hz ? "frame age (arrival->client)" : "frame round trip", frame_ms);
    if (push_hz) {
        print_latency("push interval", push_interval_ms);
    }
    print_latency("client decode", decode_ms);
    // The first command of a connection includes its setup; report it apart.
    if (!control_ms.empty()) {
        std::printf("status first call         %.3f ms\n", control_ms.front());
        control_ms.erase(control_ms.begin());
    }
    print_latency("status during stream", control_ms);
    std::printf("frames=%zu fresh=%zu fresh_per_s=%.1f bytes_per_frame=%.0f MiB_per_s=%.3f samples_per_fresh=%.0f\n",
                frames, new_frames, new_frames / elapsed, frames ? double(bytes) / frames : 0.0,
                bytes / elapsed / bench::BYTES_PER_MIB, new_frames ? double(samples) / new_frames : 0.0);
    std::printf("daemon_cpu_percent=%.1f client_cpu_percent=%.1f daemon_peak_rss_mib=%.1f client_peak_rss_mib=%.1f\n",
                100.0 * (daemon_after.cpu_seconds - daemon_before.cpu_seconds) / elapsed,
                100.0 * (client_after.cpu_seconds - client_before.cpu_seconds) / elapsed,
                daemon_after.peak_rss_mib, client_after.peak_rss_mib);
    stream.close();
    daemon.terminate();
    constexpr int DAEMON_EXIT_TIMEOUT_MS = 3000;
    if (!daemon.waitForFinished(DAEMON_EXIT_TIMEOUT_MS)) {
        daemon.kill();
    }
    return 0;
}
