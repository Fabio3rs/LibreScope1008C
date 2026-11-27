#include "hantek/storage/scope_set.hpp"

#include <algorithm>

namespace hantek::storage {
namespace {

std::uint16_t read_word(const unsigned char* bytes) {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
}

} // namespace

std::optional<double> ScopeSetChannel::input_volts_per_division() const noexcept {
    static constexpr std::array scales{0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0};
    if (scale_index >= scales.size()) return std::nullopt;
    return scales[scale_index];
}

std::optional<ScopeSetProbe> ScopeSetChannel::probe() const noexcept {
    using enum core::PhysicalUnit;
    static constexpr std::array probes{
        ScopeSetProbe{"x1", 1, Volts},
        ScopeSetProbe{"x10", 10, Volts},
        ScopeSetProbe{"x100", 100, Volts},
        ScopeSetProbe{"x1000", 1000, Volts},
        ScopeSetProbe{"x10000", 10000, Volts},
        ScopeSetProbe{"20:1", 20, Volts},
        ScopeSetProbe{"CC65(1mV/10mA)", 10, Amperes},
        ScopeSetProbe{"CC65(1mV/100mA)", 100, Amperes},
        ScopeSetProbe{"CC650(1mV/100mA)", 100, Amperes},
        ScopeSetProbe{"CC650(1mV/1A)", 1000, Amperes},
        ScopeSetProbe{"CC1100(100A)", 100, Amperes},
        ScopeSetProbe{"CC1100(1100A)", 1000, Amperes},
    };
    if (probe_index >= probes.size()) return std::nullopt;
    return probes[probe_index];
}

std::expected<ScopeSetChannels, ScopeSetError> read_scope_set_channels(std::istream& input) {
    constexpr std::array<unsigned char, 14> signature{'H', 0, 'T', 0, 'K', 0, '-', 0,
                                                      'D', 0, 'S', 0, 'O', 0};
    std::array<unsigned char, 0x24> prefix{};
    if (!input.read(reinterpret_cast<char*>(prefix.data()), prefix.size()) ||
        !std::equal(signature.begin(), signature.end(), prefix.begin())) {
        return std::unexpected(ScopeSetError::InvalidHeader);
    }

    ScopeSetChannels result{};
    result.channel_reference = read_word(prefix.data() + 0x22);
    for (auto& channel : result.channels) {
        std::array<unsigned char, 4> marker{};
        if (!input.read(reinterpret_cast<char*>(marker.data()), marker.size())) {
            return std::unexpected(ScopeSetError::TruncatedChannelTable);
        }
        if (std::ranges::all_of(marker, [](unsigned char byte) { return byte == 0; })) continue;
        std::array<unsigned char, 26> record{};
        if (!input.read(reinterpret_cast<char*>(record.data()), record.size())) {
            return std::unexpected(ScopeSetError::TruncatedChannelTable);
        }
        channel = ScopeSetChannel{read_word(record.data()), read_word(record.data() + 4)};
    }
    return result;
}

} // namespace hantek::storage
