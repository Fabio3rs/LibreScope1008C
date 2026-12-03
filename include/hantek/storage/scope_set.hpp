#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <istream>
#include <optional>
#include <string>
#include <string_view>

#include "hantek/core/types.hpp"

namespace hantek::storage {

struct SessionDocument;

struct ScopeSetProbe {
    std::string_view label;
    unsigned factor;
    core::PhysicalUnit unit;
};

enum class ScopeSetCoupling : std::uint16_t { Dc, Ac, Ground };

struct ScopeSetChannel {
    std::uint16_t scale_index;
    std::uint16_t probe_index;
    std::uint16_t coupling_index{};
    std::uint32_t bandwidth_limit_flag{};
    std::uint32_t invert_flag{};

    [[nodiscard]] std::optional<double> input_volts_per_division() const noexcept;
    [[nodiscard]] std::optional<ScopeSetProbe> probe() const noexcept;
    [[nodiscard]] std::optional<ScopeSetCoupling> coupling() const noexcept;
};

struct ScopeSetChannels {
    static constexpr int CHANNEL_RECORDS = 8;

    std::uint16_t channel_reference{};
    // Scope displays populated records as enabled in Vertical Setup.
    std::array<std::optional<ScopeSetChannel>, CHANNEL_RECORDS> channels{};
};

enum class ScopeSetError { InvalidHeader, TruncatedChannelTable };

// Consumes the verified prefix and channel records. The remaining SET data
// belongs to other settings and is left unread.
[[nodiscard]] std::expected<ScopeSetChannels, ScopeSetError>
read_scope_set_channels(std::istream& input);

struct ScopeSetImportResult {
    bool coupling_omitted{};
    bool bandwidth_limit_omitted{};
};

// Applies the verified vertical settings atomically and reports unsupported requests.
[[nodiscard]] std::expected<ScopeSetImportResult, std::string>
apply_scope_set_vertical(const ScopeSetChannels& settings, SessionDocument& session);

} // namespace hantek::storage
