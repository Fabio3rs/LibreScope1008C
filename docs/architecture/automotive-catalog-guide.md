# Catálogo de Diagnósticos Automotivos e Guia por Procedimento (G27)

## 1. Visão Geral
A tarefa **G27** entrega o mapeamento completo e fidedigno do catálogo de procedimentos automotivos do software original Hantek 1008C (`Scope.exe` v1.0.14), reconciliando as categorias de menu de `Lan_English.lug` com as capturas reais `.amr` da pasta `Auto/wfm/`.

O subsistema separa formalmente:
1. **Configuração de Hardware:** Presets que configuram parâmetros elétricos e físicos nos canais (G26).
2. **Dados de Exemplo / Referência:** Gravações de bancada `.amr` e curvas estáticas `.rfc` (G25).
3. **Guias e Instruções:** Guias técnicos passo a passo com esquemas de ligação, condições de ensaio, grandezas nominais e precauções.
4. **Análises Especializadas:** Algoritmos dedicados (como a análise de Ignição Secundária em G28).

## 2. Estrutura do Procedimento (`DiagnosticProcedure`)
Cada procedimento possui uma ficha técnica estruturada contendo:
- `id`: Identificador estável (ex.: `PROC_IGN_PRI_VI`, `PROC_BUS_CAN_LHLC`).
- `category`: Categoria principal (`Ignition`, `Actuators`, `Sensors`, `CommunicationBus`, `ChargingStarting`).
- `subcategory`: Agrupamento funcional (ex.: "Primário", "DIS", "Injetor", "CAN Bus", "Partida").
- `name_pt`: Nome em português técnico.
- `name_en`: Título correspondente no inventário original em inglês.
- `objective`: Descrição da falha investigada ou objetivo técnico da medição.
- `channels_required`: Quantidade de canais físicos necessários (1 a 4).
- `recommended_probe`: Ponta de prova ou transdutor recomendado (1X, Atenuador 20:1, Garra CC-65, Garra CC-650, Sonda HT-25).
- `test_conditions`: Condições necessárias do veículo (ex.: motor desligado/ignição ligada, marcha-lenta, carga plena).
- `physical_quantities`: Níveis de tensão, corrente e temporização típicos esperados.
- `reference_amr_file`: Arquivo de forma de onda de referência fornecido pela Hantek.
- `help_guide_text`: Procedimento de ensaio com orientações de aterramento, segurança e conexão.
- `has_automated_analysis`: Sinalizador se há algoritmo analítico automatizado.
- `associated_preset_id`: Vínculo direto ao preset que configura o hardware com um clique.

## 3. Resumo Quantitativo do Catálogo (47 Procedimentos)
| Categoria | Quantidade | Exemplos Principais |
|---|---|---|
| **Ignição (Ignition)** | 10 | Primário Tensão/Corrente, Secundário Cabo de Vela, DIS (+/-), Saída da Bobina, Sincronismo CKP |
| **Atuadores & Injeção (Actuators)** | 12 | Injetores Gasolina/Etanol (V/I), Common Rail Diesel (4 CH), Cânister, EGR, Bomba Elétrica, Marcha-lenta, VVT, Ventoinha |
| **Sensores (Sensors)** | 15 | CKP Indutivo/Hall, CMP Indutivo/Hall, Sondas Lambda (Zircônio/Titânio/Pré-Pós Cat), TPS, Detonação, MAP (Analógico/Digital), MAF/VAF, ABS |
| **Redes Automotivas (Bus)** | 4 | CAN Bus LH Long Capture, CAN Diferencial, Integridade de Sinal CAN, LIN Bus |
| **Carga e Partida (Charging & Starting)** | 6 | Partida V/I, Ripple e Diodos do Alternador, Compressão Relativa (Gasolina/Diesel), Queda de Tensão, Sistemas 24V |

## 4. Integração com a Apresentação e QML
O `OscilloscopeController` expõe:
- `getDiagnosticCatalog(categoryFilter, searchQuery)`: Listagem reativa e filtrada em tempo real para a UI desktop e touch.
- `getProcedureDetails(procedureId)`: Ficha técnica completa incluindo verificação se o arquivo `.amr` está disponível no disco local (`reference_available`).
- `applyProcedure(procedureId)`: Aplicação atômica do preset de hardware e carregamento transparente da referência de sobreposição sem interromper a aquisição.
- `getCatalogSummary()`: Sumário quantitativo para o painel de boas-vindas e status.

## 5. Testes Automatizados
A suíte `test_automotive_catalog` (40/40 testes no CTest) valida:
- Completude dos 47 procedimentos com todos os campos técnicos obrigatórios.
- Filtro exato por categoria de diagnóstico.
- Mecanismo de busca textual sensível e insensível a maiúsculas/minúsculas.
- Busca e resolução de detalhes de procedimento.
- Integração ponta a ponta com o controlador Qt Quick.
