# Rotação de Captura, Manifesto de Sessão e Orçamento de Disco (G16)

## 1. Visão Geral

Gravações contínuas de longa duração (sessões de monitoramento de bancada ou diagnóstico automotivo em pista de 8h+) geram fluxos contínuos de dados binários que podem atingir dezenas de gigabytes. Manter toda a gravação em um único arquivo de tamanho arbitrário apresenta riscos operacionais graves:
- Dificuldade de transferência, visualização e arquivamento de arquivos de 20+ GB.
- Limitações de sistemas de arquivos legados (ex.: FAT32 em pendrives automotivos com teto de 4 GB por arquivo).
- Risco de perda total em caso de corrupção ou interrupção de escrita no sistema operacional.
- Esgotamento repentino de espaço em disco sem encerramento formal seguro.

A tarefa **G16** implementa o `RotatingCaptureWriter`: um particionador seguro e append-only de sessões multi-segmento com rotação automática, monitoramento ativo de espaço livre em disco e geração de manifesto de sessão (`captura.lsrec.manifest.json`).

---

## 2. Nomenclatura Sequencial Determinística

Para uma sessão com caminho base `captures/ensaio_ignicao.lsrec`, os segmentos gerados seguem a convenção determinística:

```
captures/
  ├── ensaio_ignicao_part0001.lsrec
  ├── ensaio_ignicao_part0002.lsrec
  ├── ensaio_ignicao_part0003.lsrec
  └── captura.lsrec.manifest.json
```

- Cada segmento é um arquivo `.lsrec` autônomo, completo e válido: possui seu próprio cabeçalho `CaptureFileHeader` (64 bytes), fluxo de blocos sincronizados por `0xAA55BEEF` (36 bytes cada) e registro final de conclusão `CaptureCompletionTrailer` (64 bytes, `LSEND01\0`).
- Caso a rotação não esteja configurada (`max_segment_bytes == nullopt` e `max_segment_duration == nullopt`), a escrita é direcionada diretamente para o arquivo base sem particionamento.

---

## 3. Políticas de Rotação (`RotationPolicy`)

```cpp
struct RotationPolicy {
    std::optional<uint64_t> max_segment_bytes = std::nullopt;            ///< Tamanho máximo de cada segmento (ex.: 500 MB)
    std::optional<std::chrono::seconds> max_segment_duration = std::nullopt; ///< Duração máxima de cada segmento (ex.: 3600 s)
    uint64_t min_disk_free_bytes = 100 * 1024 * 1024;                    ///< Mínimo de segurança de espaço livre (100 MB)
    bool enable_completion_trailer = true;                               ///< Emite trailer LSEND01 em todos os segmentos
};
```

1. **Rotação por Tamanho (`max_segment_bytes`):** Avalia os bytes efetivamente escritos pelo `CaptureWriter::telemetry().total_bytes()`. Ao atingir ou exceder o teto, fecha o segmento atual e abre o próximo com a sequência exata do lote subsequente.
2. **Rotação por Tempo (`max_segment_duration`):** Monitora a duração decorrida desde a abertura do segmento atual via `std::chrono::steady_clock`. Ao cruzar o tempo configurado, a virada de arquivo é executada imediatamente antes do próximo lote.

---

## 4. Continuidade Temporal e Integridade entre Segmentos

A virada de segmento é estritamente não-destrutiva e preserva a continuidade monotônica global:

$$\text{last\_sequence}(S_k) + 1 = \text{first\_sequence}(S_{k+1})$$

- O lote que aciona a rotação não é descartado: o segmento $S_k$ é fechado com seu trailer emitido, o segmento $S_{k+1}$ é aberto tendo `first_sequence = batch.sequence_id`, e o lote é imediatamente gravado no novo segmento.
- Leitores (`CaptureReader`) que percorrem a lista ordenada de segmentos recuperam a sequência contínua completa de amostras sem descontinuidades nem lacunas artificiais.

---

## 5. Orçamento e Parada Preventiva por Espaço em Disco (`min_disk_free_bytes`)

Para evitar falhas abruptas de escrita por disco cheio (que deixam arquivos inacabados no sistema operacional), o `RotatingCaptureWriter` realiza verificação contínua de espaço disponível:

1. Antes de iniciar qualquer segmento e a cada chamada de `write_batch`, consulta o espaço livre disponível na partição (`std::filesystem::space`).
2. Se `available_space < policy.min_disk_free_bytes` (padrão de 100 MB de margem de segurança):
   - O segmento ativo é fechado imediatamente com `ClosureReason::DiskSpaceLow`.
   - O trailer `LSEND01\0` é gravado atestando formalmente o motivo `DiskSpaceLow`.
   - O manifesto `captura.lsrec.manifest.json` é gravado com `closure_reason = "DiskSpaceLow"`.
   - A chamada retorna `DeviceError::BufferOverflow`, permitindo parada limpa de todo o pipeline de aquisição.
3. Na auditoria com `CaptureReader::audit_integrity()`, o arquivo é certificado como íntegro (`CaptureIntegrityStatus::Complete`) com encerramento `DiskSpaceLow`.

---

## 6. Especificação do Manifesto de Sessão (`captura.lsrec.manifest.json`)

O arquivo `captura.lsrec.manifest.json` é gravado no diretório pai da captura e consolida todos os metadados da gravação:

```json
{
  "manifest_version": 1,
  "base_file_path": "captures/ensaio_ignicao.lsrec",
  "sample_rate_hz": 50000.0,
  "channel_rate_hz": 50000.0,
  "channel_mask": 255,
  "sample_format": "Float32_Volts",
  "closure_reason": "Normal",
  "total_segments": 3,
  "total_blocks": "1500",
  "total_samples_per_channel": "300000",
  "segments": [
    {
      "index": 1,
      "file_name": "ensaio_ignicao_part0001.lsrec",
      "file_path": "captures/ensaio_ignicao_part0001.lsrec",
      "file_size_bytes": "524288000",
      "file_crc32": "0x4a8f91b2",
      "first_sequence": "0",
      "last_sequence": "499",
      "total_blocks": "500",
      "total_samples_per_channel": "100000",
      "start_timestamp_ns": "1732410000000000000",
      "end_timestamp_ns": "1732410600000000000",
      "closure_reason": "Normal"
    },
    ...
  ]
}
```

---

## 7. Suíte de Testes e Validação (`TestCaptureRotation`)

Registrada no CTest como `TestCaptureRotation`, com 5 baterias de testes:

| Teste | Descrição | Resultado |
|---|---|---|
| `test_rotation_by_size` | Limite de 8 KB por segmento força rotação contínua em múltiplos arquivos mantendo `total_blocks == 15` e sequência contínua. | **Passou** |
| `test_rotation_by_duration` | Limite de 1s de duração força rotação após intervalo temporal com contagens de blocos preservadas. | **Passou** |
| `test_manifest_generation_and_validation` | Valida schema do `captura.lsrec.manifest.json`, conferência de tamanhos e conferência byte a byte dos checksums CRC32 de cada segmento. | **Passou** |
| `test_low_disk_space_clean_stop` | Simulação com mock de disco esgotado (< 100 MB) encerra preventivamente com `ClosureReason::DiskSpaceLow` e trailer íntegro. | **Passou** |
| `test_adjacent_segments_data_continuity` | Leitura integral em múltiplos segmentos com `CaptureReader` confirma 100% das amostras na ordem exata sem gaps. | **Passou** |


## Checkpoints por gravação

O gravador gera `<nome-base>.manifest.json` ao lado dos segmentos. Após fechar cada segmento intermediário, publica atomicamente um checkpoint com `final: false` e os segmentos fechados. Ao fechar a sessão, publica a versão com `final: true` e a causa de encerramento. Falha na publicação retorna erro. O checkpoint anterior permanece disponível quando a nova versão não pode ser publicada.

O campo `final: true` descreve o encerramento da sessão. Quando a sincronização do diretório é solicitada e falha depois da publicação da versão final, o manifesto pode permanecer visível com `final: true` e a causa original do encerramento. Nesse caso, `close()` retorna `IoError` e a durabilidade do manifesto após uma queda de energia fica sem confirmação.

A abertura exclusiva recusa manifesto já existente, e a sessão só substitui o manifesto depois de ter publicado um com sucesso: um arquivo que surja no destino durante a gravação é preservado e a publicação reporta erro. Com `--sync-on-close`, `segments` lista apenas segmentos sincronizados; depois de uma falha de `fsync`, os demais segmentos fechados aparecem em `unconfirmed_segments` (ver `capture-durability-and-recovery.md`). Sessões com nomes-base distintos podem compartilhar um diretório. Um segmento ainda aberto no instante de uma interrupção pode estar ausente do último checkpoint. A descoberta desse segmento e a sincronização durável continuam em validação.

## Identidade de sessão no LSREC v5 e no manifesto v2 (C07)

Os manifestos v1 vinculam os arquivos por nome, ordem, sequência e CRC integral. A reconstrução ainda depende da seleção dos arquivos pelo operador. O timestamp de início pertence a cada segmento e pode mudar na rotação.

- O gravador rotativo gera um UUID por sessão e o preserva até o encerramento, inclusive após reabertura do transporte USB.
- O LSREC v5 acrescenta 24 bytes após o cabeçalho fixo e a extensão de transformação, quando presente. São 16 bytes de UUID, quatro de índice de segmento little-endian a partir de 1 e quatro de CRC32 little-endian sobre os 20 bytes anteriores. O leitor valida versão, tamanho, UUID e índice antes de expor o segmento ao replay.
- O manifesto v2 publica o mesmo UUID e o replay exige correspondência com todos os segmentos e seus índices. O replay continua aceitando manifestos v1 e legados sem campo de versão para capturas antigas.
- A reconstrução confere os índices com os nomes dos arquivos, marca lacunas e recusa múltiplos UUIDs para o mesmo caminho base. Se todos os segmentos encontrados forem legados, emite um manifesto v1.
- Verificar duas sessões com a mesma configuração e sequência inicial, substituindo um segmento e atualizando o CRC no manifesto. O replay deve rejeitar o UUID divergente. Verificar também índice duplicado, extensão corrompida, manifesto removido e leitura das versões anteriores.

O UUID identifica a origem comum dos segmentos. O CRC32 detecta corrupção acidental.
