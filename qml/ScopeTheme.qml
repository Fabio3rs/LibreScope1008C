pragma Singleton
import QtQuick

QtObject {
    id: theme

    // Superfícies e Fundos Automotivos Escuros
    readonly property color backgroundDark: "#0D1117"
    readonly property color surfaceDark: "#161B22"
    readonly property color surfaceRaised: "#1E2736"
    readonly property color surfaceOverlay: "#242E3D"
    readonly property color gridBackground: "#080B10"
    
    // Bordas e Divisores
    readonly property color border: "#30363D"
    readonly property color borderLight: "#484F58"
    readonly property color borderHighlight: "#58A6FF"
    readonly property color divider: "#21262D"

    // Textos e Ícones
    readonly property color textPrimary: "#F0F6FC"
    readonly property color textSecondary: "#8B949E"
    readonly property color textMuted: "#6E7681"
    readonly property color textInverse: "#010409"
    readonly property color textLink: "#58A6FF"

    // Cores de Estado
    readonly property color stateRun: "#238636"
    readonly property color stateRunHover: "#2EA043"
    readonly property color stateStop: "#DA3633"
    readonly property color stateStopHover: "#F85149"
    readonly property color stateRecording: "#F85149"
    readonly property color stateWarning: "#D29922"
    readonly property color stateInfo: "#388BFD"
    readonly property color stateNeutral: "#30363D"

    // Paleta Oficial Hantek 1008C (8 Canais Analógicos)
    readonly property var channelColors: [
        "#FFE600", // CH1 Amarelo
        "#00E5FF", // CH2 Ciano
        "#FF007F", // CH3 Magenta
        "#00E676", // CH4 Verde
        "#FF9100", // CH5 Laranja
        "#2979FF", // CH6 Azul Elétrico
        "#D500F9", // CH7 Violeta
        "#ECEFF1"  // CH8 Prata / Branco
    ]

    // Cores de texto com contraste garantido sobre cada canal
    readonly property var channelTextColors: [
        "#000000", // CH1
        "#000000", // CH2
        "#FFFFFF", // CH3
        "#000000", // CH4
        "#000000", // CH5
        "#FFFFFF", // CH6
        "#FFFFFF", // CH7
        "#000000"  // CH8
    ]

    function getChannelColor(index) {
        if (index >= 0 && index < channelColors.length) return channelColors[index]
        return "#FFFFFF"
    }

    function getChannelTextColor(index) {
        if (index >= 0 && index < channelTextColors.length) return channelTextColors[index]
        return "#000000"
    }

    // Tipografia
    readonly property string fontSans: "Segoe UI, -apple-system, BlinkMacSystemFont, Noto Sans, Roboto, Ubuntu, Arial, sans-serif"
    readonly property string fontMono: "Consolas, SF Mono, JetBrains Mono, Roboto Mono, monospace"

    readonly property int fontSizeTiny: 10
    readonly property int fontSizeSmall: 11
    readonly property int fontSizeNormal: 13
    readonly property int fontSizeMedium: 15
    readonly property int fontSizeLarge: 18
    readonly property int fontSizeTitle: 20

    // Métricas e Alvos Táteis (Touch-First)
    readonly property int touchMinTarget: 48
    readonly property int touchComfortTarget: 52
    readonly property int buttonHeightSmall: 44
    readonly property int buttonHeightStandard: 48

    // Espaçamentos e Cantos
    readonly property int spacingTiny: 4
    readonly property int spacingSmall: 8
    readonly property int spacingMedium: 12
    readonly property int spacingLarge: 16
    readonly property int radiusSmall: 4
    readonly property int radiusMedium: 6
    readonly property int radiusLarge: 10

    // Animações
    readonly property int animFast: 150
    readonly property int animStandard: 250
}
