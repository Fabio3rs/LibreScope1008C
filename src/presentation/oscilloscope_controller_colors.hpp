#pragma once
// Default channel colors shared by the controller's translation units.
#include <QColor>

#include <array>

namespace hantek::presentation {

inline const std::array<QColor, 8> OFFICIAL_CHANNEL_COLORS = {
    QColor(0xFF, 0xE6, 0x00), // CH1: Amarelo
    QColor(0x00, 0xE5, 0xFF), // CH2: Ciano
    QColor(0xFF, 0x00, 0x7F), // CH3: Magenta
    QColor(0x00, 0xE6, 0x76), // CH4: Verde
    QColor(0xFF, 0x91, 0x00), // CH5: Laranja
    QColor(0x29, 0x79, 0xFF), // CH6: Azul Elétrico
    QColor(0xD5, 0x00, 0xF9), // CH7: Violeta
    QColor(0xEC, 0xEF, 0xF1)  // CH8: Prata / Branco
};

} // namespace hantek::presentation
