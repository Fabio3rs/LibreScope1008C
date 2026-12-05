# Generator Bench Characterization and Local Replay (G31)

## Evidence available

Captures from the original application show the sending of a finite table by BF/B8, the timer configured by B9, and the state requested by BB. The largest table observed contains 1.440 positions, transmitted in 24 packages B8. The ACKs and the reading back check the protocol and contents of the table in the host. The memory location and the mechanism that updates the outputs are still open. See [study of protocol and catches](../reverse-engineering/generator.md).

The manual identifies eight D0–D7 digital outputs with LVTTL levels and distinguishes the digital connector from the compensation output of the test tip. The specimen pinning, the earth, the measured levels and the permissible load need to be identified before the test. The consolidation plan requires specific authorization to activate physical outputs, connect loads, and investigate persistence.

## Bench test

1. Register model, board review, firmware, driver, instrument and load. Identify the connector and ground in the specimen. Start with high impedance measurement input and confirm the levels before applying load.
2. With the output disabled, send a pattern with distinct markers per track and a unique tag per cycle. Correlate the bytes sent and read back when available.
3. Measure the order D0–D7, the high and low levels, the period, the duty cycle, the ascent and descent times, the skew between tracks and the jitter. Register measurement conditions and resolution. Separately check the intervals below, at and above 20 μs.
4. Simultaneously record the electrical signal and capture USB. Measure multiple cycles in a range without B8 with maintained power. Register the other observed commands, including possible pings. This allows you to distinguish repeat without continuous remand from a bus condition without traffic.
5. Confirm the instrument stop and hold the stamps of the BB command, ACK and the last transition. Any disconnection or persistence test requires own procedure and authorization.
6. Test electrical coexistence with acquisition and measurement sample integrity and timing of outputs. The current version of daemon requires access at separate times. The transactions observed in the original application are evidence of protocol activity.

## Aid from CLI

The command below sets up a table of 40 positions, requests activation, waits, asks for the stop and reads the table back after the stop has been confirmed.

```bash
hantek_cli --mode sim --generator --gen-preset square --gen-speed-us 50 --gen-suspend 0 --gen-readback
```

On an authorized bench, the `--mode usb` option selects Handek. `--gen-suspend` controls the wait before the stop. Watchdog USB continues to operate during the wait. CLI treats crash confirmation error, read failure, and table divergence as test failures. The range displayed by CLI is the setting sent by the host.

## Accepted State

G31 remains pending. Protocol evidence and host testing are available. Electric observation of D0–D7, power-held reproduction, behavior when stopping or losing communication, and physical coexistence still need instrumentation in the copy.
