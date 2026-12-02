#include "hantek/storage/scope_set.hpp"
#include "hantek/storage/session_document.hpp"

#include <algorithm>

namespace hantek::storage {
namespace {

std::uint16_t read_word(const unsigned char* bytes) {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
}

std::uint32_t read_dword(const unsigned char* bytes) {
    return read_word(bytes) | (static_cast<std::uint32_t>(read_word(bytes + 2)) << 16);
}

} // namespace

std::optional<double> ScopeSetChannel::input_volts_per_division() const noexcept {
    static constexpr std::array scales{0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0};
    if (scale_index >= scales.size()) {
        return std::nullopt;
    }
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
    if (probe_index >= probes.size()) {
        return std::nullopt;
    }
    return probes[probe_index];
}

std::optional<ScopeSetCoupling> ScopeSetChannel::coupling() const noexcept {
    if (coupling_index > static_cast<std::uint16_t>(ScopeSetCoupling::Ground)) {
        return std::nullopt;
    }
    return static_cast<ScopeSetCoupling>(coupling_index);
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
        if (std::ranges::all_of(marker,
                                [](unsigned char byte) { return byte == 0; })) {
            continue;
        }
        std::array<unsigned char, 26> record{};
        if (!input.read(reinterpret_cast<char*>(record.data()), record.size())) {
            return std::unexpected(ScopeSetError::TruncatedChannelTable);
        }
        channel = ScopeSetChannel{read_word(record.data()), read_word(record.data() + 4),
                                  read_word(record.data() + 2), read_dword(record.data() + 6),
                                  read_dword(record.data() + 10)};
    }
    return result;
}

std::expected<ScopeSetImportResult, std::string> apply_scope_set_vertical(
    const ScopeSetChannels& settings, SessionDocument& session) {
    using enum calibration::ProbeType;
    static constexpr std::array types{
        Voltage1X, Voltage10X, Voltage100X, Voltage1000X, Custom, Voltage20X,
        CurrentClamp_CC65_10mA, CurrentClamp_CC65_100mA,
        CurrentClamp_CC650_100mA, CurrentClamp_CC650_1A, Custom, Custom,
    };

    auto channels = session.channels;
    auto trigger = session.trigger;
    ScopeSetImportResult result;
    for (std::size_t i = 0; i < channels.size(); ++i) {
        channels[i].active = settings.channels[i].has_value();
        if (!settings.channels[i]) {
            continue;
        }
        const auto& legacy = *settings.channels[i];
        result.coupling_omitted |= legacy.coupling() != ScopeSetCoupling::Dc;
        result.bandwidth_limit_omitted |= legacy.bandwidth_limit_flag != 0;
        const auto input_scale = legacy.input_volts_per_division();
        const auto probe = legacy.probe();
        if (!input_scale || !probe || legacy.invert_flag > 1) {
            return std::unexpected("CH" + std::to_string(i + 1) + ": unsupported SET scale, probe or invert value");
        }
        auto& channel = channels[i];
        auto spec = calibration::get_standard_probe(types[legacy.probe_index]);
        if (spec.type == Custom) {
            spec.name = probe->label;
            spec.scale_factor = static_cast<float>(probe->factor);
            spec.unit = probe->unit;
            spec.max_physical_range = 0.0f; // Unknown for a generic SET probe.
            spec.is_current_clamp = probe->unit == core::PhysicalUnit::Amperes;
            spec.is_high_voltage = !spec.is_current_clamp;
        }
        if (channel.profile.probe.unit != spec.unit ||
            channel.profile.probe.scale_factor != spec.scale_factor ||
            channel.profile.probe.name != spec.name) {
            channel.profile.user_zero_offset = 0.0f;
            channel.offset_volts = 0.0;
            if (trigger.channel == static_cast<int>(i)) {
                trigger.level_volts = 0.0;
            }
        }
        channel.volt_div = *input_scale * probe->factor;
        channel.probe_type = spec.type;
        channel.probe = spec;
        channel.profile.probe = std::move(spec);
        channel.inverted = legacy.invert_flag == 1;
        channel.profile.inverted = channel.inverted;
    }
    session.channels = std::move(channels);
    session.trigger = trigger;
    return result;
}

} // namespace hantek::storage
