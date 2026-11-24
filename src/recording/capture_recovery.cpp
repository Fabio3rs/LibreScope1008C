#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/capture_writer.hpp"

namespace hantek::recording {

std::expected<CaptureRecoveryReport, core::DeviceError> recover_capture(
    const std::filesystem::path& input_path,
    const std::filesystem::path& output_path
) {
    if (input_path == output_path) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    CaptureRecoveryReport report{};
    report.input_path = input_path;
    report.output_path = output_path;

    CaptureReader reader;
    auto open_res = reader.open(input_path);
    if (!open_res) {
        report.success = false;
        report.original_status = CaptureIntegrityStatus::Corrupted;
        report.message = "Falha ao abrir arquivo de entrada: " + std::string(to_string(open_res.error()));
        return report;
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
    std::optional<uint64_t> first_seq = (extended && (h.reserved_flags & HAS_FIRST_SEQUENCE)) ? std::optional(h.first_sequence) : std::nullopt;

    auto wr_res = writer.open(
        output_path,
        h.sample_rate_hz,
        h.active_channels_mask,
        storage,
        ch_rate,
        first_seq,
        CaptureCreation::Replace,
        ranges
    );
    if (!wr_res) {
        return std::unexpected(wr_res.error());
    }
    writer.enable_completion_trailer(true);

    uint64_t recovered = 0;
    uint64_t discarded = 0;
    uint64_t gaps = 0;
    uint64_t total_samples = 0;
    uint64_t start_ns = 0;
    uint64_t end_ns = 0;

    auto on_gap = [&](const CaptureGap&) {
        ++gaps;
    };

    while (true) {
        auto next = reader.read_next_recovering(on_gap, {}, true);
        if (next.has_value()) {
            auto write_res = writer.write_batch(*next);
            if (!write_res) {
                writer.close(false, ClosureReason::IoError, false);
                return std::unexpected(write_res.error());
            }
            const uint64_t block_ns = next->host_timestamp_ns.value_or(
                static_cast<uint64_t>(next->timestamp_seconds * 1e9));
            if (recovered == 0) {
                start_ns = block_ns;
            }
            end_ns = block_ns;

            ++recovered;
            if (!next->channels[0].empty()) {
                total_samples += next->channels[0].size();
            } else if (!next->raw_channels[0].empty()) {
                total_samples += next->raw_channels[0].size();
            }
        } else {
            if (next.error() == ReadError::EndOfFile) {
                break;
            }
            ++discarded;
            if (reader.is_truncated()) {
                break;
            }
        }
    }

    auto close_res = writer.close(false, ClosureReason::Recovered, true);
    if (!close_res) {
        return std::unexpected(close_res.error());
    }

    report.success = (recovered > 0);
    report.valid_blocks_recovered = recovered;
    report.corrupted_blocks_discarded = discarded + reader.corrupted_blocks_count();
    report.gaps_detected = gaps;
    report.total_samples_per_channel = total_samples;
    report.start_timestamp_ns = start_ns;
    report.end_timestamp_ns = end_ns;
    report.time_span_seconds = (end_ns >= start_ns && start_ns > 0) ? static_cast<double>(end_ns - start_ns) / 1e9 : 0.0;
    report.message = "Recuperacao concluida: " + std::to_string(recovered) + " blocos recuperados com trailer de conclusao gerado";

    return report;
}

} // namespace hantek::recording
