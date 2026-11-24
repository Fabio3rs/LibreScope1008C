pragma Singleton
import QtQuick

QtObject {
    id: theme

    // Tema ativo: "automotive_dark", "light", "high_contrast"
    property string activeTheme: "automotive_dark"

    // Superfícies e Fundos
    readonly property color backgroundDark: activeTheme === "light" ? "#F0F4F8" : (activeTheme === "high_contrast" ? "#000000" : "#0D1117")
    readonly property color surfaceDark: activeTheme === "light" ? "#FFFFFF" : (activeTheme === "high_contrast" ? "#0A0A0A" : "#161B22")
    readonly property color surfaceRaised: activeTheme === "light" ? "#E2E8F0" : (activeTheme === "high_contrast" ? "#141414" : "#1E2736")
    readonly property color surfaceOverlay: activeTheme === "light" ? "#CBD5E1" : (activeTheme === "high_contrast" ? "#1E1E1E" : "#242E3D")
    readonly property color gridBackground: activeTheme === "light" ? "#FFFFFF" : (activeTheme === "high_contrast" ? "#000000" : "#080B10")
    
    // Bordas e Divisores
    readonly property color border: activeTheme === "light" ? "#94A3B8" : (activeTheme === "high_contrast" ? "#FFFFFF" : "#30363D")
    readonly property color borderLight: activeTheme === "light" ? "#CBD5E1" : (activeTheme === "high_contrast" ? "#FFFFFF" : "#484F58")
    readonly property color borderHighlight: activeTheme === "light" ? "#0284C7" : (activeTheme === "high_contrast" ? "#00FFFF" : "#58A6FF")
    readonly property color divider: activeTheme === "light" ? "#E2E8F0" : (activeTheme === "high_contrast" ? "#333333" : "#21262D")

    // Textos e Ícones
    readonly property color textPrimary: activeTheme === "light" ? "#0F172A" : (activeTheme === "high_contrast" ? "#FFFFFF" : "#F0F6FC")
    readonly property color textSecondary: activeTheme === "light" ? "#475569" : (activeTheme === "high_contrast" ? "#FFFF00" : "#8B949E")
    readonly property color textMuted: activeTheme === "light" ? "#64748B" : (activeTheme === "high_contrast" ? "#AAAAAA" : "#6E7681")
    readonly property color textInverse: activeTheme === "light" ? "#F8FAFC" : "#010409"
    readonly property color textLink: activeTheme === "light" ? "#0284C7" : (activeTheme === "high_contrast" ? "#00FFFF" : "#58A6FF")

    // Cores de Estado
    readonly property color stateRun: activeTheme === "light" ? "#16A34A" : "#238636"
    readonly property color stateRunHover: activeTheme === "light" ? "#15803D" : "#2EA043"
    readonly property color stateStop: activeTheme === "light" ? "#DC2626" : "#DA3633"
    readonly property color stateStopHover: activeTheme === "light" ? "#B91C1C" : "#F85149"
    readonly property color stateRecording: "#F85149"
    readonly property color stateWarning: activeTheme === "light" ? "#D97706" : "#D29922"
    readonly property color stateInfo: activeTheme === "light" ? "#2563EB" : "#388BFD"
    readonly property color stateNeutral: activeTheme === "light" ? "#94A3B8" : "#30363D"

    // Paletas dos 8 Canais Analógicos por Tema
    readonly property var channelColorsDark: [
        "#FFE600", // CH1 Amarelo
        "#00E5FF", // CH2 Ciano
        "#FF007F", // CH3 Magenta
        "#00E676", // CH4 Verde
        "#FF9100", // CH5 Laranja
        "#2979FF", // CH6 Azul Elétrico
        "#D500F9", // CH7 Violeta
        "#ECEFF1"  // CH8 Prata / Branco
    ]

    readonly property var channelColorsLight: [
        "#B45309", // CH1 Âmbar
        "#0284C7", // CH2 Azul Celeste
        "#BE185D", // CH3 Magenta Escuro
        "#15803D", // CH4 Verde Floresta
        "#C2410C", // CH5 Laranja Queimado
        "#1D4ED8", // CH6 Azul Royal
        "#7E22CE", // CH7 Roxo Profundo
        "#334155"  // CH8 Cinza Escuro
    ]

    readonly property var channelColorsHighContrast: [
        "#FFFF00", // CH1 Amarelo Puro
        "#00FFFF", // CH2 Ciano Puro
        "#FF00FF", // CH3 Magenta Puro
        "#00FF00", // CH4 Verde Puro
        "#FF8000", // CH5 Laranja Puro
        "#0080FF", // CH6 Azul Puro
        "#C000FF", // CH7 Violeta Puro
        "#FFFFFF"  // CH8 Branco Puro
    ]

    readonly property var channelColors: activeTheme === "light" ? channelColorsLight
        : (activeTheme === "high_contrast" ? channelColorsHighContrast : channelColorsDark)

    readonly property var channelTextColors: activeTheme === "light"
        ? ["#FFFFFF", "#FFFFFF", "#FFFFFF", "#FFFFFF", "#FFFFFF", "#FFFFFF", "#FFFFFF", "#FFFFFF"]
        : (activeTheme === "high_contrast"
           ? ["#000000", "#000000", "#000000", "#000000", "#000000", "#000000", "#000000", "#000000"]
           : ["#000000", "#000000", "#FFFFFF", "#000000", "#000000", "#FFFFFF", "#FFFFFF", "#000000"])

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
