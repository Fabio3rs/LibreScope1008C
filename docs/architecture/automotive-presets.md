# Arquitetura de Presets Automotivos e Configuração Real (G26)

## 1. Visão Geral
A tarefa **G26** refatora e aprofunda o modelo de **Presets Automotivos** no LibreScope1008C, garantindo que a seleção de qualquer um dos 15 presets auditados na base oficial aplique imediatamente a configuração física e elétrica correspondente no hardware USB ou no backend simulado.

Além disso, G26 separa estritamente a aplicação da configuração elétrica de aquisição da sobreposição de curvas de referência (G25) e da execução de algoritmos de diagnóstico analítico (G28).

## 2. Modelo Abrangente de Preset (`AutomotivePreset`)
Cada preset automotivo é definido com tipagem estrita em `include/hantek/automotive/preset_database.hpp` contemplando:
1. **Identificação e Diagnóstico:**
   - `id`: Identificador canônico (ex.: `IGN_PRI_VOLT_CURR`, `BUS_CAN_HIGH_LOW`).
   - `name`: Nome legível em português (pt-BR).
   - `category`: Categoria de diagnóstico (`Ignition`, `Actuators`, `Sensors`, `CommunicationBus`, `ChargingStarting`).
   - `description`: Explicação técnica e objetivo do ensaio.
   - `help_procedure`: Procedimento passo a passo para conexão física de pontas, aterramento e execução.
2. **Configuração Global de Aquisição:**
   - `sample_rate`: Código da taxa de amostragem (`Rate_2_4MSa`, `Rate_400kSa`, `Rate_200kSa`, etc.).
   - `acquisition_mode`: Modo de aquisição (`Triggered`, `Roll`, `Scan`).
   - `trigger`: Canal de trigger, inclinação (Slope: Rising/Falling) e limiar em Volts.
3. **Configuração Detalhada por Canal (`channel_configs`):**
   - Habilitação individual (`enabled`).
   - Faixa de entrada de tensão no BNC (`range`: 400 mV, 2.5 V, 20 V).
   - Escala de exibição (`volt_div`).
   - Deslocamento de nível (`offset_volts`).
   - Transdutor ou ponta de prova recomendada (`probe_type`):
     - `Voltage1X`: 1:1 direta.
     - `Voltage20X`: Atenuador automotivo HT-201 20:1 (obrigatório para bicos e primário).
     - `CurrentClamp_CC65_10mA`: Garra CC-65 no modo 10 mA/mV (10 A/V).
     - `CurrentClamp_CC650_1A`: Garra CC-650 no modo 1 A/mV (1000 A/V para motor de arranque).
     - `SecondaryIgnition_HT25`: Sonda capacitiva HT-25 (10.000:1) calibrada em kV.
4. **Medidas Automáticas e Análises Recomendadas:**
   - `recommended_measurements`: Vetor com os identificadores das 20 medidas analíticas prioritárias (ex: `vmax`, `vpp`, `pos_width`, `freq`).
   - `requires_ignition_analysis`: Flag indicativa de acionamento do módulo de ignição secundária.

## 3. Resolução Configurável de Recursos
A busca de arquivos de referência (.amr / .rfc) substitui caminhos rígidos locais pelo método `PresetDatabase::resolve_reference_path()` que inspeciona:
1. Caminho absoluto ou relativo direto se existente.
2. Diretório apontado pela variável de ambiente `LIBRESCOPE_RESOURCE_DIR`.
3. Árvores locais e diretórios empacotados (`Hantek1008C/Auto/wfm/`, `replay-tests/`).
4. Caso o arquivo não seja encontrado no disco do cliente, a referência estática não é simulada com falso sucesso; em vez disso, a curva anterior é limpa e a mensagem de auxílio orienta o operador.

## 4. Transacionalidade e Rollback na Aplicação
O método `OscilloscopeController::applyPreset()` executa com garantia transacional:
- Armazena um snapshot do estado anterior dos 8 canais, base de tempo, parâmetros de trigger e textos de diagnóstico.
- Se o preset for inválido ou ocorrer exceção durante o despacho para o dispositivo, o estado anterior é restaurado integralmente via bloco catch (rollback).

## 5. Validação Automatizada
A suíte `test_preset_application` (39/39 no CTest) valida:
- Catálogo completo com os 15 presets auditados.
- Resolução dinâmica de caminhos de arquivos de referência.
- Aplicação correta de todos os parâmetros em todos os canais e base de tempo no controller.
- Associação correta de pontas atenuadoras e garras de corrente por canal.
- Rollback determinístico ao tentar aplicar identificador inexistente.
- Integração da API de categorias para a interface Qt Quick.
