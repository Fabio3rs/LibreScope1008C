#include "hantek/storage/scope_drc.hpp"
#include "hantek/storage/scope_csv.hpp"
#include "hantek/core/staged_output.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <string_view>

namespace hantek::storage {
namespace {

constexpr int FIRST_CURRENT_PROBE_INDEX = 6;
// Scope also has factor entries for probes whose units are unconfirmed.
constexpr int CONFIRMED_PROBE_COUNT = 12;

std::uint16_t word(const unsigned char* data) {
    return static_cast<std::uint16_t>(data[0] | (data[1] << 8));
}

std::uint32_t dword(const unsigned char* data) {
    return word(data) | (static_cast<std::uint32_t>(word(data + 2)) << 16);
}

bool read(std::istream& input, std::span<unsigned char> bytes) {
    return static_cast<bool>(input.read(reinterpret_cast<char*>(bytes.data()), bytes.size()));
}

bool skip(std::istream& input, std::streamsize size) {
    input.ignore(size);
    return input.gcount() == size;
}

std::expected<void, ScopeDrcError> skip_trigger(
    std::istream& input, unsigned mode, std::streamsize common_bytes) {
    constexpr std::array<std::streamsize, 3> options{2, 6, 6};
    if (mode >= options.size()) {
        return std::unexpected(ScopeDrcError::UnsupportedMetadata);
    }
    if (!skip(input, options[mode] + common_bytes)) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    return {};
}

std::expected<void, ScopeDrcError> skip_acquisition_tail(std::istream& input) {
    constexpr int PER_CHANNEL_TRIGGER_MODE = 3;
    constexpr int CHANNEL_TRIGGER_COMMON_BYTES = 14;
    constexpr int GLOBAL_TRIGGER_COMMON_BYTES = 22;
    constexpr int TRAILING_METADATA_BYTES = 2934;
    constexpr int FFT_METADATA_BYTES = 28;

    std::array<unsigned char, 2> mode{};
    if (!read(input, mode) || !skip(input, 4)) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    if (word(mode.data()) == PER_CHANNEL_TRIGGER_MODE) {
        if (!skip(input, 2)) {
            return std::unexpected(ScopeDrcError::Truncated);
        }
        for (unsigned channel = 0; channel < ScopeDrcWaveform::CHANNEL_SLOTS; ++channel) {
            if (!read(input, mode)) {
                return std::unexpected(ScopeDrcError::Truncated);
            }
            if (auto result = skip_trigger(input, word(mode.data()), CHANNEL_TRIGGER_COMMON_BYTES);
                !result) {
                return result;
            }
        }
    } else if (auto result = skip_trigger(input, word(mode.data()), GLOBAL_TRIGGER_COMMON_BYTES); !result) {
        return result;
    }
    std::array<unsigned char, 4> fft_marker{};
    if (!read(input, fft_marker) ||
        !skip(input, TRAILING_METADATA_BYTES + (dword(fft_marker.data()) ? FFT_METADATA_BYTES : 0))) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    return {};
}

using ChannelProbes = std::array<int, ScopeDrcWaveform::CHANNEL_SLOTS>;
constexpr std::streamoff waveform_header_bytes = 8;

std::optional<std::uint64_t> segment_number(const std::filesystem::path& path) {
    const auto suffix = path.stem().extension().u8string();
    if (suffix.size() < 2 || (suffix[1] == u8'0' && suffix.size() > 2)) {
        return std::nullopt;
    }
    const std::string text(suffix.begin() + 1, suffix.end());
    std::uint64_t number{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return number;
}

bool has_extension(const std::filesystem::path& path, std::u8string_view extension) {
    return std::ranges::equal(path.extension().u8string(), extension,
        [](char8_t actual, char8_t expected) {
            return actual == expected || (actual >= u8'A' && actual <= u8'Z' &&
                                           actual - u8'A' + u8'a' == expected);
        });
}

std::expected<ChannelProbes, ScopeDrcError> read_metadata(std::istream& input) {
    constexpr int CHANNEL_METADATA_OFFSET_BYTES = 0x14;
    if (!skip(input, CHANNEL_METADATA_OFFSET_BYTES)) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    ChannelProbes probes;
    probes.fill(-1);
    for (auto& probe : probes) {
        std::array<unsigned char, 4> marker{};
        if (!read(input, marker)) {
            return std::unexpected(ScopeDrcError::Truncated);
        }
        if (dword(marker.data()) == 0) {
            continue;
        }
        constexpr int ACTIVE_CHANNEL_METADATA_BYTES = 26;
        constexpr int PROBE_INDEX_OFFSET_BYTES = 4;
        std::array<unsigned char, ACTIVE_CHANNEL_METADATA_BYTES> channel_metadata{};
        if (!read(input, channel_metadata)) {
            return std::unexpected(ScopeDrcError::Truncated);
        }
        probe = word(channel_metadata.data() + PROBE_INDEX_OFFSET_BYTES);
    }
    if (std::ranges::all_of(probes, [](int probe) { return probe < 0; })) {
        return std::unexpected(ScopeDrcError::InvalidRecord);
    }
    if (auto result = skip_acquisition_tail(input); !result) {
        return std::unexpected(result.error());
    }
    return probes;
}

template <typename ReadPayload>
std::expected<void, ScopeDrcError> scan_frame(
    std::istream& input, const ChannelProbes& probes, std::uint64_t frame, ReadPayload read_payload) {
    constexpr int VERTICAL_SCALE_OFFSET_BYTES = 4;
    constexpr int TIMEBASE_OFFSET_BYTES = 6;
    constexpr int VERTICAL_SCALE_COUNT = static_cast<int>(scope_vertical_factors.size());
    constexpr int TIMEBASE_COUNT = static_cast<int>(scope_seconds_per_division.size());
    std::array<unsigned char, waveform_header_bytes> header{};
    for (std::size_t channel = 0; channel < probes.size(); ++channel) {
        if (probes[channel] < 0) {
            continue;
        }
        if (!read(input, header)) {
            return std::unexpected(ScopeDrcError::Truncated);
        }
        const auto count = dword(header.data());
        const auto vertical = word(header.data() + VERTICAL_SCALE_OFFSET_BYTES);
        const auto timebase = word(header.data() + TIMEBASE_OFFSET_BYTES);
        if (count == 0 || vertical >= VERTICAL_SCALE_COUNT || timebase >= TIMEBASE_COUNT) {
            return std::unexpected(ScopeDrcError::InvalidRecord);
        }
        const ScopeDrcWaveform waveform{frame, static_cast<unsigned>(channel + 1),
            static_cast<unsigned>(probes[channel]), vertical, timebase, 0, count, {}};
        if (auto result = read_payload(waveform); !result) {
            return result;
        }
    }
    return {};
}

std::expected<void, ScopeDrcError> decode_frame(
    std::istream& input, const ChannelProbes& probes, std::uint64_t frame,
    const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    constexpr int DECODE_BATCH_SAMPLES = 8192;
    std::array<std::int16_t, DECODE_BATCH_SAMPLES> samples;
    std::array<unsigned char, samples.size() * 2> payload;
    return scan_frame(input, probes, frame, [&](ScopeDrcWaveform waveform)
        -> std::expected<void, ScopeDrcError> {
        while (waveform.sample_offset < waveform.sample_count) {
            const auto length = std::min(waveform.sample_count - waveform.sample_offset,
                                         static_cast<std::uint32_t>(samples.size()));
            if (!read(input, std::span(payload).first(length * 2))) {
                return std::unexpected(ScopeDrcError::Truncated);
            }
            for (std::size_t i = 0; i < length; ++i) {
                samples[i] =
                    std::bit_cast<std::int16_t>(word(payload.data() + i * 2));
            }
            waveform.samples = std::span(samples).first(length);
            if (!visitor(waveform)) {
                return std::unexpected(ScopeDrcError::Cancelled);
            }
            waveform.sample_offset += length;
        }
        return {};
    });
}

} // namespace

std::expected<std::uint64_t, ScopeDrcError> read_scope_drc(
    std::istream& input, const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    const auto probes = read_metadata(input);
    if (!probes) {
        return std::unexpected(probes.error());
    }
    std::uint64_t frame = 0;
    while (input.peek() != std::istream::traits_type::eof()) {
        if (auto result = decode_frame(input, *probes, frame, visitor);
            !result) {
            return std::unexpected(result.error());
        }
        ++frame;
    }
    if (input.bad() || !input.eof() || frame == 0) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    return frame;
}

std::expected<IndexedScopeDrc, ScopeDrcError> IndexedScopeDrc::open(
    const std::filesystem::path& path, const std::atomic<bool>* cancel) {
    return open_segment(path, cancel, false);
}

std::expected<IndexedScopeDrc, ScopeDrcError> IndexedScopeDrc::open_segment(
    const std::filesystem::path& path, const std::atomic<bool>* cancel, bool keep_complete_frames) {
    IndexedScopeDrc result;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return std::unexpected(ScopeDrcError::OpenFailed);
    }
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    input.seekg(0);
    const auto probes = read_metadata(input);
    if (!probes) {
        return std::unexpected(probes.error());
    }
    result.probe_indices_ = *probes;
    auto offset = input.tellg();
    while (offset >= 0 && offset < length) {
        if (cancel && cancel->load()) {
            return std::unexpected(ScopeDrcError::Cancelled);
        }
        auto next_offset = offset;
        const auto scanned = scan_frame(input, *probes, result.frame_offsets_.size(),
            [&](const ScopeDrcWaveform& waveform) -> std::expected<void, ScopeDrcError> {
                const auto bytes = waveform_header_bytes + static_cast<std::streamoff>(waveform.sample_count) * 2;
                if (bytes > length - next_offset) {
                    return std::unexpected(ScopeDrcError::Truncated);
                }
                next_offset += bytes;
                if (!input.seekg(next_offset)) {
                    return std::unexpected(ScopeDrcError::Truncated);
                }
                return {};
            });
        if (!scanned) {
            if (!keep_complete_frames || result.frame_offsets_.empty()) {
                return std::unexpected(scanned.error());
            }
            result.damaged_tail_ = true;
            break;
        }
        result.frame_offsets_.push_back(offset);
        offset = next_offset;
    }
    if ((!result.damaged_tail_ && offset != length) ||
        result.frame_offsets_.empty()) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    result.path_ = path;
    return result;
}

std::expected<void, ScopeDrcError> IndexedScopeDrc::read_frame(
    std::size_t frame, const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    if (frame >= frame_offsets_.size()) {
        return std::unexpected(ScopeDrcError::FrameOutOfRange);
    }
    std::ifstream input(path_, std::ios::binary);
    if (!input) {
        return std::unexpected(ScopeDrcError::OpenFailed);
    }
    if (!input.seekg(frame_offsets_[frame])) {
        return std::unexpected(ScopeDrcError::Truncated);
    }
    return decode_frame(input, probe_indices_, frame, visitor);
}

std::expected<core::SampleBatch, ScopeDrcError> IndexedScopeDrc::read_display_frame(
    std::size_t frame, std::size_t max_samples) {
    core::SampleBatch batch;
    batch.source = core::SignalSource::RecordingReplay;
    batch.time_quality = core::TimeQuality::Unknown;
    batch.sequence_id = frame + 1;
    auto failure = ScopeDrcError::Cancelled;
    const auto result = read_frame(frame, [&](const ScopeDrcWaveform& waveform) {
        if (waveform.probe_index >= CONFIRMED_PROBE_COUNT) {
            failure = ScopeDrcError::UnsupportedProbe;
            return false;
        }
        const auto channel = waveform.channel - 1;
        auto& values = batch.channels[channel];
        if (waveform.sample_offset == 0) {
            if (waveform.sample_count > max_samples) {
                failure = ScopeDrcError::SampleLimitExceeded;
                return false;
            }
            max_samples -= waveform.sample_count;
            values.reserve(waveform.sample_count);
            batch.transforms[channel].unit = waveform.probe_index < FIRST_CURRENT_PROBE_INDEX
                ? core::PhysicalUnit::Volts : core::PhysicalUnit::Amperes;
        }
        for (auto sample : waveform.samples) {
            values.push_back(*scope_export_raw_to_physical(
                sample, waveform.probe_index, waveform.vertical_scale_index));
        }
        return true;
    });
    if (!result) {
        return std::unexpected(result.error() == ScopeDrcError::Cancelled
                                   ? failure
                                   : result.error());
    }
    return batch;
}

std::expected<IndexedScopeDrcSession, ScopeDrcError> IndexedScopeDrcSession::open(
    const std::filesystem::path& path, const std::atomic<bool>* cancel) {
    using Candidate = std::pair<std::uint64_t, std::filesystem::path>;
    std::vector<Candidate> candidates;
    const bool dfr_alias = has_extension(path, u8".dfr");
    if (dfr_alias || (has_extension(path, u8".drc") && segment_number(path))) {
        const auto base = dfr_alias ? path.stem() : path.stem().stem();
        const auto parent = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
        std::error_code error;
        for (std::filesystem::directory_iterator entry(parent, error), end;
             !error && entry != end; entry.increment(error)) {
            if (cancel && cancel->load()) {
                return std::unexpected(ScopeDrcError::Cancelled);
            }
            const auto name_component = std::prev(entry->path().end());
            const auto& filename = *name_component;
            if (!has_extension(filename, u8".drc")) {
                continue;
            }
            if (filename.stem().stem() != base) {
#ifdef _WIN32
                auto requested_name = base;
                requested_name += filename.stem().extension().native();
                requested_name += filename.extension().native();
                std::error_code compare_error;
                if (!std::filesystem::equivalent(entry->path(),
                                                 parent / requested_name,
                                                 compare_error)) {
                    continue;
                }
#else
                continue;
#endif
            }
            const auto number = segment_number(filename);
            if (!number) {
                continue;
            }
            std::error_code status_error;
            if (entry->is_regular_file(status_error) ||
                status_error == std::errc::no_such_file_or_directory) {
                candidates.emplace_back(*number, entry->path());
            } else if (status_error) {
                return std::unexpected(ScopeDrcError::OpenFailed);
            }
        }
        if (error) {
            return std::unexpected(ScopeDrcError::OpenFailed);
        }
        if (candidates.empty() ||
            (!dfr_alias &&
             std::ranges::none_of(candidates, [&](const Candidate &candidate) {
                 if (candidate.second.filename() == path.filename()) {
                     return true;
                 }
#ifdef _WIN32
                 std::error_code compare_error;
                 return std::filesystem::equivalent(candidate.second, path,
                                                    compare_error);
#else
                return false;
#endif
             }))) {
            return std::unexpected(ScopeDrcError::OpenFailed);
        }
        std::ranges::sort(candidates, {}, &Candidate::first);
    } else {
        candidates.emplace_back(0, path);
    }

    IndexedScopeDrcSession result;
    std::optional<std::uint64_t> previous;
    std::optional<ScopeDrcError> first_error;
    bool gap_pending = false;
    for (const auto& [number, candidate] : candidates) {
        if (cancel && cancel->load()) {
            return std::unexpected(ScopeDrcError::Cancelled);
        }
        if (previous == number) {
            return std::unexpected(ScopeDrcError::InvalidRecord);
        }
        const bool gap = gap_pending || (previous ? number - *previous > 1 : number > 0);
        previous = number;
        auto indexed = IndexedScopeDrc::open_segment(candidate, cancel, true);
        if (!indexed) {
            if (indexed.error() == ScopeDrcError::Cancelled) {
                return std::unexpected(indexed.error());
            }
            if (!first_error) {
                first_error = indexed.error();
            }
            ++result.damaged_segment_count_;
            gap_pending = true;
            continue;
        }
        if (indexed->frame_count() >
            std::numeric_limits<std::size_t>::max() - result.frame_count_) {
            return std::unexpected(ScopeDrcError::InvalidRecord);
        }
        gap_pending = indexed->damaged_tail_;
        if (gap_pending) {
            ++result.damaged_segment_count_;
        }
        result.segments_.push_back({result.frame_count_, gap, std::move(*indexed)});
        result.frame_count_ += result.segments_.back().index.frame_count();
    }
    if (result.segments_.empty()) {
        return std::unexpected(first_error.value_or(ScopeDrcError::Truncated));
    }
    result.terminal_gap_ = gap_pending;
    return result;
}

std::expected<core::SampleBatch, ScopeDrcError> IndexedScopeDrcSession::read_display_frame(
    std::size_t frame, std::size_t max_samples) {
    if (frame >= frame_count_) {
        return std::unexpected(ScopeDrcError::FrameOutOfRange);
    }
    auto segment = std::ranges::upper_bound(segments_, frame, {}, &Segment::first_frame);
    --segment;
    auto batch = segment->index.read_display_frame(frame - segment->first_frame, max_samples);
    if (!batch) {
        return batch;
    }
    batch->sequence_id = frame + 1;
    batch->has_discontinuity = segment->gap_before && frame == segment->first_frame;
    return batch;
}

std::expected<void, ScopeDrcError> IndexedScopeDrcSession::visit_frames(
    const std::function<bool(const ScopeDrcWaveform&, bool, bool)>& visitor) const {
    for (const auto& segment : segments_) {
        std::ifstream input(segment.index.path_, std::ios::binary);
        if (!input) {
            return std::unexpected(ScopeDrcError::OpenFailed);
        }
        if (!input.seekg(segment.index.frame_offsets_.front())) {
            return std::unexpected(ScopeDrcError::Truncated);
        }
        const auto end_frame = segment.first_frame + segment.index.frame_count();
        for (auto frame = segment.first_frame; frame < end_frame; ++frame) {
            const auto result = decode_frame(input, segment.index.probe_indices_, frame,
                [&](const ScopeDrcWaveform& waveform) {
                    return visitor(waveform, segment.gap_before && frame == segment.first_frame,
                                   terminal_gap_ && frame == frame_count_ - 1);
                });
            if (!result) {
                return result;
            }
        }
    }
    return {};
}

std::expected<ScopeDrcCsvSummary, ScopeDrcError> export_scope_drc_csv(
    const std::filesystem::path& input_path, const std::filesystem::path& output_path,
    bool recover_session, const std::atomic<bool>* cancel,
    const std::function<void(std::size_t, std::size_t)>& progress) {
    if (cancel && cancel->load()) {
        return std::unexpected(ScopeDrcError::Cancelled);
    }
    std::ifstream input;
    if (!recover_session) {
        input.open(input_path, std::ios::binary);
        if (!input) {
            return std::unexpected(ScopeDrcError::OpenFailed);
        }
    }
    core::StagedOutput staging;
    if (!staging.prepare(output_path)) {
        return std::unexpected(ScopeDrcError::OutputFailed);
    }
    constexpr int DRC_CSV_OUTPUT_BUFFER_BYTES = 64 * 1024;
    std::array<char, DRC_CSV_OUTPUT_BUFFER_BYTES> output_buffer;
    std::ofstream output;
    output.rdbuf()->pubsetbuf(output_buffer.data(), output_buffer.size());
    output.open(staging.file(), std::ios::binary);
    output << "Frame,Channel,SampleInFrame,ProbeIndex,VerticalScaleIndex,TimebaseIndex,Raw,NominalValue,Unit";
    if (recover_session) {
        output << ",GapBeforeFrame,TerminalGapAfterFrame";
    }
    output << '\n';

    ScopeDrcCsvSummary summary;
    std::optional<std::uint64_t> last_gap_frame;
    auto failure = ScopeDrcError::Cancelled;
    const auto write = [&](const ScopeDrcWaveform &waveform, bool gap_before,
                           bool terminal_gap) {
        if (cancel && cancel->load()) {
            return false;
        }
        if (gap_before && last_gap_frame != waveform.frame) {
            ++summary.gaps;
            last_gap_frame = waveform.frame;
        }
        if (waveform.probe_index >= CONFIRMED_PROBE_COUNT) {
            failure = ScopeDrcError::UnsupportedProbe;
            return false;
        }
        const char unit = waveform.probe_index < FIRST_CURRENT_PROBE_INDEX ? 'V' : 'A';
        auto sample_index = waveform.sample_offset;
        for (const auto sample : waveform.samples) {
            const auto physical = scope_export_raw_to_physical(
                sample, waveform.probe_index, waveform.vertical_scale_index);
            if (!physical) {
                failure = ScopeDrcError::InvalidRecord;
                return false;
            }
            // Fits one full row even with maximum-width integers and scientific float notation.
            constexpr int DRC_CSV_ROW_BYTES = 256;
            constexpr int DRC_CSV_MAX_SUFFIX_BYTES = 7; // Comma, unit, two comma-prefixed flags, newline.
            char row[DRC_CSV_ROW_BYTES];
            auto* next = row;
            auto* numeric_end = std::end(row) - DRC_CSV_MAX_SUFFIX_BYTES;
            const auto append_integer = [&](auto value) {
                const auto converted = std::to_chars(next, numeric_end, value);
                if (converted.ec != std::errc{} ||
                    converted.ptr == numeric_end) {
                    return false;
                }
                next = converted.ptr;
                *next++ = ',';
                return true;
            };
            if (!append_integer(waveform.frame) || !append_integer(waveform.channel) ||
                !append_integer(sample_index++) || !append_integer(waveform.probe_index) ||
                !append_integer(waveform.vertical_scale_index) || !append_integer(waveform.timebase_index) ||
                !append_integer(sample)) {
                failure = ScopeDrcError::OutputFailed;
                return false;
            }
            const auto converted = std::to_chars(next, numeric_end, *physical, std::chars_format::general,
                                                 std::numeric_limits<float>::max_digits10);
            if (converted.ec != std::errc{}) {
                failure = ScopeDrcError::OutputFailed;
                return false;
            }
            next = converted.ptr;
            *next++ = ',';
            *next++ = unit;
            if (recover_session) {
                *next++ = ',';
                *next++ = gap_before ? '1' : '0';
                *next++ = ',';
                *next++ = terminal_gap ? '1' : '0';
            }
            *next++ = '\n';
            output.write(row, next - row);
        }
        if (!output) {
            failure = ScopeDrcError::OutputFailed;
        }
        return bool(output);
    };
    if (recover_session) {
        auto session = IndexedScopeDrcSession::open(input_path, cancel);
        if (!session) {
            return std::unexpected(session.error());
        }
        const auto total_frames = session->frame_count();
        std::uint64_t current_frame = 0;
        if (progress) {
            progress(0, total_frames);
        }
        const auto result = session->visit_frames([&](const ScopeDrcWaveform& waveform, bool gap, bool terminal) {
            if (progress && waveform.frame != current_frame) {
                current_frame = waveform.frame;
                progress(static_cast<std::size_t>(current_frame), total_frames);
            }
            return write(waveform, gap, terminal);
        });
        if (!result) {
            return std::unexpected(result.error() == ScopeDrcError::Cancelled
                                       ? failure
                                       : result.error());
        }
        summary.frames = session->frame_count();
        summary.damaged_segments = session->damaged_segment_count();
        summary.gaps += session->has_terminal_gap();
    } else {
        const auto result = read_scope_drc(input,
            [&](const ScopeDrcWaveform& waveform) { return write(waveform, false, false); });
        if (!result) {
            return std::unexpected(result.error() == ScopeDrcError::Cancelled
                                       ? failure
                                       : result.error());
        }
        summary.frames = *result;
    }
    if (!summary.frames) {
        return std::unexpected(ScopeDrcError::InvalidRecord);
    }
    output.close();
    if (cancel && cancel->load()) {
        return std::unexpected(ScopeDrcError::Cancelled);
    }
    if (!output || !staging.publish(output_path)) {
        return std::unexpected(ScopeDrcError::OutputFailed);
    }
    return summary;
}

} // namespace hantek::storage
