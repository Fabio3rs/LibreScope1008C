# Arquitetura de Exportação por Streaming de Sessões e Regiões (G19)

## 1. Visão Geral e Requisitos

A tarefa **G19** implementa o mecanismo de exportação assíncrona por streaming de gravações contínuas, sessões multi-segmentadas (`session_manifest.json`) e janelas/regiões selecionadas para formatos padrão da indústria e formatos legados proprietários.

Os principais requisitos do subsistema são:
1. **Consumo de Memória Estritamente Delimitado ($O(1)$):** Processamento em blocos com orçamento de streaming (padrão 4096 amostras por iteração), garantindo que a exportação de gravações de múltiplos gigabytes nunca estoure a RAM disponível.
2. **Suporte a Três Formatos Principais:**
   - **CSV com comentários LibreScope:** Cabeçalho descritivo estruturado (`# LibreScope1008C Export`), precisão configurável, referência temporal flexível (`RelativeSeconds`, `AbsoluteTimestamp`, `SampleIndex`) e coluna de descontinuidade (`Gap`).
   - **Legacy TSV / TXT (Scope.exe):** Estritamente compatível com o aplicativo Windows original em dois modos:
     - *Monocanal (.txt):* Cabeçalhos `#CHANNEL:CHx`, `#CLOCK=`, `#SIZE=`, `#PROBE=`, `#VOLTDIV=`, `#UNITS:V`.
     - *Multicanal (.tsv):* Cabeçalho de colunas `CH1\tCH2\t...` com valores separados por tabulação.
   - **AMR (HTK-DSO-AM):** Formato binário proprietário Hantek com cabeçalho UTF-16LE, número de canais, contagem de amostras, escalas analógicas min/max e arrays contíguos de floats IEEE-754.
3. **Seleção de Região e Máscara de Canais:** Exportação de fatias temporais específicas `[start_sample, start_sample + count)` e filtragem arbitrária de canais através de bitmask de 8 bits.
4. **Cancelamento Cooperativo e Estado Inequívoco de Arquivos Parciais:** Suporte a callback periódico de progresso e sinalizadores atômicos (`std::atomic<bool>`). Em caso de cancelamento ou falha de escrita/disco cheio, o arquivo parcial é removido imediatamente (padrão) ou preservado propositalmente (`keep_partial_on_error == true`), prevenindo arquivos corrompidos silenciosos.
5. **Caminhos Robustos com Espaços e Unicode:** Manipulação transparente via `std::filesystem::path` em Linux e Windows.
6. **Ferramenta de Linha de Comando (`librescope_export`):** Utilitário standalone completo com opções de configuração, barra visual de progresso e manipulação de sinais (SIGINT/SIGTERM).

---

## Publicação do destino

O exportador grava em um diretório temporário irmão do destino e publica o arquivo sem substituir um caminho existente. Isso protege a captura de entrada quando o caminho indicado para saída é um alias dela, inclusive se um concorrente criar a saída durante a exportação. A publicação usa a movimentação sem substituição no Windows e um link físico nas demais plataformas. Neste último caso, o sistema de arquivos precisa oferecer links físicos.

Com `keep_partial_on_error`, um conteúdo parcial pode ser publicado sob as mesmas regras de exclusividade. O retorno da exportação continua indicando falha ou cancelamento.

## Tempo e canais em sessões com múltiplos blocos

Um `file_path` relativo no manifesto é resolvido a partir da pasta do JSON. Quando `file_name` identifica um segmento nessa mesma pasta, esse arquivo tem prioridade e permite mover a sessão inteira.

Para abrir os trechos legíveis de uma sessão com segmentos danificados, execute `librescope_recovery --rebuild-manifest base.lsrec --skip-damaged` e salve a saída em um novo JSON ao lado dos segmentos. O manifesto lista os segmentos excluídos em `omitted_segments`. Se houver um segmento legível depois da perda, a primeira amostra dele recebe a marca de lacuna. Se a perda alcançar o fim, o CSV registra `TerminalGapAtSampleIndex`. Os segmentos originais ficam disponíveis para a recuperação individual de blocos.

O CSV usa spans alinhados aos blocos gravados. Cada span identifica posição na janela e no bloco, segmento, taxa efetiva, máscara e início de lacuna. A coluna `Gap` marca a primeira amostra após uma descontinuidade registrada, mesmo quando ela está no meio de um lote de exportação. Os canais presentes na região definem as colunas. Uma célula vazia indica canal ausente naquele trecho ou amostra sem valor finito.

`RelativeSeconds` começa em zero na primeira amostra da seleção e soma as durações das amostras registradas com a taxa de cada span, excluindo o tempo perdido nas lacunas. `AbsoluteTimestamp` combina o carimbo de host gravado com um deslocamento estimado pela taxa do bloco e escreve segundos com nove dígitos fracionários. O LSREC atual não codifica o domínio de relógio de cada carimbo. Os valores podem se sobrepor ou regredir, inclusive por atraso de transporte. `SampleIndex` identifica a posição lógica nas amostras armazenadas. Os comentários `StartSampleIndex` e `SelectedSamplesPerChannel` identificam o início e a extensão da seleção em qualquer modo temporal.

Quando a API desativa a coluna `Gap`, cada descontinuidade gera um comentário `GapBeforeSampleIndex` imediatamente antes da primeira linha após a lacuna. O comentário `TerminalGapAtSampleIndex` marca uma fronteira de segmento sem retomada no próprio segmento. Os índices nos comentários são relativos ao início da sessão.

TSV e AMR exigem taxa uniforme e valores finitos nos canais selecionados. Uma lacuna no início, no interior ou no fim da seleção invalida a exportação nesses formatos, assim como um canal ausente ou uma amostra sem valor finito. A política de arquivo parcial continua sendo aplicada.

O exportador headless aceita `--replay-cache-mib N` para definir o orçamento de cache de blocos. O padrão é 32 MiB e zero desativa o cache. O tamanho da janela por lote é controlado por `--chunk`.

## 2. Diagrama de Fluxo de Exportação

```mermaid
flowchart TD
    A["Entrada: .lsrec ou session_manifest.json"] --> B["IndexedCaptureReader"]
    B --> C["StreamingExporter::export_to_file()"]
    C --> D{"Formato Escolhido"}
    D -->|CSV| E["export_csv()"]
    D -->|Legacy TSV| F["export_tsv()"]
    D -->|AMR| G["export_amr()"]
    E --> H["Loop de Streaming (Chunks)"]
    F --> H
    G --> H
    H --> I["Leitura por Janela: reader.read_window()"]
    I --> J["Escrita Bounded em Disco (std::ofstream)"]
    J --> K{"Cancelamento / Erro?"}
    K -->|Sim| L["Limpeza: remove arquivo parcial"]
    K -->|Não| M["Progresso: progress_cb()"]
    M -->|Mais Amostras| H
    M -->|Concluído| N["Flush + Close + ExportSummary"]
```

---

## 3. Formato dos Arquivos Gerados

### 3.1. CSV com comentários

Configure o importador para ignorar as linhas iniciadas por `#` ao ler apenas os dados tabulares.

O exemplo mostra três amostras a partir da posição 128 de uma captura simulada de dois canais.

```csv
# LibreScope1008C Export
# Format: CSV RFC 4180
# InitialSampleRateHz: 200000.000
# StartSampleIndex: 128
# SelectedSamplesPerChannel: 3
# TimeReference: RelativeSeconds (from selection start, excluding gaps)
# Units: Volts
# ActiveChannels: CH1,CH2
Time_s,CH1_V,CH2_V,Gap
0.000000000,0.49927,5.00000,0
0.000005000,0.50312,5.00000,0
0.000010000,0.50697,5.00000,0
```

### 3.2. Scope.exe Legacy TXT (Monocanal)
```txt
#CHANNEL:CH1
#CLOCK=0.000020000
#SIZE=500
#PROBE=1
#VOLTDIV=1.0000
#UNITS:V

0.5000
0.5100
0.5200
```

### 3.3. Scope.exe Legacy TSV (Multicanal)
```tsv
CH1	CH2	CH3
0.5000	1.0000	1.5000
0.5100	1.0200	1.5300
```

---

## 4. Cobertura de Testes Automatizados

A suíte `tests/test_streaming_export.cpp` (`TestStreamingExport`) valida:
1. `test_csv_export_counts_and_values`: Validação numérica e de cabeçalho linha por linha no CSV.
2. `test_single_channel_legacy_tsv`: Validação dos cabeçalhos `#CHANNEL:CHx` e dados do formato Scope.exe.
3. `test_multichannel_legacy_tsv`: Validação de colunas tab-separated multicanal.
4. `test_amr_export_and_roundtrip`: Validação de round-trip exportando para AMR binário e relendo via `AmrParser`.
5. `test_region_selection_and_channel_mask`: Validação de fatiamento de offset e máscara de canais (ex: CH1 e CH3).
6. `test_cooperative_cancellation_and_partial_cleanup`: Cancelamento cooperativo com limpeza determinística de arquivo parcial.
7. `test_unicode_and_spaces_in_path`: Operação com diretórios e arquivos com espaços e acentuação UTF-8 no Windows.
8. `test_large_streaming_bounded_memory`: Streaming contínuo de 25.000 amostras com chunks de 512 amostras garantindo estabilidade e memória constante $O(1)$.
