#include "hantek/storage/scope_drc.hpp"
#include "hantek/storage/scope_csv.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace hantek::storage {
namespace {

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
    if (mode >= options.size()) return std::unexpected(ScopeDrcError::UnsupportedMetadata);
    if (!skip(input, options[mode] + common_bytes)) return std::unexpected(ScopeDrcError::Truncated);
    return {};
}

std::expected<void, ScopeDrcError> skip_acquisition_tail(std::istream& input) {
    std::array<unsigned char, 2> mode{};
    if (!read(input, mode) || !skip(input, 4)) return std::unexpected(ScopeDrcError::Truncated);
    if (word(mode.data()) == 3) {
        if (!skip(input, 2)) return std::unexpected(ScopeDrcError::Truncated);
        for (unsigned channel = 0; channel < 8; ++channel) {
            if (!read(input, mode)) return std::unexpected(ScopeDrcError::Truncated);
            if (auto result = skip_trigger(input, word(mode.data()), 14); !result) return result;
        }
    } else if (auto result = skip_trigger(input, word(mode.data()), 22); !result) {
        return result;
    }
    std::array<unsigned char, 4> fft_marker{};
    if (!read(input, fft_marker) || !skip(input, 2934 + (dword(fft_marker.data()) ? 28 : 0)))
        return std::unexpected(ScopeDrcError::Truncated);
    return {};
}

using ChannelProbes = std::array<int, 8>;

std::expected<ChannelProbes, ScopeDrcError> read_metadata(std::istream& input) {
    if (!skip(input, 0x14)) return std::unexpected(ScopeDrcError::Truncated);
    ChannelProbes probes;
    probes.fill(-1);
    for (auto& probe : probes) {
        std::array<unsigned char, 4> marker{};
        if (!read(input, marker)) return std::unexpected(ScopeDrcError::Truncated);
        if (dword(marker.data()) == 0) continue;
        std::array<unsigned char, 26> channel_metadata{};
        if (!read(input, channel_metadata)) return std::unexpected(ScopeDrcError::Truncated);
        probe = word(channel_metadata.data() + 4);
    }
    if (std::ranges::all_of(probes, [](int probe) { return probe < 0; }))
        return std::unexpected(ScopeDrcError::InvalidRecord);
    if (auto result = skip_acquisition_tail(input); !result) return std::unexpected(result.error());
    return probes;
}

template <typename ReadPayload>
std::expected<void, ScopeDrcError> scan_frame(
    std::istream& input, const ChannelProbes& probes, std::uint64_t frame, ReadPayload read_payload) {
    std::array<unsigned char, 8> header{};
    for (std::size_t channel = 0; channel < probes.size(); ++channel) {
        if (probes[channel] < 0) continue;
        if (!read(input, header)) return std::unexpected(ScopeDrcError::Truncated);
        const auto count = dword(header.data());
        const auto vertical = word(header.data() + 4);
        const auto timebase = word(header.data() + 6);
        if (count == 0 || vertical >= 9 || timebase >= 41)
            return std::unexpected(ScopeDrcError::InvalidRecord);
        const ScopeDrcWaveform waveform{frame, static_cast<unsigned>(channel + 1),
            static_cast<unsigned>(probes[channel]), vertical, timebase, 0, count, {}};
        if (auto result = read_payload(waveform); !result) return result;
    }
    return {};
}

std::expected<void, ScopeDrcError> decode_frame(
    std::istream& input, const ChannelProbes& probes, std::uint64_t frame,
    const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    std::array<std::int16_t, 8192> samples;
    std::array<unsigned char, samples.size() * 2> payload;
    return scan_frame(input, probes, frame, [&](ScopeDrcWaveform waveform)
        -> std::expected<void, ScopeDrcError> {
        while (waveform.sample_offset < waveform.sample_count) {
            const auto length = std::min(waveform.sample_count - waveform.sample_offset,
                                         static_cast<std::uint32_t>(samples.size()));
            if (!read(input, std::span(payload).first(length * 2)))
                return std::unexpected(ScopeDrcError::Truncated);
            for (std::size_t i = 0; i < length; ++i)
                samples[i] = std::bit_cast<std::int16_t>(word(payload.data() + i * 2));
            waveform.samples = std::span(samples).first(length);
            if (!visitor(waveform)) return std::unexpected(ScopeDrcError::Cancelled);
            waveform.sample_offset += length;
        }
        return {};
    });
}

} // namespace

std::expected<std::uint64_t, ScopeDrcError> read_scope_drc(
    std::istream& input, const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    const auto probes = read_metadata(input);
    if (!probes) return std::unexpected(probes.error());
    std::uint64_t frame = 0;
    while (input.peek() != std::istream::traits_type::eof()) {
        if (auto result = decode_frame(input, *probes, frame, visitor); !result)
            return std::unexpected(result.error());
        ++frame;
    }
    if (input.bad() || !input.eof() || frame == 0) return std::unexpected(ScopeDrcError::Truncated);
    return frame;
}

std::expected<IndexedScopeDrc, ScopeDrcError> IndexedScopeDrc::open(
    const std::filesystem::path& path, const std::atomic<bool>* cancel) {
    IndexedScopeDrc result;
    auto& input = result.input_;
    input.open(path, std::ios::binary);
    if (!input) return std::unexpected(ScopeDrcError::OpenFailed);
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    input.seekg(0);
    const auto probes = read_metadata(input);
    if (!probes) return std::unexpected(probes.error());
    result.probe_indices_ = *probes;
    auto offset = input.tellg();
    while (offset >= 0 && offset < length) {
        if (cancel && cancel->load()) return std::unexpected(ScopeDrcError::Cancelled);
        const auto scanned = scan_frame(input, *probes, result.frame_offsets_.size(),
            [&](const ScopeDrcWaveform& waveform) -> std::expected<void, ScopeDrcError> {
                const auto start = input.tellg();
                const auto bytes = static_cast<std::streamoff>(waveform.sample_count) * 2;
                if (start < 0 || bytes > length - start || !input.seekg(bytes, std::ios::cur))
                    return std::unexpected(ScopeDrcError::Truncated);
                return {};
            });
        if (!scanned) return std::unexpected(scanned.error());
        result.frame_offsets_.push_back(offset);
        offset = input.tellg();
    }
    if (offset != length || result.frame_offsets_.empty())
        return std::unexpected(ScopeDrcError::Truncated);
    return result;
}

std::expected<void, ScopeDrcError> IndexedScopeDrc::read_frame(
    std::size_t frame, const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    if (frame >= frame_offsets_.size()) return std::unexpected(ScopeDrcError::FrameOutOfRange);
    input_.clear();
    if (!input_.seekg(frame_offsets_[frame])) return std::unexpected(ScopeDrcError::Truncated);
    return decode_frame(input_, probe_indices_, frame, visitor);
}

std::expected<core::SampleBatch, ScopeDrcError> IndexedScopeDrc::read_display_frame(
    std::size_t frame, std::size_t max_samples) {
    core::SampleBatch batch;
    batch.source = core::SignalSource::RecordingReplay;
    batch.time_quality = core::TimeQuality::Unknown;
    batch.sequence_id = frame + 1;
    auto failure = ScopeDrcError::Cancelled;
    const auto result = read_frame(frame, [&](const ScopeDrcWaveform& waveform) {
        if (waveform.probe_index >= 12) {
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
            batch.transforms[channel].unit = waveform.probe_index < 6
                ? core::PhysicalUnit::Volts : core::PhysicalUnit::Amperes;
        }
        for (auto sample : waveform.samples)
            values.push_back(*scope_export_raw_to_physical(
                sample, waveform.probe_index, waveform.vertical_scale_index));
        return true;
    });
    if (!result) return std::unexpected(result.error() == ScopeDrcError::Cancelled ? failure : result.error());
    return batch;
}

} // namespace hantek::storage
