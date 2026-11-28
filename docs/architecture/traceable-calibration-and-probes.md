# Arquitetura de Calibração Rastreável, Atenuação de Pontas e Transdutores (G13)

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
