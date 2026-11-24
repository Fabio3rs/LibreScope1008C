# Arquitetura de Curvas de Referência e Intercâmbio RFC (G25)

## 1. Visão Geral
A tarefa **G25** implementa a camada de **Curvas de Referência (REF)** estáticas e independentes no LibreScope1008C, permitindo congelar dados de qualquer canal ativo, importar/exportar arquivos binários compatíveis `.rfc` (Hantek Scope.exe) e carregar canais de capturas `.amr` como referência overlay.

## 2. Estrutura do Formato RFC
O formato `.rfc` (Reference File) do Hantek Scope original armazena um cabeçalho fixo de 8 bytes seguido por um vetor contíguo de amostras de 16 bits (ADC raw counts):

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

### Conversão de Escala e Quantização:
$$V_{\text{física}} = (s_i - \text{zero\_pos}) \times V_{\text{LSB}} \times \text{attenuation}$$
$$s_i = \text{clamp}\left(\text{round}\left(2048 + \frac{V_{\text{física}}}{V_{\text{LSB}} \times \text{attenuation}}\right), 0, 4095\right)$$

## 3. Desacoplamento e Independência da REF
1. **Independência de Taxa e Base de Tempo:** A captura estática isola o vetor de amostras e metadados (`sample_rate_hz`, `unit`, `statistics`). Mudanças de base de tempo ou taxa na aquisição ao vivo não afetam a curva de referência.
2. **Apresentação Independente:** O ganho vertical (`refVoltDiv`) e o offset (`refOffsetVolts`) são configuráveis independentemente do canal original da captura.
3. **Cálculo Completo de 20 Medidas:** Todas as 20 medidas automáticas do LibreScope1008C são calculadas diretamente sobre a curva de referência.
4. **Integração com o Sistema de Cursores:** O seletor de fonte dos cursores aceita a fonte `9` (REF), permitindo que os cursores de rastreamento (Tracking) interpolem valores sobre a referência congelada.

## 4. Verificação e Testes
O conjunto de testes `test_reference_trace` valida:
- Captura de canal com persistência independente frente a alterações de lote ao vivo.
- Ciclo de vida completo: save/load RFC binário, cálculo de tamanho exato de arquivo (`8 + 2*N` bytes).
- Tratamento de arquivos corrompidos ou inexistentes com retorno `std::unexpected`.
- Importação de referências a partir de arquivos `.amr`.
- Rastreamento por cursores e interpolação contínua sobre a curva REF.
- Integração reativa com `OscilloscopeController` e QML.
