# Reference Trace Architecture and RFC Interchange Format (G25)

## 1. Overview
The task **G25** implements the **Reference Curves (REF)** static and independent on LibreScope1008C, allowing to freeze data from any active channel, importar/exportar compatible binary files `.rfc` (Hantek Scope.exe) and load capture channels `.amr` as overlay reference.

## 2. Format Structure RFC
The original Handek Scope `.rfc` (Reference File) format stores a fixed 8 bytes header followed by a contiguous vector of 16 bits (ADC raw accounts):

```
+-------------------------------------------------------+
| Offset (bytes) | Tamanho | Descrição                  |
+-------------------------------------------------------+
| 0x00 - 0x03    | 4 bytes | num_points (uint32_t)      |
| 0x04 - 0x05    | 2 bytes | volt_div (uint16_t)        |
| 0x06 - 0x07    | 2 bytes | zero_pos = 2048 (uint16_t) |
| 0x08 - ...     | N * 2 B | samples (int16_t[N])       |
+-------------------------------------------------------+
```

### Conversion of scale and quantization

LibreScope reads the little-endian header and calculates the voltage in volts from `(amostra - zero_pos) × V/LSB` using the encoded track. For unknown track codes, the interface uses the nominal range of ±20 V. The rate can be reported on import. When it is empty, the time remains unknown.

Export converts mV and kV to volts and roundes the values for ADC counts into the selected range. The tip factor is already embedded in the physical samples. Exporting refuses values outside the range, gaps and different voltage quantities. To preserve the original unit, rate, acquisition data and gaps, save the LibreScope session with the reference curve.

The session saves the temporal quality of the captured reference, the original block timestamp in the host domain when available and the gap indication before the block. The gap duration is only recorded when known. The nanosecond fields are decimal strings to preserve the 64 bits. The reference curve axis continues relative to the beginning of the curve itself.

## 3. Decoupling and Independence of REF
1. **Time Rate and Base independence:** Static capture isolates the vector of samples and metadata (`sample_rate_hz`, `unit`, `statistics`). Time base or rate changes in live acquisition do not affect the reference curve.
2. **Independent Presentation:** Vertical gain (`refVoltDiv`) and offset (`refOffsetVolts`) are configurable regardless of the original capture channel.
3. **20 Complete Calculation Measurements:**All 20 automatic measurements of LibreScope1008C are calculated directly on the reference curve.
4. **Integration with Cursor System:** The cursor source selector accepts the source `9` (REF), allowing tracking cursors to interpolate values over the frozen reference.

## 4. Verification and Testing
The `test_reference_trace` test set validates:
- Channel capture with independent persistence against live batch changes.
- Full lifecycle: save/load RFC binary, exact file size calculation (`8 + 2*N` bytes).
- Treatment of corrupted or missing files with `std::unexpected` return.
- Importing references from `.amr` files.
- Cursor tracking and continuous interpolation over the REF curve.
- Reactive integration with `OscilloscopeController` and QML.
