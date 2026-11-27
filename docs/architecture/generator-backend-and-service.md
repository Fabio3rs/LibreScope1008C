# Arquitetura do Backend e Serviço do Gerador de Sinais (G30)

## 1. Visão Geral e Objetivos de Paridade

A tarefa **G30** implementa a cadeia de controle completa do gerador digital de sinais ($D_0 \dots D_7$) e editor de padrões do Hantek 1008C através de todas as camadas do sistema:
1. **Camada de Hardware/Protocolo USB (`UsbDevice`):** Codificação e transmissão estrita dos comandos USB auditados na DLL original (`HTNTLVDll.dll`) e nas capturas USB (`captura1.pcapng` e `captura2.pcapng`), cobrindo seleção de slot (`0xB7`), comprimento (`0xBF`), blocos de dados (`0xB8`), temporização (`0xB9`), habilitação de saída (`0xBB`) e consulta de leitura reversa (`0xBA`).
2. **Camada de Simulação (`SimulatedDevice`):** Suporte completo à configuração, execução, interrupção e leitura reversa de padrões em memória para testes offline sem dependência de hardware físico.
3. **Camada de Serviço Daemon (`librescope_acqd` / `Session`):** Operações IPC sobre soquetes locais UNIX / Named Pipes Windows para controle remoto do gerador (`generator_configure`, `generator_start`, `generator_stop`, `generator_readback`), com rastreamento estrito da origem do estado (`device_reported`, `inferred_confirmed`, `unknown`), preservação de estado e invalidação imediata em caso de erro, timeout ou reconexão.
4. **Camada de Apresentação (`OscilloscopeController`):** Propriedades reativas Qt/QML (`generatorRunning`, `generatorConfigured`, `generatorStateOrigin`, `generatorLastError`, `generatorHardwareReadbackSupported`) e métodos `Q_INVOKABLE` integrados aos modos de simulação e serviço.

---

## 2. Protocolo de Hardware Auditado e Sequenciamento USB

O fluxo de comunicação com o microcontrolador do Hantek 1008C para o gerador de sinais segue uma máquina de estados síncrona com confirmação obrigatória de 1 byte (eco do opcode) para cada transação:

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

### Detalhes de Temporização (`0xB9`):
- Se $t_{step} \ge 20\,\mu\text{s}$: Modo 1, cálculo de ticks: $\lfloor 24 \times t_{step} \rfloor$.
- Se $t_{step} < 20\,\mu\text{s}$: Modo 2, cálculo de ticks: $\max(0, \lfloor 12 \times t_{step} - \text{correção} \rfloor)$, onde $\text{correção} = 32.98$ para 8 trilhas.

---

## 3. Modelo de Estados e Rastreabilidade de Origem

Conforme exigido pelo critério de aceite G30, a interface e o serviço distinguem rigorosamente a origem de cada estado:

| Origem (`state_origin`) | Significado | Condição de Transição |
| :--- | :--- | :--- |
| `device_reported` | Confirmado diretamente por leitura de hardware (`0xBA`) | Operação `generator_readback` executada com sucesso contra o firmware. |
| `inferred_confirmed` | Inferido a partir do recebimento com sucesso de todos os ACKs de comando (`0xBF`, `0xB8`, `0xB9`, `0xBB`) | Sucesso nas operações de upload (`configure`) ou início/parada (`start`/`stop`). |
| `unknown` | Estado incerto ou não garantido | Início a frio, desconexão de soquete, timeout de transporte, erro de transmissão, ou reinicialização (`reconnect`). |

---

## 4. Estrutura do IPC no Daemon (`librescope_acqd`)

O daemon local expõe quatro novas operações JSON compatíveis com o protocolo v1:

1. **`generator_configure`:**
   - Requisição: `{"v": 1, "op": "generator_configure", "period_us": 40, "pattern": [255, 0, 255, 0, ...]}`
   - Resposta: Status atualizado contendo `"generator_configured": true`, `"generator_points": 40`, `"generator_period_us": 40`, `"generator_state_origin": "inferred_confirmed"`.
2. **`generator_start`:**
   - Requisição: `{"v": 1, "op": "generator_start"}`
   - Resposta: Status atualizado contendo `"generator_running": true`.
3. **`generator_stop`:**
   - Requisição: `{"v": 1, "op": "generator_stop"}`
   - Resposta: Status atualizado contendo `"generator_running": false`.
4. **`generator_readback`:**
   - Requisição: `{"v": 1, "op": "generator_readback"}`
   - Resposta: `{"v": 1, "ok": true, "readback_supported": true, "readback_points": 40, "readback_pattern": [...], "generator_state_origin": "device_reported"}`.

Em todas as respostas de `status`, os campos do gerador são consolidados no payload principal, permitindo sincronização atômica na interface gráfica.

O daemon usa um dispositivo ocioso para os comandos do gerador. Ao iniciar a aquisição, reconectar ou mudar de fonte, ele libera esse dispositivo e invalida a configuração da tabela. Uma nova ativação exige configuração no dispositivo reaberto. Enquanto a aquisição está ativa, o daemon recusa comandos do gerador. Enquanto o gerador consta como ativo, o daemon recusa iniciar a aquisição, reconectar e trocar de fonte. A coexistência física permanece como ensaio separado.

Uma falha de transporte ao iniciar ou parar mantém a saída como incerta. Enquanto esse estado estiver presente, o serviço aceita uma nova tentativa de parada e bloqueia a aquisição e as demais operações do gerador. Uma tentativa explícita de parada pode reabrir uma conexão com erro e enviar o comando de desabilitação. A confirmação depende do ACK de desabilitação e a comprovação elétrica continua sendo uma medição de bancada.

---

## 5. Cobertura de Testes Automatizados (`test_generator_backend.cpp`)

A suíte de testes `test_generator_backend` valida 7 cenários independentes:
1. `test_usb_generator_protocol_exchange`: Valida a sequência exata de pacotes USB `0xB7`, `0xBF`, `0xB8` (com preenchimento zero correto) e `0xB9` usando `MockTransport`.
2. `test_usb_generator_start_stop`: Valida envio de `0xB7` e `0xBB` com habilitação (1) e desabilitação (0), confirmando a alternância de `is_generator_running()`.
3. `test_usb_generator_readback`: Valida consulta `0xBA` e decodificação do padrão de retorno.
4. `test_usb_generator_error_handling`: Valida rejeição de parâmetros inválidos (período 0, padrão vazio, > 1440 pts), tratamento de timeout/perda de ACK e invalidação de estado no fechamento do dispositivo.
5. `test_simulated_device_generator`: Valida suporte completo no backend de simulação.
6. `test_controller_generator_simulation`: Valida propriedades reativas e invokables no `OscilloscopeController`.
7. `test_local_service_ipc_generator`: Valida troca de mensagens JSON de ponta a ponta com o executável real `librescope_acqd --serve`.
