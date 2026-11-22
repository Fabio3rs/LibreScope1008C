# Funcionalidades e Diagnóstico Automotivo

## 1. Visão Geral
O Hantek 1008C foi projetado especificamente para diagnóstico automotivo em oficinas mecânicas, auto elétricas e engenharia automotiva. O software Windows original integra predefinições de aquisição e formas de onda de referência para mais de 80 testes automotivos divididos em categorias.

## 2. Categorias de Diagnóstico Catalogadas nos Arquivos `.amr`

### 2.1. Atuadores (`AM_ACTUATORS_*.amr`)
- **CCSV:** Válvula de controle do cânister (Canister Control Solenoid Valve).
- **D:** Válvula dosadora de combustível (Diesel metering valve).
- **ESV:** Válvula de corte de emissões / EGR.
- **FP:** Bomba de combustível (Fuel Pump current / voltage).
- **ID_CRD:** Injetor Diesel Common Rail (Common Rail Diesel injector).
- **ID_IBCC:** Corrente de bico injetor (Injector Current waveform).
- **ID_IBD_A / ID_IBD_I:** Injetor de injeção direta (GDI / Diesel).
- **IP_IVC:** Corrente e tensão de acionamento de injetor multiponto.

### 2.2. Sensores (`AM_SENSORS_*.amr`)
- **KNOCK:** Sensor de detonação piezoelétrico.
- **L_T / L_Z / L_ZPPC:** Sondas Lambda (Zircônia, Titânio e Banda Larga / Planar).
- **M_A / M_D:** Sensores MAF (Fluxo de massa de ar analógico e digital por frequência).
- **RS_HE:** Sensor de efeito Hall (virabrequim/fase).
- **TBD:** Sensor de posição da borboleta aceleradora (TPS) / corpo eletrônico.
- **TP_TP / TS:** Sensor de temperatura de líquido de arrefecimento (CTS) e ar de admissão (IAT).

### 2.3. Ignição (`AM_IGNITION_*.amr`)
- Primário de ignição (tensão e corrente de carga da bobina, tempo de Dwell).
- Secundário de ignição convencional com distribuidor.
- Ignição individual COP (Coil-On-Plug) e centelha perdida (DIS).
- Função especializada em `MeasDll.dll`: `AMCalSecondaryIgnitionPlugLead` (análise de tempo de queima e pico de centelha kV).

### 2.4. Redes e Comunicação (`CAN`, `LIN`)
- Sinais diferenciais CAN High e CAN Low (alta e baixa velocidade).
- Barramento monocabo LIN bus.

## 3. Classificação: Presets vs Algoritmos Especializados
- **90% das opções automotivas:** São **Presets de Configuração de Hardware** (definem base de tempo, escala de tensão dos canais, atenuação recomendada ex: ponta 20:1, modo de acoplamento DC e acionamento de curva de referência sobreposta).
- **10% das opções:** Utilizam algoritmos analíticos em `MeasDll.dll` (ex: cálculo de tensão de disparo de ignição secundária, tempo de queima em milissegundos e tempo de saturação de bobina).
