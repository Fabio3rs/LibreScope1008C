# Durabilidade, Recuperação e Resiliência a Falhas de I/O (G17)

## 1. Visão Geral

O ecossistema do LibreScope 1008C foi projetado para operar em ambientes hostis de bancada eletrônica e diagnóstico veicular embarcado, onde interrupções não planejadas são frequentes:
- Desconexão física do cabo USB durante a aquisição.
- Queda de tensão da bateria veicular ou reinicialização abrupta do computador de bordo/Raspberry Pi.
- Encerramento forçado de processo pelo sistema operacional (`SIGKILL`, OOM killer ou fechamento repentino do terminal).
- Corrupção física de setores ou interrupção de escrita em pendrives e cartões SD.

A tarefa **G17** estabelece garantias estritas de durabilidade para os dados já descarregados, fornece o utilitário dedicado de diagnóstico e reparo `librescope_recovery`, e valida a resiliência do leitor e do pipeline através de um harness sistemático com 11 cenários de injeção de falhas.

---

## 2. Garantias Demonstráveis de Durabilidade

1. **Persistência Pós-Flush:**
   - Todo bloco que recebe confirmação de `CaptureWriter::flush()` foi entregue ao sistema operacional (`fflush`, page cache) e sobrevive integralmente se o processo for abortado sem executar `close()`. Isso não é `fsync`: numa queda de energia, só o que foi sincronizado (`--sync-on-close`, na rotação e no fechamento) tem persistência garantida pelo dispositivo, e mesmo assim depende do controlador de armazenamento respeitar o flush.
   - O arquivo resultante termina na borda exata do último bloco sincronizado e é classificado pelo auditor como `CaptureIntegrityStatus::InterruptedRecoverable`, permitindo leitura direta de 100% dos dados prévios sem perda de uma única amostra.
2. **Isolamento de Corrupção por Bloco:**
   - Como cada bloco append-only possui seu próprio sincronizador `0xAA55BEEF` e checksum CRC32 independente cobrindo o cabeçalho e o payload, a corrupção pontual de um bloco (bit flip ou dados corrompidos no disco) não inviabiliza a leitura dos blocos anteriores nem dos blocos posteriores.
   - O leitor resiliente descarta apenas o bloco defeituoso, registra a descontinuidade (`CaptureGap`) e continua decodificando o restante do arquivo.

3. **Sincronização em segundo plano na rotação (`--sync-on-close`):**
   - Ao rotacionar, o segmento fechado vai para uma thread própria, em ordem: `fsync` do segmento → manifesto temporário → `fsync` → publicação (`rename`) → `fsync` do diretório. No máximo dois segmentos aguardam; além disso, a rotação espera.
   - Uma falha nessa thread não é engolida: o próximo `write_batch`/`flush` retorna `IoError`, e o `close()` também. Desde a rodada 2 (02/12/2026), o manifesto publicado depois de uma falha pendente registra `closure_reason: IoError` e `final: false`. Antes, parar a gravação enquanto um sync falhava publicava `final: true` / `Normal`, embora o processo reportasse erro (regressão em `CaptureRotationTest.BackgroundSegmentSyncKeepsManifestOrderAndReportsFailure`).
   - Esse manifesto lista em `segments` apenas os segmentos com `fsync` confirmado. Os jobs rodam em ordem e param na primeira falha, então os confirmados formam um prefixo da sessão. Os segmentos fechados depois dele (inclusive o último, mesmo sincronizado em linha no `close()`) vão para `unconfirmed_segments`, e `trailing_omitted_segments` conta quantos são. O `IndexedCaptureReader` abre a sessão até o prefixo e marca uma lacuna terminal. Se o primeiro segmento falhar na sincronização, a sessão abre com zero amostras e a lacuna na posição zero. `total_segments`, `total_blocks` e `total_samples_per_channel` descrevem apenas o que está em `segments`.
   - A posse do caminho do manifesto só passa à sessão quando uma publicação foi confirmada. Na criação exclusiva, se um arquivo alheio aparecer no destino depois do `open()`, o checkpoint falha e o `close()` também não o substitui; antes, o simples enfileiramento do checkpoint liberava `replace` no fechamento.
   - CRC32 detecta corrupção acidental; não autentica o conteúdo.

---

## 3. Utilitário de Recuperação Não-Destrutiva (`librescope_recovery`)

O utilitário `librescope_recovery` (instalado em `build/librescope_recovery`) oferece comandos de auditoria e de reconstrução não-destrutiva:

### 3.1 Auditoria Formal de Integridade
```bash
librescope_recovery --audit captura_interrompida.lsrec
```
Saída detalhada no console:
```text
=== Relatorio de Auditoria LSREC ===
Arquivo: captura_interrompida.lsrec
Status de Integridade: InterruptedRecoverable
Versao do Formato: 2
Possui Trailer Formal: Nao
Motivo de Encerramento: Nenhum (Interrompido)
Blocos Validados: 450
Blocos Corrompidos/Truncados: 0
Amostras por Canal: 450000
Diagnostico: Arquivo sem trailer de encerramento formal, mas com blocos integros recuperaveis
Garantias: Versao 2: CRC32 por bloco e integridade estrutural verificada
```

### 3.2 Reconstrução Não-Destrutiva com Trailer Certificado
```bash
librescope_recovery captura_interrompida.lsrec captura_reparada.lsrec
```
- **Preservação da Origem:** O arquivo original é aberto estritamente em modo somente leitura; nenhum byte do arquivo fonte é alterado.
- **Reconstrução com Trailer:** Gera um arquivo de saída independente contendo exclusivamente os blocos com CRC32 validado e finaliza com o registro formal `CaptureCompletionTrailer` (`LSEND01\0`) assinalado com `ClosureReason::Recovered`.
- **Relatório Diagnóstico Quantitativo:**
  - Quantidade de blocos válidos recuperados.
  - Amostras totais recuperadas por canal ativo.
  - Quantidade de blocos descartados por corrupção.
  - Descontinuidades / lacunas de sequência detectadas.
  - Intervalo de tempo recuperado: timestamp inicial (ns), timestamp final (ns) e duração total em segundos.

---

## 4. Harness de Injeção de Falhas e Validação (`TestCaptureDurabilityAndFaults`)

A suíte de testes `tests/test_capture_durability_and_faults.cpp` submete o pipeline de armazenamento a 11 cenários de estresse e corrupção:

| Cenário de Falha Injetada | Mecanismo de Teste | Comportamento e Garantia Verificada |
|---|---|---|
| **1. Truncamento no meio de BlockHeader** | Arquivo truncado a 18 bytes do início do último cabeçalho de 36B. | O leitor detecta truncamento limpo sem crash; recupera 100% dos blocos anteriores e emite trailer reparado. |
| **2. Truncamento no meio de Payload** | Arquivo cortado no meio do payload de amostras. | Leitor detecta truncamento de payload sem memory leak; preserva blocos anteriores intactos. |
| **3. Truncamento na borda de bloco** | Arquivo sem trailer terminando na borda exata de um bloco completo. | Identificado como `InterruptedRecoverable`; recupera todos os blocos e gera trailer `ClosureReason::Recovered`. |
| **4. Inversão de 1 bit no payload (Bit Flip)** | 1 bit invertido via XOR no payload de um bloco intermediário. | Falha de CRC32 detectada com precisão; descarta apenas o bloco afetado, contabiliza gap e recupera os demais. |
| **5. Corrupção de Sync Marker** | Marcador `0xAA55BEEF` alterado para `0x00000000`. | Marcador inválido detectado sem travamento; o leitor resincroniza ou isola o erro. |
| **6. Trailer de encerramento corrompido** | Últimos 20 bytes do completion trailer corrompidos. | Rejeita trailer defeituoso, recupera todos os blocos íntegros de dados e emite novo trailer íntegro. |
| **7. Múltiplos blocos corrompidos alternados** | Blocos 1 e 4 corrompidos em uma sequência de 10 blocos. | Descarta exatamente os 2 blocos defeituosos e recupera os 8 blocos válidos restantes. |
| **8. Inversão temporal / Jitter de relógio** | Timestamp do bloco no passado. | Tratamento resiliente de timestamps sem overflow nem corrupção de estrutura. |
| **9. Durabilidade pós-flush (crash)** | Destruição do escritor sem `close()` após `flush()`. | 100% dos blocos que receberam flush são lidos pelo `CaptureReader` com amostras idênticas. |
| **10. Cabeçalho truncado (< 64B)** | Arquivo corrompido contendo apenas 8 bytes. | Rejeição imediata com erro descritivo limpo, sem buffer overflow. |
| **11. Relatório quantitativo e intervalo de tempo** | Auditoria e recuperação de arquivo completo. | Valida cálculo exato de `time_span_seconds`, `start_timestamp_ns` e `end_timestamp_ns`. |
### Sincronização da saída recuperada

Uma recuperação com blocos válidos sincroniza o arquivo temporário antes de publicar o destino exclusivo. A operação usa `_commit` no Windows e `fsync` no Linux. Após a publicação, o Linux também sincroniza o diretório de destino. Se a sincronização do arquivo falhar, o destino fica ausente. Se a sincronização do diretório falhar após a publicação, a operação reporta erro de E/S e preserva a saída completa para inspeção. A origem é aberta somente para leitura.
