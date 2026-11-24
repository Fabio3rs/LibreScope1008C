#include "hantek/recording/indexed_capture_reader.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/dsp/decimation.hpp"
#include "vendor/json11/json11.hpp"

#include <algorithm>
#include <cstring>
#include <cmath>

namespace hantek::recording {

std::optional<uint64_t> CaptureWindowSpan::estimated_host_time_ns(uint64_t offset) const noexcept {
    if (offset >= sample_count || !std::isfinite(sample_rate_hz) || sample_rate_hz <= 0)
        return std::nullopt;
    const auto delta = std::round((static_cast<long double>(block_offset) + offset) *
                                  1'000'000'000.0L / sample_rate_hz);
    if (!(delta >= 0 && delta < 0x1p64L)) return std::nullopt;
    const auto ns = static_cast<uint64_t>(delta);
    if (ns > std::numeric_limits<uint64_t>::max() - block_timestamp_ns) return std::nullopt;
    return block_timestamp_ns + ns;
}

IndexedCaptureReader::IndexedCaptureReader() = default;

IndexedCaptureReader::~IndexedCaptureReader() {
    close();
}

IndexedCaptureReader::IndexedCaptureReader(IndexedCaptureReader&& other) noexcept {
    std::scoped_lock lock(mutex_, other.mutex_);
    is_open_ = other.is_open_;
    segments_ = std::move(other.segments_);
    entries_ = std::move(other.entries_);
    lru_list_ = std::move(other.lru_list_);
    lru_map_ = std::move(other.lru_map_);
    cache_limit_bytes_ = other.cache_limit_bytes_;
    current_cache_bytes_ = other.current_cache_bytes_;
    cache_hits_ = other.cache_hits_;
    cache_misses_ = other.cache_misses_;
    other.is_open_ = false;
}

IndexedCaptureReader& IndexedCaptureReader::operator=(IndexedCaptureReader&& other) noexcept {
    if (this == &other) return *this;
    std::scoped_lock lock(mutex_, other.mutex_);
    close();
    is_open_ = other.is_open_;
    segments_ = std::move(other.segments_);
    entries_ = std::move(other.entries_);
    lru_list_ = std::move(other.lru_list_);
    lru_map_ = std::move(other.lru_map_);
    cache_limit_bytes_ = other.cache_limit_bytes_;
    current_cache_bytes_ = other.current_cache_bytes_;
    cache_hits_ = other.cache_hits_;
    cache_misses_ = other.cache_misses_;
    other.is_open_ = false;
    return *this;
}

void IndexedCaptureReader::close() {
    std::lock_guard lock(mutex_);
    is_open_ = false;
    segments_.clear();
    entries_.clear();
    lru_list_.clear();
    lru_map_.clear();
    current_cache_bytes_ = 0;
    cache_hits_ = 0;
    cache_misses_ = 0;
}

bool IndexedCaptureReader::is_open() const noexcept {
    std::lock_guard lock(mutex_);
    return is_open_;
}

size_t IndexedCaptureReader::total_blocks() const noexcept {
    std::lock_guard lock(mutex_);
    return entries_.size();
}

uint64_t IndexedCaptureReader::total_samples_per_channel() const noexcept {
    std::lock_guard lock(mutex_);
    if (entries_.empty()) return 0;
    const auto& last = entries_.back();
    return last.global_sample_offset + last.points_per_channel;
}

double IndexedCaptureReader::sample_rate_hz() const noexcept {
    std::lock_guard lock(mutex_);
    if (segments_.empty()) return 0.0;
    const auto& h = segments_.front().header;
    if ((h.reserved_flags & HAS_CHANNEL_RATE) && h.channel_rate_hz > 0.0) {
        return h.channel_rate_hz;
    }
    return h.sample_rate_hz;
}

uint8_t IndexedCaptureReader::channel_mask() const noexcept {
    std::lock_guard lock(mutex_);
    if (segments_.empty()) return 0;
    return segments_.front().header.active_channels_mask;
}

uint8_t IndexedCaptureReader::channel_mask(uint64_t start, uint64_t count) const noexcept {
    std::lock_guard lock(mutex_);
    const auto first = seek_by_sample_index(start);
    if (!first || count == 0) return 0;
    uint8_t mask = 0;
    for (size_t i = *first; i < entries_.size(); ++i) {
        const auto& entry = entries_[i];
        if (entry.global_sample_offset >= start && entry.global_sample_offset - start >= count) break;
        if (entry.points_per_channel && entry.global_sample_offset + entry.points_per_channel > start)
            mask |= entry.channel_mask;
    }
    return mask;
}

uint64_t IndexedCaptureReader::start_timestamp_ns() const noexcept {
    std::lock_guard lock(mutex_);
    if (entries_.empty()) return 0;
    return entries_.front().timestamp_ns;
}

uint64_t IndexedCaptureReader::end_timestamp_ns() const noexcept {
    std::lock_guard lock(mutex_);
    if (entries_.empty()) return 0;
    return entries_.back().timestamp_ns;
}

double IndexedCaptureReader::total_duration_seconds() const noexcept {
    std::lock_guard lock(mutex_);
    if (entries_.size() < 2) return 0.0;
    const uint64_t start = entries_.front().timestamp_ns;
    const uint64_t end = entries_.back().timestamp_ns;
    if (end < start) return 0.0;
    return static_cast<double>(end - start) / 1e9;
}

std::expected<void, core::DeviceError> IndexedCaptureReader::open_file(const std::filesystem::path& file_path) {
    std::lock_guard lock(mutex_);
    close();

    uint64_t running_sample_offset = 0;
    auto res = index_segment_file(file_path, 0, running_sample_offset);
    if (!res) return res;

    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> IndexedCaptureReader::open_session(const std::filesystem::path& manifest_path) {
    std::lock_guard lock(mutex_);
    close();

    std::ifstream is(manifest_path);
    if (!is.good()) return std::unexpected(core::DeviceError::DeviceNotFound);

    std::string text((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    std::string err;
    auto json = json11::Json::parse(text, err);
    if (!err.empty()) return std::unexpected(core::DeviceError::InvalidParameter);

    auto segs_array = json["segments"].array_items();
    if (segs_array.empty()) return std::unexpected(core::DeviceError::InvalidParameter);

    uint64_t running_sample_offset = 0;
    for (size_t i = 0; i < segs_array.size(); ++i) {
        std::filesystem::path seg_path = segs_array[i]["file_path"].string_value();
        if (!std::filesystem::exists(seg_path) && manifest_path.has_parent_path()) {
            seg_path = manifest_path.parent_path() / segs_array[i]["file_name"].string_value();
        }
        auto res = index_segment_file(seg_path, i, running_sample_offset);
        if (!res) return res;
    }

    is_open_ = true;
    return {};
}

std::expected<void, core::DeviceError> IndexedCaptureReader::index_segment_file(
    const std::filesystem::path& path,
    size_t segment_idx,
    uint64_t& running_sample_offset
) {
    std::ifstream is(path, std::ios::binary);
    if (!is.good()) return std::unexpected(core::DeviceError::DeviceNotFound);

    CaptureFileHeader header{};
    is.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (is.gcount() != sizeof(header)) return std::unexpected(core::DeviceError::IoError);

    if (std::memcmp(header.magic.data(), CAPTURE_FILE_MAGIC.data(), 7) != 0 &&
        std::memcmp(header.magic.data(), CAPTURE_FILE_MAGIC_V2.data(), 7) != 0) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }

    const size_t first_entry_idx = entries_.size();
    const uint64_t start_sample = running_sample_offset;
    const bool is_raw = (header.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16));
    const size_t sample_bytes = is_raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample);

    std::vector<uint8_t> payload_buf;

    while (is.good()) {
        const uint64_t block_file_offset = static_cast<uint64_t>(is.tellg());
        BlockHeader b_hdr{};
        is.read(reinterpret_cast<char*>(&b_hdr), sizeof(b_hdr));
        if (is.gcount() != sizeof(b_hdr)) break;

        if (b_hdr.sync_marker != BLOCK_SYNC_MARKER) {
            if (std::memcmp(&b_hdr, CAPTURE_TRAILER_MAGIC.data(), 7) == 0) {
                // Trailer de conclusão alcançado com sucesso
                break;
            }
            // Bloco inválido ou fim de dados
            break;
        }

        BlockIndexEntry entry{};
        entry.segment_index = segment_idx;
        entry.file_offset = block_file_offset;
        entry.seq_id = b_hdr.seq_id;
        entry.timestamp_ns = b_hdr.timestamp_ns;
        entry.global_sample_offset = running_sample_offset;
        entry.points_per_channel = b_hdr.points_per_channel;
        entry.payload_bytes = b_hdr.payload_bytes;
        entry.channel_mask = b_hdr.channel_mask;
        entry.flags = b_hdr.flags;

        // Pré-calcula envelope min/max para o índice/mipmap
        for (size_t ch = 0; ch < 8; ++ch) {
            entry.min_volts[ch] = 0.0f;
            entry.max_volts[ch] = 0.0f;
        }

        if (b_hdr.payload_bytes > 0 && b_hdr.points_per_channel > 0) {
            payload_buf.resize(b_hdr.payload_bytes);
            is.read(reinterpret_cast<char*>(payload_buf.data()), b_hdr.payload_bytes);
            if (static_cast<uint32_t>(is.gcount()) != b_hdr.payload_bytes) break;

            const size_t ch_stride = b_hdr.points_per_channel * sample_bytes;
            const uint8_t* src = payload_buf.data();
            for (size_t ch = 0; ch < 8; ++ch) {
                if (!(b_hdr.channel_mask & (1u << ch))) continue;
                float mn = std::numeric_limits<float>::max();
                float mx = -std::numeric_limits<float>::max();

                if (is_raw) {
                    const auto transform = capture_raw_transform(header, ch);
                    const auto* raw_ptr = reinterpret_cast<const core::RawSample*>(src);
                    for (size_t i = 0; i < b_hdr.points_per_channel; ++i) {
                        const float v = transform.raw_to_physical(raw_ptr[i]);
                        mn = std::min(mn, v);
                        mx = std::max(mx, v);
                    }
                } else {
                    const auto* flt_ptr = reinterpret_cast<const float*>(src);
                    for (size_t i = 0; i < b_hdr.points_per_channel; ++i) {
                        mn = std::min(mn, flt_ptr[i]);
                        mx = std::max(mx, flt_ptr[i]);
                    }
                }
                entry.min_volts[ch] = (mn <= mx) ? mn : 0.0f;
                entry.max_volts[ch] = (mn <= mx) ? mx : 0.0f;
                src += ch_stride;
            }
        }

        running_sample_offset += b_hdr.points_per_channel;
        entries_.push_back(entry);
    }

    IndexedSegment seg;
    seg.index = segment_idx;
    seg.path = path;
    seg.header = header;
    seg.start_global_sample = start_sample;
    seg.total_samples_per_channel = running_sample_offset - start_sample;
    seg.first_entry_idx = first_entry_idx;
    seg.entry_count = entries_.size() - first_entry_idx;

    segments_.push_back(std::move(seg));
    return {};
}

std::optional<size_t> IndexedCaptureReader::seek_by_timestamp(uint64_t timestamp_ns) const {
    std::lock_guard lock(mutex_);
    if (entries_.empty()) return std::nullopt;

    auto it = std::upper_bound(entries_.begin(), entries_.end(), timestamp_ns,
        [](uint64_t val, const BlockIndexEntry& e) {
            return val < e.timestamp_ns;
        });

    if (it == entries_.begin()) return 0;
    return std::distance(entries_.begin(), it - 1);
}

std::optional<size_t> IndexedCaptureReader::seek_by_sample_index(uint64_t sample_index) const {
    std::lock_guard lock(mutex_);
    if (entries_.empty()) return std::nullopt;

    auto it = std::upper_bound(entries_.begin(), entries_.end(), sample_index,
        [](uint64_t val, const BlockIndexEntry& e) {
            return val < (e.global_sample_offset + e.points_per_channel);
        });

    if (it == entries_.end()) return entries_.size() - 1;
    return std::distance(entries_.begin(), it);
}

const BlockIndexEntry& IndexedCaptureReader::index_entry(size_t block_index) const {
    std::lock_guard lock(mutex_);
    return entries_.at(block_index);
}

void IndexedCaptureReader::get_session_envelope(size_t channel, std::vector<float>& out_min, std::vector<float>& out_max) const {
    std::lock_guard lock(mutex_);
    out_min.clear();
    out_max.clear();
    out_min.reserve(entries_.size());
    out_max.reserve(entries_.size());

    const size_t ch = std::min(channel, size_t{7});
    for (const auto& e : entries_) {
        out_min.push_back(e.min_volts[ch]);
        out_max.push_back(e.max_volts[ch]);
    }
}

std::expected<core::SampleBatch, core::DeviceError> IndexedCaptureReader::read_block_from_disk(const BlockIndexEntry& entry) {
    if (entry.segment_index >= segments_.size()) return std::unexpected(core::DeviceError::InvalidParameter);
    const auto& seg = segments_[entry.segment_index];

    std::ifstream is(seg.path, std::ios::binary);
    if (!is.good()) return std::unexpected(core::DeviceError::IoError);

    is.seekg(entry.file_offset, std::ios::beg);
    BlockHeader b_hdr{};
    is.read(reinterpret_cast<char*>(&b_hdr), sizeof(b_hdr));
    if (is.gcount() != sizeof(b_hdr) || b_hdr.sync_marker != BLOCK_SYNC_MARKER) {
        return std::unexpected(core::DeviceError::IoError);
    }

    std::vector<uint8_t> payload(b_hdr.payload_bytes);
    is.read(reinterpret_cast<char*>(payload.data()), b_hdr.payload_bytes);
    if (static_cast<uint32_t>(is.gcount()) != b_hdr.payload_bytes) {
        return std::unexpected(core::DeviceError::IoError);
    }

    core::SampleBatch batch;
    batch.sequence_id = b_hdr.seq_id;
    batch.timestamp_seconds = static_cast<double>(b_hdr.timestamp_ns) / 1e9;
    batch.host_timestamp_ns = b_hdr.timestamp_ns;
    batch.source = core::SignalSource::RecordingReplay;
    batch.time_quality = core::TimeQuality::Unknown;

    const auto& h = seg.header;
    const bool is_raw = (h.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16));
    const size_t sample_bytes = is_raw ? sizeof(core::RawSample) : sizeof(core::VoltageSample);
    const size_t ch_stride = b_hdr.points_per_channel * sample_bytes;
    const uint8_t* src = payload.data();

    batch.sample_rate_hz = (h.reserved_flags & HAS_CHANNEL_RATE) ? h.channel_rate_hz : h.sample_rate_hz;

    for (size_t ch = 0; ch < 8; ++ch) {
        if (!(b_hdr.channel_mask & (1u << ch))) continue;
        if (is_raw) {
            batch.raw_channels[ch].resize(b_hdr.points_per_channel);
            std::memcpy(batch.raw_channels[ch].data(), src, ch_stride);
            const auto transform = capture_raw_transform(h, ch);
            batch.transforms[ch] = transform;
            core::convert_adc_to_physical(batch.raw_channels[ch], transform, batch.channels[ch]);
        } else {
            batch.channels[ch].resize(b_hdr.points_per_channel);
            std::memcpy(batch.channels[ch].data(), src, ch_stride);
        }
        src += ch_stride;
    }

    return batch;
}

std::expected<core::SampleBatch, core::DeviceError> IndexedCaptureReader::read_block(size_t block_index) {
    std::lock_guard lock(mutex_);
    if (block_index >= entries_.size()) return std::unexpected(core::DeviceError::InvalidParameter);

    // Consulta no Cache LRU
    auto it = lru_map_.find(block_index);
    if (it != lru_map_.end()) {
        ++cache_hits_;
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
        return it->second->batch;
    }

    // Cache Miss -> Leitura em disco
    ++cache_misses_;
    auto disk_res = read_block_from_disk(entries_[block_index]);
    if (!disk_res) return disk_res;

    // Mede tamanho em bytes do lote para o cache
    size_t batch_bytes = sizeof(core::SampleBatch);
    for (size_t ch = 0; ch < 8; ++ch) {
        batch_bytes += disk_res->channels[ch].capacity() * sizeof(core::VoltageSample);
        batch_bytes += disk_res->raw_channels[ch].capacity() * sizeof(core::RawSample);
    }

    // Evicção LRU se exceder o teto de memória configurado
    while (current_cache_bytes_ + batch_bytes > cache_limit_bytes_ && !lru_list_.empty()) {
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

    return *disk_res;
}

std::expected<core::SampleBatch, core::DeviceError> IndexedCaptureReader::read_window(
    uint64_t start_sample,
    uint64_t count,
    size_t max_display_points,
    std::vector<CaptureWindowSpan>* spans
) {
    std::lock_guard lock(mutex_);
    if (spans) spans->clear();
    if (entries_.empty() || count == 0 || (spans && max_display_points) ||
        count > std::numeric_limits<uint64_t>::max() - start_sample) return std::unexpected(core::DeviceError::InvalidParameter);

    auto start_block_opt = seek_by_sample_index(start_sample);
    if (!start_block_opt) return std::unexpected(core::DeviceError::InvalidParameter);

    size_t curr_block = *start_block_opt;
    const uint64_t end_sample = start_sample + count;

    core::SampleBatch result;
    result.source = core::SignalSource::RecordingReplay;
    result.time_quality = core::TimeQuality::Unknown;

    uint64_t samples_collected = 0;

    while (curr_block < entries_.size() && samples_collected < count) {
        const auto& entry = entries_[curr_block];
        if (entry.global_sample_offset >= end_sample) break;

        // Leitura do bloco via cache interno
        auto it = lru_map_.find(curr_block);
        core::SampleBatch batch;
        if (it != lru_map_.end()) {
            ++cache_hits_;
            lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
            batch = it->second->batch;
        } else {
            ++cache_misses_;
            auto disk_res = read_block_from_disk(entry);
            if (!disk_res) return disk_res;
            batch = *disk_res;

            size_t batch_bytes = sizeof(core::SampleBatch);
            for (size_t ch = 0; ch < 8; ++ch) {
                batch_bytes += batch.channels[ch].capacity() * sizeof(core::VoltageSample);
                batch_bytes += batch.raw_channels[ch].capacity() * sizeof(core::RawSample);
            }
            while (current_cache_bytes_ + batch_bytes > cache_limit_bytes_ && !lru_list_.empty()) {
                auto last = --lru_list_.end();
                current_cache_bytes_ -= last->approximate_bytes;
                lru_map_.erase(last->block_index);
                lru_list_.pop_back();
            }
            CacheNode node{curr_block, batch, batch_bytes};
            lru_list_.push_front(std::move(node));
            lru_map_[curr_block] = lru_list_.begin();
            current_cache_bytes_ += batch_bytes;
        }

        const uint64_t block_start = entry.global_sample_offset;
        const uint64_t block_end = block_start + entry.points_per_channel;

        const size_t slice_begin = (start_sample > block_start) ? static_cast<size_t>(start_sample - block_start) : 0;
        const size_t slice_end = (end_sample < block_end) ? static_cast<size_t>(end_sample - block_start) : entry.points_per_channel;

        if (slice_end > slice_begin) {
            const size_t take = slice_end - slice_begin;
            const bool discontinuity = curr_block > 0 &&
                (entries_[curr_block - 1].seq_id + 1) != entry.seq_id;
            constexpr uint8_t gap_flags = Flag_GapDetected | Flag_BufferOverrun | Flag_Truncated | Flag_HardwareError;
            const CaptureWindowSpan span{samples_collected, take, slice_begin, entry.timestamp_ns,
                                         entry.segment_index, batch.sample_rate_hz, entry.channel_mask,
                                         slice_begin == 0 && (discontinuity || (entry.flags & gap_flags))};
            if (spans) spans->push_back(span);
            if (samples_collected == 0) {
                result.sample_rate_hz = span.sample_rate_hz;
                result.host_timestamp_ns = span.estimated_host_time_ns(0);
                if (result.host_timestamp_ns)
                    result.timestamp_seconds = static_cast<double>(*result.host_timestamp_ns) / 1e9;
            }
            for (size_t ch = 0; ch < 8; ++ch) {
                auto& channel = result.channels[ch];
                const auto& source = batch.channels[ch];
                if (!source.empty()) {
                    channel.resize(samples_collected, std::numeric_limits<float>::quiet_NaN());
                    channel.insert(channel.end(), source.begin() + slice_begin, source.begin() + slice_end);
                } else if (!channel.empty()) {
                    channel.resize(samples_collected + take, std::numeric_limits<float>::quiet_NaN());
                }
            }
            samples_collected += take;
        }
        ++curr_block;
    }

    if (samples_collected != count) return std::unexpected(core::DeviceError::IoError);

    if (max_display_points > 0 && samples_collected > max_display_points) {
        core::SampleBatch decimated = result;
        for (size_t ch = 0; ch < 8; ++ch) {
            if (!result.channels[ch].empty()) {
                decimated.channels[ch] = dsp::decimate_min_max_envelope(result.channels[ch], max_display_points);
            }
        }
        return decimated;
    }

    return result;
}

void IndexedCaptureReader::set_cache_memory_limit(size_t max_bytes) noexcept {
    std::lock_guard lock(mutex_);
    cache_limit_bytes_ = max_bytes;
    while (current_cache_bytes_ > cache_limit_bytes_ && !lru_list_.empty()) {
        auto last = --lru_list_.end();
        current_cache_bytes_ -= last->approximate_bytes;
        lru_map_.erase(last->block_index);
        lru_list_.pop_back();
    }
}

size_t IndexedCaptureReader::cache_memory_bytes() const noexcept {
    std::lock_guard lock(mutex_);
    return current_cache_bytes_;
}

} // namespace hantek::recording
