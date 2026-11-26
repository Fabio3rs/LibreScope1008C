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

### Conversão de escala e quantização

O LibreScope lê o cabeçalho little-endian e calcula a tensão em volts a partir de `(amostra - zero_pos) × V/LSB`, usando a faixa codificada. Para códigos de faixa desconhecidos, a interface usa a faixa nominal de ±20 V. A taxa pode ser informada na importação. Quando fica em branco, o tempo permanece desconhecido.

A exportação converte mV e kV para volts e arredonda os valores para contagens ADC na faixa selecionada. O fator de ponta já está incorporado nas amostras físicas. A exportação recusa valores fora da faixa, lacunas e grandezas diferentes de tensão. Para preservar a unidade original, a taxa, os dados da aquisição e as lacunas, salve a sessão LibreScope com a curva de referência.

A sessão guarda a qualidade temporal da referência capturada, o timestamp original do bloco no domínio do host quando disponível e a indicação de lacuna antes do bloco. A duração da lacuna só é registrada quando conhecida. Os campos em nanossegundos são strings decimais para preservar os 64 bits. O eixo da curva de referência continua relativo ao início da própria curva.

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
