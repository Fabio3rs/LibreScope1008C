#include "case_runner.hpp"
#include <array>
#include <iostream>
#include <vector>
#include <string>
#include <chrono>
#include <thread>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <cassert>
#include "hantek/service/acquisition.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "temp_directory.hpp"
#include "fixtures/pcap_batch47_fixture.hpp"
#include "vendor/json11/json11.hpp"

namespace {


#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            throw std::runtime_error(std::string("Assertion failed: ") + #cond + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

#define TEST_ASSERT_NEAR(a, b, eps) \
    do { \
        if (std::abs((a) - (b)) > (eps)) { \
            throw std::runtime_error(std::string("Assertion failed: |") + #a + " - " + #b + "| <= " + #eps + " at line " + std::to_string(__LINE__)); \
        } \
    } while (0)

// Polls a condition the caller then asserts. The deadline only bounds a hung
// worker; a slow host waits longer instead of failing.
template <class Condition> void wait_until(Condition ready) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!ready() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

} // namespace

// 1. Simulação direta de dispositivo no modo Single Shot
void test_simulated_device_single_shot() {
    hantek::backends::SimulatedDevice dev;
    TEST_ASSERT(dev.open().has_value());
    dev.set_single_shot(true);
    TEST_ASSERT(dev.is_single_shot());

    std::atomic_int batches_received{0};
    dev.set_data_callback([&](const hantek::core::SampleBatch&) {
        batches_received.fetch_add(1);
    });

    TEST_ASSERT(dev.start_acquisition(hantek::core::AcquisitionMode::Triggered).has_value());

    // Aguarda a emissão de exatamente 1 lote e a finalização automática do loop
    wait_until([&] { return !dev.is_acquiring(); });

    TEST_ASSERT(!dev.is_acquiring());
    TEST_ASSERT(batches_received.load() == 1);
    dev.close();
}

// 2. Transições e estados de Preview::State
void test_preview_state_transitions() {
    hantek::service::Preview preview;
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Ready);
    TEST_ASSERT(std::string(hantek::service::Preview::state_to_string(preview.get_state())) == "ready");

    preview.set_state(hantek::service::Preview::State::Configuring);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Configuring);

    preview.set_state(hantek::service::Preview::State::Armed);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Armed);

    preview.set_state(hantek::service::Preview::State::Acquiring);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Acquiring);

    preview.set_state(hantek::service::Preview::State::Completed);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Completed);

    preview.reset();
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Ready);
    TEST_ASSERT(!preview.is_single.load());
    TEST_ASSERT(preview.single_acquisitions_completed.load() == 0);
}

// 3. Execução de aquisição com argumento --single (exatamente 1 janela capturada)
void test_run_acquisition_single_mode() {
    hantek::service::Preview preview;
    std::atomic_bool running{true};
    std::ostringstream errors;

    // Linha de comando com --single e --no-record
    std::vector<std::string> args = {
        "librescope_acqd",
        "--device", "sim",
        "--mode", "triggered",
        "--rate", "3",
        "--channels", "2",
        "--no-record",
        "--single"
    };
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());

    // Executa aquisição em thread para testar conclusão limpa
    std::jthread worker([&]() {
        hantek::service::run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview, errors);
    });

    // Aguarda conclusão (deve terminar automaticamente após exatamente 1 lote).
    // The worker counts the window before it publishes Completed, so wait for
    // both; the deadline only bounds a hung worker.
    wait_until([&] {
        return preview.single_acquisitions_completed.load() >= 1 &&
               preview.get_state() == hantek::service::Preview::State::Completed;
    });

    TEST_ASSERT(preview.single_acquisitions_completed.load() == 1);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Completed);
    running = false;
    if (worker.joinable()) worker.join();

    // Verifica que o preview possui os dados capturados da janela única
    auto [rev, snap] = preview.read(512, "");
    TEST_ASSERT(snap.has_value());
    TEST_ASSERT(snap->channels[0].size() == 512);
}

class InterruptedStreamTransport final : public hantek::protocol::ITransport {
public:
    InterruptedStreamTransport(bool allow_reopen, hantek::core::DeviceError read_error,
                               bool interrupt_rearm, uint8_t interrupted_command,
                               std::stop_source* stop_on_reopen)
        : allow_reopen_(allow_reopen), read_error_(read_error), interrupt_rearm_(interrupt_rearm),
          interrupted_command_(interrupted_command), stop_on_reopen_(stop_on_reopen) {}

    Clock::time_point monotonic_now() const noexcept override { return {}; }

    std::expected<void, hantek::core::DeviceError> write_bulk(
        std::span<const uint8_t> data, uint32_t) override {
        command_ = data.front();
        if (command_ == 0xB0) {
            // Fail the first handshake after the interruption, even when a retry can succeed.
            if (sessions_ && (++reopen_attempts_ == 1 || !allow_reopen_))
                return std::unexpected(hantek::core::DeviceError::DeviceNotFound);
            ++sessions_;
            polls_ = 0;
            if (sessions_ == 2 && stop_on_reopen_) stop_on_reopen_->request_stop();
        }
        return {};
    }

    std::expected<size_t, hantek::core::DeviceError> read_bulk(
        std::span<uint8_t> buffer, uint32_t) override {
        if (command_ == 0xE6) {
            std::fill_n(buffer.begin(), 10, uint8_t{0});
            return 10;
        }
        if (command_ == 0xA5) {
            buffer[0] = command_;
            buffer[1] = 2;
            return 2;
        }
        if (command_ == 0xC7 || command_ == 0xC9) {
            ++polls_;
            if (interrupt_rearm_ && sessions_ == 2)
                return std::unexpected(hantek::core::DeviceError::DeviceNotFound);
            const bool interrupted_poll = sessions_ == 1 && polls_ == 2;
            if (interrupted_poll && interrupted_command_ == command_)
                return std::unexpected(read_error_);
            buffer[0] = 0;
            buffer[1] = polls_ == 1 || interrupted_poll ? (command_ == 0xC7 ? 60 : 40) : 0;
            return 2;
        }
        if (command_ == 0xC8 || command_ == 0xCA) {
            if (sessions_ == 1 && polls_ == 2 && interrupted_command_ == command_)
                return std::unexpected(read_error_);
            std::fill(buffer.begin(), buffer.end(), uint8_t{0});
            const size_t row_bytes = command_ == 0xC8 ? 6 : 4;
            for (size_t row = 0; row + row_bytes <= buffer.size(); row += row_bytes) {
                buffer[row] = static_cast<uint8_t>(sessions_);
                buffer[row + 1] = 0xa8;
                buffer[row + 2] = 0x55;
                buffer[row + 3] = 0xc9;
            }
            return buffer.size();
        }
        buffer[0] = command_;
        return 1;
    }

private:
    bool allow_reopen_;
    hantek::core::DeviceError read_error_;
    bool interrupt_rearm_;
    uint8_t interrupted_command_;
    std::stop_source* stop_on_reopen_;
    uint8_t command_{};
    unsigned sessions_{};
    unsigned polls_{};
    unsigned reopen_attempts_{};
};

void check_stream_read_interruption(
    const char* filename, bool allow_reopen,
    hantek::core::DeviceError read_error = hantek::core::DeviceError::Timeout,
    bool interrupt_rearm = false, bool rotate_on_resume = false, uint8_t interrupted_command = 0xC7,
    bool stop_during_reopen = false) {
    const auto path = test::temp_directory() / filename;
    const bool scan = interrupted_command == 0xCA;
    std::vector<std::string> args{
        "librescope_acqd", "--device", "usb", "--mode", scan ? "scan" : "roll", "--rate", scan ? "10" : "8",
        "--channels", "2", "--storage", "raw", "--duration", scan ? "6" : "2",
        "--usb-timing", "--output", path.string()
    };
    if (rotate_on_resume) args.insert(args.end(), {"--rotate-bytes", "1"});
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    std::atomic_bool running{true};
    std::ostringstream errors;
    hantek::service::Preview preview;
    std::ostringstream output;
    std::stop_source stop;
    const auto result = [&] {
        struct RestoreOutput {
            std::streambuf* previous;
            ~RestoreOutput() { std::cout.rdbuf(previous); }
        } restore{std::cout.rdbuf(output.rdbuf())};
        return hantek::service::run_acquisition(
            static_cast<int>(argv.size()), argv.data(), running, &preview, errors, stop.get_token(),
            std::make_unique<InterruptedStreamTransport>(allow_reopen || stop_during_reopen,
                read_error, interrupt_rearm, interrupted_command, stop_during_reopen ? &stop : nullptr));
    }();
    if (result != 0) throw std::runtime_error(errors.str());
    if (stop_during_reopen) TEST_ASSERT(stop.stop_requested());
    const auto log = output.str();
    TEST_ASSERT(log.contains(scan ? "0xCA IN" : interrupted_command == 0xC7 ? "0xC7 IN" : "0xC8 IN"));

    const auto gap = preview.gap_status();
    const auto& cause = allow_reopen ? gap.last_usb_cause : gap.pending_usb_cause;
    TEST_ASSERT(cause && cause->error == read_error &&
                cause->opcode == interrupted_command && cause->inbound);
    if (allow_reopen) {
        TEST_ASSERT(log.contains("[USB] Rearme apos 2 tentativa(s), em "));
        TEST_ASSERT(log.contains(" ms; primeira sequencia prevista 2."));
        TEST_ASSERT(!log.contains("[USB] Sessao encerrada sem rearme"));
        TEST_ASSERT(!gap.pending);
        TEST_ASSERT(gap.last && gap.last->first == 1 && gap.last->second == 2);
        TEST_ASSERT(gap.last_host_recovery_ns && *gap.last_host_recovery_ns > 0);
    } else {
        TEST_ASSERT(!log.contains("[USB] Rearme apos "));
        TEST_ASSERT(log.contains("[USB] Sessao encerrada sem rearme apos "));
        TEST_ASSERT(log.contains(" ms; sequencia esperada 1."));
        TEST_ASSERT(gap.pending == 1);
        TEST_ASSERT(!gap.last && !gap.last_host_recovery_ns);
    }

    hantek::recording::CaptureReader reader;
    const auto first_path = rotate_on_resume
        ? path.parent_path() / (path.stem().string() + "_part0001.lsrec") : path;
    TEST_ASSERT(reader.open(first_path));
    const auto report = reader.audit_integrity();
    TEST_ASSERT(report.status == (rotate_on_resume ? hantek::recording::CaptureIntegrityStatus::Complete
                                                  : hantek::recording::CaptureIntegrityStatus::RecordedGaps));
    TEST_ASSERT(report.has_completion_trailer == allow_reopen);
    TEST_ASSERT(report.has_terminal_gap == !allow_reopen);
    const bool resumed_in_first = allow_reopen && !rotate_on_resume;
    TEST_ASSERT(report.total_blocks_found == (resumed_in_first ? 2 : 1));
    TEST_ASSERT(report.gaps_detected == (rotate_on_resume ? 0 : 1));
    TEST_ASSERT(report.first_verified_sequence == 0 && report.last_verified_sequence == (resumed_in_first ? 2 : 0));
    reader.close();
    TEST_ASSERT(reader.open(first_path));
    const auto first = reader.read_next_block();
    TEST_ASSERT(first && first->time_quality == hantek::core::TimeQuality::HostMonotonic);
    TEST_ASSERT(first->raw_channels[0] == std::vector<hantek::core::RawSample>(10, 0x801));
    TEST_ASSERT(first->raw_channels[1] == std::vector<hantek::core::RawSample>(10, 0x955));
    hantek::recording::IndexedCaptureReader indexed;
    if (rotate_on_resume) {
        auto manifest = path;
        manifest += ".manifest.json";
        TEST_ASSERT(indexed.open_session(manifest));
        reader.close();
        const auto resumed_path = path.parent_path() / (path.stem().string() + "_part0002.lsrec");
        TEST_ASSERT(reader.open(resumed_path));
        const auto resumed_report = reader.audit_integrity();
        TEST_ASSERT(resumed_report.has_completion_trailer && !resumed_report.has_terminal_gap);
        TEST_ASSERT(resumed_report.total_blocks_found == 1 && resumed_report.gaps_detected == 1);
        TEST_ASSERT(resumed_report.first_verified_sequence == 2 && resumed_report.last_verified_sequence == 2);
        reader.close();
        TEST_ASSERT(reader.open(resumed_path));
    } else {
        TEST_ASSERT(indexed.open_file(path));
    }
    if (allow_reopen) {
        TEST_ASSERT(report.closure_reason == hantek::recording::ClosureReason::Normal);
        const auto resumed = reader.read_next_block();
        TEST_ASSERT(resumed && resumed->time_quality == hantek::core::TimeQuality::HostMonotonic);
        TEST_ASSERT(resumed->has_gap_before());
        const hantek::core::RawSample resumed_sample = interrupt_rearm ? 0x803 : 0x802;
        TEST_ASSERT(resumed->raw_channels[0] == std::vector<hantek::core::RawSample>(10, resumed_sample));
        TEST_ASSERT(resumed->raw_channels[1] == std::vector<hantek::core::RawSample>(10, 0x955));

        std::vector<hantek::recording::CaptureWindowSpan> spans;
        TEST_ASSERT(indexed.read_window(9, 2, 0, &spans));
        TEST_ASSERT(spans.size() == 2);
        TEST_ASSERT(spans[0].window_offset == 0 && !spans[0].gap_before);
        TEST_ASSERT(spans[1].window_offset == 1 && spans[1].gap_before);
    }

    hantek::recording::ExportOptions options;
    options.start_sample = 9;
    const uint64_t expected_rows = allow_reopen ? 2 : 1;
    options.sample_count = expected_rows;
    options.chunk_samples = 1;
    options.time_reference = hantek::recording::TimeReference::SampleIndex;
    auto csv_path = path;
    csv_path.replace_extension(".csv");
    const auto exported = hantek::recording::StreamingExporter{}.export_to_file(indexed, csv_path, options);
    TEST_ASSERT(exported && exported->samples_written_per_channel == expected_rows && exported->gaps_recorded == 1);

    std::ifstream csv(csv_path);
    std::string row;
    bool terminal_gap = false;
    while (std::getline(csv, row) && row.starts_with('#')) {
        terminal_gap |= row == "# TerminalGapAtSampleIndex: 10";
    }
    TEST_ASSERT(terminal_gap == !allow_reopen);
    TEST_ASSERT(row.ends_with(",Gap"));
    TEST_ASSERT(std::getline(csv, row) && row.starts_with("9,") && row.ends_with(",0"));
    if (allow_reopen) {
        TEST_ASSERT(std::getline(csv, row) && row.starts_with("10,") && row.ends_with(",1"));
    }
    TEST_ASSERT(!std::getline(csv, row));
}

void test_roll_recovers_from_interrupted_read() {
    check_stream_read_interruption("roll-recovery.lsrec", true);
}

void test_roll_recovers_after_device_returns() {
    check_stream_read_interruption("roll-device-return.lsrec", true,
                                 hantek::core::DeviceError::DeviceNotFound, false, true);
}

void test_roll_recovers_after_payload_read_disconnects() {
    check_stream_read_interruption("roll-payload-disconnect.lsrec", true,
                                 hantek::core::DeviceError::DeviceNotFound, false, true, 0xC8);
}

void test_roll_recovers_when_rearm_delivers_no_samples() {
    check_stream_read_interruption("roll-rearm-interrupted.lsrec", true, hantek::core::DeviceError::Timeout, true);
}

void test_roll_ends_with_gap_if_reopen_fails() {
    check_stream_read_interruption("roll-interrupted.lsrec", false);
}

void test_roll_stop_during_reopen_preserves_terminal_gap() {
    check_stream_read_interruption("roll-stop-during-reopen.lsrec", false,
                                 hantek::core::DeviceError::DeviceNotFound, false, false, 0xC7, true);
}

void test_scan_recovers_after_payload_read_disconnects() {
    check_stream_read_interruption("scan-payload-disconnect.lsrec", true,
                                   hantek::core::DeviceError::DeviceNotFound, false, true, 0xCA);
}

// 4. Execução de preview sem gravação (--no-record): visualização sem I/O em disco
void test_run_acquisition_preview_only_no_record() {
    hantek::service::Preview preview;
    std::atomic_bool running{true};
    std::ostringstream errors;

    std::vector<std::string> args = {
        "librescope_acqd",
        "--device", "sim",
        "--mode", "triggered",
        "--rate", "3",
        "--channels", "2",
        "--no-record",
        "--duration", "1"
    };
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());

    int res = hantek::service::run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview, errors);
    TEST_ASSERT(res == 0);
    // Gravação desabilitada
    TEST_ASSERT(!preview.recording.load());
    TEST_ASSERT(preview.blocks.load() == 0);

    // Amostras chegaram no preview normalmente
    auto [rev, snap] = preview.read(512, "");
    TEST_ASSERT(snap.has_value());
    TEST_ASSERT(!snap->channels[0].empty());
}

class WaitingForTriggerTransport final : public hantek::protocol::ITransport {
public:
    WaitingForTriggerTransport(std::atomic_bool& polled, unsigned& forced)
        : polled_(polled), forced_(forced) {}
    std::expected<void, hantek::core::DeviceError> write_bulk(
        std::span<const uint8_t> data, uint32_t) override {
        command_ = data.front();
        if (command_ == 0xC2) ++forced_;
        return {};
    }

    std::expected<size_t, hantek::core::DeviceError> read_bulk(
        std::span<uint8_t> buffer, uint32_t) override {
        buffer[0] = command_;
        if (command_ != 0xA5) return 1;
        buffer[1] = 0;
        polled_ = true;
        polls_.fetch_add(1);
        return 2;
    }

    // Device time advances with each "not triggered" poll, so the 500 ms auto
    // trigger is due after a few polls whatever the host's scheduling delay;
    // the test's wall-clock --duration then only has to cover those polls.
    [[nodiscard]] Clock::time_point monotonic_now() const noexcept override {
        return origin_ + polls_.load() * std::chrono::milliseconds(100);
    }

private:
    std::atomic_bool& polled_;
    unsigned& forced_;
    uint8_t command_{};
    const Clock::time_point origin_ = Clock::now();
    std::atomic<long long> polls_{0};
};

void check_acquisition_cancellation(bool record) {
    hantek::service::Preview preview;
    std::atomic_bool running{true};
    std::ostringstream errors;
    std::atomic_bool polled{false};
    unsigned forced = 0;
    int result = -1;

    std::vector<std::string> args = {
        "librescope_acqd",
        "--device", "usb",
        "--mode", "triggered",
        "--trigger", "normal",
        "--single",
        "--rate", "3",
        "--channels", "2",
        "--duration", "10"
    };
    if (record) {
        args.insert(args.end(), {"--output", (test::temp_directory() / "cancelled-single.lsrec").string()});
    } else {
        args.push_back("--no-record");
    }
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());

    std::jthread worker([&](std::stop_token st) {
        result = hantek::service::run_acquisition(
            static_cast<int>(argv.size()), argv.data(), running, &preview, errors, st,
            std::make_unique<WaitingForTriggerTransport>(polled, forced));
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!polled && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    TEST_ASSERT(polled && running && preview.get_state() == hantek::service::Preview::State::Armed);

    worker.request_stop();
    worker.join();

    if (result != 0) throw std::runtime_error(errors.str());
    TEST_ASSERT(forced == 0);
    TEST_ASSERT(preview.single_acquisitions_completed.load() == 0);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Ready);
}

void test_acquisition_cancellation() {
    check_acquisition_cancellation(false);
    check_acquisition_cancellation(true);
}

void check_single_trigger_timeout(bool automatic, bool record = false) {
    const auto path = test::temp_directory() / "expired-single.lsrec";
    std::vector<std::string> args{
        "librescope_acqd", "--device", "usb", "--mode", "triggered",
        "--single", "--channels", "2", "--duration", "0.7"
    };
    if (record) {
        args.insert(args.end(), {"--output", path.string()});
    } else {
        args.push_back("--no-record");
    }
    if (automatic) args.insert(args.end(), {"--trigger", "auto"});
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    std::atomic_bool running{true};
    std::atomic_bool polled{false};
    unsigned forced = 0;
    std::ostringstream errors;
    hantek::service::Preview preview;
    const auto result = hantek::service::run_acquisition(
        static_cast<int>(argv.size()), argv.data(), running, &preview, errors, {},
        std::make_unique<WaitingForTriggerTransport>(polled, forced));
    TEST_ASSERT(polled && result == 1);
    if (record) {
        TEST_ASSERT(errors.str().contains("[SEM DADOS] A aquisicao terminou sem receber"));
        // A session that waited for a real edge must say so instead of looking like a dead link.
        TEST_ASSERT(errors.str().contains("[DISPARO] Nenhuma janela disparou no CH1") != automatic);
        hantek::recording::CaptureReader reader;
        TEST_ASSERT(reader.open(path));
        const auto audit = reader.audit_integrity();
        TEST_ASSERT(audit.total_blocks_found == 0 && !audit.has_completion_trailer);
    } else {
        TEST_ASSERT(errors.str().contains("expirou"));
    }
    TEST_ASSERT(forced == (automatic ? 1u : 0u));
    TEST_ASSERT(preview.single_acquisitions_completed.load() == 0);
    TEST_ASSERT(preview.get_state() == hantek::service::Preview::State::Error);
}

void test_single_trigger_timeout() {
    check_single_trigger_timeout(false);
    check_single_trigger_timeout(true);
    check_single_trigger_timeout(false, true);
}

class CapturedTriggerTransport final : public hantek::protocol::ITransport {
public:
    std::expected<void, hantek::core::DeviceError> write_bulk(
        std::span<const uint8_t> data, uint32_t) override {
        command_ = data.front();
        if (command_ == 0xC6) {
            bank_ = data[1];
            offset_ = 0;
        }
        return {};
    }

    std::expected<size_t, hantek::core::DeviceError> read_bulk(
        std::span<uint8_t> buffer, uint32_t) override {
        if (command_ == 0xA6) {
            const auto& bank = bank_ == 2 ? hantek::test::kBatch47Bank2 : hantek::test::kBatch47Bank3;
            const size_t count = std::min(buffer.size(), bank.size() - offset_);
            std::copy_n(bank.begin() + offset_, count, buffer.begin());
            offset_ += count;
            return count;
        }
        if (command_ == 0xC6) {
            buffer[0] = 0x0F;
            buffer[1] = 0xA0;
            return 2;
        }
        buffer[0] = command_;
        if (command_ != 0xA5) return 1;
        buffer[1] = 2;
        return 2;
    }

private:
    uint8_t command_{};
    uint8_t bank_{};
    size_t offset_{};
};

void test_single_records_captured_usb_window() {
    const auto path = test::temp_directory() / "triggered-single.lsrec";
    std::vector<std::string> args{
        "librescope_acqd", "--device", "usb", "--mode", "triggered", "--single",
        "--channels", "8", "--rate", "1", "--storage", "raw", "--duration", "2",
        "--output", path.string(), "--verify"
    };
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    std::atomic_bool running{true};
    std::ostringstream errors;
    const auto result = hantek::service::run_acquisition(
        static_cast<int>(argv.size()), argv.data(), running, nullptr, errors, {},
        std::make_unique<CapturedTriggerTransport>());
    if (result != 0) throw std::runtime_error(errors.str());

    hantek::recording::CaptureReader reader;
    TEST_ASSERT(reader.open(path));
    const auto block = reader.read_next_block();
    TEST_ASSERT(block);
    for (size_t channel = 0; channel < 8; ++channel) {
        const auto& samples = block->raw_channels[channel];
        TEST_ASSERT(samples.size() == 500);
        for (size_t point = 0; point < samples.size(); ++point) {
            const auto& bank = point < 250 ? hantek::test::kBatch47Bank2 : hantek::test::kBatch47Bank3;
            const auto offset = (point % 250) * 16 + channel * 2;
            const auto expected = (bank[offset] | (bank[offset + 1] << 8)) & 0x0FFF;
            TEST_ASSERT(samples[point] == expected);
        }
    }
    TEST_ASSERT(reader.verify_remaining());
    TEST_ASSERT(reader.valid_blocks_read() == 1 && reader.total_samples_per_channel() == 500);
    TEST_ASSERT(reader.has_completion_trailer() && reader.gaps_detected() == 0);
    TEST_ASSERT(reader.completion_trailer()->closure_reason ==
                static_cast<uint32_t>(hantek::recording::ClosureReason::SingleCompleted));
}

int main(int argc, char** argv) {
    std::cout << "=== TestAcquisitionStateMachine (G12) ===\n";
    static constexpr auto cases = std::to_array<test::Case>({
        {"test_simulated_device_single_shot", test_simulated_device_single_shot},
        {"test_preview_state_transitions", test_preview_state_transitions},
        {"test_run_acquisition_single_mode", test_run_acquisition_single_mode},
        {"Roll resumes recording after a USB read timeout", test_roll_recovers_from_interrupted_read},
        {"Roll resumes recording after a missing USB device returns", test_roll_recovers_after_device_returns},
        {"Roll resumes after the device disappears during payload read", test_roll_recovers_after_payload_read_disconnects},
        {"Roll records one gap across an interrupted rearm", test_roll_recovers_when_rearm_delivers_no_samples},
        {"Stopping during USB reopen preserves a terminal gap", test_roll_stop_during_reopen_preserves_terminal_gap},
        {"Scan resumes after the device disappears during payload read", test_scan_recovers_after_payload_read_disconnects},
        {"Roll records a terminal gap if USB does not reopen", test_roll_ends_with_gap_if_reopen_fails},
        {"test_run_acquisition_preview_only_no_record", test_run_acquisition_preview_only_no_record},
        {"test_acquisition_cancellation", test_acquisition_cancellation},
        {"Single reports timeout without a trigger", test_single_trigger_timeout},
        {"Single records one captured USB window headlessly", test_single_records_captured_usb_window},
    });
    return test::run_cases(cases, argc, argv);
}
