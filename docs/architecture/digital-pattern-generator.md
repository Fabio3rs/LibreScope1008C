# Pattern Model and Digital Editor for D0–D7 (G29)

## 1. Overview
The task **G29** opens the **Marco M6 (Full digital generator)** delivering the unified digital standard model (`DigitalPatternModel`) and the editor of 8 trilhas (D0..D7) with support of 1 to 1.440 positions, bidirectional compatibility with binary file format `.squ` (2,926 bytes) of the original Hantek software, direct parameterization in Hertz, microseconds and RPM de 720°/360°, canonical library of automotive presets and preventive validation before any transmission USB.

---

## 2. Common Digital Standard Model (`DigitalPatternModel`)

### 2.1 Structure and Geometry
- **Channels / Digital Tracks:**8 independent logic outputs LVTTL (D0 to D7).
- **Extension of Table:** 1 to 1,440 points (standard 40 positions of the original editor, expandable to 1.440 positions).
- **Storage:**16 word vector bits, where the less significant byte stores the states of the D0..D7 tracks (bit 0 = D0, ..., bit 7 = D7), mirroring the internal memory of the original application (`Scope.exe`) and DLL `HTNTLVDll.dll`.

### 2.2 Time and Physical Greatness
The model dynamically converts between the different temporal representations:
1. **Step duration ($t_{pos}$ or `step_us`).** Time per position in microseconds, from $1.0\,\mu\text{s}$ to $30{,}000{,}000.0\,\mu\text{s}$.
2. **Repeat Frequency ($f_{pat}$):** Full pattern frequency in Hertz:
   $$f_{pat} = \frac{1.000.000}{t_{pos} \times N_{pontos}}$$
3. ** Automotive Rotation ($\text{RPM}$):**
   - **720° (4 Engine Time, 2 crankshaft spins):**
     $$\text{RPM}_{720} = \frac{120.000.000}{t_{pos} \times N_{pontos}} \iff t_{pos} = \frac{120.000.000}{N_{pontos} \times \text{RPM}}$$
   - **360° (1 turn crankshaft):**
     $$\text{RPM}_{360} = \frac{60.000.000}{t_{pos} \times N_{pontos}} \iff t_{pos} = \frac{60.000.000}{N_{pontos} \times \text{RPM}}$$

---

## 3. SQU file binary format (`SquFormat`)

Hantek `.squ` file format Scope.exe has strict structure of **2,926 bytes**:
- **0x00–0x0F (16 bytes):**Magic signature UTF-16LE `L"HTK-DSO\0"` (`48 00 54 00 4B 00 2D 00 44 00 53 00 4F 00 00 00`).
- **0x10–0x17 (8 bytes):**`double` little-endian with step speed in microseconds (`speed_us`).
- **0x18–0x19 (2 bytes):**`uint16_t` little-endian with track count (`num_tracks`, standard 8).
- **0x1A–0x1D (4 bytes):**`uint32_t` little-endian with the amount of active positions (`num_points`, 1 to 1.440).
- **0x1E–0x2D (16 bytes):**Bytes reserved zeros.
- **0x2E–0xB6D (2,880 bytes):**1.440 word table `uint16_t` in little-endian.

The implementation in `hantek::storage::SquFormat` performs the reading and recording ensuring validation of magic, size, track limits (3, 5, 8) and round-trip bit by bit with original files Handek.

---

## 4. Specialized Preset Library (G29)

### 4.1 Onda Quadrada (`make_square_wave`)
- Generates digital signals with configurable duty cycle (5% to 95%) and desired frequency in Hertz.
- D0 trail receives the main square wave; D1 track receives the additional counterphase output.

### 4.2 CKP 60-2 and CMP (`make_ckp_60_2`)
- Cover the full cycle of 4 times (720°, 2 crankshaft turns).
- Each lap has 60 tooth positions: 58 active teeth (50% duty level alto/baixo) followed by 2 missing teeth at continuous low level (PMS synchronism failure).
- **CKP x CMP Phase Correlation:**The D1 track emits the valve control signal (CMP) with reference pulse located at the specified angular lag (e.g. 90° after the crankshaft span), demonstrating the teeth count and intervals of the combustion cycle.

### 4.3 CKP 36-1 (`make_ckp_36_1`)
- Common pattern in automakers such as Ford and industrial motors.
- 36 tooth positions around: 35 active teeth followed by 1 missing tooth of synchronism.

### 4.4 Step Engine 4 Phases (`make_stepper_motor`)
Generates the logical switching sequences in the first 4 digital outputs D0..D3:
- **Full-Step (Full Pass, 4 steps):**Two windings energized simultaneously for maximum torque (`0011`, `0110`, `1100`, `1001`).
- **Wave-Drive (Wave, 4 steps):** One energized winding at a time for lower consumption (`0001`, `0010`, `0100`, `1000`).
- **Half-Step (Half-Step, 8 steps):**Alternance between 1 and 2 windings for double angular resolution (`0001`, `0011`, `0010`, `0110`, `0010`, `0011`, `0001`, `1001`).

---

## 5. Preparation for USB Protocol (G08 / G30)

The model encapsulates the generation of binary packages required by the Hantek 1008C STM32F103 firmware:
1. ** Length Command (`0xBF`):** `[0xBF, len_lo, len_hi]`.
2. **Standard Transfer (`0xB8`):**Block Fragmentation of 64 bytes (`[0xB8, chunk_idx, 62 bytes de dados]`).For 1,440 points, generates exactly 24 blocks ($23 \times 62 + 14 = 1.440$).
3. **Timer Configuration (`0xB9`):**`[0xB9, modo, ticks_32b_le]`.
   - Modo 1 ($t_{pos} \ge 20\,\mu\text{s}$): $\text{ticks} = 24 \times t_{pos}$.
   - 2 mode ($t_{pos} < 20\,\mu\text{s}$): $\text{ticks} = 12 \times t_{pos} - \text{correct}$.

---

## 6. Integration with Presentation (`OscilloscopeController`)

The controller exposes the properties and methods of `Q_INVOKABLE` for the Qt Quick visual editor:
- Propriedades reativas: `generatorRunning`, `generatorPointCount`, `generatorTrackCount`, `generatorStepUs`, `generatorFrequencyHz`, `generatorRpm`, `generatorPresetName`.
- Edit and control operations:
  - `loadGeneratorSqu(path)` e `saveGeneratorSqu(path)`
  - `applyGeneratorPreset(presetName)`
  - `setGeneratorPointCount(points)`, `setGeneratorStepUs(stepUs)`, `setGeneratorFrequency(freqHz)`, `setGeneratorRpm(rpm)`
  - `setGeneratorBit(point, track, high)`, `toggleGeneratorBit(point, track)`, `invertGeneratorTrack(track)`
  - `getGeneratorPointMask(point)`, `getGeneratorTrackSamples(track)`, `getGeneratorSummary()`

The Qt Quick editor opens and saves SQU, applies presets, sets the high or low level of a track in an inclusive range of points and changes the interval by point. The selection of the interval appears over the track in the previous one. The position in the controls starts at 1 and the tracks follow the D0–D7 numbering. Operations edit the local template shared with the session. The Control generator panel provides sending the table, reading to the editor, activation, and stopping. The activation asks for confirmation and uses the table already configured in the backend. The interface indicates when there is a pending request and displays the state informed by the backend. Confirmation differentiates the points of the table in the backend and the last range sent from the editor values. The displayed range comes from the configuration sent by the host.

In service mode, the boolean returned by the generator methods indicates that the request was accepted by the controller. `generatorRequestPending` remains active until the response or shutdown of the transport. Confirmation and error arrive by the generator status properties. Restore a session loads its table in the editor and uploading to the device requires an explicit request.

The preview uses a copy of the model updated by `generatorPatternChanged`. Scene Graph draws each transition at the corresponding table position, including single point pulses in 1.440 positions tables. Reading the cursors uses the default period displayed.

---

## 7. Automatic Tests

The `test_digital_pattern` suite (42/42 tests on CTest) validates:
1. Individual editing of bits, masks, pulses and resizing.
2. Frequency and rotation calculations in 720° and 360°.
3. Serialization and binary round-trip SQU files from 2,926 bytes.
4. Real supplier `.squ` file loading.
5. Standard CKP 60-2 and phase correlation with CMP.
6. Standard CKP 36-1.
7. 4 phase step motor sequences (Full, Wave, Half).
8. Formatting the USB protocol packages (`0xBF`, `0xB8`, `0xB9`).
9. Preventive rejection of illegal parameters.
10. Full integration with `OscilloscopeController`.
