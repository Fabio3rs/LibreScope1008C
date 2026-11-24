# Arquitetura de Integridade LSREC v2 e Encerramento Verificável (G14)

## 1. Visão Geral e Motivação

O formato de arquivo **LSREC** (*LibreScope Recording*) é o formato binário de streaming e datalogging do LibreScope1008C, projetado para suportar gravações longas (horas ou dias contínuos), taxas agregadas de até 2,4 MSa/s, baixa sobrecarga de CPU e garantia estrita de integridade dos dados coletados.

No marco **G14**, o formato foi evoluído para garantir **encerramento verificável e detecção determinística de anomalias**, respondendo aos seguintes desafios:
1. **Identificação de Sessões Incompletas vs. Completas:** Distinguir uma sessão que foi finalizada normalmente de uma gravação que foi interrompida prematuramente (por queda de energia, encerramento forçado do processo ou desconexão física), mesmo quando a interrupção ocorreu exatamente no limite final de um bloco de amostras.
2. **Proteção Integral de Metadados e Amostras:** Detecção imediata de corrupção ou adulteração de payloads, contagens de bloco, descontinuidades de sequência temporal ou inversão de relógio do host.
3. **Validação Estrita de Limites Pré-Alocação:** Imunidade contra *out-of-memory* (OOM) ou alocações gigantescas forçadas por arquivos forjados ou corrompidos.
4. **Recuperação Não Destrutiva com Preservação da Origem:** Capacidade de resgatar todo o prefixo íntegro de dados de gravações danificadas gerando um novo arquivo certificado sem alterar nenhum byte do arquivo original.
5. **Retrocompatibilidade com Versões Anteriores:** Suporte total à leitura de arquivos legados (V1 e V2 sem trailer), informando explicitamente ao usuário quais garantias a respectiva versão permite demonstrar.

---

## 2. Estrutura Binária do Arquivo LSREC

O arquivo LSREC possui estrutura append-only composta por três seções:

```
┌─────────────────────────────────────────────────────────────┐
│  Cabeçalho Fixo do Arquivo (CaptureFileHeader - 64 bytes)    │
│  - Magic: 'LSREC01\0' ou 'LSREC02\0'                        │
│  - Versão, sample_rate_hz, channel_mask, formato (raw/volts)│
│  - Taxas por canal, primeira sequência, ranges analógicos   │
│  - header_crc32 (CRC32 dos primeiros 60 bytes)              │
├─────────────────────────────────────────────────────────────┤
│  Bloco 0 (BlockHeader 36B + Payload N bytes)                │
│  - Marcador de sincronismo (0xAA55BEEF)                      │
│  - seq_id, host_timestamp_ns, points_per_channel            │
│  - flags (Gap, Overrun, Truncated, HardwareError)           │
│  - block_crc32 (CRC32 calculado sobre o payload)            │
├─────────────────────────────────────────────────────────────┤
│  Bloco 1 (BlockHeader 36B + Payload N bytes)                │
├─────────────────────────────────────────────────────────────┤
│  ...                                                        │
├─────────────────────────────────────────────────────────────┤
│  Bloco K (BlockHeader 36B + Payload N bytes)                │
├─────────────────────────────────────────────────────────────┤
│  Registro Final de Encerramento (Trailer - 64 bytes)         │
│  - Magic: 'LSEND01\0'                                       │
│  - Motivo do encerramento (ClosureReason)                   │
│  - Contagem total de blocos e amostras por canal            │
│  - Timestamp Unix de conclusão (ns)                         │
│  - trailer_crc32 (CRC32 dos primeiros 60 bytes do trailer)  │
└─────────────────────────────────────────────────────────────┘
```

---

## 3. Especificação do Registro Final de Encerramento (Completion Trailer)

O trailer possui exatamente 64 bytes empacotados (`#pragma pack(push, 1)`):

| Campo | Tipo | Tamanho | Offset | Descrição |
| :--- | :--- | :--- | :--- | :--- |
| `magic` | `uint8_t[8]` | 8 B | 0 | Assinatura ASCII fixa: `'L','S','E','N','D','0','1', 0` |
| `version` | `uint32_t` | 4 B | 8 | Versão da especificação do trailer (1) |
| `trailer_size` | `uint32_t` | 4 B | 12 | Tamanho total do trailer (64) |
| `closure_reason`| `uint32_t` | 4 B | 16 | Motivo do encerramento (`ClosureReason`) |
| `gaps_count` | `uint32_t` | 4 B | 20 | Total de lacunas/descontinuidades registradas |
| `total_blocks` | `uint64_t` | 8 B | 24 | Quantidade exata de blocos de dados gravados |
| `total_samples_per_channel` | `uint64_t` | 8 B | 32 | Total acumulado de amostras por canal ativo |
| `end_timestamp_ns` | `uint64_t` | 8 B | 40 | Timestamp Unix Epoch da conclusão em nanossegundos |
| `first_sequence`| `uint64_t` | 8 B | 48 | Sequência numérica do primeiro bloco |
| `overruns_count`| `uint32_t` | 4 B | 56 | Total de eventos de buffer overrun |
| `trailer_crc32` | `uint32_t` | 4 B | 60 | CRC32 (IEEE 802.3) calculado sobre os primeiros 60 bytes |

### 3.1 Motivos Formais de Encerramento (`ClosureReason`)
- `Normal` (0): Operador ou aplicação solicitou encerramento regular da gravação.
- `SingleCompleted` (1): Captura de disparo único finalizada com sucesso.
- `MaxSamplesReached` (2): Limite configurado de amostras ou duração atingido.
- `DiskSpaceLow` (3): Encerramento preventivo por orçamento ou esgotamento de disco.
- `DeviceDisconnected` (4): Equipamento USB desconectado pelo operador ou falha de barramento.
- `IoError` (5): Erro de I/O na escrita.
- `Recovered` (6): Arquivo reconstruído por ferramenta de recuperação a partir de dados resgatados.
- `Interrupted` (7): Sinal de encerramento abrupto (SIGINT / SIGTERM / abort).

---

## 4. Classificação Formal de Integridade

O leitor e a ferramenta de auditoria (`CaptureReader::audit_integrity()`) avaliam e classificam o arquivo em uma de quatro categorias estritas:

### 4.1 `Complete` (Completo)
- Cabeçalho válido e suportado com CRC32 verificado.
- Todos os blocos possuem marcador de sincronismo `0xAA55BEEF` e CRC32 do payload válido.
- Sequência monotônica contígua sem gaps não anunciados.
- Timestamps monotônicos sem inversão temporal.
- Registro final de encerramento (`LSEND01\0`) íntegro, com CRC32 do trailer verificado.
- Coincidência exata entre `trailer.total_blocks` e a contagem real de blocos presentes no arquivo.

### 4.2 `InterruptedRecoverable` (Interrompido Recuperável)
- O arquivo possui cabeçalho válido e todos os blocos até o ponto de interrupção possuem estrutura e CRC32 válidos.
- **Ausência do trailer de conclusão:** Mesmo que o arquivo termine perfeitamente alinhado na borda do último bloco de dados, a ausência do trailer indica que a gravação não foi encerrada de forma limpa pelo gravador.
- Todos os dados até o corte são 100% confiáveis e utilizáveis para análise e replay.

### 4.3 `Corrupted` (Corrompido)
- Divergência de CRC32 no cabeçalho, em qualquer bloco de dados ou no trailer.
- Truncamento parcial dentro de um bloco (cabeçalho de bloco incompleto ou payload com bytes faltantes).
- Remoção de blocos: se blocos foram removidos mantendo o trailer, a contagem de blocos do arquivo diverge de `trailer.total_blocks`.
- Inversão temporal detectada no relógio do host entre blocos sucessivos.
- Blocos corrompidos ou bytes espúrios não sincronizados.

### 4.4 `UnsupportedVersion` (Versão Não Suportada)
- Mágica de cabeçalho desconhecida ou campo `version` incompatível com os parsers disponíveis.

---

## 5. Garantias por Versão de Formato (Retrocompatibilidade)

| Versão | Mágica | Proteção por Bloco | Encerramento | Garantias Demonstráveis |
| :--- | :--- | :--- | :--- | :--- |
| **V1** | `LSREC01\0` | CRC32 no cabeçalho e payload | Ausente | Amostras válidas verificadas por bloco; ausência de encerramento demonstrável. |
| **V2 (legado)** | `LSREC02\0` | CRC32 estendido, ranges analógicos | Opcional | Metadados de taxa por canal e ranges analógicos verificados; recuperável. |
| **V2 (G14)** | `LSREC02\0` + `LSEND01` | CRC32 estendido + trailer 64B | Verificável | Integridade ponta a ponta; conferência de contagens de blocos e encerramento garantido. |

---

## 6. Ferramenta de Recuperação Não Destrutiva (`recover_capture`)

A função `recover_capture(input_path, output_path)` implementa o resgate seguro de dados:
1. **Preservação Estrita da Origem:** O arquivo de entrada `input_path` é aberto exclusivamente em modo de leitura binária (`std::ios::in`). Nenhum byte do arquivo original é modificado.
2. **Extração Resiliente de Blocos:** Utiliza varredura resiliente por marcadores `0xAA55BEEF`. Blocos danificados ou truncados são descartados e contabilizados; blocos válidos são copiados integralmente para `output_path`.
3. **Geração de Trailer de Conclusão:** O arquivo recuperado em `output_path` recebe um cabeçalho idêntico e é fechado com um `CaptureCompletionTrailer` formal (`ClosureReason::Recovered`), tornando-o classificado imediatamente como `Complete`.
4. **Relatório Estruturado:** Retorna `CaptureRecoveryReport` detalhando blocos recuperados, blocos descartados, contagem de amostras e integridade original vs. recuperada.
