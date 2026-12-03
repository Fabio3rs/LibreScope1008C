#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include "fixtures/pcap_batch47_fixture.hpp"
#include "hantek/backends/simulated_device.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/streaming_exporter.hpp"
#include "hantek/service/acquisition.hpp"
#include "support/temp_directory.hpp"
#include "vendor/json11/json11.hpp"

namespace {

// std::cout is redirected here while the acquisition thread also prints to it
// ("[LACUNA] ..."). A stringbuf is not thread-safe; the real std::cout (synced
// with stdio) is, so the capture buffer must be too.
class LockedStringBuf final : public std::streambuf {
public:
    std::string str() {
        std::scoped_lock lock(mutex_);
        return text_;
    }

protected:
    int_type overflow(int_type ch) override {
        if (traits_type::eq_int_type(ch, traits_type::eof())) {
            return traits_type::not_eof(ch);
        }
        std::scoped_lock lock(mutex_);
        text_.push_back(traits_type::to_char_type(ch));
        return ch;
    }
    std::streamsize xsputn(const char* data, std::streamsize n) override {
        std::scoped_lock lock(mutex_);
        text_.append(data, static_cast<size_t>(n));
        return n;
    }

private:
    std::mutex mutex_;
    std::string text_;
};

template <class Condition> void wait_until(Condition ready) {
    constexpr auto STATE_WAIT_TIMEOUT = std::chrono::seconds{5};
    constexpr auto STATE_POLL_INTERVAL = std::chrono::milliseconds{5};
    const auto deadline = std::chrono::steady_clock::now() + STATE_WAIT_TIMEOUT;
    while (!ready() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(STATE_POLL_INTERVAL);
    }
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
            if (sessions_ && (++reopen_attempts_ == 1 || !allow_reopen_)) {
                return std::unexpected(
                    hantek::core::DeviceError::DeviceNotFound);
            }
            ++sessions_;
            polls_ = 0;
            if (sessions_ == 2 && stop_on_reopen_) {
                stop_on_reopen_->request_stop();
            }
        }
        return {};
    }

    std::expected<size_t, hantek::core::DeviceError> read_bulk(
        std::span<uint8_t> buffer, uint32_t) override {
        if (command_ == 0xE6) {
            constexpr int TEMPERATURE_REPLY_BYTES = 10;
            std::fill_n(buffer.begin(), TEMPERATURE_REPLY_BYTES, uint8_t{0});
            return TEMPERATURE_REPLY_BYTES;
        }
        if (command_ == 0xA5) {
            buffer[0] = command_;
            buffer[1] = 2;
            return 2;
        }
        if (command_ == 0xC7 || command_ == 0xC9) {
            // Each synthetic block contains ten rows in either mode.
            constexpr int ROLL_BLOCK_BYTES = 60;
            constexpr int SCAN_BLOCK_BYTES = 40;
            ++polls_;
            if (interrupt_rearm_ && sessions_ == 2) {
                return std::unexpected(
                    hantek::core::DeviceError::DeviceNotFound);
            }
            const bool interrupted_poll = sessions_ == 1 && polls_ == 2;
            if (interrupted_poll && interrupted_command_ == command_) {
                return std::unexpected(read_error_);
            }
            buffer[0] = 0;
            buffer[1] = polls_ == 1 || interrupted_poll
                ? (command_ == 0xC7 ? ROLL_BLOCK_BYTES : SCAN_BLOCK_BYTES) : 0;
            return 2;
        }
        if (command_ == 0xC8 || command_ == 0xCA) {
            if (sessions_ == 1 && polls_ == 2 &&
                interrupted_command_ == command_) {
                return std::unexpected(read_error_);
            }
            std::ranges::fill(buffer, uint8_t{0});
            constexpr int ROLL_ROW_BYTES = 6;
            constexpr int SCAN_ROW_BYTES = 4;
            const size_t row_bytes = command_ == 0xC8 ? ROLL_ROW_BYTES : SCAN_ROW_BYTES;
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
    constexpr int EXPECTED_BLOCK_SAMPLES_PER_CHANNEL = 10;
    constexpr int LAST_SAMPLE_BEFORE_GAP = 9;
    test::TempDirectory temp;
    const auto path = temp.path() / filename;
    const bool scan = interrupted_command == 0xCA;
    std::vector<std::string> args{
        "librescope_acqd", "--device", "usb", "--mode", scan ? "scan" : "roll", "--rate", scan ? "10" : "8",
        "--channels", "2", "--storage", "raw", "--duration", scan ? "6" : "2",
        "--usb-timing", "--output", path.string()
    };
    if (rotate_on_resume) {
        args.insert(args.end(), {"--rotate-bytes", "1"});
    }
    std::vector<char*> argv;
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    std::atomic_bool running{true};
    std::ostringstream errors;
    hantek::service::Preview preview;
    LockedStringBuf output;
    std::stop_source stop;
    const auto result = [&] {
        struct RestoreOutput {
            std::streambuf* previous;
            ~RestoreOutput() { std::cout.rdbuf(previous); }
        } restore{std::cout.rdbuf(&output)};
        return hantek::service::run_acquisition(
            static_cast<int>(argv.size()), argv.data(), running, &preview, errors, stop.get_token(),
            std::make_unique<InterruptedStreamTransport>(allow_reopen || stop_during_reopen,
                read_error, interrupt_rearm, interrupted_command, stop_during_reopen ? &stop : nullptr));
    }();
    ASSERT_EQ(result, 0) << errors.str();
    if (stop_during_reopen) {
        EXPECT_TRUE(stop.stop_requested());
    }
    const auto log = output.str();
    EXPECT_TRUE(log.contains(scan ? "0xCA IN" : interrupted_command == 0xC7 ? "0xC7 IN" : "0xC8 IN"));

    const auto gap = preview.gap_status();
    const auto& cause = allow_reopen ? gap.last_usb_cause : gap.pending_usb_cause;
    ASSERT_TRUE(cause.has_value());
    EXPECT_EQ(cause->error, read_error);
    EXPECT_EQ(cause->opcode, interrupted_command);
    EXPECT_TRUE(cause->inbound);
    if (allow_reopen) {
        EXPECT_TRUE(log.contains("[USB] Rearme apos 2 tentativa(s), em "));
        EXPECT_TRUE(log.contains(" ms; primeira sequencia prevista 2."));
        EXPECT_FALSE(log.contains("[USB] Sessao encerrada sem rearme"));
        EXPECT_FALSE(gap.pending.has_value());
        ASSERT_TRUE(gap.last.has_value());
        EXPECT_EQ(gap.last->first, 1U);
        EXPECT_EQ(gap.last->second, 2U);
        ASSERT_TRUE(gap.last_host_recovery_ns.has_value());
        EXPECT_GT(*gap.last_host_recovery_ns, 0U);
    } else {
        EXPECT_FALSE(log.contains("[USB] Rearme apos "));
        EXPECT_TRUE(log.contains("[USB] Sessao encerrada sem rearme apos "));
        EXPECT_TRUE(log.contains(" ms; sequencia esperada 1."));
        EXPECT_EQ(gap.pending, 1U);
        EXPECT_FALSE(gap.last.has_value());
        EXPECT_FALSE(gap.last_host_recovery_ns.has_value());
    }

    hantek::recording::CaptureReader reader;
    const auto first_path = rotate_on_resume
        ? path.parent_path() / (path.stem().string() + "_part0001.lsrec") : path;
    ASSERT_TRUE(reader.open(first_path).has_value());
    const auto report = reader.audit_integrity();
    EXPECT_EQ(report.status, (rotate_on_resume ? hantek::recording::CaptureIntegrityStatus::Complete
                                               : hantek::recording::CaptureIntegrityStatus::RecordedGaps));
    EXPECT_EQ(report.has_completion_trailer, allow_reopen);
    EXPECT_EQ(report.has_terminal_gap, !allow_reopen);
    const bool resumed_in_first = allow_reopen && !rotate_on_resume;
    EXPECT_EQ(report.total_blocks_found, (resumed_in_first ? 2U : 1U));
    EXPECT_EQ(report.gaps_detected, (rotate_on_resume ? 0U : 1U));
    EXPECT_EQ(report.first_verified_sequence, 0U);
    EXPECT_EQ(report.last_verified_sequence, (resumed_in_first ? 2U : 0U));
    reader.close();

    ASSERT_TRUE(reader.open(first_path).has_value());
    const auto first = reader.read_next_block();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->time_quality, hantek::core::TimeQuality::HostMonotonic);
    EXPECT_EQ(first->raw_channels[0], std::vector<hantek::core::RawSample>(EXPECTED_BLOCK_SAMPLES_PER_CHANNEL, 0x801));
    EXPECT_EQ(first->raw_channels[1], std::vector<hantek::core::RawSample>(EXPECTED_BLOCK_SAMPLES_PER_CHANNEL, 0x955));
    hantek::recording::IndexedCaptureReader indexed;
    if (rotate_on_resume) {
        auto manifest = path;
        manifest += ".manifest.json";
        ASSERT_TRUE(indexed.open_session(manifest).has_value());
        reader.close();
        const auto resumed_path = path.parent_path() / (path.stem().string() + "_part0002.lsrec");
        ASSERT_TRUE(reader.open(resumed_path).has_value());
        const auto resumed_report = reader.audit_integrity();
        EXPECT_TRUE(resumed_report.has_completion_trailer);
        EXPECT_FALSE(resumed_report.has_terminal_gap);
        EXPECT_EQ(resumed_report.total_blocks_found, 1U);
        EXPECT_EQ(resumed_report.gaps_detected, 1U);
        EXPECT_EQ(resumed_report.first_verified_sequence, 2U);
        EXPECT_EQ(resumed_report.last_verified_sequence, 2U);
        reader.close();
        ASSERT_TRUE(reader.open(resumed_path).has_value());
    } else {
        ASSERT_TRUE(indexed.open_file(path).has_value());
    }
    if (allow_reopen) {
        EXPECT_EQ(report.closure_reason, hantek::recording::ClosureReason::Normal);
        const auto resumed = reader.read_next_block();
        ASSERT_TRUE(resumed.has_value());
        EXPECT_EQ(resumed->time_quality, hantek::core::TimeQuality::HostMonotonic);
        EXPECT_TRUE(resumed->has_gap_before());
        const hantek::core::RawSample resumed_sample = interrupt_rearm ? 0x803 : 0x802;
        EXPECT_EQ(resumed->raw_channels[0],
                  std::vector<hantek::core::RawSample>(EXPECTED_BLOCK_SAMPLES_PER_CHANNEL, resumed_sample));
        EXPECT_EQ(resumed->raw_channels[1], std::vector<hantek::core::RawSample>(EXPECTED_BLOCK_SAMPLES_PER_CHANNEL, 0x955));

        std::vector<hantek::recording::CaptureWindowSpan> spans;
        ASSERT_TRUE(indexed.read_window(LAST_SAMPLE_BEFORE_GAP, 2, 0, &spans).has_value());
        ASSERT_EQ(spans.size(), 2U);
        EXPECT_EQ(spans[0].window_offset, 0U);
        EXPECT_FALSE(spans[0].gap_before);
        EXPECT_EQ(spans[1].window_offset, 1U);
        EXPECT_TRUE(spans[1].gap_before);
    }

    hantek::recording::ExportOptions options;
    options.start_sample = LAST_SAMPLE_BEFORE_GAP;
    const uint64_t expected_rows = allow_reopen ? 2 : 1;
    options.sample_count = expected_rows;
    options.chunk_samples = 1;
    options.time_reference = hantek::recording::TimeReference::SampleIndex;
    auto csv_path = path;
    csv_path.replace_extension(".csv");
    const auto exported = hantek::recording::StreamingExporter{}.export_to_file(indexed, csv_path, options);
    ASSERT_TRUE(exported.has_value());
    EXPECT_EQ(exported->samples_written_per_channel, expected_rows);
    EXPECT_EQ(exported->gaps_recorded, 1U);

    std::ifstream csv(csv_path);
    std::string row;
    bool terminal_gap = false;
    while (std::getline(csv, row) && row.starts_with('#')) {
        terminal_gap |= row == "# TerminalGapAtSampleIndex: 10";
    }
    EXPECT_EQ(terminal_gap, !allow_reopen);
    EXPECT_TRUE(row.ends_with(",Gap"));
    EXPECT_TRUE(bool(std::getline(csv, row)) && row.starts_with("9,") && row.ends_with(",0"));
    if (allow_reopen) {
        EXPECT_TRUE(bool(std::getline(csv, row)) && row.starts_with("10,") && row.ends_with(",1"));
    }
    EXPECT_FALSE(std::getline(csv, row));
}

class WaitingForTriggerTransport final : public hantek::protocol::ITransport {
public:
    WaitingForTriggerTransport(std::atomic_bool& polled, unsigned& forced)
        : polled_(polled), forced_(forced) {}
    std::expected<void, hantek::core::DeviceError> write_bulk(
        std::span<const uint8_t> data, uint32_t) override {
        command_ = data.front();
        if (command_ == 0xC2) {
            ++forced_;
        }
        return {};
    }

    std::expected<size_t, hantek::core::DeviceError> read_bulk(
        std::span<uint8_t> buffer, uint32_t) override {
        buffer[0] = command_;
        if (command_ != 0xA5) {
            return 1;
        }
        buffer[1] = 0;
        polled_ = true;
        polls_.fetch_add(1);
        return 2;
    }

    [[nodiscard]] Clock::time_point monotonic_now() const noexcept override {
        constexpr auto SIMULATED_TIME_PER_POLL = std::chrono::milliseconds{100};
        return origin_ + polls_.load() * SIMULATED_TIME_PER_POLL;
    }

private:
    std::atomic_bool& polled_;
    unsigned& forced_;
    uint8_t command_{};
    const Clock::time_point origin_ = Clock::now();
    std::atomic<long long> polls_{0};
};

void check_acquisition_cancellation(bool record) {
    constexpr auto ARM_WAIT_TIMEOUT = std::chrono::seconds{2};
    constexpr auto ARM_POLL_INTERVAL = std::chrono::milliseconds{5};
    test::TempDirectory temp;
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
        args.insert(args.end(), {"--output", (temp.path() / "cancelled-single.lsrec").string()});
    } else {
        args.push_back("--no-record");
    }
    std::vector<char*> argv;
    for (auto &a : args) {
        argv.push_back(a.data());
    }

    std::jthread worker([&](std::stop_token st) {
        result = hantek::service::run_acquisition(
            static_cast<int>(argv.size()), argv.data(), running, &preview, errors, st,
            std::make_unique<WaitingForTriggerTransport>(polled, forced));
    });

    const auto deadline = std::chrono::steady_clock::now() + ARM_WAIT_TIMEOUT;
    while (!polled && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(ARM_POLL_INTERVAL);
    }
    EXPECT_TRUE(polled);
    EXPECT_TRUE(running);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Armed);

    worker.request_stop();
    worker.join();

    ASSERT_EQ(result, 0) << errors.str();
    EXPECT_EQ(forced, 0U);
    EXPECT_EQ(preview.single_acquisitions_completed.load(), 0U);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Ready);
}

void check_single_trigger_timeout(bool automatic, bool record = false) {
    test::TempDirectory temp;
    const auto path = temp.path() / "expired-single.lsrec";
    std::vector<std::string> args{
        "librescope_acqd", "--device", "usb", "--mode", "triggered",
        "--single", "--channels", "2", "--duration", "0.7"
    };
    if (record) {
        args.insert(args.end(), {"--output", path.string()});
    } else {
        args.push_back("--no-record");
    }
    if (automatic) {
        args.insert(args.end(), {"--trigger", "auto"});
    }
    std::vector<char*> argv;
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    std::atomic_bool running{true};
    std::atomic_bool polled{false};
    unsigned forced = 0;
    std::ostringstream errors;
    hantek::service::Preview preview;
    const auto result = hantek::service::run_acquisition(
        static_cast<int>(argv.size()), argv.data(), running, &preview, errors, {},
        std::make_unique<WaitingForTriggerTransport>(polled, forced));
    EXPECT_TRUE(polled);
    EXPECT_EQ(result, 1);
    if (record) {
        EXPECT_TRUE(errors.str().contains("[SEM DADOS] A aquisicao terminou sem receber"));
        EXPECT_NE(errors.str().contains("[DISPARO] Nenhuma janela disparou no CH1"), automatic);
        hantek::recording::CaptureReader reader;
        ASSERT_TRUE(reader.open(path).has_value());
        const auto audit = reader.audit_integrity();
        EXPECT_EQ(audit.total_blocks_found, 0U);
        EXPECT_FALSE(audit.has_completion_trailer);
    } else {
        EXPECT_TRUE(errors.str().contains("expirou"));
    }
    EXPECT_EQ(forced, (automatic ? 1U : 0U));
    EXPECT_EQ(preview.single_acquisitions_completed.load(), 0U);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Error);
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
        if (command_ != 0xA5) {
            return 1;
        }
        buffer[1] = 2;
        return 2;
    }

private:
    uint8_t command_{};
    uint8_t bank_{};
    size_t offset_{};
};

} // namespace

TEST(AcquisitionStateMachineTest, SimulatedDeviceSingleShot) {
    hantek::backends::SimulatedDevice dev;
    ASSERT_TRUE(dev.open().has_value());
    dev.set_single_shot(true);
    EXPECT_TRUE(dev.is_single_shot());

    std::atomic_int batches_received{0};
    dev.set_data_callback([&](const hantek::core::SampleBatch&) {
        batches_received.fetch_add(1);
    });

    ASSERT_TRUE(dev.start_acquisition(hantek::core::AcquisitionMode::Triggered).has_value());
    wait_until([&] { return !dev.is_acquiring(); });

    EXPECT_FALSE(dev.is_acquiring());
    EXPECT_EQ(batches_received.load(), 1);
    dev.close();
}

TEST(AcquisitionStateMachineTest, PreviewStateTransitions) {
    hantek::service::Preview preview;
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Ready);
    EXPECT_EQ(std::string(hantek::service::Preview::state_to_string(preview.get_state())), "ready");

    preview.set_state(hantek::service::Preview::State::Configuring);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Configuring);

    preview.set_state(hantek::service::Preview::State::Armed);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Armed);

    preview.set_state(hantek::service::Preview::State::Acquiring);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Acquiring);

    preview.set_state(hantek::service::Preview::State::Completed);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Completed);

    preview.reset();
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Ready);
    EXPECT_FALSE(preview.is_single.load());
    EXPECT_EQ(preview.single_acquisitions_completed.load(), 0U);
}

TEST(AcquisitionStateMachineTest, RunAcquisitionSingleMode) {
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
        "--single"
    };
    std::vector<char*> argv;
    for (auto &a : args) {
        argv.push_back(a.data());
    }

    std::jthread worker([&]() {
        hantek::service::run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview, errors);
    });

    wait_until([&] {
        return preview.single_acquisitions_completed.load() >= 1 &&
               preview.get_state() == hantek::service::Preview::State::Completed;
    });

    EXPECT_EQ(preview.single_acquisitions_completed.load(), 1U);
    EXPECT_EQ(preview.get_state(), hantek::service::Preview::State::Completed);
    running = false;
    if (worker.joinable()) {
        worker.join();
    }

    auto [rev, snap] = preview.read(512, "");
    ASSERT_TRUE(snap.has_value());
    EXPECT_EQ(snap->channels[0].size(), 512U);
}

TEST(AcquisitionStateMachineTest, RollResumesRecordingAfterUsbReadTimeout) {
    check_stream_read_interruption("roll-recovery.lsrec", true);
}

TEST(AcquisitionStateMachineTest, RollResumesRecordingAfterMissingUsbDeviceReturns) {
    check_stream_read_interruption("roll-device-return.lsrec", true,
                                 hantek::core::DeviceError::DeviceNotFound, false, true);
}

TEST(AcquisitionStateMachineTest, RollResumesAfterDeviceDisappearsDuringPayloadRead) {
    check_stream_read_interruption("roll-payload-disconnect.lsrec", true,
                                 hantek::core::DeviceError::DeviceNotFound, false, true, 0xC8);
}

TEST(AcquisitionStateMachineTest, RollRecordsOneGapAcrossInterruptedRearm) {
    check_stream_read_interruption("roll-rearm-interrupted.lsrec", true, hantek::core::DeviceError::Timeout, true);
}

TEST(AcquisitionStateMachineTest, StoppingDuringUsbReopenPreservesTerminalGap) {
    check_stream_read_interruption("roll-stop-during-reopen.lsrec", false,
                                 hantek::core::DeviceError::DeviceNotFound, false, false, 0xC7, true);
}

TEST(AcquisitionStateMachineTest, ScanResumesAfterDeviceDisappearsDuringPayloadRead) {
    check_stream_read_interruption("scan-payload-disconnect.lsrec", true,
                                   hantek::core::DeviceError::DeviceNotFound, false, true, 0xCA);
}

TEST(AcquisitionStateMachineTest, RollRecordsTerminalGapIfUsbDoesNotReopen) {
    check_stream_read_interruption("roll-interrupted.lsrec", false);
}

TEST(AcquisitionStateMachineTest, RunAcquisitionPreviewOnlyNoRecord) {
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
    for (auto &a : args) {
        argv.push_back(a.data());
    }

    int res = hantek::service::run_acquisition(static_cast<int>(argv.size()), argv.data(), running, &preview, errors);
    EXPECT_EQ(res, 0);
    EXPECT_FALSE(preview.recording.load());
    EXPECT_EQ(preview.blocks.load(), 0U);

    auto [rev, snap] = preview.read(512, "");
    ASSERT_TRUE(snap.has_value());
    EXPECT_FALSE(snap->channels[0].empty());
}

TEST(AcquisitionStateMachineTest, AcquisitionCancellation) {
    check_acquisition_cancellation(false);
    check_acquisition_cancellation(true);
}

TEST(AcquisitionStateMachineTest, SingleTriggerTimeout) {
    check_single_trigger_timeout(false);
    check_single_trigger_timeout(true);
    check_single_trigger_timeout(false, true);
}

TEST(AcquisitionStateMachineTest, SingleRecordsOneCapturedUsbWindowHeadlessly) {
    constexpr int CAPTURED_CHANNEL_COUNT = 8;
    constexpr int CAPTURED_SAMPLES_PER_BANK_PER_CHANNEL = 250;
    constexpr int CAPTURED_ROW_BYTES = 16;
    constexpr int CAPTURED_WORD_BYTES = 2;
    test::TempDirectory temp;
    const auto path = temp.path() / "triggered-single.lsrec";
    std::vector<std::string> args{
        "librescope_acqd", "--device", "usb", "--mode", "triggered", "--single",
        "--channels", "8", "--rate", "1", "--storage", "raw", "--duration", "2",
        "--output", path.string(), "--verify"
    };
    std::vector<char*> argv;
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    std::atomic_bool running{true};
    std::ostringstream errors;
    const auto result = hantek::service::run_acquisition(
        static_cast<int>(argv.size()), argv.data(), running, nullptr, errors, {},
        std::make_unique<CapturedTriggerTransport>());
    ASSERT_EQ(result, 0) << errors.str();

    hantek::recording::CaptureReader reader;
    ASSERT_TRUE(reader.open(path).has_value());
    const auto block = reader.read_next_block();
    ASSERT_TRUE(block.has_value());
    for (size_t channel = 0; channel < CAPTURED_CHANNEL_COUNT; ++channel) {
        const auto& samples = block->raw_channels[channel];
        ASSERT_EQ(samples.size(), 500U);
        for (size_t point = 0; point < samples.size(); ++point) {
            const auto& bank = point < CAPTURED_SAMPLES_PER_BANK_PER_CHANNEL
                ? hantek::test::kBatch47Bank2 : hantek::test::kBatch47Bank3;
            const auto offset = (point % CAPTURED_SAMPLES_PER_BANK_PER_CHANNEL) * CAPTURED_ROW_BYTES +
                channel * CAPTURED_WORD_BYTES;
            const auto expected = (bank[offset] | (bank[offset + 1] << 8)) & 0x0FFF;
            EXPECT_EQ(samples[point], expected);
        }
    }
    EXPECT_TRUE(reader.verify_remaining().has_value());
    EXPECT_EQ(reader.valid_blocks_read(), 1U);
    EXPECT_EQ(reader.total_samples_per_channel(), 500U);
    EXPECT_TRUE(reader.has_completion_trailer());
    EXPECT_EQ(reader.gaps_detected(), 0U);
    const uint32_t closure_reason = reader.completion_trailer()->closure_reason;
    EXPECT_EQ(closure_reason,
              static_cast<uint32_t>(hantek::recording::ClosureReason::SingleCompleted));
}
