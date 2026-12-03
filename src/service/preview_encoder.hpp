#pragma once
// Builds preview frames from an immutable Preview snapshot. Display envelopes
// are computed into reusable buffers; analysis windows are encoded straight
// from the snapshot and retained history blocks, without joining them.
#include "acquisition_session.hpp"

#include <array>
#include <optional>
#include <vector>

namespace hantek::service {

class PreviewEncoder {
public:
    // Appends one frame (as a Response or Event) to out.
    void append(rpc::Bytes& out, rpc::MessageKind kind, std::uint32_t id, std::uint32_t request_id,
                const AcquisitionSession::PreviewSource& source, const api::PreviewRequest& request,
                const Preview& preview, std::optional<api::ServiceStatus> status);

private:
    static_assert(core::SampleBatch::CHANNEL_SLOTS == api::ANALOG_CHANNEL_SLOTS);
    std::array<std::vector<float>, api::ANALOG_CHANNEL_SLOTS> display_;
    std::array<std::vector<std::size_t>, api::ANALOG_CHANNEL_SLOTS> offsets_;
    std::array<std::vector<std::uint32_t>, api::ANALOG_CHANNEL_SLOTS> positions_;
};

} // namespace hantek::service
