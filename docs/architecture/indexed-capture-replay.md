# Arquitetura de Replay Indexado, Cache LRU e Navegação por Janela (G18)

## 1. Visão Geral e Objetivos

A tarefa **G18** implementa o mecanismo de leitura, indexação e reprodução eficiente para gravações em formato `.lsrec` (versões V1 e V2) e sessões multi-segmentadas estruturadas via `session_manifest.json` (introduzido em G16).

O principal desafio é suportar arquivos e sessões de gravação contínua cujas dimensões excedem largamente a memória RAM física disponível (por exemplo, gravações de 8 horas com centenas de megabytes ou gigabytes de dados), garantindo:
1. **Seek em tempo logarítmico ($O(\log N)$):** Localização instantânea de blocos e amostras tanto por timestamp (em nanossegundos) quanto por índice global de amostra ($T_{seek} < 5\text{ ms}$, medido em ~0.022 µs no benchmark).
2. **Orçamento de RAM estritamente delimitado via Cache LRU:** Descodificação sob demanda de blocos com evicção automática baseada em algoritmo *Least Recently Used*, mantendo o consumo de memória restrito ao teto configurado (padrão 32 MB).
3. **Visão Geral / Mipmap da Sessão sem Custo de RAM:** Construção de envelope preliminar de picos [min, max] durante o escaneamento do índice, permitindo traçar o gráfico global de visão geral da gravação sem carregar as matrizes de amostras dos blocos na memória.
4. **Leitura por Janela com Decimação de Envelope:** Suporte a leitura de fatias contínuas de amostras `[start_sample, start_sample + count)` interpolando blocos adjacentes com decimação peak-detect min/max preservando transições e picos estreitos (anti-aliasing).
5. **Transparência Multi-Segmento:** Navegação unificada através de manifestos `session_manifest.json`, permitindo seek e replay sem costuras entre múltiplos arquivos de segmento.

---

## 2. Estrutura de Classes e Componentes

### 2.1. `BlockIndexEntry`
Entrada compacta do índice na memória para cada bloco gravado em disco:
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
Localizado em `include/hantek/recording/indexed_capture_reader.hpp` e implementado em `src/recording/indexed_capture_reader.cpp`:
- **`open_file(path)`:** Abre e indexa um arquivo `.lsrec` único.
- **`open_session(manifest_path)`:** Abre todos os segmentos descritos em um manifesto `session_manifest.json`, construindo um índice contíguo e unificado.
- **`seek_by_timestamp(uint64_t timestamp_ns)`:** Busca binária com `std::upper_bound` no vetor de índices de blocos ordenados monotonicamente por tempo.
- **`seek_by_sample_index(uint64_t sample_index)`:** Busca binária no vetor ordenado por deslocamentos cumulativos de amostras por canal.
- **`read_block(block_index)`:** Obtém o bloco requisitado. Em caso de *Cache Hit*, promove o nó para a frente da lista LRU. Em caso de *Cache Miss*, lê do arquivo no offset específico e armazena no cache, desalojando blocos antigos se `current_cache_bytes_ > cache_limit_bytes_`.
- **`read_window(start_sample, count, max_display_points)`:** Lê o intervalo de amostras requerido, concatenando blocos adjacentes e aplicando `decimate_min_max_envelope` se o número de pontos solicitado exceder a resolução de tela.
- **`get_session_envelope(channel, out_min, out_max)`:** Extrai o envelope consolidado do canal a partir dos metadados dos blocos indexados com zero chamadas ao cache e zero alocações de buffers de amostras.

---

## 3. Verificação e Testes

A suíte de testes `tests/test_indexed_capture_replay.cpp` (`TestIndexedCaptureReplay`) valida 7 cenários exaustivos:
1. `test_indexing_single_file`: Validação de contagem de blocos, taxa de amostragem, máscara e timestamps em arquivo único.
2. `test_random_seek_latency`: 1000 seeks aleatórios medindo latência média de 0.022 µs (meta < 5 ms).
3. `test_lru_cache_hit_and_eviction`: Verificação de contadores de *cache miss*, *cache hit*, desalojamento pelo algoritmo LRU e aderência estrita ao teto de bytes.
4. `test_session_envelope_overview_zero_load`: Geração do envelope global de canal com 0 leituras no cache LRU.
5. `test_windowed_read_and_decimation`: Leitura de janela fatiada com decimação peak-detect para orçamento de tela.
6. `test_multi_segment_session_navigation`: Navegação transparente entre múltiplos segmentos rotacionados a partir de `session_manifest.json`.
7. `test_ram_ceiling_under_large_replay`: Estabilidade de consumo de memória sob leituras contínuas aleatórias em dataset extenso respeitando o teto de 32 MB.
