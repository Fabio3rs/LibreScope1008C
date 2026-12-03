#include "hantek/automotive/catalog.hpp"
#include <algorithm>
#include <cctype>

namespace hantek::automotive {

namespace {

// Search the Portuguese and English catalogue without requiring a system locale.
std::string search_key(std::string_view text) {
    constexpr int ACCENTED_LATIN_LEAD_BYTE = 0xc3;
    constexpr int ASCII_BYTE_LIMIT = 0x80;
    constexpr std::string_view accented[] = {
        "ÀÁÂÃÄàáâãä", "Çç", "ÉÊÈËéêèë", "ÍÎÌÏíîìï", "ÓÔÕÒÖóôõòö", "ÚÛÙÜúûùü"
    };
    constexpr std::string_view plain = "aceiou";
    std::string key;
    key.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c == ACCENTED_LATIN_LEAD_BYTE && i + 1 < text.size()) {
            const auto pair = text.substr(i, 2);
            bool folded = false;
            for (size_t j = 0; j < plain.size(); ++j) {
                if (accented[j].find(pair) != std::string_view::npos) {
                    key.push_back(plain[j]);
                    i += 2;
                    folded = true;
                    break;
                }
            }
            if (folded) {
                continue;
            }
        }
        key.push_back(c < ASCII_BYTE_LIMIT ? static_cast<char>(std::tolower(c)) : text[i]);
        ++i;
    }
    return key;
}

void append_ignition_procedures(std::vector<DiagnosticProcedure>& v) {
    const DiagnosticProcedure items[] = {
        {
            .id = "PROC_IGN_PRI_V",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Primário",
            .name_pt = "Ignição Primária (Tensão)",
            .name_en = "Primary Ignition (Voltage)",
            .objective = "Avaliar o chaveamento do primário, tempo de carga (dwell) e pico indutivo da bobina.",
            .channels_required = 1,
            .recommended_probe = "Atenuador 20:1 (HT-201)",
            .test_conditions = "Motor em marcha-lenta na temperatura operacional.",
            .physical_quantities = "Pico indutivo 300V - 400V, tempo de saturação 2.0ms - 3.5ms.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_P_P.amr",
            .help_guide_text = "Conecte o atenuador 20:1 no CH1. Ligue a garra de aterramento ao chassi ou polo negativo da bateria. Conecte a ponta de prova ao borne negativo da bobina de ignição.",
            .has_automated_analysis = false,
            .associated_preset_id = "IGN_PRI_PATTERN"
        },
        {
            .id = "PROC_IGN_PRI_I",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Primário",
            .name_pt = "Ignição Primária (Corrente)",
            .name_en = "Primary Ignition (Current)",
            .objective = "Verificar a rampa linear de corrente e a integridade magnética do enrolamento primário.",
            .channels_required = 1,
            .recommended_probe = "Garra de Corrente CC-65 (10 mA/mV)",
            .test_conditions = "Motor em marcha-lenta ou durante a partida.",
            .physical_quantities = "Corrente de pico 6A - 9A.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PC.amr",
            .help_guide_text = "Conecte a garra de corrente CC-65 no cabo de alimentação positivo da bobina de ignição. Oriente a seta da garra no sentido do fluxo convencional.",
            .has_automated_analysis = false,
            .associated_preset_id = "IGN_PRI_CURRENT"
        },
        {
            .id = "PROC_IGN_PRI_VI",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Primário",
            .name_pt = "Ignição Primária (Tensão & Corrente)",
            .name_en = "Primary Ignition (Voltage & Current)",
            .objective = "Análise simultânea de chaveamento, saturação do transistor e rampa de corrente.",
            .channels_required = 2,
            .recommended_probe = "CH1: Atenuador 20:1, CH2: Garra CC-65",
            .test_conditions = "Motor em funcionamento em diferentes regimes de rotação.",
            .physical_quantities = "Tensão: até 400V; Corrente: 6A a 8A.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PVC.amr",
            .help_guide_text = "CH1 monitora a tensão de primário no negativo da bobina. CH2 monitora a corrente no positivo da bobina. Observe se o corte de corrente coincide com o pico de tensão.",
            .has_automated_analysis = false,
            .associated_preset_id = "IGN_PRI_VOLT_CURR"
        },
        {
            .id = "PROC_IGN_PRI_CKP",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Sincronismo",
            .name_pt = "Primário de Ignição & Sensor de Rotação",
            .name_en = "Primary Ignition & Crankshaft Sensor",
            .objective = "Verificar o avanço inicial de ignição e sincronismo com a roda fônica.",
            .channels_required = 2,
            .recommended_probe = "CH1: Atenuador 20:1, CH2: Ponta 1X",
            .test_conditions = "Marcha-lenta estabilizada.",
            .physical_quantities = "Avanço de ignição em relação à falha dos dentes (60-2).",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PICAS.amr",
            .help_guide_text = "CH1 no primário da bobina do cilindro 1. CH2 no sinal do sensor de rotação CKP.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_IGN_PRI_SEC",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Correlação",
            .name_pt = "Primário & Secundário Simultâneos",
            .name_en = "Primary Ignition & Secondary Ignition",
            .objective = "Correlacionar o chaveamento do primário com o tempo de queima no secundário.",
            .channels_required = 2,
            .recommended_probe = "CH1: Atenuador 20:1, CH2: Sonda HT-25 (kV)",
            .test_conditions = "Motor em marcha-lenta.",
            .physical_quantities = "Pico primário ~350V, Queima secundária ~1.5 kV / 1.5 ms.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_P_PSI.amr",
            .help_guide_text = "CH1 no borne negativo da bobina. CH2 no cabo de vela com sonda capacitiva HT-25.",
            .has_automated_analysis = true,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_IGN_SEC_PL",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Secundário",
            .name_pt = "Ignição Secundária (Cabo de Vela)",
            .name_en = "Secondary Ignition Distributor Type (Plug Lead)",
            .objective = "Medir tensão de disparo (pico kV), tensão de queima e tempo de centelha.",
            .channels_required = 1,
            .recommended_probe = "Sonda Capacitiva HT-25 (10.000:1)",
            .test_conditions = "Marcha-lenta e aceleração rápida (snap throttle).",
            .physical_quantities = "Disparo 8 kV - 18 kV, Queima 1.0 kV - 2.0 kV, Duração 1.0 ms - 2.2 ms.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDPL.amr",
            .help_guide_text = "Acople a sonda HT-25 no cabo de vela do cilindro sob teste. Aterre o clipe da sonda ao bloco do motor.",
            .has_automated_analysis = true,
            .associated_preset_id = "IGN_SECONDARY_PL"
        },
        {
            .id = "PROC_IGN_SEC_KL",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Secundário",
            .name_pt = "Ignição Secundária (Cabo da Bobina / Distribuidor)",
            .name_en = "Secondary Ignition Distributor Type (King Lead)",
            .objective = "Analisar a saída total da bobina em sistemas com distribuidor antes da divisão pelos cilindros.",
            .channels_required = 1,
            .recommended_probe = "Sonda Capacitiva HT-25",
            .test_conditions = "Motor em funcionamento.",
            .physical_quantities = "Trem de pulsos contínuo de todos os cilindros.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDKL.amr",
            .help_guide_text = "Acople a sonda HT-25 no cabo principal que liga a bobina à tampa do distribuidor.",
            .has_automated_analysis = true,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_IGN_SEC_DIS_POS",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "DIS",
            .name_pt = "Secundária DIS (Disparo Positivo)",
            .name_en = "Secondary DIS (Positive-fired)",
            .objective = "Avaliar cilindro disparado em polaridade positiva em bobinas de centelha perdida (DIS).",
            .channels_required = 1,
            .recommended_probe = "Sonda Capacitiva HT-25",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Disparo positivo acima da linha de zero.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDP.amr",
            .help_guide_text = "Coloque a sonda no cabo do cilindro com disparo positivo. Em sistemas DIS, um cilindro dispara positivo e seu par correspondente dispara negativo.",
            .has_automated_analysis = true,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_IGN_SEC_DIS_NEG",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "DIS",
            .name_pt = "Secundária DIS (Disparo Negativo)",
            .name_en = "Secondary DIS or CPC (Negative-fired)",
            .objective = "Avaliar cilindro disparado em polaridade negativa em bobinas de centelha perdida.",
            .channels_required = 1,
            .recommended_probe = "Sonda Capacitiva HT-25",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Disparo negativo abaixo da linha de zero.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SDN.amr",
            .help_guide_text = "Coloque a sonda no cabo do cilindro complementar de polaridade invertida.",
            .has_automated_analysis = true,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_IGN_SEC_COIL_OUT",
            .category = DiagnosticCategory::Ignition,
            .subcategory = "Bobina",
            .name_pt = "Saída Direta da Bobina de Ignição",
            .name_en = "Secondary Coil Output Diagnosis",
            .objective = "Verificar oscilações residuais da bobina indicando saúde do enrolamento secundário.",
            .channels_required = 1,
            .recommended_probe = "Sonda Capacitiva HT-25",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Mínimo de 3 a 5 oscilações residuais amortecidas após o fim da centelha.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_IGNITION_S_SCOT.amr",
            .help_guide_text = "Monitore as oscilações após a linha de queima. Bobinas em curto-circuito interno perdem as oscilações residuais.",
            .has_automated_analysis = true,
            .associated_preset_id = ""
        }
    };
    v.insert(v.end(), std::begin(items), std::end(items));
}

void append_actuators_procedures(std::vector<DiagnosticProcedure>& v) {
    const DiagnosticProcedure items[] = {
        {
            .id = "PROC_ACT_INJ_VI",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Injetor",
            .name_pt = "Injetor Gasolina/Etanol (Tensão & Corrente)",
            .name_en = "Injector Voltage & Current",
            .objective = "Medir o tempo de injeção exato, pico de contratensão indutiva e abertura mecânica da agulha.",
            .channels_required = 2,
            .recommended_probe = "CH1: Atenuador 20:1, CH2: Garra CC-65",
            .test_conditions = "Marcha-lenta e aceleração.",
            .physical_quantities = "Pico de corte 60V a 80V, tempo de injeção 1.5ms a 4.0ms, corrente pico 1.0A a 2.5A.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_IP_IVC.amr",
            .help_guide_text = "CH1 com atenuador 20:1 no terminal de controle da ECU. CH2 com garra CC-65 no cabo de alimentação 12V do bico.",
            .has_automated_analysis = false,
            .associated_preset_id = "ACT_INJECTOR_VOLT"
        },
        {
            .id = "PROC_ACT_INJ_SP_V",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Injetor",
            .name_pt = "Injetor Monoponto (Tensão)",
            .name_en = "Single-point Injector (Voltage)",
            .objective = "Verificar chaveamento em sistemas de injeção monoponto (TBI).",
            .channels_required = 1,
            .recommended_probe = "Atenuador 20:1",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Pulsos de injeção frequentes sincronizados com cada meia volta.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_IP_MIV.amr",
            .help_guide_text = "Conecte com atenuador 20:1 no pino de comando da ECU do injetor monoponto.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_INJ_SP_I",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Injetor",
            .name_pt = "Injetor Monoponto (Corrente)",
            .name_en = "Single-point Injector (Current)",
            .objective = "Verificar saturação e pico de corrente em injetores monoponto de baixa impedância.",
            .channels_required = 1,
            .recommended_probe = "Garra CC-65 (10 mA/mV)",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Corrente de pico de até 4A.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_IP_MIC.amr",
            .help_guide_text = "Ligue a garra CC-65 no fio de alimentação do injetor monoponto.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_INJ_CRD",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Diesel",
            .name_pt = "Injetor Diesel Common Rail",
            .name_en = "Common Rail Diesel (Current/Voltage)",
            .objective = "Identificar pré-injeção, injeção principal e pós-injeção em alta pressão.",
            .channels_required = 4,
            .recommended_probe = "Atenuadores 20:1 em todos os canais",
            .test_conditions = "Motor Diesel em marcha-lenta.",
            .physical_quantities = "Tensão de comando de até 80V a 100V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ID_CRD.amr",
            .help_guide_text = "Monitore os 4 eletroinjetores simultaneamente com atenuadores 20:1 para verificar balanceamento entre cilindros.",
            .has_automated_analysis = false,
            .associated_preset_id = "ACT_INJECTOR_COMMON_RAIL"
        },
        {
            .id = "PROC_ACT_CANISTER",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Válvulas",
            .name_pt = "Válvula do Cânister (Purga)",
            .name_en = "Carbon Canister Solenoid Valve",
            .objective = "Verificar modulação PWM da válvula de purga de vapores de combustível.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Motor aquecido em marcha-lenta e aceleração moderada.",
            .physical_quantities = "Frequência PWM 10Hz a 30Hz, razão cíclica 0% a 100%.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_CCSV.amr",
            .help_guide_text = "Conecte CH1 ao terminal negativo de controle da válvula. Observe a variação do Duty Cycle.",
            .has_automated_analysis = false,
            .associated_preset_id = "ACT_CARBON_CANISTER"
        },
        {
            .id = "PROC_ACT_EGR",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Válvulas",
            .name_pt = "Válvula EGR (Recirculação de Gases)",
            .name_en = "Exhaust Gas Recirculation Solenoid Valve",
            .objective = "Verificar o acionamento e resposta da válvula EGR eletropneumática.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Motor em carga parcial (2000 RPM a 2500 RPM).",
            .physical_quantities = "Sinal PWM de comando 12V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ESV.amr",
            .help_guide_text = "Conecte a ponta 1X no pino de comando da eletroválvula EGR.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_FUEL_PUMP",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Bomba",
            .name_pt = "Bomba Elétrica de Combustível",
            .name_en = "Electronic Fuel Pump",
            .objective = "Avaliar o ripple de comutação das palhetas do coletor do motor elétrico da bomba.",
            .channels_required = 1,
            .recommended_probe = "Garra CC-65 (10 mA/mV)",
            .test_conditions = "Ignição ligada ou motor em funcionamento.",
            .physical_quantities = "Corrente média 3A a 6A, ondulação homogênea de comutação.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_FP.amr",
            .help_guide_text = "Instale a garra CC-65 no fusível ou relé da bomba de combustível para inspecionar os segmentos do coletor.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_ISCV_ROT",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Marcha-lenta",
            .name_pt = "Válvula de Marcha-Lenta Rotativa",
            .name_en = "Idle Speed Control Valve (Rotary)",
            .objective = "Verificar os dois enrolamentos de abertura e fechamento em PWM.",
            .channels_required = 2,
            .recommended_probe = "Pontas 1X",
            .test_conditions = "Motor em marcha-lenta com cargas adicionais (ar-condicionado ligado/desligado).",
            .physical_quantities = "Pulsos PWM complementares entre 100Hz e 300Hz.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ISCV_R.amr",
            .help_guide_text = "Conecte CH1 e CH2 aos terminais de controle dos enrolamentos da válvula.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_ISCV_EM",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Marcha-lenta",
            .name_pt = "Válvula de Marcha-Lenta Eletromagnética",
            .name_en = "Idle Speed Control Valve (Electromagnetic)",
            .objective = "Verificar modulação simples de marcha-lenta em solenoide linear.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta com variação de carga elétrica.",
            .physical_quantities = "Variação de Duty Cycle proporcional à compensação de carga.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_ISCV_E.amr",
            .help_guide_text = "Conecte CH1 ao terminal negativo de acionamento do atuador.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_STEPPER",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Motor de Passo",
            .name_pt = "Motor de Passo de Marcha-Lenta",
            .name_en = "Stepper Motor Example 1",
            .objective = "Verificar a sequência de fases (A1, A2, B1, B2) de acionamento do motor de passo.",
            .channels_required = 2,
            .recommended_probe = "Pontas 1X",
            .test_conditions = "Ligando e desligando a ignição.",
            .physical_quantities = "Trens de pulsos digitais 12V em quadratura de fase.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_SM_E1.amr",
            .help_guide_text = "Conecte CH1 e CH2 nas bobinas A e B do motor de passo para verificar avanço e recuo.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_VVT",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Comando Variável",
            .name_pt = "Comando de Válvulas Variável (VVT)",
            .name_en = "Variable Valve Timing",
            .objective = "Verificar acionamento PWM do solenoide de avanço do comando de válvulas.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Aceleração rápida acima de 2500 RPM com motor aquecido.",
            .physical_quantities = "Ativação PWM com aumento imediato do Duty Cycle.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_VVT.amr",
            .help_guide_text = "Conecte CH1 à eletroválvula do atuador hidráulico do comando variável.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_ACT_FAN",
            .category = DiagnosticCategory::Actuators,
            .subcategory = "Arrefecimento",
            .name_pt = "Eletroventilador de Velocidade Variável",
            .name_en = "Variable-Speed Cooling Fan",
            .objective = "Verificar o controle modulado da velocidade da ventoinha do radiador.",
            .channels_required = 2,
            .recommended_probe = "Pontas 1X",
            .test_conditions = "Temperatura do motor subindo até o acionamento do ventilador.",
            .physical_quantities = "Sinal PWM de controle e tensão de alimentação do motor.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_ACTUATORS_VSCF_FAN_ON.amr",
            .help_guide_text = "Monitore o sinal PWM da ECU para o módulo da ventoinha e a alimentação efetiva do motor.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        }
    };
    v.insert(v.end(), std::begin(items), std::end(items));
}

void append_sensors_procedures(std::vector<DiagnosticProcedure>& v) {
    const DiagnosticProcedure items[] = {
        {
            .id = "PROC_SEN_CKP_IND",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Rotação",
            .name_pt = "Sensor de Rotação (CKP Indutivo)",
            .name_en = "Crankshaft Inductive Running",
            .objective = "Verificar a integridade do enrolamento indutivo, amplitude CA e falha dos dentes.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Tensão Vpp 2V a 10V (crescente com RPM), intervalo de falha 60-2.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_C_I.amr",
            .help_guide_text = "Conecte CH1 ao terminal de sinal do sensor indutivo no conector do sensor.",
            .has_automated_analysis = false,
            .associated_preset_id = "SEN_CRANK_INDUCTIVE"
        },
        {
            .id = "PROC_SEN_CKP_HALL",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Rotação",
            .name_pt = "Sensor de Rotação (CKP Hall)",
            .name_en = "Crankshaft Hall Effect",
            .objective = "Inspecionar integridade da onda quadrada digital 0-5V do sensor Hall.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Nível baixo < 0.5V, nível alto > 4.5V, bordas verticais limpas.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_C_HE.amr",
            .help_guide_text = "Conecte CH1 ao fio de sinal do sensor de efeito Hall.",
            .has_automated_analysis = false,
            .associated_preset_id = "SEN_CRANK_HALL"
        },
        {
            .id = "PROC_SEN_CMP_IND",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Fase",
            .name_pt = "Sensor de Fase (CMP Indutivo)",
            .name_en = "Camshaft (Inductive)",
            .objective = "Verificar identificação de fase do cilindro 1 em comando de válvulas.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Pulso de sincronismo a cada 720 graus do virabrequim.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_D_IP_R.amr",
            .help_guide_text = "Ligue CH1 ao pino de sinal do sensor de fase no cabeçote.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_CMP_HALL",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Fase",
            .name_pt = "Sensor de Fase (CMP Hall)",
            .name_en = "Camshaft (Hall Effect)",
            .objective = "Verificar o sinal digital de posição do comando de válvulas.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta.",
            .physical_quantities = "Sinal lógico 0-5V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_D_HEP.amr",
            .help_guide_text = "Conecte CH1 ao pino de sinal Hall do comando de válvulas.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_LAMBDA_ZIRC",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Lambda",
            .name_pt = "Sonda Lambda (Zircônio)",
            .name_en = "Lambda Sensor Zirconia",
            .objective = "Monitorar a comutação rápida entre mistura rica (>0.8V) e pobre (<0.2V).",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Motor aquecido (temperatura > 80°C) em marcha-lenta e 2500 RPM.",
            .physical_quantities = "Tensão oscilante de 0.1V a 0.9V com período de 1s a 2s.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_L_Z.amr",
            .help_guide_text = "Conecte CH1 ao fio de sinal (frequentemente preto) da sonda lambda pré-catalisador.",
            .has_automated_analysis = false,
            .associated_preset_id = "SEN_LAMBDA_ZIRCONIA"
        },
        {
            .id = "PROC_SEN_LAMBDA_TIT",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Lambda",
            .name_pt = "Sonda Lambda (Titânio)",
            .name_en = "Lambda Sensor Titania",
            .objective = "Inspecionar sensor resistivo de titânio alimentado a 5V.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Motor aquecido.",
            .physical_quantities = "Oscilação entre 0.5V e 4.5V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_L_T.amr",
            .help_guide_text = "Conecte CH1 ao sinal da sonda de titânio (geralmente sonda de 5V).",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_LAMBDA_CAT",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Lambda",
            .name_pt = "Sondas Lambda Pré & Pós-Catalisador",
            .name_en = "Lambda Sensor Zirconia Pre & Post Cat",
            .objective = "Avaliar a eficiência de conversão catalítica do catalisador.",
            .channels_required = 2,
            .recommended_probe = "Pontas 1X em ambos os canais",
            .test_conditions = "Motor em marcha-lenta acelerada a 2500 RPM.",
            .physical_quantities = "Sonda 1 oscilando rapidamente; Sonda 2 praticamente estável em ~0.45V - 0.6V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_L_ZPPC.amr",
            .help_guide_text = "CH1 na sonda pré-catalisador e CH2 na sonda pós-catalisador.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_TPS_POT",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Borboleta",
            .name_pt = "Sensor TPS (Posição da Borboleta)",
            .name_en = "Throttle Position Potentiometer",
            .objective = "Detectar descontinuidades, ruídos de pista ou perda de contato durante a abertura.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Ignição ligada, motor parado, acionamento manual lento do pedal/borboleta.",
            .physical_quantities = "Subida contínua e suave de ~0.5V até ~4.5V sem interrupções.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_TP_TP.amr",
            .help_guide_text = "Conecte CH1 no fio de sinal do TPS. Abra a borboleta bem devagar até o fim de curso.",
            .has_automated_analysis = false,
            .associated_preset_id = "SEN_THROTTLE_POSITION"
        },
        {
            .id = "PROC_SEN_KNOCK",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Acústico",
            .name_pt = "Sensor de Detonação (Knock Sensor)",
            .name_en = "Knock Sensor",
            .objective = "Verificar a resposta piezoelétrica de vibração contra batida de pino.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Golpe leve no bloco do motor com chave metálica.",
            .physical_quantities = "Oscilação transitória de 0.5V a 2.0V amortecida em poucos milissegundos.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_KNOCK.amr",
            .help_guide_text = "Ligue CH1 nos pinos do sensor de detonação e aplique uma pequena vibração de ensaio.",
            .has_automated_analysis = false,
            .associated_preset_id = "SEN_KNOCK"
        },
        {
            .id = "PROC_SEN_MAP_ANALOG",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Pressão",
            .name_pt = "Sensor MAP Analógico (Pressão do Coletor)",
            .name_en = "MAP Analog",
            .objective = "Medir vácuo do coletor de admissão em marcha-lenta e aceleração plena.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta estável e snap throttle.",
            .physical_quantities = "~1.0V a 1.5V em marcha-lenta (alto vácuo), subindo a 4.5V em plena carga.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_M_A.amr",
            .help_guide_text = "Conecte CH1 ao sinal analógico do sensor MAP.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_MAP_DIG",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Pressão",
            .name_pt = "Sensor MAP Digital (Frequência)",
            .name_en = "MAP Digital",
            .objective = "Verificar modulação de frequência de sensores MAP digitais (ex: Ford).",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Variação de carga no motor.",
            .physical_quantities = "Frequência de 100Hz a 160Hz proporcional à pressão absoluta.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_M_D.amr",
            .help_guide_text = "Ligue CH1 na saída digital de frequência do sensor MAP.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_AFM_HW",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Vazão de Ar",
            .name_pt = "Sensor MAF (Fio Aquecido)",
            .name_en = "Air Flow Meter (Hot Wire)",
            .objective = "Verificar a curva de resposta da massa de ar admitida durante acelerações.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Marcha-lenta (~1.2V) e aceleração brusca (pico > 4.0V).",
            .physical_quantities = "Tensão contínua de 1.0V a 4.5V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_AFM_HW.amr",
            .help_guide_text = "Conecte CH1 ao pino de sinal do sensor MAF de filme/fio aquecido.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_AFM_VANE",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Vazão de Ar",
            .name_pt = "Sensor VAF (Palheta Móvel)",
            .name_en = "Air Flow Meter (Air Vane)",
            .objective = "Verificar pista de resistência mecânica de medidores de fluxo tipo palheta.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Aceleração lenta de motor.",
            .physical_quantities = "Sinal contínuo sem saltos bruscos decorrentes de desgaste da pista.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_AFM_AV.amr",
            .help_guide_text = "Conecte CH1 ao sinal potenciométrico do medidor VAF.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_ABS_ANALOG",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Freios ABS",
            .name_pt = "Sensor ABS Indutivo (Analógico)",
            .name_en = "ABS Analog Speed Sensor",
            .objective = "Avaliar sinal senoidal gerado pela coroa dentada da roda.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Girando a roda suspensa manualmente.",
            .physical_quantities = "Senoide CA com amplitude e frequência proporcionais à velocidade.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_ABS_A.amr",
            .help_guide_text = "Conecte CH1 aos terminais do sensor indutivo de roda do ABS.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_SEN_ABS_DIGITAL",
            .category = DiagnosticCategory::Sensors,
            .subcategory = "Freios ABS",
            .name_pt = "Sensor ABS Digital (Hall / Magnetorresistivo)",
            .name_en = "ABS Digital Speed Sensor",
            .objective = "Inspecionar pulsos de corrente ou tensão lógicos de velocidade da roda.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X ou Garra CC-65",
            .test_conditions = "Roda em rotação.",
            .physical_quantities = "Pulsos retangulares bem definidos.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_SENSORS_ABS_D.amr",
            .help_guide_text = "Monitore o sinal do sensor ativo de roda do sistema ABS.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        }
    };
    v.insert(v.end(), std::begin(items), std::end(items));
}

void append_bus_procedures(std::vector<DiagnosticProcedure>& v) {
    const DiagnosticProcedure items[] = {
        {
            .id = "PROC_BUS_CAN_LHLC",
            .category = DiagnosticCategory::CommunicationBus,
            .subcategory = "CAN Bus",
            .name_pt = "Rede CAN Bus (CAN-High + CAN-Low)",
            .name_en = "CAN Bus LH Long Capture",
            .objective = "Inspecionar a integridade do par trançado físico diferencial da rede CAN.",
            .channels_required = 2,
            .recommended_probe = "Pontas 1X em CH1 e CH2",
            .test_conditions = "Rede CAN em operação (chave de ignição ligada).",
            .physical_quantities = "Recessivo: 2.5V; Dominante: CAN-H ~3.5V, CAN-L ~1.5V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CAN_LHLC.amr",
            .help_guide_text = "CH1 no pino 6 (CAN-H) e CH2 no pino 14 (CAN-L) do conector OBD-II de 16 pinos. Aterra no pino 4 ou 5.",
            .has_automated_analysis = false,
            .associated_preset_id = "BUS_CAN_HIGH_LOW"
        },
        {
            .id = "PROC_BUS_CAN_DIFF",
            .category = DiagnosticCategory::CommunicationBus,
            .subcategory = "CAN Bus",
            .name_pt = "Rede CAN Bus (Tensão Diferencial)",
            .name_en = "CAN Bus Differential",
            .objective = "Visualizar a subtração CAN-H - CAN-L eliminando ruídos em modo comum.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X ou Canal Matemático",
            .test_conditions = "Rede em transmissão ativa.",
            .physical_quantities = "0V recessivo e ~2.0V dominante.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CAN_DV.amr",
            .help_guide_text = "Utilize ponta diferencial ou utilize a ferramenta de Canal Matemático CH1 - CH2 do osciloscópio.",
            .has_automated_analysis = false,
            .associated_preset_id = "BUS_CAN_DIFFERENTIAL"
        },
        {
            .id = "PROC_BUS_CAN_INTEG",
            .category = DiagnosticCategory::CommunicationBus,
            .subcategory = "CAN Bus",
            .name_pt = "Integridade de Sinal CAN (Bordas & Reflexões)",
            .name_en = "CAN Bus Signal Integrity",
            .objective = "Avaliar reflexões, terminação de 120 ohms e tempo de subida dos bits CAN.",
            .channels_required = 2,
            .recommended_probe = "Pontas 1X de alta frequência",
            .test_conditions = "Transmissão contínua em 500 kbps.",
            .physical_quantities = "Bordas de subida < 50ns, ausência de ringing excessivo.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CAN_SI.amr",
            .help_guide_text = "Verifique se a rede possui resistores terminais corretos inspecionando a forma de onda expandida no tempo.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_BUS_LIN",
            .category = DiagnosticCategory::CommunicationBus,
            .subcategory = "LIN Bus",
            .name_pt = "Barramento LIN Bus",
            .name_en = "LIN Bus Engine Off Diagnosis",
            .objective = "Verificar comunicação serial unifilar LIN em periféricos da carroceria.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Chave ligada e acionamento de periféricos (vidro elétrico, limpador, etc.).",
            .physical_quantities = "Comunicação 12V em taxas de 9600 a 19200 bps.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_BUS_K.amr",
            .help_guide_text = "Ligue CH1 ao fio de comunicação unifilar da rede LIN.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        }
    };
    v.insert(v.end(), std::begin(items), std::end(items));
}

void append_charging_procedures(std::vector<DiagnosticProcedure>& v) {
    const DiagnosticProcedure items[] = {
        {
            .id = "PROC_CS_CRANK_CV",
            .category = DiagnosticCategory::ChargingStarting,
            .subcategory = "Partida",
            .name_pt = "Partida (Queda de Tensão & Corrente)",
            .name_en = "Starting Circuits Current/Voltage (Cranking)",
            .objective = "Avaliar saúde da bateria, motor de arranque e resistência dos cabos principais.",
            .channels_required = 2,
            .recommended_probe = "CH1: Ponta 1X, CH2: Garra de Alta Amperagem CC-650 (1 A/mV)",
            .test_conditions = "Acionamento do motor de partida por 3 a 5 segundos com ignição desabilitada.",
            .physical_quantities = "Queda de tensão > 9.6V na bateria, pico de engrenamento 300A a 600A.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CS_CC_CV.amr",
            .help_guide_text = "CH1 nos polos da bateria. CH2 com garra CC-650 no cabo principal positivo ou negativo do arranque.",
            .has_automated_analysis = false,
            .associated_preset_id = "CS_CRANKING_CURR_VOLT"
        },
        {
            .id = "PROC_CS_ALT_RIPPLE",
            .category = DiagnosticCategory::ChargingStarting,
            .subcategory = "Alternador",
            .name_pt = "Ripple CA do Alternador & Diodos",
            .name_en = "Alternator AC Ripple/Diode Diagnosis",
            .objective = "Identificar diodos retificadores abertos ou em curto na ponte do alternador.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X acoplamento CA",
            .test_conditions = "Motor a 2000 RPM com faróis e ventilador ligados.",
            .physical_quantities = "Ondulação CA máxima permitida: < 0.5Vpp com 6 cristas homogêneas por volta.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CS_CC_ACRDT.amr",
            .help_guide_text = "Conecte CH1 aos bornes da bateria. Em caso de diodo queimado, surgem vales profundos ou picos acentuados.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_CS_REL_COMP_PETROL",
            .category = DiagnosticCategory::ChargingStarting,
            .subcategory = "Compressão",
            .name_pt = "Compressão Relativa (Gasolina/Etanol)",
            .name_en = "Relative Compression Petrol",
            .objective = "Comparar a compressão de todos os cilindros através do consumo de corrente do arranque.",
            .channels_required = 1,
            .recommended_probe = "Garra CC-650 (1 A/mV)",
            .test_conditions = "Arranque contínuo de 5 segundos com injeção/ignição desabilitadas.",
            .physical_quantities = "Picos de corrente de compressão uniformes com variação máxima de 10% a 15% entre cilindros.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CS_RC_PETROL.amr",
            .help_guide_text = "Desconecte os bicos injetores para impedir a partida. Posicione a garra CC-650 no cabo da bateria e dê a partida.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_CS_REL_COMP_DIESEL",
            .category = DiagnosticCategory::ChargingStarting,
            .subcategory = "Compressão",
            .name_pt = "Compressão Relativa (Diesel)",
            .name_en = "Relative Compression Diesel",
            .objective = "Avaliar compressão relativa em motores diesel de alta taxa de compressão.",
            .channels_required = 1,
            .recommended_probe = "Garra CC-650 (1 A/mV)",
            .test_conditions = "Arranque com regulador de pressão desconectado para impedir combustão.",
            .physical_quantities = "Picos altos e regulares de compressão entre cilindros.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CS_RC_DIESEL.amr",
            .help_guide_text = "Garra CC-650 no cabo principal do motor de arranque durante acionamento da chave.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_CS_START_DROP",
            .category = DiagnosticCategory::ChargingStarting,
            .subcategory = "Bateria",
            .name_pt = "Queda de Tensão no Arranque",
            .name_en = "Starting Voltage Drop",
            .objective = "Medir a resistência interna da bateria e a tensão mínima de partida.",
            .channels_required = 1,
            .recommended_probe = "Ponta 1X",
            .test_conditions = "Partida em motor frio.",
            .physical_quantities = "A tensão não deve cair abaixo de 9.6V em sistemas de 12V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CS_SVD.amr",
            .help_guide_text = "Ligue CH1 diretamente nos postes de chumbo da bateria.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        },
        {
            .id = "PROC_CS_24V_START",
            .category = DiagnosticCategory::ChargingStarting,
            .subcategory = "Caminhões / 24V",
            .name_pt = "Circuito de Carga e Partida 24V (Veículos Pesados)",
            .name_en = "Charging Circuits Current/Voltage Starting 24V",
            .objective = "Analisar partida e carga de alternador em caminhões e ônibus com sistema elétrico de 24V.",
            .channels_required = 2,
            .recommended_probe = "CH1: Ponta 1X (até 40V), CH2: Garra CC-650",
            .test_conditions = "Partida e marcha-lenta em veículo pesado 24V.",
            .physical_quantities = "Tensão nominal 24V, carga 28.0V a 28.8V, queda mínima na partida > 19.0V.",
            .reference_amr_file = "Hantek1008C/Auto/wfm/AM_CS_CC_CVS24V.amr",
            .help_guide_text = "CH1 na bateria de 24V. CH2 no cabo de força do motor de partida de 24V.",
            .has_automated_analysis = false,
            .associated_preset_id = ""
        }
    };
    v.insert(v.end(), std::begin(items), std::end(items));
}

} // namespace

const std::vector<DiagnosticProcedure>& AutomotiveCatalog::get_all_procedures() {
    static const std::vector<DiagnosticProcedure> catalog = []() {
        constexpr int INITIAL_PROCEDURE_CAPACITY = 50;
        std::vector<DiagnosticProcedure> v;
        v.reserve(INITIAL_PROCEDURE_CAPACITY);
        append_ignition_procedures(v);
        append_actuators_procedures(v);
        append_sensors_procedures(v);
        append_bus_procedures(v);
        append_charging_procedures(v);
        return v;
    }();
    return catalog;
}

std::vector<DiagnosticProcedure> AutomotiveCatalog::get_by_category(DiagnosticCategory cat) {
    const auto& all = get_all_procedures();
    std::vector<DiagnosticProcedure> result;
    for (const auto& proc : all) {
        if (proc.category == cat) {
            result.push_back(proc);
        }
    }
    return result;
}

std::vector<DiagnosticProcedure> AutomotiveCatalog::search(std::string_view query) {
    const auto& all = get_all_procedures();
    if (query.empty()) {
        return all;
    }

    const auto key = search_key(query);
    auto contains = [&](std::string_view field) {
        return search_key(field).find(key) != std::string::npos;
    };

    std::vector<DiagnosticProcedure> result;
    for (const auto& proc : all) {
        if (contains(to_string(proc.category)) ||
            contains(proc.id) ||
            contains(proc.name_pt) ||
            contains(proc.name_en) ||
            contains(proc.subcategory) ||
            contains(proc.objective) ||
            contains(proc.physical_quantities) ||
            contains(proc.recommended_probe)) {
            result.push_back(proc);
        }
    }
    return result;
}

std::optional<DiagnosticProcedure> AutomotiveCatalog::find_by_id(std::string_view id) {
    const auto& all = get_all_procedures();
    auto it = std::ranges::find_if(
        all, [&](const DiagnosticProcedure &proc) { return proc.id == id; });
    if (it != all.end()) {
        return *it;
    }
    return std::nullopt;
}

CatalogSummary AutomotiveCatalog::get_summary() {
    const auto& all = get_all_procedures();
    CatalogSummary s;
    s.total_procedures = all.size();
    for (const auto& proc : all) {
        switch (proc.category) {
            case DiagnosticCategory::Ignition: ++s.ignition_count; break;
            case DiagnosticCategory::Actuators: ++s.actuators_count; break;
            case DiagnosticCategory::Sensors: ++s.sensors_count; break;
            case DiagnosticCategory::CommunicationBus: ++s.bus_count; break;
            case DiagnosticCategory::ChargingStarting: ++s.charging_starting_count; break;
        }
        if (!proc.associated_preset_id.empty()) {
            ++s.with_preset_count;
        }
        if (proc.has_automated_analysis) {
            ++s.with_automated_analysis_count;
        }
        if (proc.has_reference()) {
            ++s.with_reference_count;
        }
    }
    return s;
}

} // namespace hantek::automotive
