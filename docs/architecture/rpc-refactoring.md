# Arquitetura: inventário e plano da refatoração do RPC

Revisão de partida: `4ea0ed18`, com as correções `cf373313`, `2fac0422` e `62eb47f3`.
Este documento é curto de propósito. Os resultados ficam nos commits, nos testes e em
[`ipc-benchmarks.md`](ipc-benchmarks.md).

## Inventário

### Responsabilidades concentradas

| Arquivo | Linhas | Responsabilidades misturadas |
|---|---:|---|
| `src/presentation/oscilloscope_controller.cpp` | 4.605 | Cliente IPC (QLocalSocket, fila `pending_`/`deferred_`, parse JSON de cerca de 350 linhas), simulador, replay LSREC/AMR/DRC/CSV, exportação, calibração, FFT, MATH, X–Y, cursores, referências, gerador, sessões, relatórios, histórico local |
| `src/service/local_server.cpp` | 1.089 | `Session`: validação de configuração, ciclo de vida do worker, gerador, consultas de histórico, montagem de preview e análise, serialização JSON e Base64, dispatch por string `op` |
| `tools/librescope_acqd.cpp` | 1.405 | CLI, ferramentas de inspeção e recuperação, e `run_acquisition` (dispositivo, gravação, rearme USB, publicação). O servidor chama `run_acquisition` montando um `argv` de strings |
| `qml/MainWindow.qml` | 1.483 | Layout principal, faixa de diagnóstico, controles de canal, trigger, aquisição, replay e telemetria |

### Dependências

```
QML ──► OscilloscopeController ──► (QLocalSocket, JSON) ──► local_server Session ──► run_acquisition(argv)
             │                                                     │                      │
             ├─► SimulatedDevice / replay / DSP (em processo)      └─► Preview, AcquisitionHistory
             └─► AcquisitionHistory local                                 ▲
                                                       RecordingQueue ◄───┘ (gravação independe do preview)
```

A gravação já é independente da GUI: `run_acquisition` encaminha cada lote à
`RecordingQueue` antes de publicar o preview, e o `Preview` descarta frames
em vez de bloquear.

### Usos de JSON

| Local | Finalidade | Decisão |
|---|---|---|
| `local_server.cpp` ↔ `oscilloscope_controller.cpp`, `test_local_service.cpp`, `test_generator_backend.cpp`, `test_service_shutdown.py` | RPC interno, amostras de preview (arrays JSON de números), janelas de análise (float32 em **Base64**), raw16 (arrays JSON) | **Remover**: substituir por RPC binário tipado |
| `ipc_limits.hpp` | Limite dimensionado para JSON+Base64 | Redimensionar para o payload binário |
| `rotating_capture_writer.cpp`, `indexed_capture_reader.cpp`, `librescope_recovery.cpp`, `librescope_export.cpp` | Manifesto `*.manifest.json` de sessões gravadas, lido por humanos e pelos scripts de auditoria (`tools/audit_soak_manifest.py`) | **Manter**: arquivo persistente legível, usado por ferramentas externas e com gravações existentes |
| `session_document.cpp`, `probe_profile.hpp`, `hantek_cli --import-set-vertical` | Documento de sessão e perfis de sonda salvos pelo usuário (editáveis) | **Manter**: configuração para edição humana |
| `librescope_acqd --inspect/--info`, `result.json`, `librescope_doctor --json` | Saída de CLI para humanos e agentes | **Manter**: interface externa pedida explicitamente |
| `oscilloscope_controller.cpp` (`get/applyChannelCalibrationProfile`) | Ponte QML↔perfil (json11 → texto → QJsonObject) | Manter (API QML); conversão secundária fora do caminho crítico |
| `report_generator.cpp` (PNG em Base64 no HTML) | Relatório HTML autocontido | **Manter**: interoperabilidade externa |

### Caminhos críticos (medidos em [`ipc-benchmarks.md`](ipc-benchmarks.md))

- **Cópias e alocações no servidor:** a cada `latest`, o servidor cria um `json11::Json` por amostra (8×512 de preview e 8×512 de posições), dizima de novo em vetores temporários e codifica até 8×65.536 floats em Base64.
- **Janelas de várias amostras:** são concatenadas em `combined` (uma cópia).
- **Cliente:** `QJsonDocument` converte cada número e decodifica Base64 para um `QByteArray` temporário antes do `memcpy`.
- **Polling:** o timer do controller pede `latest` a cada 50 ms (ou 150 ms em repouso), mesmo sem revisão nova. Em modo contínuo, o polling vazio custa cerca de 30% de CPU do daemon para entregar os mesmos 9 frames/s.
- **Bloqueio:** o mutex global da `Session` fica preso durante toda a serialização do `latest`. Um `status` de outro cliente espera o frame inteiro.
- **Estado duplicado:**
  - `service_config_` (QJsonObject) espelha a configuração confirmada da `Session`.
  - Estados de aquisição existem como strings (`state`, `acquisition_state`) e como `Preview::State`.
- **Caminho legado interno:** `Session` monta um `argv` de strings para chamar `run_acquisition`.

## Plano

1. **Núcleo RPC** `include/hantek/rpc`: codec, framing e dispatch, sem Qt. *(feito: `12501386`)*
2. **Contratos tipados** `include/hantek/service/rpc_contracts.hpp`:
   - um `Method` por operação atual;
   - `ServiceStatus` tipado;
   - `PreviewFrame` com cabeçalho tipado e blocos contíguos float32/u32;
   - páginas de histórico com raw16 em bloco.
3. **Servidor**:
   - `Session` passa a receber structs, e a validação vira tipos (enums e máscaras no lugar de strings);
   - transporte com frames e full-duplex: um leitor e um escritor por cliente, com fila de saída limitada;
   - assinatura de preview por notificação de revisão do `Preview`, com política "último frame vence" e taxa máxima por assinante;
   - comandos não esperam frames grandes, porque o frame de preview é serializado fora do mutex da sessão a partir do snapshot imutável.
4. **Cliente**: `AcquisitionClient` (Qt) extraído do controller, com:
   - requisições correlacionadas;
   - timeouts;
   - eventos `status` e `preview` como sinais;
   - fim do polling de `latest`.

   O controller passa a consumir structs.
5. **Migrar** `test_local_service`, `test_generator_backend` e `test_service_shutdown.py` (codec mínimo em Python).
6. **Remover** o RPC JSON (sem adaptador legado: todos os clientes são internos) e redimensionar `ipc_limits.hpp`.
7. **Benchmark comparativo** com a mesma carga.
8. **Extrair responsabilidades** do controller seguindo as fronteiras reais (cliente IPC, replay/exportação, gerador) e dividir `MainWindow.qml`.

O protocolo USB e o formato LSREC não mudam.
