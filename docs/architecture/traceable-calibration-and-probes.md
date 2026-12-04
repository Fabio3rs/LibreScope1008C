# Arquitetura de Calibração Rastreável, Atenuação de Pontas e Transdutores (G13)

## Implementação dos fluxos no Linux

O [plano de calibração do Hantek 1008C](hantek-calibration-implementation-plan.md) detalha as rotinas internas, as 20 etapas do assistente e os critérios de aceite.

O [Scope.exe e a captura USB de referência](../reverse-engineering/uncertainties.md#autozero-térmico-e-calibração-pelo-menu) distinguem o zero volátil da calibração assistida persistente. A primeira entrega pode cobrir o zero volátil e aproveitar o formato LSREC atual. A calibração de amplitude e a escrita no aparelho têm critérios de validação próprios.

1. **Autozero USB exclusivo.** Em `UsbDevice`, reaproveitar o handshake Triggered e a leitura dos bancos 2 e 3 para obter uma janela privada, sem iniciar o worker nem publicar amostras. No tráfego de referência, `F5` precede `A0 08`, a abertura dos oito canais e `A3 11`. Para cada faixa física `A2` 1–3, `A4 01`, `C0` e `C2` armam e forçam o disparo. Após o estado pronto, a média truncada de 500 amostras por canal gera 24 zeros. Preservar a ordem e a temporização observadas, incluindo a posição do trigger. Usar prazo de captura e cancelamento, respeitar o keepalive, invalidar o cache dos comandos que a calibração altera e confirmar `F6` e a restauração da configuração em todas as saídas em que a conexão permita. Se o estado das entradas ficar incerto, exigir reabertura ou recuperação confirmada antes de voltar a adquirir. Publicar os 24 zeros juntos depois da validação. A tara e o offset de apresentação continuam sendo propriedades distintas do zero elétrico.
2. **Aplicação e gravação.** Resolver o zero por aparelho, canal físico e faixa antes de abrir o gravador. `UsbDevice::publish()` deriva a transformação do lote em `ChannelTransform::from_config()`. `start_acquisition()` usa outra conversão nominal para o DAC de trigger. `open_device()` no daemon preenche a extensão LSREC a partir da configuração nominal antes de abrir o USB. Fazer esses três caminhos consumirem os mesmos coeficientes de aquisição e testar polaridade e escala da ponta para evitar correção duplicada. Verificar em bancada o limiar do DAC com a transformação inversa. Fixar a transformação durante cada segmento Raw16 e preencher `cal_zero` e `cal_gain` no cabeçalho existente. Leitores de arquivos antigos continuam usando os campos armazenados ou o fallback já previsto pelo leitor. Em reconexões, conservar a transformação do segmento se a identidade e o estado do aparelho permitirem. Se for necessário aplicar novos coeficientes, encerrar o segmento e iniciar outro com o novo cabeçalho e uma descontinuidade explícita. Para arquivos Float32, os valores gravados já incorporam a transformação da captura.
3. **Compensação térmica.** O backend já lê E4/E6. Comparar as leituras com a temperatura registrada no último autozero bem-sucedido, usando relógio monotônico para o intervalo de 120 s observado no original. Confirmar no Linux o tamanho efetivo da resposta do firmware e o comportamento durante o aquecimento. Para a primeira entrega, adiar o ajuste durante a aquisição ou gravação. Compensação durante uma sessão exige pausa coordenada, limite de tempo, descontinuidade auditável e novo segmento se a transformação mudar. GND interrompe a medição do sinal externo.
4. **Calibração assistida de amplitude.** Derivar cada ponto do procedimento original a partir de uma referência DC aferida, com a faixa, o canal, o zero e a validação do ponto registrados. Reaproveitar a conexão USB do daemon e oferecer o mesmo estado e as mesmas operações para CLI e Qt, incluindo progresso, repetição do ponto e cancelamento. Guardar primeiro o perfil no host. Confirmar a conversão por trechos com pontos Int16, escala, arredondamento e casos degenerados. `AmplitudeCalibrationTable::amplitude_gain()` fornece um modelo linear auxiliar; o original interpola por trecho e o cabeçalho LSREC atual guarda só uma transformação afim. A paridade não linear em Raw16 exige metadados versionados com a curva, além da sua aplicação no replay e na exportação. A estratégia de escrita na EEPROM é uma operação separada, com backup exportável, confirmação explícita, verificação dos ACKs por opcode, releitura byte a byte e ensaio de restauração após falha parcial. Na DLL, o último pacote F9 verifica um retorno F1; esse detalhe precisa ser confirmado no firmware antes de validar a gravação física.

**Validação.** Usar `tests/usb/usb_replay_test.cpp` para a sequência F5–F6, as 24 médias do PCAP, ACK inválido, timeout, cancelamento e falha na restauração; `tests/recording` para consistência entre dados ao vivo, replay, CSV, rotação e arquivos anteriores; e `tests/presentation/local_service_test.cpp` para exclusão mútua, estado e cancelamento da operação. O aceite físico é em Linux com libusb. Usar entradas aterradas para zero, fonte DC aferida nas três faixas para amplitude, e o sinal quadrado de 1 kHz para comparar frequência, duty cycle e disparo em CH1/CH8. Verificar repetibilidade, deriva após aquecimento e confirmação da volta à aquisição normal.

## 1. Visão Geral

> **Estado em 28/11/2026.** No backend USB, a conversão de contagens ADC para volts usa ganho e offset **nominais** da faixa (±400 mV, ±2,5 V ou ±20 V em 4.096 códigos). As tabelas de fábrica B5/B6 e F7/F8/FA são lidas por `librescope_acqd --inspect-usb --calibration` apenas como diagnóstico e não entram na conversão. Pontas, transdutores, tara e inversão são aplicados sobre esse valor nominal. Nenhuma medição foi aferida com instrumento independente. Gravações `--storage raw` preservam as contagens e permitem reconverter quando houver calibração. O pipeline abaixo descreve o modelo de dados; "rastreável" refere-se ao registro do perfil usado, não a uma calibração metrológica.


No LibreScope1008C, a transformação de amostras analógicas brutas (ADC counts de 12 bits transmitidos em 2 bytes ou 8 bits dependendo do modo) para grandezas físicas reais segue um pipeline rigoroso, determinístico e invertível.

O objetivo do subsistema de calibração e pontas (G13) é assegurar que todas as etapas de aquisição, disparo (trigger), exibição no osciloscópio, medições automáticas, datalogging e exportação mantenham rastreabilidade metrológica completa.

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

## 2. Modelo Matemático de Transformação

### 2.1 Transformação Direta (Raw $\to$ Física)

Dado um valor bruto $R$ (`uint16_t` / ADC count):
$$V_{\text{core}} = (R - \text{zero\_offset\_adc}) \times \text{gain\_correction} \times V_{\text{per\_lsb}}$$

Para a ponta / transdutor com fator de escala $S$ (unidades físicas por Volt do canal), tare de usuário $T$ e polaridade $P \in \{+1, -1\}$:
$$Y_{\text{phys}} = P \times \left( V_{\text{core}} \times S - T \right)$$

Onde:
- $\text{zero\_offset\_adc}$: Offset de zero em contagens ADC (obtido via EEPROM de fábrica ou autocalibração).
- $\text{gain\_correction}$: Fator adimensional de correção de ganho (nominalmente 1.0).
- $V_{\text{per\_lsb}}$: Resolução analógica nominal da escala ativa do canal ($\text{Range} \times \frac{2}{4096}$).
- $S$: Fator da ponta (`scale_factor`). Exemplos:
  - Tensão 1X: $S = 1.0$
  - Tensão 10X: $S = 10.0$
  - Atenuador automotivo HT-201 (20:1): $S = 20.0$
  - Alicate de corrente Hantek CC-65 (escala 10 mA/mV $\to$ 10 A/V): $S = 10.0$
  - Alicate CC-650 (escala 100 mA/mV $\to$ 100 A/V): $S = 100.0$
  - Sensor de ignição secundária HT-25 (10.000:1 em kV): $S = 10.0\text{ kV/V}$
- $T$: Offset de usuário / Tare (ex: zeramento de offset DC em garras amperimétricas em repouso no ar).
- $P$: Inversão de polaridade ($-1.0$ se `inverted = true`, caso contrário $+1.0$).

### 2.2 Transformação Inversa (Física $\to$ Raw)

A transformação inversa exata é fundamental para computar o código ADC de limiar de trigger e posições de cursores no hardware:

$$V_{\text{core}} = \frac{P \times Y_{\text{phys}} + T}{S}$$
$$R = \text{clamp}_{[0, 4095]}\left( \text{round}\left( \frac{V_{\text{core}}}{\text{gain\_correction} \times V_{\text{per\_lsb}}} + \text{zero\_offset\_adc} \right) \right)$$

Para o limiar de trigger transmitido no pacote de controle (0xAB com 8 bits):
$$\text{level\_code} = \text{clamp}_{[0, 255]}\left( \frac{R}{16} \right)$$

---

## 3. Inversão de Canal e Invariância de Disparo (Trigger)

Quando um canal é visualmente invertido (`inverted = true`), a forma de onda é espelhada no eixo horizontal ($V \mapsto -V$).
Portanto, a semântica do trigger no hardware físico deve ser ajustada para preservar a intenção do usuário:
1. **Nível de Trigger Físico:** Se o usuário seleciona $+5.0\text{ V}$ com o canal invertido, o sinal analógico que chega ao comparador de trigger do hardware precisa cruzar $-5.0\text{ V}$.
2. **Declive de Disparo (Slope):** Um evento que parece `Rising` ($\nearrow$) na tela invertida corresponde a um declive `Falling` ($\searrow$) no hardware real.
A função `transform_trigger(level, slope, profile)` aplica automaticamente essa conversão para os comandos USB 0xAB do Hantek 1008C.

---

## 4. Catálogo de Pontas e Transdutores Suportados

| Identificador | Nome Comercial | Fator de Escala | Unidade Física | Aplicação Típica |
| :--- | :--- | :--- | :--- | :--- |
| `Voltage1X` | Direto 1:1 | 1.0 | V | Sinais lógicos, sensores 0-5V |
| `Voltage10X` | Ponta Passiva 10:1 | 10.0 | V | Barramentos CAN, LIN, ripple |
| `Voltage20X` | Atenuador HT-201 20:1 | 20.0 | V | Primário de ignição, injetores (até 400V) |
| `Voltage100X` | Ponta Alta Tensão 100:1 | 100.0 | V | Fontes chaveadas, inversores |
| `Voltage1000X` | Ponta Alta Tensão 1000:1| 1000.0 | V | Linhas de alta tensão |
| `CurrentClamp_CC65_10mA` | Hantek CC-65 (1mV/10mA)| 10.0 A/V | A | Corrente de injetores, bombas de combustível |
| `CurrentClamp_CC65_100mA`| Hantek CC-65 (1mV/100mA)| 100.0 A/V | A | Corrente geral automotiva |
| `CurrentClamp_CC650_100mA`| Hantek CC-650 (1mV/100mA)| 100.0 A/V | A | Motor de partida, alternador leve |
| `CurrentClamp_CC650_1A` | Hantek CC-650 (1mV/1A) | 1000.0 A/V | A | Correntes de partida pesadas (> 500 A) |
| `SecondaryIgnition_HT25` | Pinça Capacitiva HT-25 | 10.0 kV/V | kV | Tensão de queima secundária de ignição |
| `Custom` | Personalizado | Definido pelo usuário | V, A, bar, psi, kPa | Transdutores de pressão e vácuo piezoelétricos |

---

## 5. Serialização e Rastreabilidade Metrológica

Cada `CalibrationProfile` possui formato JSON canônico persistível:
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

### Reprocessamento Não Destrutivo
Os lotes de amostras (`SampleBatch`) mantêm os dados brutos (`raw_data`), permitindo que a função `reprocess_batch_with_profile()` alterne pontas, aplique tare ou mude o perfil de calibração a posteriori sem perda de resolução nem necessidade de reaquisição de dados.
