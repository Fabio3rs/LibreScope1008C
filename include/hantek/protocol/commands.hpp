#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace hantek::protocol {

// Bulk endpoint packet size in the device descriptor.
inline constexpr std::size_t USB_BULK_PACKET_BYTES = 64;
inline constexpr int ANALOG_INPUT_CHANNELS = 8;

// B5/B6 each return a full packet. F7/F8 do the same, followed by a short FA.
inline constexpr int AMPLITUDE_TAIL_READ_BYTES = 56;
inline constexpr std::size_t ZERO_CALIBRATION_BYTES = 2 * USB_BULK_PACKET_BYTES;
inline constexpr std::size_t AMPLITUDE_CALIBRATION_BYTES = 2 * USB_BULK_PACKET_BYTES + AMPLITUDE_TAIL_READ_BYTES;

// Opcodes do protocolo USB do Hantek 1008C auditados em HTNTLVDll.dll e libsigrok
enum class CommandOpcode : uint8_t {
    Init               = 0xB0, // Handshake / Inicializacao
    StartWatch         = 0xF3, // Keepalive / Watchdog ping (~250 ms)
    EndWatch           = 0xF4, // Fim de monitoramento
    SetGND             = 0xF5, // Auto-zero calibração (conecta entradas a GND)
    ExitGND            = 0xF6, // Retorna entradas para sinal externo
    SetChannelCount    = 0xA0, // Quantidade de canais fisicos (arredonda impares)
    SetChannelOpen     = 0xAA, // Mascara de canais habilitados (8 bytes de 0 ou 1)
    SetChannelVolt     = 0xA2, // Faixa de ganho/tensao dos 8 canais (1, 2 ou 3)
    SetSampleRate      = 0xA3, // Divisor de taxa de amostragem
    SetHTrigPos        = 0xAC, // Posicao horizontal / timebase (3 inteiros big-endian)
    SetTriggerSource   = 0xAB, // Alias para SetTrigLevel
    SetTrigLevel       = 0xAB, // Nivel de trigger DAC 12-bit (high, low)
    SetTriggerInfo     = 0xC1, // Fonte e borda de subida/descida do trigger
    TriggerEnable      = 0xC0, // Habilita trigger por hardware
    ForceTrigger       = 0xC2, // Disparo forcado por software
    StartCapture       = 0xA4, // Disparo de aquisicao (0x01: normal, 0x02: roll)
    PollCapture        = 0xA5, // Consulta estado de conclusao (enviado com 0x5A)
    QueryBankLength    = 0xC6, // Consulta tamanho do banco (bancos 0x02 e 0x03)
    ReadBankChunk      = 0xA6, // Requisita pacote de 64 bytes do banco
    ReadRollChunk      = 0xC7, // Requisita pacote do modo Roll
    ReadRollAux        = 0xC8, // Leitura auxiliar do modo Roll
    ReadScanChunk      = 0xC9, // Requisita pacote do modo Scan
    ReadScanAux        = 0xCA, // Leitura auxiliar do modo Scan
    SetGeneratorTimeUS = 0xB9, // Temporizacao do gerador em microssegundos
    SetGeneratorOut    = 0xB7, // Padrao de saida digital do gerador
    DdsDownload        = 0xBB, // Nome legado para configuração de saída do gerador
    DigitalPatternChunk = 0xB8, // Bloco de posições digitais do editor
    DigitalPatternLength = 0xBF, // Contagem de posições digitais
    QueryGeneratorPattern = 0xBA, // Leitura de padrão do gerador (readback da tabela)
    SetIOEnableProgram = 0xBC, // Habilita modo de programacao I/O
    SaveToDevice       = 0xEA, // Grava velocidade/configuracao no dispositivo
    WriteCalDataBank1  = 0xB1, // Escrita de calibracao de zero (bloco 1, 32B)
    WriteCalDataBank2  = 0xB2, // Escrita de calibracao de zero (bloco 2, 32B)
    WriteCalDataBank3  = 0xB3, // Escrita de calibracao de zero (bloco 3, 32B)
    WriteCalDataBank4  = 0xB4, // Escrita de calibracao de zero (bloco 4, 32B)
    ReadCalDataBank1   = 0xB5, // Leitura de calibracao de offset (banco 1)
    ReadCalDataBank2   = 0xB6, // Leitura de calibracao de offset (banco 2)
    GetCalTemperature  = 0xE5, // Leitura de temperatura de calibracao de fabrica
    StartTemperature   = 0xE4, // Inicia amostragem do sensor de temperatura
    ReadTemperature    = 0xE6, // Leitura de palavras do sensor de temperatura
    GetArmVersion      = 0xE9, // Consulta versao do microcontrolador ARM
    WriteAmpCalBank1   = 0xF1, // Escrita de calibracao de ganho (bloco 1, 63B)
    WriteAmpCalBank2   = 0xF2, // Escrita de calibracao de ganho (bloco 2, 63B)
    WriteAmpCalBank3   = 0xF9, // Escrita de calibracao de ganho (bloco 3, 58B)
    ReadAmpCalBank1    = 0xF7, // Leitura calibracao de ganho (bloco 1)
    ReadAmpCalBank2    = 0xF8, // Leitura calibracao de ganho (bloco 2)
    ReadAmpCalBank3    = 0xFA  // Leitura calibracao de ganho (bloco 3)
};

[[nodiscard]] constexpr std::string_view to_string(CommandOpcode op) noexcept {
    switch (op) {
        case CommandOpcode::Init: return "Init (0xB0)";
        case CommandOpcode::StartWatch: return "StartWatch (0xF3)";
        case CommandOpcode::EndWatch: return "EndWatch (0xF4)";
        case CommandOpcode::SetGND: return "SetGND (0xF5)";
        case CommandOpcode::ExitGND: return "ExitGND (0xF6)";
        case CommandOpcode::SetChannelCount: return "SetChannelCount (0xA0)";
        case CommandOpcode::SetChannelOpen: return "SetChannelOpen (0xAA)";
        case CommandOpcode::SetChannelVolt: return "SetChannelVolt (0xA2)";
        case CommandOpcode::SetSampleRate: return "SetSampleRate (0xA3)";
        case CommandOpcode::SetHTrigPos: return "SetHTrigPos (0xAC)";
        case CommandOpcode::SetTrigLevel: return "SetTrigLevel (0xAB)";
        case CommandOpcode::SetTriggerInfo: return "SetTriggerInfo (0xC1)";
        case CommandOpcode::TriggerEnable: return "TriggerEnable (0xC0)";
        case CommandOpcode::ForceTrigger: return "ForceTrigger (0xC2)";
        case CommandOpcode::StartCapture: return "StartCapture (0xA4)";
        case CommandOpcode::PollCapture: return "PollCapture (0xA5)";
        case CommandOpcode::QueryBankLength: return "QueryBankLength (0xC6)";
        case CommandOpcode::ReadBankChunk: return "ReadBankChunk (0xA6)";
        case CommandOpcode::ReadRollChunk: return "ReadRollChunk (0xC7)";
        case CommandOpcode::ReadRollAux: return "ReadRollAux (0xC8)";
        case CommandOpcode::ReadScanChunk: return "ReadScanChunk (0xC9)";
        case CommandOpcode::ReadScanAux: return "ReadScanAux (0xCA)";
        case CommandOpcode::SetGeneratorTimeUS: return "SetGeneratorTimeUS (0xB9)";
        case CommandOpcode::SetGeneratorOut: return "SetGeneratorOut (0xB7)";
        case CommandOpcode::DdsDownload: return "DdsDownload (0xBB)";
        case CommandOpcode::DigitalPatternChunk: return "DigitalPatternChunk (0xB8)";
        case CommandOpcode::DigitalPatternLength: return "DigitalPatternLength (0xBF)";
        case CommandOpcode::QueryGeneratorPattern: return "QueryGeneratorPattern (0xBA)";
        case CommandOpcode::SetIOEnableProgram: return "SetIOEnableProgram (0xBC)";
        case CommandOpcode::SaveToDevice: return "SaveToDevice (0xEA)";
        case CommandOpcode::WriteCalDataBank1: return "WriteCalDataBank1 (0xB1)";
        case CommandOpcode::WriteCalDataBank2: return "WriteCalDataBank2 (0xB2)";
        case CommandOpcode::WriteCalDataBank3: return "WriteCalDataBank3 (0xB3)";
        case CommandOpcode::WriteCalDataBank4: return "WriteCalDataBank4 (0xB4)";
        case CommandOpcode::ReadCalDataBank1: return "ReadCalDataBank1 (0xB5)";
        case CommandOpcode::ReadCalDataBank2: return "ReadCalDataBank2 (0xB6)";
        case CommandOpcode::GetCalTemperature: return "GetCalTemperature (0xE5)";
        case CommandOpcode::StartTemperature: return "StartTemperature (0xE4)";
        case CommandOpcode::ReadTemperature: return "ReadTemperature (0xE6)";
        case CommandOpcode::GetArmVersion: return "GetArmVersion (0xE9)";
        case CommandOpcode::WriteAmpCalBank1: return "WriteAmpCalBank1 (0xF1)";
        case CommandOpcode::WriteAmpCalBank2: return "WriteAmpCalBank2 (0xF2)";
        case CommandOpcode::WriteAmpCalBank3: return "WriteAmpCalBank3 (0xF9)";
        case CommandOpcode::ReadAmpCalBank1: return "ReadAmpCalBank1 (0xF7)";
        case CommandOpcode::ReadAmpCalBank2: return "ReadAmpCalBank2 (0xF8)";
        case CommandOpcode::ReadAmpCalBank3: return "ReadAmpCalBank3 (0xFA)";
    }
    return "Unknown Opcode";
}

} // namespace hantek::protocol
