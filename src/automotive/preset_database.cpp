#include "hantek/automotive/preset_database.hpp"
#include <algorithm>
#include <filesystem>
#include <cstdlib>

namespace hantek::automotive {

namespace {

const std::vector<AutomotivePreset> PRESET_CATALOG = {
    // -------------------------------------------------------------
    // 1. Ignição (Ignition)
    // -------------------------------------------------------------
    {.id = "IGN_PRI_CURRENT",
     .name = "Ignição Primária (Corrente)",
     .category = DiagnosticCategory::Ignition,
     .description =
         "Verificação do tempo de Dwell e rampa de carga da bobina de ignição",
     .help_procedure = "Conecte a garra de corrente CC-65 no cabo de alimentação positivo da bobina de ignição. "
                       "Oriente a seta da garra no sentido do fluxo de corrente convencional. "
                       "Observe a rampa linear de subida de corrente e a saturação (~6A a 8A).",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PC.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 1.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 1.0,
                          .offset_volts = 0.0,
                          .probe_type =
                              calibration::ProbeType::CurrentClamp_CC65_10mA,
                          .inverted = false,
                          .channel_label = "Corrente Bobina (A)"}},
     .recommended_measurements = {"vmax", "vmean", "freq", "period"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_2V5,
     .recommended_attenuation = 10.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 1.0F}},
    {.id = "IGN_PRI_VOLT_CURR",
     .name = "Ignição Primária (Tensão e Corrente)",
     .category = DiagnosticCategory::Ignition,
     .description =
         "Tensão de primário com pico indutivo e rampa de corrente simultâneos",
     .help_procedure =
         "ATENÇÃO: CH1 EXIGE ATENUADOR 20:1 (HT-201) para suportar o pico indutivo de até 400V. "
         "Conecte CH1 ao negativo da bobina (comando da ECU) com ponta 20:1. "
         "Conecte CH2 com garra CC-65 no cabo positivo da bobina.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PVC.amr",
     .sample_rate = core::SampleRateCode::Rate_400kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Falling,
                 .level_volts = 5.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 10.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Tensão Primária (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 1.0,
                          .offset_volts = 0.0,
                          .probe_type =
                              calibration::ProbeType::CurrentClamp_CC65_10mA,
                          .inverted = false,
                          .channel_label = "Corrente Bobina (A)"}},
     .recommended_measurements = {"vmax", "vpp", "pos_width"},
     .requires_ignition_analysis = false,
     .recommended_channels = 2,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 20.0F,
     .recommended_rate = core::SampleRateCode::Rate_400kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Falling,
                             .level_volts = 5.0F}},
    {.id = "IGN_PRI_PATTERN",
     .name = "Ignição Primária Padrão",
     .category = DiagnosticCategory::Ignition,
     .description = "Forma de onda típica de comando de primário de ignição",
     .help_procedure = "OBRIGATÓRIO ATENUADOR 20:1 no CH1. "
                       "Conecte a garra de aterramento no chassi do veículo ou borne negativo da bateria. "
                       "Conecte a ponta de prova ao borne de chaveamento negativo da bobina de ignição.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_P_P.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Falling,
                 .level_volts = 10.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 10.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Primário (V)"}},
     .recommended_measurements = {"vmax", "vpp", "pos_width", "freq"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 20.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Falling,
                             .level_volts = 10.0F}},
    {.id = "IGN_SECONDARY_PL",
     .name = "Ignição Secundária (Cabo de Vela)",
     .category = DiagnosticCategory::Ignition,
     .description =
         "Análise de pico kV de disparo, linha de queima e tempo de centelha",
     .help_procedure =
         "Conecte a sonda capacitiva HT-25 no cabo de alta tensão de vela. "
         "Conecte o clipe de aterramento da sonda HT-25 firmemente no bloco do motor. "
         "A unidade física é automaticamente calibrada para kilovolts (kV).",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDPL.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 2.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 5.0,
                          .offset_volts = 0.0,
                          .probe_type =
                              calibration::ProbeType::SecondaryIgnition_HT25,
                          .inverted = false,
                          .channel_label = "Secundária (kV)"}},
     .recommended_measurements = {"vmax", "vpp", "pos_width"},
     .requires_ignition_analysis = true,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 10000.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 2.0F}},

    // -------------------------------------------------------------
    // 2. Atuadores (Actuators)
    // -------------------------------------------------------------
    {.id = "ACT_INJECTOR_VOLT",
     .name = "Injetor Gasolina/Etanol (Tensão e Corrente)",
     .category = DiagnosticCategory::Actuators,
     .description = "Tempo de injeção (pulso negativo) e pico de corte indutivo (~60V-80V)",
     .help_procedure =
         "CH1: Utilize atenuador 20:1 no pino de comando da ECU do eletroinjetor. "
         "CH2: Conecte a garra CC-65 no fio de alimentação do injetor. "
         "Avalie o tempo de abertura (largura negativa) e o pico de tensão da bobina.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_IP_IVC.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Falling,
                 .level_volts = 6.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 5.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Tensão Injetor (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.5,
                          .offset_volts = 0.0,
                          .probe_type =
                              calibration::ProbeType::CurrentClamp_CC65_10mA,
                          .inverted = false,
                          .channel_label = "Corrente Injetor (A)"}},
     .recommended_measurements = {"neg_width", "vmax", "vpp"},
     .requires_ignition_analysis = false,
     .recommended_channels = 2,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 20.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Falling,
                             .level_volts = 6.0F}},
    {.id = "ACT_INJECTOR_COMMON_RAIL",
     .name = "Injetor Diesel Common Rail",
     .category = DiagnosticCategory::Actuators,
     .description =
         "Injeção piloto, principal e pós-injeção piezelétrica / solenoide",
     .help_procedure =
         "Monitore os 4 eletroinjetores simultaneamente com atenuadores 20:1. "
         "Observe a sequência de injeção piloto seguida da injeção principal.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ID_CRD.amr",
     .sample_rate = core::SampleRateCode::Rate_400kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Falling,
                 .level_volts = 10.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 10.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Injetor 1 (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 10.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Injetor 2 (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 10.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Injetor 3 (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 10.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage20X,
                          .inverted = false,
                          .channel_label = "Injetor 4 (V)"}},
     .recommended_measurements = {"vmax", "vpp", "neg_width"},
     .requires_ignition_analysis = false,
     .recommended_channels = 4,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 20.0F,
     .recommended_rate = core::SampleRateCode::Rate_400kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Falling,
                             .level_volts = 10.0F}},
    {.id = "ACT_CARBON_CANISTER",
     .name = "Válvula do Cânister (Purga)",
     .category = DiagnosticCategory::Actuators,
     .description =
         "Sinal PWM de controle da eletroválvula de purga do cânister",
     .help_procedure = "Conecte CH1 com ponta 1X ao terminal negativo de controle da válvula. "
                       "Varie a rotação do motor aquecido para verificar a variação da razão cíclica (Duty Cycle).",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr",
     .sample_rate = core::SampleRateCode::Rate_80kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Falling,
                 .level_volts = 2.5F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 2.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "Válvula Cânister (V)"}},
     .recommended_measurements = {"freq", "pos_duty", "neg_duty"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_80kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Falling,
                             .level_volts = 2.5F}},

    // -------------------------------------------------------------
    // 3. Sensores (Sensors)
    // -------------------------------------------------------------
    {.id = "SEN_CRANK_INDUCTIVE",
     .name = "Sensor de Rotação (CKP Indutivo)",
     .category = DiagnosticCategory::Sensors,
     .description =
         "Senoide alternada com falha de dentes da roda fônica (ex: 60-2)",
     .help_procedure =
         "Conecte CH1 com ponta 1X ao pino de sinal do sensor indutivo. "
         "Observe a amplitude CA crescente com a rotação e a falha de sincronismo dos dentes.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_C_I.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 0.5F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 2.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "CKP Indutivo (V)"}},
     .recommended_measurements = {"vpp", "freq"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 0.5F}},
    {.id = "SEN_CRANK_HALL",
     .name = "Sensor de Rotação (CKP Hall)",
     .category = DiagnosticCategory::Sensors,
     .description = "Onda quadrada 0-5V digital com falha de sincronismo",
     .help_procedure =
         "Conecte CH1 com ponta 1X na saída de sinal digital Hall do sensor. "
         "Verifique se as bordas de subida e descida são nítidas entre 0V e 5V (ou 12V).",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_C_HE.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 2.5F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 1.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "CKP Hall (V)"}},
     .recommended_measurements = {"freq", "pos_duty", "vmax", "vmin"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 2.5F}},
    {.id = "SEN_LAMBDA_ZIRCONIA",
     .name = "Sonda Lambda (Zircônio)",
     .category = DiagnosticCategory::Sensors,
     .description =
         "Oscilação lenta entre 0.1V (mistura pobre) e 0.9V (mistura rica)",
     .help_procedure =
         "Conecte CH1 com ponta 1X no fio de sinal preto da sonda aquecida. "
         "Em modo Roll (contínuo), monitore a alternância a cada 1-2 segundos em malha fechada.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_L_Z.amr",
     .sample_rate = core::SampleRateCode::Rate_20kSa,
     .acquisition_mode = core::AcquisitionMode::Roll,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 0.5F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.2,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "Sonda Lambda (V)"}},
     .recommended_measurements = {"vmax", "vmin", "vmean"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_2V5,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_20kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 0.5F}},
    {.id = "SEN_THROTTLE_POSITION",
     .name = "Sensor de Posição da Borboleta (TPS)",
     .category = DiagnosticCategory::Sensors,
     .description =
         "Pista potenciométrica de aceleração sem ruídos de contato ou falhas",
     .help_procedure =
         "Com ignição ligada e motor parado, conecte CH1 ao fio de sinal do TPS. "
         "Pressione o pedal do acelerador lentamente de 0% a 100%. "
         "A tensão deve subir continuamente sem descontinuidades ou spikes.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_TP_TP.amr",
     .sample_rate = core::SampleRateCode::Rate_40kSa,
     .acquisition_mode = core::AcquisitionMode::Roll,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 1.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.5,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "TPS (V)"}},
     .recommended_measurements = {"vmax", "vmin", "vmean"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_2V5,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_40kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 1.0F}},
    {.id = "SEN_KNOCK",
     .name = "Sensor de Detonação (Knock Sensor)",
     .category = DiagnosticCategory::Sensors,
     .description =
         "Sinal piezelétrico de detecção de batida de pino / detonação",
     .help_procedure =
         "Conecte CH1 ao sensor piezelétrico de detonação no bloco. "
         "Golpeie levemente o bloco com uma ferramenta adequada próximo ao sensor "
         "e observe a resposta acústico-elétrica de amortecimento.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_SENSORS_KNOCK.amr",
     .sample_rate = core::SampleRateCode::Rate_200kSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 0.5F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.5,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "Detonação (V)"}},
     .recommended_measurements = {"vpp", "vmax", "vmin"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_2V5,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_200kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 0.5F}},

    // -------------------------------------------------------------
    // 4. Redes Automotivas (Communication Bus)
    // -------------------------------------------------------------
    {.id = "BUS_CAN_HIGH_LOW",
     .name = "Rede CAN Bus (CAN-High + CAN-Low)",
     .category = DiagnosticCategory::CommunicationBus,
     .description = "Par trançado diferencial CAN: Recessivo 2.5V, Dominante CAN-H 3.5V e CAN-L 1.5V",
     .help_procedure =
         "Conecte CH1 ao pino 6 (CAN-H) e CH2 ao pino 14 (CAN-L) do conector OBD-II. "
         "Aterre no pino 4 ou 5 do conector. "
         "Observe a simetria perfeita em espelho entre CAN-H e CAN-L.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_CAN_LHLC.amr",
     .sample_rate = core::SampleRateCode::Rate_2_4MSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 2.8F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.5,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "CAN-High (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.5,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "CAN-Low (V)"}},
     .recommended_measurements = {"vmax", "vmin", "vpp"},
     .requires_ignition_analysis = false,
     .recommended_channels = 2,
     .recommended_range = core::VoltageRange::Range_2V5,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_2_4MSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 2.8F}},
    {.id = "BUS_CAN_DIFFERENTIAL",
     .name = "Rede CAN Bus (Tensão Diferencial)",
     .category = DiagnosticCategory::CommunicationBus,
     .description = "Tensão diferencial calculada ou medida diretamente entre CAN-High e CAN-Low",
     .help_procedure = "Sinal diferencial entre os nós CAN: 0V em estado recessivo e ~2.0V em estado dominante. "
                       "Pode ser verificado com ponta diferencial ou através da ferramenta de Canal Matemático (CH1 - CH2).",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_CAN_DV.amr",
     .sample_rate = core::SampleRateCode::Rate_2_4MSa,
     .acquisition_mode = core::AcquisitionMode::Triggered,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Rising,
                 .level_volts = 1.0F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.5,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "CAN Diff (V)"}},
     .recommended_measurements = {"vmax", "vmin", "vpp"},
     .requires_ignition_analysis = false,
     .recommended_channels = 1,
     .recommended_range = core::VoltageRange::Range_2V5,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_2_4MSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Rising,
                             .level_volts = 1.0F}},

    // -------------------------------------------------------------
    // 5. Carga e Partida (Charging & Starting)
    // -------------------------------------------------------------
    {.id = "CS_CRANKING_CURR_VOLT",
     .name = "Partida (Corrente e Queda de Tensão)",
     .category = DiagnosticCategory::ChargingStarting,
     .description = "Corrente de arranque e queda de tensão da bateria durante a partida do motor",
     .help_procedure =
         "CH1: Conecte ponta 1X nos bornes da bateria (tensão CC). "
         "CH2: Conecte garra de corrente de alta amperagem (CC-650 no modo 1A/mV) no cabo principal de partida. "
         "Dê a partida no motor e analise o pico inicial de engrenamento e a compressão cilindro a cilindro.",
     .reference_wfm_path = "Hantek1008C/Auto/wfm/AM_CS_CC_CV.amr",
     .sample_rate = core::SampleRateCode::Rate_40kSa,
     .acquisition_mode = core::AcquisitionMode::Roll,
     .trigger = {.channel = 0,
                 .slope = core::TriggerSlope::Falling,
                 .level_volts = 10.5F},
     .channel_configs = {{.enabled = true,
                          .range = core::VoltageRange::Range_20V,
                          .volt_div = 2.0,
                          .offset_volts = 0.0,
                          .probe_type = calibration::ProbeType::Voltage1X,
                          .inverted = false,
                          .channel_label = "Tensão Bateria (V)"},
                         {.enabled = true,
                          .range = core::VoltageRange::Range_2V5,
                          .volt_div = 0.2,
                          .offset_volts = 0.0,
                          .probe_type =
                              calibration::ProbeType::CurrentClamp_CC650_1A,
                          .inverted = false,
                          .channel_label = "Corrente Partida (A)"}},
     .recommended_measurements = {"vmin", "vmax", "vpp"},
     .requires_ignition_analysis = false,
     .recommended_channels = 2,
     .recommended_range = core::VoltageRange::Range_20V,
     .recommended_attenuation = 1.0F,
     .recommended_rate = core::SampleRateCode::Rate_40kSa,
     .recommended_trigger = {.channel = 0,
                             .slope = core::TriggerSlope::Falling,
                             .level_volts = 10.5F}}};

} // namespace

const std::vector<AutomotivePreset>& PresetDatabase::get_all_presets() {
    return PRESET_CATALOG;
}

std::vector<AutomotivePreset> PresetDatabase::get_by_category(DiagnosticCategory cat) {
    std::vector<AutomotivePreset> result;
    for (const auto& p : PRESET_CATALOG) {
        if (p.category == cat) {
            result.push_back(p);
        }
    }
    return result;
}

std::optional<AutomotivePreset> PresetDatabase::find_by_id(std::string_view id) {
    auto it = std::find_if(PRESET_CATALOG.begin(), PRESET_CATALOG.end(), [&](const AutomotivePreset& p) {
        return p.id == id;
    });
    if (it != PRESET_CATALOG.end()) {
        return *it;
    }
    return std::nullopt;
}

std::optional<std::string> PresetDatabase::resolve_reference_path(const std::string& relative_path) {
    if (relative_path.empty()) {
        return std::nullopt;
    }

    if (std::filesystem::exists(relative_path)) {
        return relative_path;
    }

    // 1. Variável de ambiente LIBRESCOPE_RESOURCE_DIR
    const char* env_dir = std::getenv("LIBRESCOPE_RESOURCE_DIR");
    if (env_dir) {
        std::filesystem::path p = std::filesystem::path(env_dir) / relative_path;
        if (std::filesystem::exists(p)) {
            return p.string();
        }
    }

    // 2. Caminhos relativos comuns
    std::vector<std::filesystem::path> search_paths = {
        std::filesystem::current_path() / relative_path,
        std::filesystem::current_path() / "Hantek1008C" / relative_path,
        std::filesystem::current_path() / "replay-tests" / relative_path,
        std::filesystem::current_path() / "build_qt6_official" / "replay-tests" / relative_path
    };

    // Extrair apenas o nome do arquivo caso a estrutura interna de pastas difira
    std::string filename = std::filesystem::path(relative_path).filename().string();
    search_paths.push_back(std::filesystem::current_path() / "Hantek1008C" / "Auto" / "wfm" / filename);
    search_paths.push_back(std::filesystem::current_path() / "replay-tests" / "Hantek1008C" / "Auto" / "wfm" / filename);

    for (const auto& sp : search_paths) {
        if (std::filesystem::exists(sp)) {
            return sp.string();
        }
    }

    return std::nullopt;
}

} // namespace hantek::automotive
