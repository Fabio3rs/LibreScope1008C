#include "hantek/storage/scope_drc.hpp"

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

} // namespace

std::expected<std::uint64_t, ScopeDrcError> read_scope_drc(
    std::istream& input, const std::function<bool(const ScopeDrcWaveform&)>& visitor) {
    if (!skip(input, 0x14)) return std::unexpected(ScopeDrcError::Truncated);
    std::array<bool, 8> enabled{};
    std::array<unsigned, 8> probe_indices{};
    for (std::size_t channel = 0; channel < enabled.size(); ++channel) {
        std::array<unsigned char, 4> marker{};
        if (!read(input, marker)) return std::unexpected(ScopeDrcError::Truncated);
        if (dword(marker.data()) == 0) continue;
        std::array<unsigned char, 26> channel_metadata{};
        if (!read(input, channel_metadata)) return std::unexpected(ScopeDrcError::Truncated);
        enabled[channel] = true;
        probe_indices[channel] = word(channel_metadata.data() + 4);
    }
    if (std::ranges::none_of(enabled, [](bool value) { return value; }))
        return std::unexpected(ScopeDrcError::InvalidRecord);
    if (auto result = skip_acquisition_tail(input); !result) return std::unexpected(result.error());

    std::array<unsigned char, 8> header{};
    std::array<std::int16_t, 8192> samples{};
    std::array<unsigned char, samples.size() * 2> payload{};
    std::uint64_t frame = 0;
    while (input.peek() != std::istream::traits_type::eof()) {
        for (std::size_t channel = 0; channel < enabled.size(); ++channel) {
            if (!enabled[channel]) continue;
            if (!read(input, header)) return std::unexpected(ScopeDrcError::Truncated);
            const auto count = dword(header.data());
            const auto vertical = word(header.data() + 4);
            const auto timebase = word(header.data() + 6);
            if (count == 0 || vertical >= 9 || timebase >= 41)
                return std::unexpected(ScopeDrcError::InvalidRecord);
            std::uint32_t offset = 0;
            while (offset < count) {
                const auto length = std::min(count - offset, static_cast<std::uint32_t>(samples.size()));
                if (!read(input, std::span(payload).first(length * 2)))
                    return std::unexpected(ScopeDrcError::Truncated);
                for (std::size_t i = 0; i < length; ++i)
                    samples[i] = std::bit_cast<std::int16_t>(word(payload.data() + i * 2));
                if (!visitor({frame, static_cast<unsigned>(channel + 1), probe_indices[channel],
                              vertical, timebase, offset, count, std::span(samples).first(length)}))
                    return std::unexpected(ScopeDrcError::Cancelled);
                offset += length;
            }
        }
        ++frame;
    }
    if (input.bad() || !input.eof() || frame == 0) return std::unexpected(ScopeDrcError::Truncated);
    return frame;
}

} // namespace hantek::storage
