#pragma once

#include <cstdint>
#include <string_view>

namespace hantek::protocol {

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
    SetTriggerSource   = 0xAB, // Canal de trigger e polaridade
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
    DdsDownload        = 0xBB  // Download de tabela de forma de onda DDS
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
        case CommandOpcode::SetTriggerSource: return "SetTriggerSource (0xAB)";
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
    }
    return "Unknown Opcode";
}

} // namespace hantek::protocol
