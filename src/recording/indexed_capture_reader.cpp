#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/dsp/decimation.hpp"
#include "vendor/json11/json11.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <cmath>
#include <numeric>
#include <ranges>
#include <utility>

namespace hantek::recording {

static uint32_t transform_fingerprint(const CaptureReader& reader) noexcept {
    const auto& extension = reader.transform_extension();
    if (!extension) {
        return 0;
    }
    if (reader.header().version != CAPTURE_FORMAT_VERSION_6) {
        return extension->crc32;
    }
    return Crc32::calculate({reinterpret_cast<const uint8_t*>(&extension->curves), sizeof(CaptureCurves)},
                           ~extension->crc32);
}

namespace {

core::DeviceError indexed_read_error(ReadError error) {
    switch (error) {
    case ReadError::FileNotFound: return core::DeviceError::DeviceNotFound;
    case ReadError::InvalidMagic:
    case ReadError::CorruptedHeader: return core::DeviceError::InvalidParameter;
    default: return core::DeviceError::IoError;
    }
}

size_t cached_batch_bytes(const core::SampleBatch& batch) {
    size_t bytes = sizeof(batch) + batch.trailing_adc_words.capacity() * sizeof(core::RawSample);
    if (!batch.session_id.empty()) {
        bytes += batch.session_id.capacity() + 1;
    }
    for (const auto &channel : batch.channels) {
        bytes += channel.capacity() * sizeof(core::VoltageSample);
    }
    for (const auto &channel : batch.raw_channels) {
        bytes += channel.capacity() * sizeof(core::RawSample);
    }
    return bytes;
}

double segment_sample_rate(const CaptureFileHeader& header) {
    return has_extended_capture_header(header.version) && (header.reserved_flags & HAS_CHANNEL_RATE)
        ? header.channel_rate_hz : header.sample_rate_hz;
}

} // namespace

std::optional<uint64_t> CaptureWindowSpan::estimated_host_time_ns(uint64_t offset) const noexcept {
    if (offset >= sample_count) {
        return std::nullopt;
    }
    return estimate_block_host_time_ns(block_timestamp_ns, static_cast<long double>(block_offset) + offset,
                                       sample_rate_hz, time_quality);
}

IndexedCaptureReader::IndexedCaptureReader(EnvelopeMode mode) : envelope_mode_(mode) {}

IndexedCaptureReader::~IndexedCaptureReader() {
    close();
}

IndexedCaptureReader::IndexedCaptureReader(IndexedCaptureReader&& other) noexcept {
    std::scoped_lock lock(mutex_, other.mutex_);
    is_open_ = other.is_open_;
    empty_session_terminal_gap_ = std::exchange(other.empty_session_terminal_gap_, false);
    segments_ = std::move(other.segments_);
    entries_ = std::move(other.entries_);
    elapsed_timing_known_ = other.elapsed_timing_known_;
    offset_runs_ = std::move(other.offset_runs_);
    attribute_runs_ = std::move(other.attribute_runs_);
    dense_attributes_ = std::move(other.dense_attributes_);
    sequence_runs_ = std::move(other.sequence_runs_);
    envelope_mode_ = other.envelope_mode_;
    overview_blocks_per_envelope_ = other.overview_blocks_per_envelope_;
    envelopes_ = std::move(other.envelopes_);
    timestamp_order_ = std::move(other.timestamp_order_);
    lru_list_ = std::move(other.lru_list_);
    lru_map_ = std::move(other.lru_map_);
    previous_window_ = std::exchange(other.previous_window_, std::nullopt);
    cache_limit_bytes_ = other.cache_limit_bytes_;
    current_cache_bytes_ = other.current_cache_bytes_;
    cache_hits_ = other.cache_hits_;
    cache_misses_ = other.cache_misses_;
    other.is_open_ = false;
}

IndexedCaptureReader& IndexedCaptureReader::operator=(IndexedCaptureReader&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    std::scoped_lock lock(mutex_, other.mutex_);
    close();
    is_open_ = other.is_open_;
    empty_session_terminal_gap_ = std::exchange(other.empty_session_terminal_gap_, false);
    segments_ = std::move(other.segments_);
    entries_ = std::move(other.entries_);
    elapsed_timing_known_ = other.elapsed_timing_known_;
    offset_runs_ = std::move(other.offset_runs_);
    attribute_runs_ = std::move(other.attribute_runs_);
    dense_attributes_ = std::move(other.dense_attributes_);
    sequence_runs_ = std::move(other.sequence_runs_);
    envelope_mode_ = other.envelope_mode_;
    overview_blocks_per_envelope_ = other.overview_blocks_per_envelope_;
    envelopes_ = std::move(other.envelopes_);
    timestamp_order_ = std::move(other.timestamp_order_);
    lru_list_ = std::move(other.lru_list_);
    lru_map_ = std::move(other.lru_map_);
    previous_window_ = std::exchange(other.previous_window_, std::nullopt);
    cache_limit_bytes_ = other.cache_limit_bytes_;
    current_cache_bytes_ = other.current_cache_bytes_;
    cache_hits_ = other.cache_hits_;
    cache_misses_ = other.cache_misses_;
    other.is_open_ = false;
    return *this;
}

void IndexedCaptureReader::close() {
    std::scoped_lock lock(mutex_);
    is_open_ = false;
    empty_session_terminal_gap_ = false;
    segments_.clear();
    entries_.clear();
    elapsed_timing_known_ = true;
    offset_runs_.clear();
    attribute_runs_.clear();
    dense_attributes_.clear();
    sequence_runs_.clear();
    envelopes_.clear();
    overview_blocks_per_envelope_ = 1;
    timestamp_order_.clear();
    lru_list_.clear();
    lru_map_.clear();
    previous_window_.reset();
    current_cache_bytes_ = 0;
    cache_hits_ = 0;
    cache_misses_ = 0;
}

bool IndexedCaptureReader::is_open() const noexcept {
    std::scoped_lock lock(mutex_);
    return is_open_;
}

size_t IndexedCaptureReader::total_blocks() const noexcept {
    std::scoped_lock lock(mutex_);
    return entries_.size();
}

uint64_t IndexedCaptureReader::total_samples_per_channel() const noexcept {
    std::scoped_lock lock(mutex_);
    if (entries_.empty()) {
        return 0;
    }
    return sample_end_at(entries_.size() - 1);
}

double IndexedCaptureReader::sample_rate_hz() const noexcept {
    return sample_rate_hz_at(0);
}

double IndexedCaptureReader::sample_rate_hz_at(uint64_t sample_index) const noexcept {
    std::scoped_lock lock(mutex_);
    const auto block = seek_by_sample_index(sample_index);
    if (!block) {
        return 0.0;
    }
    return segment_sample_rate(segments_[segment_at(*block)].header);
}

uint8_t IndexedCaptureReader::channel_mask() const noexcept {
    std::scoped_lock lock(mutex_);
    uint8_t mask = 0;
    for (const auto& segment : segments_) {
        if (segment.total_samples_per_channel) {
            mask |= segment.header.active_channels_mask;
        }
    }
    return mask;
}

uint8_t IndexedCaptureReader::channel_mask(uint64_t start, uint64_t count) const noexcept {
    std::scoped_lock lock(mutex_);
    const auto first = seek_by_sample_index(start);
    if (!first || count == 0) {
        return 0;
    }
    uint8_t mask = 0;
    for (size_t i = segment_at(*first); i < segments_.size(); ++i) {
        const auto& segment = segments_[i];
        const auto offset = segment.start_global_sample;
        if (offset >= start && offset - start >= count) {
            break;
        }
        if (segment.total_samples_per_channel &&
            offset + segment.total_samples_per_channel > start) {
            mask |= segment.header.active_channels_mask;
        }
    }
    return mask;
}

std::optional<std::array<core::PhysicalUnit, CAPTURE_CHANNEL_SLOTS>> IndexedCaptureReader::channel_units(
    uint64_t start, uint64_t count, uint8_t mask) const noexcept {
    std::scoped_lock lock(mutex_);
    std::array<core::PhysicalUnit, CAPTURE_CHANNEL_SLOTS> units{};
    const auto first = seek_by_sample_index(start);
    if (!first || count == 0) {
        return units;
    }

    uint8_t seen = 0;
    for (size_t i = segment_at(*first); i < segments_.size(); ++i) {
        const auto& segment = segments_[i];
        const auto offset = segment.start_global_sample;
        if (offset >= start && offset - start >= count) {
            break;
        }
        if (!segment.total_samples_per_channel ||
            offset + segment.total_samples_per_channel <= start) {
            continue;
        }
        const auto selected = segment.header.active_channels_mask & mask;
        const auto& segment_units = segment.channel_units;
        for (size_t ch = 0; ch < units.size(); ++ch) {
            const auto bit = static_cast<uint8_t>(1U << ch);
            if (!(selected & bit)) {
                continue;
            }
            if ((seen & bit) && units[ch] != segment_units[ch]) {
                return std::nullopt;
            }
            units[ch] = segment_units[ch];
            seen |= bit;
        }
    }
    return units;
}

std::vector<uint64_t> IndexedCaptureReader::terminal_gap_offsets() const {
    std::scoped_lock lock(mutex_);
    if (empty_session_terminal_gap_) {
        return {0};
    }
    std::vector<uint64_t> offsets;
    for (const auto& segment : segments_) {
        if (!segment.terminal_gap) {
            continue;
        }
        const auto end = segment.start_global_sample + segment.total_samples_per_channel;
        // Interrupted empty segments can share the previous segment's boundary.
        if (offsets.empty() || offsets.back() != end) {
            offsets.push_back(end);
        }
    }
    return offsets;
}

bool IndexedCaptureReader::has_terminal_gap_at_end() const {
    std::scoped_lock lock(mutex_);
    return has_terminal_gap_at_end_locked();
}

bool IndexedCaptureReader::has_terminal_gap_at_end_locked() const noexcept {
    if (empty_session_terminal_gap_) {
        return true;
    }
    for (const auto &segment : std::views::reverse(segments_)) {
        if (segment.terminal_gap) {
            return true;
        }
        if (segment.total_samples_per_channel != 0) {
            break;
        }
    }
    return false;
}

uint64_t IndexedCaptureReader::start_timestamp_ns() const noexcept {
    std::scoped_lock lock(mutex_);
    if (entries_.empty()) {
        return 0;
    }
    return entries_.front().timestamp_ns();
}

uint64_t IndexedCaptureReader::end_timestamp_ns() const noexcept {
    std::scoped_lock lock(mutex_);
    if (entries_.empty()) {
        return 0;
    }
    return entries_.back().timestamp_ns();
}

double IndexedCaptureReader::total_duration_seconds() const noexcept {
    std::scoped_lock lock(mutex_);
    return segments_.empty() || !elapsed_timing_known_ ? 0.0 : segments_.back().elapsed_end_seconds;
}

std::expected<void, core::DeviceError> IndexedCaptureReader::open_file(
    const std::filesystem::path& file_path, const std::atomic<bool>* cancel) {
    std::scoped_lock lock(mutex_);
    close();

    uint64_t running_sample_offset = 0;
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    auto res = index_segment_file(reader, file_path, 0, running_sample_offset, cancel);
    if (!res) {
        close();
        return res;
    }

    index_timestamp_order();
    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> IndexedCaptureReader::open_session(
    const std::filesystem::path& manifest_path, const std::atomic<bool>* cancel) {
    std::scoped_lock lock(mutex_);
    close();
    if (cancel && cancel->load(std::memory_order_relaxed)) {
        return std::unexpected(core::DeviceError::OperationCancelled);
    }

    json11::Json json;
    {
        std::ifstream is(manifest_path);
        if (!is.good()) {
            return std::unexpected(core::DeviceError::DeviceNotFound);
        }
        const std::string text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
        std::string err;
        json = json11::Json::parse(text, err);
        if (!err.empty()) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
    }
    const auto& version = json["manifest_version"];
    const bool identified = version.is_number() && version.number_value() == 2;
    if (json.object_items().contains("manifest_version") && !identified &&
        (!version.is_number() || version.number_value() != 1)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const auto& session_uuid = json["session_uuid"].string_value();
    if (identified && session_uuid.size() != CAPTURE_SESSION_UUID_TEXT_LENGTH) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const auto& segments = json["segments"];
    if (!segments.is_array()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const auto& segs_array = segments.array_items();
    const auto valid_segment_count = [](const json11::Json& value) {
        const auto count = value.number_value();
        return value.is_number() && count >= 0 && count <= std::numeric_limits<uint32_t>::max() &&
               std::trunc(count) == count;
    };
    const auto& trailing_omitted = json["trailing_omitted_segments"];
    if (json.object_items().contains("trailing_omitted_segments") &&
        !valid_segment_count(trailing_omitted)) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const bool has_omissions = trailing_omitted.number_value() > 0;
    if (segs_array.empty() &&
        (!identified || !has_omissions || !json["final"].is_bool() ||
         json["final"].bool_value())) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    uint64_t running_sample_offset = 0;
    uint64_t next_segment_index = 1;
    bool pending_terminal_gap = false;
    CaptureReader reader(CaptureReader::sequential_buffer_bytes);
    for (size_t i = 0; i < segs_array.size(); ++i) {
        const auto& segment = segs_array[i];
        const auto& path = segment["file_path"].string_value();
        const auto& name = segment["file_name"].string_value();
        if (path.find('\0') != std::string::npos || name.find('\0') != std::string::npos) {
            close();
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        std::filesystem::path seg_path;
        try {
            seg_path = std::filesystem::path(std::u8string(path.begin(), path.end()));
            if (!seg_path.empty() && seg_path.is_relative()) {
                seg_path = manifest_path.parent_path() / seg_path;
            }
            if (!name.empty()) {
                auto sibling = manifest_path.parent_path() /
                    std::filesystem::path(std::u8string(name.begin(), name.end()));
                std::error_code error;
                if (std::filesystem::is_regular_file(sibling, error) ||
                    seg_path.empty()) {
                    seg_path = std::move(sibling);
                }
            }
        } catch (const std::filesystem::filesystem_error&) {
            close();
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        if (segment.object_items().contains("file_size_bytes")) {
            const auto& size = segment["file_size_bytes"].string_value();
            uint64_t expected_size = 0;
            const auto end = size.data() + size.size();
            const auto parsed = std::from_chars(size.data(), end, expected_size);
            if (parsed.ec != std::errc{} || parsed.ptr != end) {
                close();
                return std::unexpected(core::DeviceError::InvalidParameter);
            }
            std::error_code error;
            const auto actual_size = std::filesystem::file_size(seg_path, error);
            if (error || actual_size != expected_size) {
                close();
                return std::unexpected(error == std::errc::no_such_file_or_directory
                    ? core::DeviceError::DeviceNotFound : core::DeviceError::IoError);
            }
        }
        const auto& missing_field = segment["missing_segments_before"];
        const auto& discontinuity = segment["sequence_discontinuity_before"];
        if ((segment.object_items().contains("missing_segments_before") &&
             !valid_segment_count(missing_field)) ||
            (segment.object_items().contains("sequence_discontinuity_before") && !discontinuity.is_bool())) {
            close();
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
        const auto missing = missing_field.number_value();
        const bool gap = missing > 0 || discontinuity.bool_value();
        std::optional<uint32_t> expected_crc;
        if (segment.object_items().contains("file_crc32")) {
            const auto& crc = segment["file_crc32"].string_value();
            uint32_t value = 0;
            if (!crc.starts_with(MANIFEST_CRC32_PREFIX) ||
                crc.size() != MANIFEST_CRC32_PREFIX.size() + MANIFEST_CRC32_HEX_DIGITS) {
                close();
                return std::unexpected(core::DeviceError::InvalidParameter);
            }
            const auto end = crc.data() + crc.size();
            const auto parsed = std::from_chars(crc.data() + MANIFEST_CRC32_PREFIX.size(), end, value, MANIFEST_CRC32_BASE);
            if (parsed.ec != std::errc{} || parsed.ptr != end) {
                close();
                return std::unexpected(core::DeviceError::InvalidParameter);
            }
            expected_crc = value;
        }
        uint32_t manifest_index = 0;
        if (identified) {
            const auto index = segment["index"].number_value();
            const bool valid_index = index >= next_segment_index &&
                index <= std::numeric_limits<uint32_t>::max() && std::trunc(index) == index &&
                missing == index - next_segment_index &&
                (missing == 0 || json["reconstructed"].bool_value());
            if (!valid_index) {
                close();
                return std::unexpected(core::DeviceError::InvalidParameter);
            }
            manifest_index = static_cast<uint32_t>(index);
            next_segment_index = static_cast<uint64_t>(manifest_index) + 1;
        }
        auto res = index_segment_file(reader, seg_path, i, running_sample_offset, cancel, gap,
                                      pending_terminal_gap, expected_crc,
                                      identified ? std::string_view(session_uuid) : std::string_view{}, manifest_index);
        if (!res) {
            close();
            return res;
        }
        const auto& indexed = segments_.back();
        pending_terminal_gap = indexed.terminal_gap ||
            (indexed.total_samples_per_channel == 0 && pending_terminal_gap);
    }

    if (has_omissions) {
        if (segments_.empty()) {
            empty_session_terminal_gap_ = true;
        } else {
            segments_.back().terminal_gap = true;
        }
    }
    index_timestamp_order();
    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> IndexedCaptureReader::index_segment_file(
    CaptureReader& reader,
    const std::filesystem::path& path,
    size_t segment_idx,
    uint64_t& running_sample_offset,
    const std::atomic<bool>* cancel,
    bool gap_before_segment,
    bool pending_terminal_gap,
    std::optional<uint32_t> expected_crc,
    std::optional<std::string_view> manifest_session,
    uint32_t manifest_segment_index
) {
    if (cancel && cancel->load(std::memory_order_relaxed)) {
        return std::unexpected(core::DeviceError::OperationCancelled);
    }
    if (segment_idx > std::numeric_limits<uint32_t>::max()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    if (const auto opened = reader.open(path); !opened) {
        return std::unexpected(indexed_read_error(opened.error()));
    }
    const auto& identity = reader.segment_identity();
    // A direct file has no manifest constraint. An empty UUID denotes a legacy manifest.
    if (manifest_session) {
        const bool matches = identity ?
            identity->index == manifest_segment_index && format_session_uuid(identity->session_uuid) == *manifest_session :
            manifest_session->empty();
        if (!matches) {
            return std::unexpected(core::DeviceError::InvalidParameter);
        }
    }

    const auto& header = reader.header();
    uint32_t file_crc = 0;
    const auto accumulate_crc = [&](const auto& record) {
        file_crc = Crc32::calculate({reinterpret_cast<const uint8_t*>(&record), sizeof(record)}, ~file_crc);
    };
    if (expected_crc) {
        accumulate_crc(header);
        if (reader.transform_extension()) {
            const auto& transform = *reader.transform_extension();
            file_crc = Crc32::calculate({reinterpret_cast<const uint8_t*>(&transform),
                                         CAPTURE_AFFINE_TRANSFORM_BYTES}, ~file_crc);
            if (header.version == CAPTURE_FORMAT_VERSION_6) {
                const auto curves = std::span(reinterpret_cast<const uint8_t*>(&transform.curves), sizeof(CaptureCurves));
                file_crc = Crc32::calculate(curves, ~file_crc);
                accumulate_crc(Crc32::calculate(curves));
            }
        }
        if (reader.segment_identity()) {
            accumulate_crc(encode_segment_identity(*reader.segment_identity()));
        }
    }
    const size_t first_entry_idx = entries_.size();
    const uint64_t start_sample = running_sample_offset;
    const bool raw = has_extended_capture_header(header.version) &&
                     header.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    std::optional<uint64_t> expected;
    if (has_extended_capture_header(header.version) &&
        (header.reserved_flags & HAS_FIRST_SEQUENCE)) {
        expected = static_cast<uint64_t>(header.first_sequence);
    } else if (!entries_.empty()) {
        expected = sequence_at(entries_.size() - 1) + 1;
    }

    bool terminal_gap = false;
    uint64_t offset = header.header_size;
    auto* segment_crc = expected_crc ? &file_crc : nullptr;
    constexpr float infinity = std::numeric_limits<float>::infinity();
    BlockEnvelope envelope{};
    CaptureReader::PayloadVisitor visit_payload;
    if (envelope_mode_ != EnvelopeMode::Skip) {
        const size_t sample_bytes = raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample);
        visit_payload = [&, sample_bytes](const BlockHeader& block, size_t offset, std::span<const uint8_t> chunk) {
            const size_t channel_bytes = block.points_per_channel * sample_bytes;
            size_t channel_start = 0;
            for (size_t ch = 0; ch < envelope.min_volts.size(); ++ch) {
                if (!(header.active_channels_mask & (1U << ch))) {
                    continue;
                }
                const size_t begin = std::max(channel_start, offset);
                channel_start += channel_bytes;
                const size_t end = std::min(channel_start, offset + chunk.size());
                for (size_t pos = begin; pos < end; pos += sample_bytes) {
                    float value;
                    if (raw) {
                        core::RawSample code;
                        std::memcpy(&code, chunk.data() + pos - offset, sizeof(code));
                        value = code;
                    } else {
                        std::memcpy(&value, chunk.data() + pos - offset, sizeof(value));
                        if (!std::isfinite(value)) {
                            continue;
                        }
                    }
                    envelope.min_volts[ch] = std::min(envelope.min_volts[ch], value);
                    envelope.max_volts[ch] = std::max(envelope.max_volts[ch], value);
                }
            }
        };
    }
    for (;;) {
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            return std::unexpected(core::DeviceError::OperationCancelled);
        }
        BlockHeader b_hdr{};
        if (visit_payload) {
            envelope.min_volts.fill(infinity);
            envelope.max_volts.fill(-infinity);
        }
        const auto decoded = reader.decode_next_block(nullptr, nullptr, false, &b_hdr, segment_crc, visit_payload);
        if (!decoded) {
            if (decoded.error() == ReadError::SequenceGap) {
                if (expected_crc) {
                    accumulate_crc(USB_GAP_TRAILER);
                }
                terminal_gap = true;
                break;
            }
            if (decoded.error() == ReadError::EndOfFile) {
                if (expected_crc && reader.completion_trailer()) {
                    accumulate_crc(*reader.completion_trailer());
                }
                break;
            }
            return std::unexpected(indexed_read_error(decoded.error()));
        }

        const StoredBlock entry{static_cast<uint32_t>(b_hdr.timestamp_ns),
                                static_cast<uint32_t>(b_hdr.timestamp_ns >> INDEX_WORD_BITS),
                                static_cast<uint32_t>(offset),
                                static_cast<uint32_t>(running_sample_offset),
                                b_hdr.block_crc32};
        append_offset_high(offset, running_sample_offset);
        constexpr uint8_t gap_flags = Flag_GapDetected | Flag_BufferOverrun | Flag_Truncated | Flag_HardwareError;
        const bool gap_before = gap_before_segment || pending_terminal_gap ||
                                (expected && *expected != b_hdr.seq_id) || (b_hdr.flags & gap_flags);
        gap_before_segment = false;
        pending_terminal_gap = false;
        expected = b_hdr.seq_id + 1;

        append_attributes({b_hdr.trailing_adc_words, b_hdr.physical_scan_width, gap_before, b_hdr.flags});
        if (header.version >= CAPTURE_FORMAT_VERSION_3 &&
            decode_block_time_quality(b_hdr.flags) ==
                core::TimeQuality::Unknown) {
            elapsed_timing_known_ = false;
        }
        if (envelope_mode_ != EnvelopeMode::Skip) {
            for (size_t ch = 0; ch < envelope.min_volts.size(); ++ch) {
                auto& minimum = envelope.min_volts[ch];
                auto& maximum = envelope.max_volts[ch];
                if (minimum > maximum) {
                    minimum = maximum = std::numeric_limits<float>::quiet_NaN();
                } else if (raw) {
                    const auto transform = reader.raw_transform(ch);
                    const float first = transform.raw_to_physical(static_cast<core::RawSample>(minimum));
                    const float last = transform.raw_to_physical(static_cast<core::RawSample>(maximum));
                    minimum = std::min(first, last);
                    maximum = std::max(first, last);
                }
            }
            const auto merge = [](BlockEnvelope& group, const BlockEnvelope& next) {
                for (size_t ch = 0; ch < group.min_volts.size(); ++ch) {
                    group.min_volts[ch] = std::fmin(group.min_volts[ch], next.min_volts[ch]);
                    group.max_volts[ch] = std::fmax(group.max_volts[ch], next.max_volts[ch]);
                }
            };
            if (envelope_mode_ == EnvelopeMode::Overview &&
                envelopes_.size() == overview_envelope_limit &&
                entries_.size() % overview_blocks_per_envelope_ == 0) {
                for (size_t i = 0; i < overview_envelope_limit / 2; ++i) {
                    const auto left = envelopes_[2 * i];
                    const auto right = envelopes_[2 * i + 1];
                    envelopes_[i] = left;
                    merge(envelopes_[i], right);
                }
                envelopes_.resize(overview_envelope_limit / 2);
                overview_blocks_per_envelope_ *= 2;
            }
            if (envelope_mode_ == EnvelopeMode::Build ||
                entries_.size() % overview_blocks_per_envelope_ == 0) {
                envelopes_.push_back(envelope);
            } else {
                merge(envelopes_.back(), envelope);
            }
        }

        if (b_hdr.points_per_channel >
            std::numeric_limits<uint64_t>::max() - running_sample_offset) {
            return std::unexpected(core::DeviceError::IoError);
        }
        const uint64_t block_bytes = sizeof(BlockHeader) + static_cast<uint64_t>(b_hdr.payload_bytes);
        if (block_bytes > std::numeric_limits<uint64_t>::max() - offset) {
            return std::unexpected(core::DeviceError::IoError);
        }
        offset += block_bytes;
        running_sample_offset += b_hdr.points_per_channel;
        if (sequence_runs_.empty() ||
            sequence_runs_.back().first_sequence +
                    (entries_.size() - sequence_runs_.back().first_block) !=
                b_hdr.seq_id) {
            sequence_runs_.push_back({entries_.size(), b_hdr.seq_id});
        }
        entries_.push_back(entry);
    }

    if (expected_crc && file_crc != *expected_crc) {
        return std::unexpected(core::DeviceError::IoError);
    }

    IndexedSegment seg;
    seg.index = segment_idx;
    seg.path = path;
    seg.header = header;
    if (reader.transform_extension()) {
        seg.transform_crc32 = transform_fingerprint(reader);
        for (size_t ch = 0; ch < seg.channel_units.size(); ++ch) {
            seg.channel_units[ch] = reader.raw_transform(ch).unit;
        }
    }
    seg.start_global_sample = start_sample;
    seg.total_samples_per_channel = running_sample_offset - start_sample;
    seg.first_entry_idx = first_entry_idx;
    seg.entry_count = entries_.size() - first_entry_idx;
    seg.elapsed_start_seconds = segments_.empty() ? 0.0 : segments_.back().elapsed_end_seconds;
    seg.elapsed_end_seconds = seg.elapsed_start_seconds +
        static_cast<double>(seg.total_samples_per_channel) / segment_sample_rate(header);
    seg.terminal_gap = terminal_gap || gap_before_segment;

    seg.identity = reader.segment_identity();
    segments_.push_back(std::move(seg));
    return {};
}

void IndexedCaptureReader::index_timestamp_order() {
    const auto stamp = &StoredBlock::timestamp_ns;
    if (std::ranges::is_sorted(entries_, {}, stamp)) {
        return;
    }
    timestamp_order_.resize(entries_.size());
    std::iota(timestamp_order_.begin(), timestamp_order_.end(), size_t{0});
    std::ranges::sort(timestamp_order_, [&](size_t left, size_t right) {
        return std::pair(entries_[left].timestamp_ns(), left) < std::pair(entries_[right].timestamp_ns(), right);
    });
}

std::optional<size_t> IndexedCaptureReader::seek_by_timestamp(uint64_t timestamp_ns) const {
    std::scoped_lock lock(mutex_);
    if (entries_.empty()) {
        return std::nullopt;
    }

    if (!timestamp_order_.empty()) {
        const auto it = std::ranges::upper_bound(timestamp_order_, timestamp_ns, {},
            [&](size_t block) { return entries_[block].timestamp_ns(); });
        return it == timestamp_order_.begin() ? timestamp_order_.front() : *(it - 1);
    }

    auto it = std::upper_bound(entries_.begin(), entries_.end(), timestamp_ns,
        [](uint64_t val, const StoredBlock& e) {
            return val < e.timestamp_ns();
        });

    if (it == entries_.begin()) {
        return 0;
    }
    return std::distance(entries_.begin(), it - 1);
}

std::optional<size_t> IndexedCaptureReader::seek_by_sample_index(uint64_t sample_index) const {
    std::scoped_lock lock(mutex_);
    if (entries_.empty()) {
        return std::nullopt;
    }

    const auto blocks = std::views::iota(size_t{0}, entries_.size());
    const auto it = std::ranges::upper_bound(blocks, sample_index, {}, [&](size_t block) {
        return sample_end_at(block);
    });
    if (it == blocks.end()) {
        return std::nullopt;
    }
    return *it;
}

std::optional<size_t> IndexedCaptureReader::seek_by_elapsed_seconds(double seconds) const {
    std::scoped_lock lock(mutex_);
    if (!elapsed_timing_known_ || !std::isfinite(seconds) || seconds < 0) {
        return std::nullopt;
    }

    const auto segment = std::ranges::upper_bound(segments_, seconds, {}, &IndexedSegment::elapsed_end_seconds);
    if (segment == segments_.end()) {
        return std::nullopt;
    }
    const auto blocks = std::views::iota(segment->first_entry_idx, segment->first_entry_idx + segment->entry_count);
    const auto rate = segment_sample_rate(segment->header);
    const auto block = std::ranges::upper_bound(blocks, seconds, {}, [&](size_t index) {
        return segment->elapsed_start_seconds +
            static_cast<double>(sample_offset_at(index) - segment->start_global_sample) / rate;
    });
    if (block == blocks.begin()) {
        return std::nullopt;
    }
    return *(block - 1);
}

uint64_t IndexedCaptureReader::sequence_at(size_t block_index) const {
    const auto next = std::ranges::upper_bound(sequence_runs_, block_index, {}, &SequenceRun::first_block);
    const auto& run = *std::prev(next);
    return run.first_sequence + (block_index - run.first_block);
}

size_t IndexedCaptureReader::segment_at(size_t block) const {
    const auto segment = std::ranges::upper_bound(segments_, block, {}, &IndexedSegment::first_entry_idx);
    return static_cast<size_t>(std::distance(segments_.begin(), segment) - 1);
}

void IndexedCaptureReader::append_attributes(BlockAttributes attributes) {
    if (!dense_attributes_.empty()) {
        dense_attributes_.push_back(attributes);
        return;
    }
    const size_t block = entries_.size();
    if (attributes != (attribute_runs_.empty()
                           ? BlockAttributes{}
                           : attribute_runs_.back().attributes)) {
        attribute_runs_.push_back({block, attributes});
    }
    // Switch once runs are more expensive than storing four bytes per block.
    constexpr int DENSE_ATTRIBUTES_MIN_BLOCKS = 4096;
    if (block < DENSE_ATTRIBUTES_MIN_BLOCKS ||
        attribute_runs_.size() <=
            block / (sizeof(AttributeRun) / sizeof(BlockAttributes))) {
        return;
    }
    auto run = attribute_runs_.begin();
    BlockAttributes current{};
    for (size_t i = 0; i <= block; ++i) {
        if (run != attribute_runs_.end() && run->first_block == i) {
            current = run->attributes;
            ++run;
        }
        dense_attributes_.push_back(current);
    }
    std::vector<AttributeRun>().swap(attribute_runs_);
}

IndexedCaptureReader::BlockAttributes IndexedCaptureReader::attributes_at(size_t block) const {
    if (!dense_attributes_.empty()) {
        return dense_attributes_[block];
    }
    const auto run = std::ranges::upper_bound(attribute_runs_, block, {}, &AttributeRun::first_block);
    return run == attribute_runs_.begin() ? BlockAttributes{} : (run - 1)->attributes;
}

void IndexedCaptureReader::append_offset_high(uint64_t file_offset, uint64_t sample_offset) {
    const OffsetRun next{entries_.size(), static_cast<uint32_t>(file_offset >> INDEX_WORD_BITS),
                        static_cast<uint32_t>(sample_offset >> INDEX_WORD_BITS)};
    const auto prior = offset_runs_.empty() ? OffsetRun{} : offset_runs_.back();
    if (next.file_high != prior.file_high ||
        next.sample_high != prior.sample_high) {
        offset_runs_.push_back(next);
    }
}

IndexedCaptureReader::OffsetRun IndexedCaptureReader::offset_high_at(size_t block) const {
    const auto run = std::ranges::upper_bound(offset_runs_, block, {}, &OffsetRun::first_block);
    return run == offset_runs_.begin() ? OffsetRun{} : *(run - 1);
}

uint64_t IndexedCaptureReader::sample_offset_at(size_t block) const {
    return (static_cast<uint64_t>(offset_high_at(block).sample_high) << INDEX_WORD_BITS) |
           entries_[block].sample_offset_low;
}

uint64_t IndexedCaptureReader::sample_end_at(size_t block) const {
    if (block + 1 < entries_.size()) {
        return sample_offset_at(block + 1);
    }
    const auto& last = segments_.back();
    return last.start_global_sample + last.total_samples_per_channel;
}

BlockIndexMetadata IndexedCaptureReader::block_metadata(size_t block) const {
    const auto& entry = entries_.at(block);
    const auto attributes = attributes_at(block);
    const auto high = offset_high_at(block);
    const auto start = (static_cast<uint64_t>(high.sample_high) << INDEX_WORD_BITS) | entry.sample_offset_low;
    return {(static_cast<uint64_t>(high.file_high) << INDEX_WORD_BITS) | entry.file_offset_low, entry.timestamp_ns(),
            start, static_cast<uint32_t>(segment_at(block)), static_cast<uint32_t>(sample_end_at(block) - start),
            entry.block_crc32,
            attributes.trailing_adc_words, attributes.physical_scan_width, attributes.gap_before, attributes.flags};
}

BlockIndexEntry IndexedCaptureReader::index_entry(size_t block_index) const {
    std::scoped_lock lock(mutex_);
    const auto entry = block_metadata(block_index);
    const auto& header = segments_[entry.segment_index].header;
    const bool raw = has_extended_capture_header(header.version) &&
                     header.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    const auto payload_bytes = entry.points_per_channel * header.channel_count *
                               (raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample)) +
                               (has_extended_capture_header(header.version) ? entry.trailing_adc_words : 0) * sizeof(core::RawSample);
    return {entry, envelope_mode_ == EnvelopeMode::Build ? envelopes_.at(block_index) : BlockEnvelope{},
            sequence_at(block_index), static_cast<uint32_t>(payload_bytes), header.active_channels_mask};
}

void IndexedCaptureReader::get_session_envelope(size_t channel, std::vector<float>& out_min,
                                                std::vector<float>& out_max, size_t max_bins,
                                                std::vector<bool>* gaps, std::vector<size_t>* seek_targets) const {
    std::scoped_lock lock(mutex_);
    out_min.clear();
    out_max.clear();
    if (seek_targets) {
        seek_targets->clear();
    }
    if (envelopes_.empty()) {
        if (gaps) {
            gaps->clear();
        }
        return;
    }
    const size_t ch = std::min(channel, size_t{7});
    const size_t group_width = overview_blocks_per_envelope_;
    const auto bins = max_bins ? std::min(max_bins, envelopes_.size()) : envelopes_.size();
    if (gaps) {
        gaps->assign(bins, false);
    }
    if (!bins) {
        return;
    }
    const bool terminal_gap = (gaps || seek_targets) && has_terminal_gap_at_end_locked();
    out_min.reserve(bins);
    out_max.reserve(bins);
    const size_t blocks_per_bin = envelopes_.size() / bins;
    const size_t remainder = envelopes_.size() % bins;
    size_t begin = 0;
    for (size_t bin = 0; bin < bins; ++bin) {
        const size_t end = begin + blocks_per_bin + (bin < remainder);
        float minimum = std::numeric_limits<float>::infinity();
        float maximum = -minimum;
        const size_t first = begin * group_width;
        const size_t block_end = end == envelopes_.size() ? entries_.size() : end * group_width;
        size_t target = first;
        bool has_gap = false;
        if ((gaps || seek_targets) && !dense_attributes_.empty()) {
            const auto from = dense_attributes_.begin() + first;
            const auto to = dense_attributes_.begin() + block_end;
            const auto gap = std::find_if(from, to, [](const BlockAttributes& attributes) { return attributes.gap_before; });
            has_gap = gap != to;
            if (has_gap) {
                target = first + static_cast<size_t>(gap - from);
            }
        } else if (gaps || seek_targets) {
            auto run = std::ranges::upper_bound(attribute_runs_, first, {}, &AttributeRun::first_block);
            has_gap = run != attribute_runs_.begin() && (run - 1)->attributes.gap_before;
            if (!has_gap) {
                for (; run != attribute_runs_.end() && run->first_block < block_end; ++run) {
                    if (!run->attributes.gap_before) {
                        continue;
                    }
                    target = run->first_block;
                    has_gap = true;
                    break;
                }
            }
        }
        if (!has_gap && end == envelopes_.size() && terminal_gap) {
            target = block_end - 1;
            has_gap = true;
        }
        if (gaps) {
            (*gaps)[bin] = has_gap;
        }
        if (seek_targets) {
            seek_targets->push_back(target);
        }
        for (size_t i = begin; i < end; ++i) {
            minimum = std::min(minimum, envelopes_[i].min_volts[ch]);
            maximum = std::max(maximum, envelopes_[i].max_volts[ch]);
        }
        out_min.push_back(minimum <= maximum ? minimum : std::numeric_limits<float>::quiet_NaN());
        out_max.push_back(minimum <= maximum ? maximum : std::numeric_limits<float>::quiet_NaN());
        begin = end;
    }
}

struct IndexedCaptureReader::DiskCursor {
    CaptureReader reader;
    std::optional<size_t> segment;
    uint64_t next_offset = 0;
    decltype(core::SampleBatch::channels) slice_channels;
};

std::expected<core::SampleBatch, core::DeviceError> IndexedCaptureReader::read_block_from_disk(
    size_t block_index, DiskCursor& cursor, std::optional<BlockSlice> slice) {
    const auto entry = block_metadata(block_index);
    if (entry.segment_index >= segments_.size()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    const auto& seg = segments_[entry.segment_index];
    auto& reader = cursor.reader;
    if (cursor.segment != entry.segment_index) {
        if (const auto opened = reader.open(seg.path); !opened) {
            return std::unexpected(indexed_read_error(opened.error()));
        }
        if (reader.header().header_crc32 != seg.header.header_crc32 ||
            reader.segment_identity() != seg.identity ||
            transform_fingerprint(reader) != seg.transform_crc32) {
            return std::unexpected(core::DeviceError::IoError);
        }
        cursor.segment = entry.segment_index;
        cursor.next_offset = reader.header().header_size;
    }
    if (cursor.next_offset != entry.file_offset &&
        !reader.file_.seekg(static_cast<std::streamoff>(entry.file_offset))) {
        return std::unexpected(core::DeviceError::IoError);
    }

    core::SampleBatch batch;
    BlockHeader header{};
    const auto& file_header = reader.header();
    const bool raw = has_extended_capture_header(file_header.version) &&
                     file_header.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
    const size_t sample_bytes = raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample);
    const auto visit_slice = [&](const BlockHeader &block, size_t offset,
                                 std::span<const uint8_t> chunk) {
        if (block.points_per_channel != entry.points_per_channel) {
            return;
        }
        const size_t channel_bytes = block.points_per_channel * sample_bytes;
        size_t channel_start = 0;
        for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
            if (!(block.channel_mask & (1U << ch))) {
                continue;
            }
            const size_t start = channel_start;
            channel_start += channel_bytes;
            if (!(slice->channel_mask & (1U << ch))) {
                continue;
            }
            const size_t begin = std::max(start + slice->begin * sample_bytes, offset);
            const size_t end = std::min(start + slice->end * sample_bytes, offset + chunk.size());
            if (begin >= end) {
                continue;
            }
            auto& values = batch.channels[ch];
            if (values.empty()) {
                values.reserve(slice->end - slice->begin);
                if (raw) {
                    batch.transforms[ch] = reader.raw_transform(ch);
                }
            }
            for (size_t pos = begin; pos < end; pos += sample_bytes) {
                float value;
                if (raw) {
                    core::RawSample code;
                    std::memcpy(&code, chunk.data() + pos - offset, sizeof(code));
                    value = batch.transforms[ch].raw_to_physical(code);
                } else {
                    std::memcpy(&value, chunk.data() + pos - offset, sizeof(value));
                }
                values.push_back(value);
            }
        }
    };
    CaptureReader::PayloadVisitor visit_payload;
    // The decoder visits the payload synchronously, so it can borrow this callable.
    if (slice) {
        batch.channels.swap(cursor.slice_channels);
        visit_payload = std::cref(visit_slice);
    }
    const auto decoded = reader.decode_next_block(&batch, nullptr, !slice, &header, nullptr, visit_payload,
                                                  /*include_session_id=*/!slice);
    if (!decoded) {
        return std::unexpected(indexed_read_error(decoded.error()));
    }
    if (header.seq_id != sequence_at(block_index) ||
        header.timestamp_ns != entry.timestamp_ns ||
        header.points_per_channel != entry.points_per_channel ||
        header.flags != entry.flags ||
        header.block_crc32 != entry.block_crc32 ||
        header.trailing_adc_words != entry.trailing_adc_words ||
        header.physical_scan_width != entry.physical_scan_width) {
        return std::unexpected(core::DeviceError::IoError);
    }

    cursor.next_offset = entry.file_offset + sizeof(BlockHeader) + header.payload_bytes;
    batch.has_discontinuity = entry.gap_before;
    for (size_t ch = 0; ch < batch.channels.size(); ++ch) {
        if (!batch.raw_channels[ch].empty()) {
            core::convert_adc_to_physical(batch.raw_channels[ch],
                                          batch.transforms[ch],
                                          batch.channels[ch]);
        }
    }

    return batch;
}

std::expected<core::SampleBatch, core::DeviceError> IndexedCaptureReader::read_block(size_t block_index) {
    std::scoped_lock lock(mutex_);
    previous_window_.reset();
    if (block_index >= entries_.size()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    // Consulta no Cache LRU
    auto it = lru_map_.find(block_index);
    if (it != lru_map_.end()) {
        ++cache_hits_;
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
        return it->second->batch;
    }

    // Cache Miss -> Leitura em disco
    ++cache_misses_;
    DiskCursor cursor;
    auto disk_res = read_block_from_disk(block_index, cursor);
    if (!disk_res) {
        return disk_res;
    }

    // Mede tamanho em bytes do lote para o cache
    const auto batch_bytes = cached_batch_bytes(*disk_res);
    if (batch_bytes > cache_limit_bytes_) {
        return disk_res;
    }

    // Evicção LRU se exceder o teto de memória configurado
    while (current_cache_bytes_ > cache_limit_bytes_ - batch_bytes) {
        auto last = --lru_list_.end();
        current_cache_bytes_ -= last->approximate_bytes;
        lru_map_.erase(last->block_index);
        lru_list_.pop_back();
    }

    CacheNode node;
    node.block_index = block_index;
    node.batch = *disk_res;
    node.approximate_bytes = batch_bytes;

    lru_list_.push_front(std::move(node));
    lru_map_[block_index] = lru_list_.begin();
    current_cache_bytes_ += batch_bytes;

    return disk_res;
}

std::expected<core::SampleBatch, core::DeviceError> IndexedCaptureReader::read_window(
    uint64_t start_sample,
    uint64_t count,
    size_t max_display_points,
    std::vector<CaptureWindowSpan>* spans,
    uint8_t channel_mask
) {
    std::scoped_lock lock(mutex_);
    if (spans) {
        spans->clear();
    }
    const auto available = total_samples_per_channel();
    if (count == 0 || channel_mask == 0 || (spans && max_display_points) ||
        start_sample >= available || count > available - start_sample) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    auto start_block_opt = seek_by_sample_index(start_sample);
    if (!start_block_opt) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    size_t curr_block = *start_block_opt;
    const uint64_t end_sample = start_sample + count;
    const auto previous = std::exchange(previous_window_, std::nullopt);
    const bool sequential = previous && previous->end_sample == start_sample;

    core::SampleBatch result;
    result.source = core::SignalSource::RecordingReplay;
    result.time_quality = core::TimeQuality::Unknown;

    uint64_t samples_collected = 0;
    DiskCursor cursor;

    while (curr_block < entries_.size() && samples_collected < count) {
        const auto entry = block_metadata(curr_block);
        if (entry.global_sample_offset >= end_sample) {
            break;
        }

        const uint64_t block_start = entry.global_sample_offset;
        const uint64_t block_end = block_start + entry.points_per_channel;

        const size_t slice_begin = (start_sample > block_start) ? static_cast<size_t>(start_sample - block_start) : 0;
        const size_t slice_end = (end_sample < block_end) ? static_cast<size_t>(end_sample - block_start) : entry.points_per_channel;

        const auto& segment = segments_[entry.segment_index].header;
        constexpr size_t minimum_streamed_points = 16'384;
        const size_t physical_bytes = static_cast<size_t>(entry.points_per_channel) *
                                      segment.channel_count * sizeof(core::VoltageSample);
        const bool sparse_channels =
            (channel_mask & segment.active_channels_mask) != segment.active_channels_mask;
        const bool partial_block = slice_begin != 0 || slice_end != entry.points_per_channel;
        const bool large_partial_block = entry.points_per_channel >= minimum_streamed_points &&
            partial_block;
        const bool raw_block = has_extended_capture_header(segment.version) &&
            segment.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16);
        const bool exceeds_cache = physical_bytes > cache_limit_bytes_ &&
            (raw_block || sparse_channels || large_partial_block);

        // Leitura do bloco via cache interno
        auto it = lru_map_.find(curr_block);
        std::optional<core::SampleBatch> uncached;
        const core::SampleBatch* block;
        bool read_slice = false;
        if (it != lru_map_.end()) {
            ++cache_hits_;
            lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
            block = &it->second->batch;
        } else {
            ++cache_misses_;
            // Avoid converting and retaining a large Raw16 block for a small
            // selection on a random seek. Retain full blocks during local or
            // sequential access, when subsequent windows can reuse them.
            const size_t raw_bytes = physical_bytes / sizeof(core::VoltageSample) * sizeof(core::RawSample);
            const bool selective = raw_block && sparse_channels && partial_block &&
                raw_bytes > CaptureReader::verification_chunk_bytes;
            const bool same_block = previous && previous->last_block == curr_block;
            read_slice = exceeds_cache || (selective && !same_block && !sequential);
            const auto slice = read_slice
                ? std::optional(BlockSlice{slice_begin, slice_end, channel_mask}) : std::nullopt;
            auto disk_res = read_block_from_disk(curr_block, cursor, slice);
            if (!disk_res) {
                return disk_res;
            }
            const auto batch_bytes = cached_batch_bytes(*disk_res);
            if (read_slice || batch_bytes > cache_limit_bytes_) {
                uncached.emplace(std::move(*disk_res));
                block = &*uncached;
            } else {
                while (current_cache_bytes_ > cache_limit_bytes_ - batch_bytes) {
                    auto last = --lru_list_.end();
                    current_cache_bytes_ -= last->approximate_bytes;
                    lru_map_.erase(last->block_index);
                    lru_list_.pop_back();
                }
                lru_list_.push_front(CacheNode{curr_block, std::move(*disk_res), batch_bytes});
                lru_map_[curr_block] = lru_list_.begin();
                current_cache_bytes_ += batch_bytes;
                block = &lru_list_.front().batch;
            }
        }
        const auto& batch = *block;



        if (slice_end > slice_begin) {
            const size_t take = slice_end - slice_begin;
            const CaptureWindowSpan span{samples_collected, take, slice_begin, entry.timestamp_ns,
                                         entry.segment_index, batch.sample_rate_hz,
                                         segments_[entry.segment_index].header.active_channels_mask,
                                         slice_begin == 0 && entry.gap_before, batch.time_quality};
            if (samples_collected == 0) {
                result.sample_rate_hz = span.sample_rate_hz;
                // A v2 manifest verifies the same session UUID for every segment.
                result.session_id = read_slice ? cursor.reader.session_id_ : batch.session_id;
                if (take == count) {
                    result.time_quality = batch.time_quality;
                }
                result.host_timestamp_ns = span.estimated_host_time_ns(0);
                if (result.host_timestamp_ns) {
                    constexpr double NANOSECONDS_PER_SECOND = 1e9;
                    result.timestamp_seconds =
                        static_cast<double>(*result.host_timestamp_ns) / NANOSECONDS_PER_SECOND;
                }
            } else if (span.gap_before || result.sample_rate_hz != span.sample_rate_hz) {
                // The individual spans retain their rates for segmented analysis and export.
                result.sample_rate_hz = 0.0;
            }
            result.has_discontinuity |= span.gap_before;
            for (size_t ch = 0; ch < CAPTURE_CHANNEL_SLOTS; ++ch) {
                if (!(channel_mask & (1U << ch))) {
                    continue;
                }
                auto& channel = result.channels[ch];
                const auto& source = batch.channels[ch];
                if (!source.empty()) {
                    const auto unit = batch.transforms[ch].unit;
                    if (!channel.empty() && result.transforms[ch].unit != unit) {
                        if (spans) {
                            spans->clear();
                        }
                        return std::unexpected(core::DeviceError::NotSupported);
                    }
                    result.transforms[ch].unit = unit;
                    channel.resize(samples_collected, std::numeric_limits<float>::quiet_NaN());
                    const auto first = read_slice ? source.begin() : source.begin() + slice_begin;
                    channel.insert(channel.end(), first, first + take);
                } else if (!channel.empty()) {
                    channel.resize(samples_collected + take, std::numeric_limits<float>::quiet_NaN());
                }
                // Display windows join blocks in one trace. Break the line at
                // a discontinuity while keeping analysis/export windows intact.
                if (max_display_points > 0 && samples_collected > 0 && span.gap_before &&
                    !source.empty()) {
                    channel[samples_collected] = std::numeric_limits<float>::quiet_NaN();
                }
            }
            if (spans) {
                spans->push_back(span);
            }
            samples_collected += take;
        }
        if (read_slice && uncached) {
            uncached->channels.swap(cursor.slice_channels);
            for (auto &channel : cursor.slice_channels) {
                channel.clear();
            }
        }
        ++curr_block;
    }

    if (samples_collected != count) {
        return std::unexpected(core::DeviceError::IoError);
    }
    previous_window_ = PreviousWindow{.last_block = curr_block - 1, .end_sample = end_sample};

    if (max_display_points > 0 && samples_collected > max_display_points) {
        result.time_quality = core::TimeQuality::Unknown;
        for (auto& channel : result.channels) {
            if (!channel.empty()) {
                channel = dsp::decimate_min_max_envelope(channel, max_display_points);
            }
        }
    }

    return result;
}

void IndexedCaptureReader::set_cache_memory_limit(size_t max_bytes) noexcept {
    std::scoped_lock lock(mutex_);
    previous_window_.reset();
    cache_limit_bytes_ = max_bytes;
    while (current_cache_bytes_ > cache_limit_bytes_ && !lru_list_.empty()) {
        auto last = --lru_list_.end();
        current_cache_bytes_ -= last->approximate_bytes;
        lru_map_.erase(last->block_index);
        lru_list_.pop_back();
    }
}

size_t IndexedCaptureReader::cache_memory_bytes() const noexcept {
    std::scoped_lock lock(mutex_);
    return current_cache_bytes_;
}

} // namespace hantek::recording
