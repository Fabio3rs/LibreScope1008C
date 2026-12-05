# Signal Generator Backend and Service Architecture (G30)

## 1. Overview and Parity Goals

The task **G30** implements the complete control chain of the digital signal generator ($D_0 \dots D_7$) and standard editor of the Hantek 1008C through all layers of the system:
1. **Hardware/Protocolo USB (`UsbDevice`):**Coding and strict transmission of the USB commands audited in the original DLL (`HTNTLVDll.dll`) and USB (`captura1.pcapng` and `captura2.pcapng`), covering slot selection (`0xB7`), length (`0xBF`), data blocks (`0xB8`), timing (`0xB9`), output enable (`0xBB`) and reverse read query (`0xBA`).
2. **Simulation Layer (`SimulatedDevice`):**Full support for configuration, execution, interruption and reverse reading of memory patterns for offline tests without physical hardware dependency.
3. **Daemon Service Command (`librescope_acqd` / `Session`):**IPC operations on local sockets UNIX / Named Pipes Windows for remote generator control (`generator_configure`, `generator_start`, `generator_stop`, `generator_readback`), with strict state source tracking (`device_reported`, `inferred_confirmed`, `unknown`), state preservation and immediate invalidation in case of error, timeout or reconnection.
4. **Presentation Field (`OscilloscopeController`):**Reactive properties Qt/QML (`generatorRunning`, `generatorConfigured`, `generatorStateOrigin`, `generatorLastError`, `generatorHardwareReadbackSupported`) and methods `Q_INVOKABLE` integrated into simulation and service modes.

---

## 2. Audited Hardware Protocol and Sequencing USB

The communication flow with the Hantek 1008C microcontroller to the signal generator follows a synchronous state machine with mandatory confirmation of 1 byte (opcode echo) for each transaction:

```mermaid
sequenceDiagram
    participant Host as LibreScope Host (UsbDevice)
    participant HW as Hantek 1008C Hardware
    Note over Host,HW: 1. Configuração do Padrão (Upload)
    Host->>HW: [0xB7, 0x00] (Seleciona Slot 0)
    HW-->>Host: [0xB7] (ACK)
    Host->>HW: [0xBF, len_lo, len_hi] (Anuncia Comprimento N)
    HW-->>Host: [0xBF] (ACK)
    loop Para cada bloco de até 62 posições
        Host->>HW: [0xB8, chunk_id_1based, 62 bytes dados] (64B total)
        HW-->>Host: [0xB8] (ACK)
    end
    Host->>HW: [0xB9, mode, ticks_le32] (Temporização em µs)
    HW-->>Host: [0xB9] (ACK)
    Note over Host,HW: 2. Habilitação de Saída (Start)
    Host->>HW: [0xB7, 0x00] (Seleciona Slot 0)
    HW-->>Host: [0xB7] (ACK)
    Host->>HW: [0xBB, 0x08, 0x01] (Habilita 8 trilhas)
    HW-->>Host: [0xBB] (ACK)
    Note over Host,HW: 3. Interrupção de Saída (Stop)
    Host->>HW: [0xB7, 0x00] (Seleciona Slot 0)
    HW-->>Host: [0xB7] (ACK)
    Host->>HW: [0xBB, 0x08, 0x00] (Desabilita 8 trilhas)
    HW-->>Host: [0xBB] (ACK)
    Note over Host,HW: 4. Leitura Reversa da Tabela (Readback)
    Host->>HW: [0xB7, 0x00] (Seleciona Slot 0)
    HW-->>Host: [0xB7] (ACK)
    Host->>HW: [0xBA] (Solicita Bloco 1)
    HW-->>Host: [len_lo, len_hi, pos0..pos61] (64B)
    opt Se N > 62
        Host->>HW: [0xBA] (Solicita Bloco de Continuação)
        HW-->>Host: [pos62..pos125] (64B)
    end
```

### Timeout Details (`0xB9`):
- Se $t_{step} \ge 20\,\mu\text{s}$: Modo 1, cálculo de ticks: $\lfloor 24 \times t_{step} \rfloor$.
- Se $t_{step} < 20\,\mu\text{s}$: Modo 2, cálculo de ticks: $\max(0, \lfloor 12 \times t_{step} - \text{correction} \rfloor)$, onde $\text{correct} = 32.98$ for 8 trilhas.

---

## 3. Status Model and Origin Traceability

As required by the G30 acceptance criterion, the interface and service strictly distinguish the origin of each state:

| Origem (`state_origin`) | Significado | Transition Condition |
| :--- | :--- | :--- |
| `device_reported` | Confirmed directly by hardware reading (`0xBA`) | Operation `generator_readback` executed successfully against firmware. |
| `inferred_confirmed` | Inferred from the successful receipt of all command ACKs (`0xBF`, `0xB8`, `0xB9`, `0xBB`) | Success in upload operations (`configure`) or início/parada (`start`/`stop`). |
| `unknown` | Uncertain or unsecured state | Cold start, socket disconnection, transport timeout, transmission error, or reboot (`reconnect`). |

---

## 4. Structure of the IPC in Daemon (`librescope_acqd`)

The local daemon exposes four new JSON operations compatible with protocol v1:

1. **`generator_configure`:**
   - Request: `{"v": 1, "op": "generator_configure", "period_us": 40, "pattern": [255, 0, 255, 0, ...]}`
   - Answer: Status updated containing `"generator_configured": true`, `"generator_points": 40`, `"generator_period_us": 40`, `"generator_state_origin": "inferred_confirmed"`.
2. **`generator_start`:**
   - Request: `{"v": 1, "op": "generator_start"}`
   - Answer: Status updated containing `"generator_running": true`.
3. **`generator_stop`:**
   - Request: `{"v": 1, "op": "generator_stop"}`
   - Answer: Status updated containing `"generator_running": false`.
4. **`generator_readback`:**
   - Request: `{"v": 1, "op": "generator_readback"}`
   - Answer: `{"v": 1, "ok": true, "readback_supported": true, "readback_points": 40, "readback_pattern": [...], "generator_state_origin": "device_reported"}`.

In all `status` responses, the generator fields are consolidated in the main payload, allowing atomic synchronization in the graphical interface.

The daemon uses a idle device for the generator commands. When starting the acquisition, reconnecting or changing the source, it releases this device and invalidates the table configuration. A new activation requires configuration on the reopened device. While the acquisition is active, the daemon refuses the generator commands. While the generator is active, the daemon refuses to start the acquisition, reconnect, and change the source. Physical coexistence remains as separate test.

A transport failure when starting or stopping keeps the output as uncertain. As long as this state is present, the service accepts a new stop attempt and blocks the acquisition and other operations of the generator. An explicit stop attempt can reopen an error connection and send the disable command. Confirmation depends on the ACK of disabling and the electrical proof remains a bench measurement.

---

## 5. Auto Test Coverage (`test_generator_backend.cpp`)

The test suite `test_generator_backend` validates 7 independent scenarios:
1. `test_usb_generator_protocol_exchange`: Validates the exact sequence of USB `0xB7`, `0xBF`, `0xB8` (with correct zero fill) and `0xB9` using `MockTransport`.
2. `test_usb_generator_start_stop`: Validated `0xB7` and `0xBB` with enable (1) and disabling (0), confirming the alternation of `is_generator_running()`.
3. `test_usb_generator_readback`: Valid `0xBA` query and return pattern decoding.
4. `test_usb_generator_error_handling`: Validate invalid rejection of parameters (0, empty pattern, > 1440 pts), timeout/perda treatment of ACK and state invalidation at device closure.
5. `test_simulated_device_generator`: Validate full support in the simulation backend.
6. `test_controller_generator_simulation`: Validates reactive and invokable properties in `OscilloscopeController`.
7. `test_local_service_ipc_generator`: Valid JSON message exchange from end to end with the actual `librescope_acqd --serve` executable.
