# Traceable Calibration, Probe Attenuation, and Transducer Architecture (G13)

## Implementation of Linux flows

The [Hantek 1008C calibration plan](hantek-calibration-implementation-plan.md) details the internal routines, the 20 wizard steps and the acceptance criteria.

[Scope.exe and the USB reference capture](../reverse-engineering/uncertainties.md#thermal-autozero-and-calibration-by-menu) distinguishes zero volatile from persistent assisted calibration. The first delivery can cover zero volatile and take advantage of the current LSREC format. The amplitude calibration and writing on the device have their own validation criteria.

1. **Exclusive USB autozero.** In `UsbDevice`, reuse the Triggered handshake and read the 2 and 3 banks to get a private window, without starting the worker or publishing samples. In reference traffic, `F5` precedes `A0 08`, the opening of the eight channels and `A3 11`. For each physical range `A2` 1–3, `A4 01`, `C0` and `C2` arm and force the firing. After the ready state, the truncated mean of 500 samples per channel generates 24 zeros. Preserve the observed order and timing, including the trigger position. Use capture and cancellation time, respect keepalive, invalidate the cache of commands that calibration changes and confirm `F6` and restore the configuration on all outputs in which connection allows. If the status of the entries becomes uncertain, it requires re-opening or recovery confirmed before re-acquiring. Post 24 zeros together after validation. The tara and the presentation offset remain distinct properties of the electrical zero.
2. **Application and recording.**Resolve zero by device, physical channel, and track before opening the recorder. `UsbDevice::publish()` derives batch transformation into `ChannelTransform::from_config()`. `start_acquisition()` uses another nominal conversion to the DAC of trigger. `open_device()` in daemon fills the LSREC extension from the nominal setting before opening the USB. Make these three paths consume the same acquisition coefficients and test polarity and tip scale to avoid duplicate correction. Check the DAC threshold on a bench with the reverse transformation. Set the transformation during each segment Raw16 and fill `cal_zero` and `cal_gain` in the existing header. Old file readers continue using the fields stored or fallback already predicted by the reader. Reconnection, maintain the transformation of the segment if the identity and state of the device allows for the application of new data processing, add-up to the image.
3. **The thermal compensation.**The backend already reads E4/E6. Compare the readings with the temperature recorded in the last successful autozero, using monotonic clock for the 120 s range observed in the original. Confirm on Linux the effective size of the firmware response and behavior during heating. For the first delivery, postpone the adjustment during acquisition or recording. Compensation during a session requires coordinated pause, time limit, auditable discontinuity and new segment if the transformation changes. GND interrupts the external signal measurement.
4. **Attendive range assisted calibration.**Drift each point of the original procedure from a reference DC measured, with track, channel, zero and validation of the registered point. Reuse the daemon's USB connection and offer the same status and same operations for CLI and Qt, including progress, point repetition and cancellation. Store profile first in the host. Confirm the conversion by snippets with Int16 points, scale, rounding and degenerate cases. `AmplitudeCalibrationTable::amplitude_gain()` provides an auxiliary linear model; the original interpolates by snippet and the current LSREC header holds only one transformation in the same way. The nonlinear parity in Raw16 requires metadata that are reversed with the curve, in addition to its application in replay and export. The writing strategy in EEPROM is a separate operation, with exportable backup, explicit confirmation, verification of ACKs by option, byte-byte rereading and restoration test after partial failure. In DLL, the latest F9 package checks for a F1 return; this detail needs to be confirmed in the firmware before validating the physical recording.

**Validation.** Use `tests/usb/usb_replay_test.cpp` for the F5–F6 sequence, the 24 averages of the PCAP, ACK invalid, timeout, cancellation and restore failure; `tests/recording` for consistency between live data, replay, CSV, rotation and previous files; and `tests/presentation/local_service_test.cpp` for mutual deletion, status and cancellation of the operation. Physical acceptance is in Linux with libusb. Use grounded entries to zero, source DC measured in the three ranges for amplitude, and the square signal of 1 kHz to compare frequency, duty cycle and firing in CH1/CH8. Check repeatability, drift after heating and confirmation of the return to normal acquisition.

## 1. Overview

> **State in 28/11/2026.**In the USB backend, conversion of ADC counts to volts uses gain and offset **nominal**of the range (±400 mV, ±2.5 V or ±20 V in 4.096 codes).The B5/B6 and F7/F8/FA factory tables are read by `librescope_acqd --inspect-usb --calibration` only as a diagnosis and do not enter the conversion. Tips, transducers, tara and inversion are applied on this nominal value. No measurement is measured with an independent instrument. `--storage raw` recordings preserve the counts and allow to be converted when there is calibration. The pipeline below describes the data model; "stratable" refers to the profile record used, not a metrological calibration.


In LibreScope1008C, the transformation of raw analog samples (ADC 12 bits transmitted in 2 bytes or 8 bits depending on the mode) to real physical quantities follows a rigorous, deterministic and invertible pipeline.

The purpose of the calibration subsystem and tips (G13) is to ensure that all acquisition, triggering (trigger), oscilloscope display, automatic measurements, datalogging and export maintain complete metrological traceability.

```
       [ ADC Counts (Raw 12-bit / 8-bit) ]
                       │
                       ▼
       [ Subtração de Zero Offset (ADC) ]
                       │
                       ▼
    [ Multiplicação pelo Ganho de Calibração ]
                       │
                       ▼
     [ Conversão Tensão Nominal (V/LSB) ]
                       │
                       ▼
 [ Escalonamento da Ponta / Transdutor (Scale) ]
                       │
                       ▼
      [ Subtração do Tare / Zero de Usuário ]
                       │
                       ▼
       [ Inversão de Polaridade (se ativo) ]
                       │
                       ▼
           [ Grandeza Física Final ]
   (Tensão: V/kV, Corrente: A, Pressão: bar/psi/kPa)
```

---

## 2. Mathematic Transformation Model

### 2.1 Direct Transformation (Raw $\to$ Physics)

Given a gross value $R$ (`uint16_t` / ADC count):
$$V_{\text{core}} = (R - \text{zero\_offset\_adc}) \times \text{gain\_correction} \times V_{\text{per\_lsb}}$$

For tip / transducer with scale factor $S$ (unidades físicas por Volt do canal), tare de usuário $T$ e polaridade $P \in \{+1, -1\}$:
$$Y_{\text{phys}} = P \times \left( V_{\text{core}} \times S - T \right)$$

Onde:
- $\text{zero\_offset\_adc}$: Zero offset on ADC counts (obtained via factory EEPROM or autocalibration).
- $\text{gain\_correction}$: Adimensional gain correction factor (nominally 1.0).
- $V_{\text{per\_lsb}}$: Resolução analógica nominal da escala ativa do canal ($\text{Range} \times \frac{2}{4096}$).
- $S$: Point factor (`scale_factor`). Examples:
  - 1X voltage: $S = 1.0$
  - Tension 10X: $S = 10.0$
  - Atenuador automotivo HT-201 (20:1): $S = 20.0$
  - Alicate de corrente Hantek CC-65 (escala 10 mA/mV $\to$ 10 A/V): $S = 10.0$
  - Alicate CC-650 (escala 100 mA/mV $\to$ 100 A/V): $S = 100.0$
  - Secondary ignition sensor HT-25 (10.000:1 in kV): $S = 10.0\text{kV/V}$
- $T$: User Offset / Tare (e.g. DC offset zeroing in amperimetric claws at rest in the air).
- $P$: Inversão de polaridade ($-1.0$ se `inverted = true`, caso contrário $+1.0$).

### 2.2 Reverse Transformation ($\to$ Raw Physics)

The exact inverse transformation is critical to compute the ADC code of trigger threshold and cursor positions in hardware:

$$V_{\text{core}} = \frac{P \times Y_{\text{phys}} + T}{S}$$
$$R = \text{clamp}_{[0, 4095]}\left( \text{round}\left( \frac{V_{\text{core}}}{\text{gain\_correction} \times V_{\text{per\_lsb}}} + \text{zero\_offset\_adc} \right) \right)$$

For the trigger threshold transmitted in the control package (0xAB with 8 bits):
$$\text{level\_code} = \text{clamp}_{[0, 255]}\left( \frac{R}{16} \right)$$

---

## 3. Channel Inversion and Fire Invariance (Trigger)

When a channel is visually inverted (`inverted = true`), the waveform is mirrored in the horizontal axis ($V \mapsto -V$).
Therefore, the trigger semantics in the physical hardware must be adjusted to preserve the user's intention:
1. **Physic Trigger Level:** If the user selects $+5.0\text{ V}$ with the inverted channel, the analog signal that reaches the hardware trigger comparator needs to cross $-5.0\text{ V}$.
2. **Slope:**An event that looks like `Rising` ($\nearrow$) on the inverted screen corresponds to a slope `Falling` ($\searrow$) on the actual hardware.
The `transform_trigger(level, slope, profile)` function automatically applies this conversion to the USB 0xAB commands of Hantek 1008C.

---

## 4. Supported Tips and Transducers Catalog

| Identificador | Nome Comercial | Scale Factor | Physical Unit | Typical Application |
| :--- | :--- | :--- | :--- | :--- |
| `Voltage1X` | Direto 1:1 | 1.0 | V | Logical signals, sensors 0-5V |
| `Voltage10X` | Ponta Passiva 10:1 | 10.0 | V | Barramentos CAN, LIN, ripple |
| `Voltage20X` | Atenuador HT-201 20:1 | 20.0 | V | Primary ignition, injectors (up to 400V) |
| `Voltage100X` | High Voltage Tip 100:1 | 100.0 | V | Keyed fonts, inverters |
| `Voltage1000X` | High Voltage Tip 1000:1| 1000.0 | V | High voltage lines |
| `CurrentClamp_CC65_10mA` | Hantek CC-65 (1mV/10mA)| 10.0 A/V | A | Chain of injectors, fuel pumps |
| `CurrentClamp_CC65_100mA`| Hantek CC-65 (1mV/100mA)| 100.0 A/V | A | General automotive current |
| `CurrentClamp_CC650_100mA`| Hantek CC-650 (1mV/100mA)| 100.0 A/V | A | Start engine, light alternator |
| `CurrentClamp_CC650_1A` | Hantek CC-650 (1mV/1A) | 1000.0 A/V | A | Heavy starting currents (> 500 A) |
| `SecondaryIgnition_HT25` | Capacitive Clamp HT-25 | 10.0 kV/V | kV | Ignition secondary burning voltage |
| `Custom` | Personalizado | User-defined | V, A, bar, psi, kPa | Piezoelectric pressure and vacuum transducers |

---

## 5. Metrological Serialization and Traceability

Each `CalibrationProfile` has canonizable JSON format:
```json
{
  "profile_id": "CH1-RANGE_1V-HT201-20261124",
  "version": 1,
  "source": "Nominal",
  "channel": 0,
  "range": 2,
  "zero_offset_adc": 2048,
  "gain_correction": 1.0,
  "v_per_lsb": 0.00048828125,
  "user_zero_offset": 0.0,
  "inverted": false,
  "probe": {
    "type": "Voltage20X",
    "name": "HT-201 20:1 Attenuator",
    "scale_factor": 20.0,
    "user_offset": 0.0,
    "unit": "V",
    "description": "20:1 passive attenuator for primary ignition and injectors"
  }
}
```

### Non-destructive Reprocessing
Sample batches (`SampleBatch`) maintain raw data (`raw_data`), allowing the `reprocess_batch_with_profile()` function to alternate tips, apply tare or change the post-calibration profile without loss of resolution or need for data reacquisition.
