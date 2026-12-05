# Waveform File Formats (.amr)

The manual reference oscillogram library of Hantek 1008C contains 87 files in the `Auto/wfm/` folder with the `.amr` extension.

## 1. Binary Specification for Format AMR

The decompiled function in `Scope.exe` (`FUN_00402fa0` in `0x00402fa0`) implements the full format reader and validator:

### Header Layout (Header)

| Offset (bytes) | Tamanho | Type | Description |
| :--- | :--- | :--- | :--- |
| `0x00` | 20 bytes | `wchar_t[10]` (UTF-16LE) | Magic Signature: `L"HTK-DSO-AM"` (type 0) or `L"HTK-NEW-AM"` (type 1). |
| `0x14` | 2 bytes | `uint16_t` (little-endian) | Number of Channels recorded in the file (`num_channels`, e.g. 1, 2, 4, 8). |
| `0x16` | 4 bytes | `uint32_t` (little-endian) | Number of Points per channel (`num_points`, e.g. 1.467, 4.000, etc.). |

### Scale Metadata Table (Channel Scales)
Immediately after the header (offset `0x1A` / 26 bytes), there are `num_channels` records of 16 bytes:

| Campo | Tamanho | Type | Description |
| :--- | :--- | :--- | :--- |
| `d1` | 8 bytes | `double` (IEEE 754 float64) | Maximum channel voltage/top channel scale (e.g. `20.0` for 20V scale). |
| `d2` | 8 bytes | `double` (IEEE 754 float64) | Minimum voltage / lower channel scale (e.g. `-20.0` for -20V scale). |

### Sample Data Block (Sample Date)
After the scaling metadata, the sample blocks for each channel sequentially come:

1. **Standard Format (`HTK-DSO-AM` - 86 files from the original dataset):**
   - Each channel has `num_points` values in simple precision floating point: `float32_t` (4 bytes each).
   - Channel size: `num_points * 4` bytes.
   - Total file size formula:
     $$\text{Size} = 26 + (16 \times \text{num\_channels}) + (4 \times \text{num\_channels} \times \text{num\_points})$$
   - Example checked in `AM_ACTUATORS_CCSV.amr`:
     - 1 channel, 1,467 points.
     - Size: $26 + 16 + (1467 \times 4) = 5.910$ bytes (exact!).

2. **Compact / Gross format (`HTK-NEW-AM`):**
   - Each channel has `num_points` integer values of 16 bits (`uint16_t` / `int16_t`, 2 bytes each) corresponding to unscheduled ADC samples.
   - Channel size: `num_points * 2` bytes.
   - Total size formula:
     $$\text{Size} = 26 + (16 \times \text{num\_channels}) + (2 \times \text{num\_channels} \times \text{num\_points})$$

## 2. Special Cases Identified
- A single Chinese backup file (`AM_IGNITION_P_P - ¸±±¾.amr`) has `JWWD` header of 32 bytes of legacy proprietary format, identified and isolated from the main specification.
