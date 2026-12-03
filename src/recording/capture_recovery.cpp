#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"
#include "hantek/recording/file_sync.hpp"
#include "hantek/core/staged_output.hpp"

namespace hantek::recording {

std::expected<CaptureRecoveryReport, core::DeviceError> recover_capture(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path
) {
    std::error_code identity_error;
    if (input_path == output_path || std::filesystem::equivalent(input_path, output_path, identity_error)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    CaptureRecoveryReport report{};
    report.input_path = input_path;
    report.output_path = output_path;

    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    auto open_res = reader.open(input_path);
    if (!open_res) {
        report.success = false;
        report.original_status = CaptureIntegrityStatus::Corrupted;
        report.message = "Falha ao abrir arquivo de entrada: " + std::string(to_string(open_res.error()));
        return report;
    }

    core::StagedOutput staging;
    if (!staging.prepare(output_path)) {
        return std::unexpected(core::DeviceError::IoError);
    }

    // Avalia estado original
    auto initial_audit = reader.audit_integrity();
    report.original_status = initial_audit.status;

    const auto& h = reader.header();
    const bool extended = has_extended_capture_header(h.version);
    const auto storage = extended ? static_cast<SampleStorageFormat>(h.sample_format)
                                  : SampleStorageFormat::Float32_Volts;

    // Reabre para leitura dos blocos
    if (auto reopen = reader.open(input_path); !reopen) {
        return std::unexpected(core::DeviceError::IoError);
    }


    CaptureWriter writer;
    std::optional<ChannelRanges> ranges;
    if (extended && (h.reserved_flags & HAS_CHANNEL_RANGES)) {
        ranges = h.channel_ranges;
    }
    double ch_rate = (extended && (h.reserved_flags & HAS_CHANNEL_RATE)) ? h.channel_rate_hz : 0.0;
    std::optional<uint64_t> first_seq;
    if (extended && (h.reserved_flags & HAS_FIRST_SEQUENCE)) {
        first_seq = static_cast<uint64_t>(h.first_sequence);
    }

    auto wr_res = writer.open(
        staging.file(),
        h.sample_rate_hz,
        h.active_channels_mask,
        storage,
        ch_rate,
        first_seq,
        CaptureCreation::Exclusive,
        ranges,
        false,
        reader.transform_extension(),
        reader.segment_identity()
    );
    if (!wr_res) {
        return std::unexpected(wr_res.error());
    }
    writer.enable_completion_trailer(true);

    uint64_t recovered = 0;
    uint64_t gaps = 0;
    uint64_t total_samples = 0;
    uint64_t start_ns = 0;
    uint64_t end_ns = 0;

    bool terminal_gap = false;
    auto on_gap = [&](const CaptureGap& gap) {
        ++gaps;
        terminal_gap = !gap.resumed_sequence;
    };

    while (true) {
        auto next = reader.read_next_recovering(on_gap, {}, true);
        if (next.has_value()) {
            auto write_res = writer.write_batch(*next);
            if (!write_res) {
                (void)writer.close(false, ClosureReason::IoError, false);
                return std::unexpected(write_res.error());
            }
            const uint64_t block_ns = next->host_timestamp_ns.value_or(0);
            if (recovered == 0) {
                start_ns = block_ns;
            }
            end_ns = block_ns;

            ++recovered;
            total_samples += next->sample_count(std::countr_zero(h.active_channels_mask));
        } else {
            if (next.error() == ReadError::EndOfFile) {
                break;
            }
            (void)writer.close(false, ClosureReason::IoError, false);
            return std::unexpected(core::DeviceError::IoError);
        }
    }

    auto close_res = writer.close(terminal_gap, ClosureReason::Recovered, recovered > 0, recovered > 0);
    if (!close_res) {
        return std::unexpected(close_res.error());
    }

    if (recovered > 0) {
        if (!staging.publish(output_path)) {
            return std::unexpected(core::DeviceError::IoError);
        }
#ifndef _WIN32
        // Keep the complete file if publishing succeeded but directory sync failed.
        if (!sync_parent_directory(output_path)) return std::unexpected(core::DeviceError::IoError);
#endif
    }

    report.success = (recovered > 0);
    report.valid_blocks_recovered = recovered;
    report.corrupted_blocks_discarded = reader.corrupted_blocks_count();
    report.gaps_detected = gaps;
    report.total_samples_per_channel = total_samples;
    report.start_timestamp_ns = start_ns;
    report.end_timestamp_ns = end_ns;
    constexpr double NANOSECONDS_PER_SECOND = 1e9;
    report.time_span_seconds = (end_ns >= start_ns && start_ns > 0)
        ? static_cast<double>(end_ns - start_ns) / NANOSECONDS_PER_SECOND : 0.0;
    report.message = "Blocos recuperados: " + std::to_string(recovered);
    if (terminal_gap) {
        report.message += " (lacuna terminal preservada)";
    }

    return report;
}

} // namespace hantek::recording
