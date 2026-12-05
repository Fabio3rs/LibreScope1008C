# Indexed Replay Architecture, LRU Cache and Window Navigation (G18)

## 1. Overview and Objectives

The task **G18** implements the efficient reading, indexing and playback mechanism for recordings in `.lsrec` format (V1 and V2 versions) and multi-segmented sessions structured via `session_manifest.json` (entered in G16).

The main challenge is to support files and continuous recording sessions whose dimensions greatly exceed the available physical RAM memory (e.g. 8 recordings hours with hundreds of megabytes or gigabytes of data), ensuring:
1. **Seek in logarithmic time ($O(\log N)$):** Localização instantânea de blocos e amostras tanto por timestamp (em nanossegundos) quanto por índice global de amostra ($T_{seek} < 5\text{ms}$, measured in ~0.022 µs no benchmark).
2. **RAM budget strictly delimited via LRU Cache:**Decoding on demand of blocks with automatic algorithm-based eviction *Least Recently Used*, keeping memory consumption restricted to the configured ceiling (standard 32 MB).
3. **General Vision / Mipmap of the Session without cost of RAM:**Construction of preliminary envelope of peaks [min, max] during the index scan, allowing you to plot the overall overview chart of the recording without loading the sample matrices of the blocks into memory.
4. **Window Reading with Envelope Decimation:** Support for continuous sample slices `[start_sample, start_sample + count)` interpolating adjacent blocks with peak-detect min/max decimation preserving transitions and narrow peaks (anti-aliasing).
5. **Transparency Multi-Segment:** Unified navigation via `session_manifest.json` manifests, allowing seinesless seek and replay between multiple segment files.

---

## 2. Class and Component Structure

### 2.1. `BlockIndexEntry`
Compact index input in memory for each disk-recorded block:
```cpp
struct BlockIndexEntry {
    size_t segment_index{0};          ///< Índice do segmento na sessão (0-based)
    uint64_t file_offset{0};          ///< Deslocamento do bloco no arquivo em bytes
    uint64_t seq_id{0};               ///< Número de sequência do bloco
    uint64_t timestamp_ns{0};         ///< Timestamp do bloco em nanossegundos
    uint64_t global_sample_offset{0}; ///< Índice global acumulado da 1ª amostra do bloco no canal
    uint32_t points_per_channel{0};   ///< Amostras por canal neste bloco
    uint32_t payload_bytes{0};        ///< Tamanho do payload de dados
    uint8_t channel_mask{0};          ///< Máscara de canais ativos
    uint8_t flags{0};                 ///< Flags de bloco (BlockFlags)
    std::array<float, 8> min_volts{}; ///< Mipmap preliminar: mínimo por canal para zoom rápido
    std::array<float, 8> max_volts{}; ///< Mipmap preliminar: máximo por canal para zoom rápido
};
```

### 2.2. `IndexedCaptureReader`
Located in `include/hantek/recording/indexed_capture_reader.hpp` and implemented in `src/recording/indexed_capture_reader.cpp`:
- **`open_file(path)`:** Opens and indexes a unique `.lsrec` file.
- **`open_session(manifest_path)`:**Opens all the segments described in a `session_manifest.json` manifesto, building a contiguous and unified index.
- **`seek_by_timestamp(uint64_t timestamp_ns)`:**Binary search with `std::upper_bound` in the monotonicly ordered block index vector by time.
- **`seek_by_sample_index(uint64_t sample_index)`:**Birious search in vector ordered by cumulative displacements of samples per channel.
- **`read_block(block_index)`:** Gets the requested block. In case of *Hate Cache*, it promotes the node forward of the list LRU. In case of *Miss Cache*, reads the file in the specific offset and stores it in the cache, dislodging old blocks if `current_cache_bytes_ > cache_limit_bytes_`.
- **`read_window(start_sample, count, max_display_points)`:**Reads the required sample range, concatenating adjacent blocks and applying `decimate_min_max_envelope` if the number of points requested exceeds the screen resolution.
- **`get_session_envelope(channel, out_min, out_max)`:** Extracts the consolidated channel envelope from the metadata of the zero-linked blocks called the cache and zero-allocations of sample buffers.

---

## 3. Verification and Testing

The test suite `tests/test_indexed_capture_replay.cpp` (`TestIndexedCaptureReplay`) validates 7 exhaustive scenarios:
1. `test_indexing_single_file`: Block count validation, sampling rate, mask and timestamps in single file.
2. `test_random_seek_latency`: 1000 random seeks measuring mean latency of 0.022 μs (meta < 5 ms).
3. `test_lru_cache_hit_and_eviction`: Checking for *miss* cache counters, *hit* cache, dislodging by the LRU algorithm, and strict adherence to the byte roof.
4. `test_session_envelope_overview_zero_load`: Generation of the global channel envelope with 0 readings in the LRU cache.
5. `test_windowed_read_and_decimation`: Sliced window reading with peak-detect decimation for screen budget.
6. `test_multi_segment_session_navigation`: Transparent navigation between multiple rotating segments from `session_manifest.json`.
7. `test_ram_ceiling_under_large_replay`: Memory consumption stability under random continuous readings in extensive dataset respecting the 32 MB ceiling.
