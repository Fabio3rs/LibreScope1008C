# Session and Settings Persistence and Migration (G32)

## 1. Overview and Context

In the original software of Hantek 1008C (`Scope.exe` v1.0.14), the configuration save was rudimentary and often dispersed in Windows `.ini` files or static sections within `.amr` files, without support for formal schema versioning, structural validation against corruption, or synchronization with external services.

The task **G32** of LibreScope1008C implements a robust, versioned and fault-tolerant architecture for saving and restoring complete oscilloscope sessions, analytical tools, reference curves, digital patterns and interface preferences in format JSON auditable.

## 2. Session Document Structure (`SessionDocument`)

The session document is represented by the structure `hantek::storage::SessionDocument` (`include/hantek/storage/session_document.hpp`), structured in the following sections:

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

## 3. Invariant Banking Security Critical: Generator Output

> **G32 Mandate Criteria:** *"Avoid automatically reactivating the output of the generator when restoring a session; recover the default and parameters, making the start action clear."*

When restoring a saved or transferred session between computers:
1. The application always sets `generator.running` to `false`.
2. Even if an adulterated or external JSON file contains `"running": true`, deserialization disables it and sends an explicit warning:
   `"Segurança de bancada: Saída do gerador foi desativada ao restaurar sessão; inicie manualmente."`
3. The digital standard (bitmask D0..D7 per point, `step_us` speed, score and track) is 100% recovered from the local model (`DigitalPatternModel`) and prepared in hardware/daemon via `uploadGeneratorPattern()`, but the output on the physical pins of the 12 pins remains turned off in high impedance until the operator explicitly press "Start Generator".

## 4. Failure, Migration and Gracious Degradation Tolerance

The `SessionDocument::from_json_string` function is designed to never release exceptions and ensure integrity status preservation:
1. **Legacy Documents without `schema_version`:** Automatically migrated to `schema_version = 1`, assuming default values for sections that did not exist in previous versions and issuing information notice.
2. **Future Version Documents (`schema_version > kCurrentSchemaVersion`):**Known fields are restored; unrecognized fields are ignored with advanced version warning.
3. **Incomplete or Absent Sections:**If a file contains only preferences or only channels, missing sections receive the default factory values (`SessionDocument::create_default()`) and the `warnings` vector documents each missing section.
4. **Validation and Clamping of Physical Limits:**
   - `volt_div <= 0` is fixed for `1.0 V/div`.
   - `channel` out of `0..7` is fixed for `0` (CH1).
   - `pre_trigger_percent` is clamped between `0%` and `100%`.
   - `grid_intensity` is clamped between `0.05` and `1.0`.
   - Generator `step_us` is clamped between `1.0 µs` and `30.0 s`.
5. **Syntically Corrupted Files:** If the file is invalid (JSON broken or non-object root), the function returns `success = false` with parser error message, and `OscilloscopeController`**does not change any internal variables**, preserving the instrument in a perfectly usable state.
6. **Disk Atomic Recording:** Save is performed by writing first on `${path}.tmp` and performing atomic `std::filesystem::rename`, preventing truncated files in case of abrupt closure.

## 5. Bidirectional Synchronization with Service and Interface

The Qt Quick app stores theme, grid style and intensity, grid and panel visibility and language in Qt user preferences. These values are loaded before the main window. Acquisition settings, references and generator continue in the session document.

When calling `OscilloscopeController::restoreSession(filePath)` or `OscilloscopeController::resetToDefaults()`:
1. All presentation members (`channels_`, `timebase_index_`, `trigger_*`, `fft_*`, `math_*`, `xy_*`, `latest_cursors_`, `latest_ref_`, `theme_`, `grid_style_`, `language_`) are updated atomically.
2. Qt Quick signals are fired (`channelConfigChanged`, `timebaseIndexChanged`, `triggerConfigChanged`, `fftResultUpdated`, `mathConfigChanged`, `xyConfigChanged`, `cursorConfigChanged`, `referenceChanged`, `generatorPatternChanged`, `generatorStateChanged`, `preferencesChanged`, `sessionFileChanged`, `sessionWarningsChanged`), while maintaining the UI em QML synchronised in real time.
3. If connected to the local service (`librescope_acqd`), the method dispatches a `configure` request via `configureServiceMask` to update channel mask, sampling rate and hardware mode in the IPC daemon.

## 6. Test and Validation Evidence

The `test_session_document` suite comprehensively covers the required 8 scenarios:
- `test_default_session`: 100% validation of the factory standard parameters.
- `test_roundtrip_serialization`: Total reliability of serialization and deserialization of all subsystems.
- `test_generator_safety_never_auto_starts`: Automatic generator activation lock proof.
- `test_schema_migration_and_compatibility`: Migration of legacy and future documents.
- `test_missing_and_partial_sections`: Clamping and soft fallback of partial sections.
- `test_corrupted_json_handling`: Gracious processing of damaged files without state mutation.
- `test_file_io_atomic_persistence`: Atomic disk recording and bit-a-bit recovery.
- `test_controller_session_integration`: Full integration with `OscilloscopeController`, `resetToDefaults()` and `getSessionSummary()`.

On Windows, `TestSessionDocument` has also passed with a child process that restores files by local URLs with Unicode and reserved characters. The test verifies acquisition and interface settings, recovery of generator parameters with the output off, reference rate of 2 kHz and reading the cursor before and within the gap.

The reference section may contain `acquisition` with gain, zero, nominal resolution, calibration offset, inversion and temporal deviation of the channel in nanoseconds. These fields describe the original acquisition. The restored curve uses the recorded physical samples, with time relative to the beginning of the reference. Previous sessions and imported references without these metadata remain readable.
