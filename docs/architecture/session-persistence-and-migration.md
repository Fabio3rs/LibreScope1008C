# Persistência de Sessões, Configurações e Migração (G32)

## 1. Visão Geral e Contexto

No software original do Hantek 1008C (`Scope.exe` v1.0.14), o salvamento de configurações era rudimentar e frequentemente disperso em arquivos `.ini` do Windows ou seções estáticas dentro de arquivos `.amr`, sem suporte a versionamento formal de schema, validação estrutural contra corrupção, ou sincronização com serviços externos.

A tarefa **G32** do LibreScope1008C implementa uma arquitetura robusta, versionada e tolerante a falhas para salvamento e restauração completa de sessões de osciloscópio, ferramentas analíticas, curvas de referência, padrões digitais e preferências de interface, em formato JSON auditável.

## 2. Estrutura do Documento de Sessão (`SessionDocument`)

O documento de sessão é representado pela estrutura `hantek::storage::SessionDocument` (`include/hantek/storage/session_document.hpp`), estruturado nas seguintes seções:

```
SessionDocument (schema_version = 1, app_version = "1.0.0")
├── metadata: timestamp, session_name, notes
├── acquisition: device ("sim"|"usb"), mode ("triggered"|"roll"|"scan"), rate, timebase, channel_mask
├── trigger: channel (0..7), slope (Rising/Falling), level_volts, pre_trigger_percent, auto_trigger
├── channels[8]:
│   ├── active, volt_div, offset_volts, inverted, color
│   ├── range (Range_400mV, Range_2V5, Range_20V)
│   ├── probe (ProbeType, scale_factor, unit, user_offset)
│   └── calibration (profile_id, source, zero_offset_adc, gain_correction, v_per_lsb)
├── measurements: listas de medições ativas por canal (vpp, vrms, freq, vmax, vmin, etc.)
├── fft: enabled, channel, window (0..5), scale (Linear/dB), size (256..4096)
├── math: enabled, op (Add, Sub, Mul, Div, Invert), channel_a, channel_b, scalar_b, use_scalar_b
├── xy: enabled, channel_x, channel_y, deskew_seconds
├── cursors: mode (Off, Vertical, Horizontal, Crosshair, Tracking), source, coordinates (T1, T2, V1, V2)
├── reference: enabled, name, source_description, volt_div, offset_volts, unit, samples
├── generator: configured, running (= false), preset_name, step_us, point_count, track_count, pattern_bytes
└── preferences: theme ("dark"|"light"), grid_style ("full"|"cross"|"dots"), grid_intensity, language ("pt-BR"|"en-US")
```

## 3. Invariante Crítica de Segurança de Bancada: Saída do Gerador

> **Critério Mandatório G32:** *"Evite reativar automaticamente a saída do gerador ao restaurar uma sessão; recupere o padrão e os parâmetros, deixando clara a ação de iniciar."*

Ao restaurar uma sessão gravada ou transferida entre computadores:
1. `generator.running` é **forçado incondicionalmente a `false`**.
2. Mesmo que um arquivo JSON adulterado ou externo contenha `"running": true`, a desserialização o desativa e emite um aviso explícito:
   `"Segurança de bancada: Saída do gerador foi desativada ao restaurar sessão; inicie manualmente."`
3. O padrão digital (bitmask D0..D7 por ponto, velocidade `step_us`, contagem de pontos e trilhas) é 100% recuperado no modelo local (`DigitalPatternModel`) e preparado no hardware/daemon via `uploadGeneratorPattern()`, mas a saída nos pinos físicos do conector de 12 pinos permanece desligada em alta impedância até que o operador pressione explicitamente "Iniciar Gerador".

## 4. Tolerância a Falhas, Migração e Degradação Graciosa

A função `SessionDocument::from_json_string` foi desenhada para nunca lançar exceções e garantir preservação de estado íntegro:
1. **Documentos Legados sem `schema_version`:** Migrados automaticamente para `schema_version = 1`, assumindo valores padrão para seções que não existiam em versões prévias e emitindo aviso informativo.
2. **Documentos de Versões Futuras (`schema_version > kCurrentSchemaVersion`):** Campos conhecidos são restaurados; campos não reconhecidos são ignorados com aviso de versão avançada.
3. **Seções Incompletas ou Ausentes:** Se um arquivo contiver apenas preferências ou apenas canais, as seções faltantes recebem os valores padrão de fábrica (`SessionDocument::create_default()`) e o vetor `warnings` documenta cada seção ausente.
4. **Validação e Clamping de Limites Físicos:**
   - `volt_div <= 0` é corrigido para `1.0 V/div`.
   - `channel` de trigger fora de `0..7` é corrigido para `0` (CH1).
   - `pre_trigger_percent` é clampado entre `0%` e `100%`.
   - `grid_intensity` é clampado entre `0.05` e `1.0`.
   - `step_us` do gerador é clampado entre `1.0 µs` e `30.0 s`.
5. **Arquivos Sintaticamente Corrompidos:** Se o arquivo for inválido (JSON quebrado ou raiz não-objeto), a função retorna `success = false` com a mensagem de erro do parser, e o `OscilloscopeController` **não altera nenhuma variável interna**, preservando o instrumento em estado perfeitamente utilizável.
6. **Gravação Atômica em Disco:** O salvamento é realizado escrevendo primeiro em `${path}.tmp` e efetuando `std::filesystem::rename` atômico, prevenindo arquivos truncados em caso de encerramento abrupto.

## 5. Sincronização Bidirecional com o Serviço e Interface

O aplicativo Qt Quick guarda tema, estilo e intensidade da grade, visibilidade da grade e dos painéis e idioma nas preferências do usuário do Qt. Esses valores são carregados antes da janela principal. Configurações de aquisição, referências e gerador continuam no documento de sessão.

Ao chamar `OscilloscopeController::restoreSession(filePath)` ou `OscilloscopeController::resetToDefaults()`:
1. Todos os membros de apresentação (`channels_`, `timebase_index_`, `trigger_*`, `fft_*`, `math_*`, `xy_*`, `latest_cursors_`, `latest_ref_`, `theme_`, `grid_style_`, `language_`) são atualizados atomicamente.
2. Sinais Qt Quick são disparados (`channelConfigChanged`, `timebaseIndexChanged`, `triggerConfigChanged`, `fftResultUpdated`, `mathConfigChanged`, `xyConfigChanged`, `cursorConfigChanged`, `referenceChanged`, `generatorPatternChanged`, `generatorStateChanged`, `preferencesChanged`, `sessionFileChanged`, `sessionWarningsChanged`), mantendo a UI em QML sincronizada em tempo real.
3. Se conectado ao serviço local (`librescope_acqd`), o método despacha uma requisição `configure` via `configureServiceMask` para atualizar máscara de canais, taxa de amostragem e modo de hardware no daemon IPC.

## 6. Evidências de Teste e Validação

A suite `test_session_document` cobre exaustivamente os 8 cenários exigidos:
- `test_default_session`: Validação de 100% dos parâmetros padrão de fábrica.
- `test_roundtrip_serialization`: Fidelidade total de serialização e desserialização de todos os subsistemas.
- `test_generator_safety_never_auto_starts`: Comprovação de bloqueio da ativação automática do gerador.
- `test_schema_migration_and_compatibility`: Migração de documentos legados e futuros.
- `test_missing_and_partial_sections`: Clamping e fallback suave de seções parciais.
- `test_corrupted_json_handling`: Tratamento gracioso de arquivos danificados sem mutação de estado.
- `test_file_io_atomic_persistence`: Gravação atômica em disco e recuperação bit-a-bit.
- `test_controller_session_integration`: Integração completa com `OscilloscopeController`, `resetToDefaults()` e `getSessionSummary()`.

No Windows, `TestSessionDocument` também passou com um processo filho que restaura arquivos por URLs locais com Unicode e caracteres reservados. O teste verifica configurações de aquisição e interface, recuperação dos parâmetros do gerador com a saída desligada, taxa da referência de 2 kHz e a leitura do cursor antes e dentro da lacuna.

A seção de referência pode conter `acquisition` com ganho, zero, resolução nominal, offset de calibração, inversão e desvio temporal do canal em nanossegundos. Esses campos descrevem a aquisição original. A curva restaurada usa as amostras físicas gravadas, com tempo relativo ao início da referência. Sessões anteriores e referências importadas sem esses metadados continuam legíveis.
