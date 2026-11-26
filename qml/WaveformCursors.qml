import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Item {
    id: root

    property bool showCursors: false
    property var controller: null
    property var waveformItem: null

    // Canal ativo para medição vertical (0 a 7)
    property int activeChannel: (controller && controller.triggerChannel >= 0) ? controller.triggerChannel : 0

    // Posições normalizadas na tela (0.0 a 1.0)
    property real t1Norm: 0.25
    property real t2Norm: 0.75
    property real v1Norm: 0.35 // do topo (0 = topo, 1 = fundo)
    property real v2Norm: 0.65

    visible: showCursors
    anchors.fill: parent

    // Propriedades derivadas de visualização (zoom e pan)
    readonly property real zoom: (waveformItem && waveformItem.zoom > 0) ? waveformItem.zoom : 1.0
    readonly property real pan: waveformItem ? waveformItem.pan : 0.0

    // Metadados reais de aquisição do canal ativo
    property real sampleRate: (controller && controller.channelSampleRate > 0) ? controller.channelSampleRate : 0.0
    property int sampleCount: 0
    property real rawTimeSpan: 0.0

    // Escala vertical e calibração do canal ativo
    property real voltDiv: 1.0
    property real offsetVolts: 0.0
    property string physicalUnit: "V"
    readonly property string levelSymbol: ["V", "mV", "kV"].includes(physicalUnit) ? "V" :
        (["A", "mA"].includes(physicalUnit) ? "I" : "")
    readonly property color channelColor: controller ? controller.getChannelColor(activeChannel) : ScopeTheme.getChannelColor(activeChannel)

    function updateChannelScaling() {
        if (!controller) return
        voltDiv = controller.getChannelVoltDiv(activeChannel)
        offsetVolts = controller.getChannelOffset(activeChannel)
        physicalUnit = controller.getChannelUnit(activeChannel)
    }

    function updateData() {
        if (!controller) return
        physicalUnit = controller.getChannelUnit(activeChannel)
        sampleRate = (controller.channelSampleRate > 0) ? controller.channelSampleRate : 0.0
        var cnt = controller.getChannelSampleCount(activeChannel)
        if (cnt <= 0 && controller.sampleCount > 0) cnt = controller.sampleCount
        sampleCount = cnt
        var span = controller.getChannelTimeSpan(activeChannel)
        if (span <= 0.0 && controller.timeSpanSeconds > 0.0) span = controller.timeSpanSeconds
        if (span <= 0.0 && sampleCount > 1 && sampleRate > 0.0) span = (sampleCount - 1) / sampleRate
        rawTimeSpan = span
    }

    onActiveChannelChanged: {
        updateChannelScaling()
        updateData()
    }
    onControllerChanged: {
        updateChannelScaling()
        updateData()
    }

    Connections {
        target: controller
        function onDataUpdated() { root.updateData() }
        function onChannelConfigChanged(ch) {
            if (ch === root.activeChannel) root.updateChannelScaling()
        }
    }

    Component.onCompleted: {
        updateChannelScaling()
        updateData()
    }

    readonly property bool hasValidData: sampleCount > 0 && sampleRate > 0.0 && rawTimeSpan > 0.0

    // Intervalo temporal visível na tela
    readonly property real visibleTimeSpan: hasValidData ? (rawTimeSpan / zoom) : 0.0
    // Origem temporal (tempo no canto esquerdo x=0)
    readonly property real timeOrigin: hasValidData ? ((0.5 + (pan - 0.5) / zoom) * rawTimeSpan) : 0.0

    // Posições temporais absolutas dos cursores (em segundos)
    readonly property real t1Seconds: hasValidData ? (timeOrigin + t1Norm * visibleTimeSpan) : 0.0
    readonly property real t2Seconds: hasValidData ? (timeOrigin + t2Norm * visibleTimeSpan) : 0.0
    readonly property real dtSeconds: hasValidData ? Math.abs(t2Norm - t1Norm) * visibleTimeSpan : 0.0
    readonly property real dtMillis: dtSeconds * 1000.0
    readonly property real freqHz: dtSeconds > 1e-9 ? (1.0 / dtSeconds) : 0.0

    // Valores físicos de tensão dos cursores
    readonly property real v1Volts: (0.5 - v1Norm) * 8.0 * voltDiv + offsetVolts
    readonly property real v2Volts: (0.5 - v2Norm) * 8.0 * voltDiv + offsetVolts
    readonly property real dvVolts: Math.abs(v1Volts - v2Volts)

    // Funções de conversão bidirecionais
    function xNormToTime(xNorm) {
        if (!hasValidData) return 0.0
        return (0.5 + (pan - 0.5 + xNorm) / zoom) * rawTimeSpan
    }

    function timeToXNorm(t) {
        if (!hasValidData || visibleTimeSpan <= 0) return 0.5
        return (t - timeOrigin) / visibleTimeSpan
    }

    function yNormToVolts(yNorm) {
        return (0.5 - yNorm) * 8.0 * voltDiv + offsetVolts
    }

    function voltsToYNorm(v) {
        if (voltDiv <= 0) return 0.5
        return 0.5 - (v - offsetVolts) / (8.0 * voltDiv)
    }

    function formatTime(s) {
        if (!hasValidData) return "—"
        var absS = Math.abs(s)
        if (absS >= 1.0) return s.toFixed(4) + " s"
        if (absS >= 0.001) return (s * 1000.0).toFixed(3) + " ms"
        if (absS >= 0.000001) return (s * 1000000.0).toFixed(2) + " µs"
        return (s * 1000000000.0).toFixed(1) + " ns"
    }

    function formatFreq(hz) {
        if (!hasValidData || hz <= 0) return "—"
        if (hz >= 1000000) return (hz / 1000000).toFixed(3) + " MHz"
        if (hz >= 1000) return (hz / 1000).toFixed(2) + " kHz"
        return hz.toFixed(1) + " Hz"
    }

    function formatLevel(v) {
        if (!Number.isFinite(v)) return "—"
        var absV = Math.abs(v)
        if (physicalUnit === "V" && absV < 1.0)
            return (v * 1000.0).toFixed(1) + " mV"
        return v.toFixed(3) + (physicalUnit ? " " + physicalUnit : "")
    }

    // 1. Linha Vertical T1 (Azul Ciano)
    Item {
        id: lineT1
        x: Math.round(root.t1Norm * root.width) - 1
        y: 0
        width: 2
        height: root.height

        Rectangle {
            anchors.fill: parent
            color: "#00E5FF"
            opacity: 0.85
        }

        // Alça tátil superior para arrastar T1
        Rectangle {
            id: handleT1
            width: 44
            height: 32
            radius: 4
            color: dragT1.pressed ? "#00E5FF" : "#161B22"
            border.color: "#00E5FF"
            border.width: 1.5
            x: -width / 2 + 1
            y: 4

            Text {
                anchors.centerIn: parent
                text: "T1"
                color: dragT1.pressed ? "#000000" : "#00E5FF"
                font.bold: true
                font.pixelSize: 12
            }

            MouseArea {
                id: dragT1
                anchors.centerIn: parent
                width: Math.max(48, parent.width + 12)
                height: Math.max(48, parent.height + 12)
                cursorShape: Qt.SizeHorCursor
                preventStealing: true

                property real grabOffsetX: 0
                onPressed: (mouse) => {
                    grabOffsetX = mouse.x - width / 2
                }
                onPositionChanged: (mouse) => {
                    if (pressed && root.width > 0) {
                        var scenePt = mapToItem(root, mouse.x - grabOffsetX, mouse.y)
                        root.t1Norm = Math.max(0.005, Math.min(0.995, scenePt.x / root.width))
                    }
                }
            }
        }
    }

    // 2. Linha Vertical T2 (Magenta)
    Item {
        id: lineT2
        x: Math.round(root.t2Norm * root.width) - 1
        y: 0
        width: 2
        height: root.height

        Rectangle {
            anchors.fill: parent
            color: "#FF007F"
            opacity: 0.85
        }

        // Alça tátil superior para arrastar T2 (deslocada verticalmente para evitar sobreposição)
        Rectangle {
            id: handleT2
            width: 44
            height: 32
            radius: 4
            color: dragT2.pressed ? "#FF007F" : "#161B22"
            border.color: "#FF007F"
            border.width: 1.5
            x: -width / 2 + 1
            y: 40

            Text {
                anchors.centerIn: parent
                text: "T2"
                color: dragT2.pressed ? "#000000" : "#FF007F"
                font.bold: true
                font.pixelSize: 12
            }

            MouseArea {
                id: dragT2
                anchors.centerIn: parent
                width: Math.max(48, parent.width + 12)
                height: Math.max(48, parent.height + 12)
                cursorShape: Qt.SizeHorCursor
                preventStealing: true

                property real grabOffsetX: 0
                onPressed: (mouse) => {
                    grabOffsetX = mouse.x - width / 2
                }
                onPositionChanged: (mouse) => {
                    if (pressed && root.width > 0) {
                        var scenePt = mapToItem(root, mouse.x - grabOffsetX, mouse.y)
                        root.t2Norm = Math.max(0.005, Math.min(0.995, scenePt.x / root.width))
                    }
                }
            }
        }
    }

    // 3. Linha Horizontal V1 (Amarelo)
    Item {
        id: lineV1
        x: 0
        y: Math.round(root.v1Norm * root.height) - 1
        width: root.width
        height: 2

        Rectangle {
            anchors.fill: parent
            color: "#FFE600"
            opacity: 0.75
        }

        // Alça tátil lateral para arrastar V1
        Rectangle {
            id: handleV1
            width: 40
            height: 30
            radius: 4
            color: dragV1.pressed ? "#FFE600" : "#161B22"
            border.color: "#FFE600"
            border.width: 1.5
            x: root.width - width - 6
            y: -height / 2 + 1

            Text {
                anchors.centerIn: parent
                text: "V1"
                color: dragV1.pressed ? "#000000" : "#FFE600"
                font.bold: true
                font.pixelSize: 12
            }

            MouseArea {
                id: dragV1
                anchors.centerIn: parent
                width: Math.max(48, parent.width + 12)
                height: Math.max(48, parent.height + 12)
                cursorShape: Qt.SizeVerCursor
                preventStealing: true

                property real grabOffsetY: 0
                onPressed: (mouse) => {
                    grabOffsetY = mouse.y - height / 2
                }
                onPositionChanged: (mouse) => {
                    if (pressed && root.height > 0) {
                        var scenePt = mapToItem(root, mouse.x, mouse.y - grabOffsetY)
                        root.v1Norm = Math.max(0.01, Math.min(0.99, scenePt.y / root.height))
                    }
                }
            }
        }
    }

    // 4. Linha Horizontal V2 (Verde)
    Item {
        id: lineV2
        x: 0
        y: Math.round(root.v2Norm * root.height) - 1
        width: root.width
        height: 2

        Rectangle {
            anchors.fill: parent
            color: "#00E676"
            opacity: 0.75
        }

        // Alça tátil lateral para arrastar V2
        Rectangle {
            id: handleV2
            width: 40
            height: 30
            radius: 4
            color: dragV2.pressed ? "#00E676" : "#161B22"
            border.color: "#00E676"
            border.width: 1.5
            x: root.width - width - 50 // deslocado horizontalmente para não colidir com V1 quando próximas
            y: -height / 2 + 1

            Text {
                anchors.centerIn: parent
                text: "V2"
                color: dragV2.pressed ? "#000000" : "#00E676"
                font.bold: true
                font.pixelSize: 12
            }

            MouseArea {
                id: dragV2
                anchors.centerIn: parent
                width: Math.max(48, parent.width + 12)
                height: Math.max(48, parent.height + 12)
                cursorShape: Qt.SizeVerCursor
                preventStealing: true

                property real grabOffsetY: 0
                onPressed: (mouse) => {
                    grabOffsetY = mouse.y - height / 2
                }
                onPositionChanged: (mouse) => {
                    if (pressed && root.height > 0) {
                        var scenePt = mapToItem(root, mouse.x, mouse.y - grabOffsetY)
                        root.v2Norm = Math.max(0.01, Math.min(0.99, scenePt.y / root.height))
                    }
                }
            }
        }
    }

    // 5. Painel Flutuante de Leitura dos Cursores (Δt, 1/Δt, ΔV, V1, V2)
    Rectangle {
        id: cursorReadout
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 8
        width: Math.min(parent.width - 16, readoutRow.implicitWidth + 20)
        height: 40
        radius: 6
        color: "#E6161B22"
        border.color: ScopeTheme.border
        border.width: 1

        RowLayout {
            id: readoutRow
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 10

            // Seletor rápido de canal ativo para os cursores
            Rectangle {
                Layout.preferredWidth: 42
                Layout.preferredHeight: 26
                radius: 4
                color: root.channelColor
                Text {
                    anchors.centerIn: parent
                    text: "CH" + (root.activeChannel + 1)
                    color: ScopeTheme.getChannelTextColor(root.activeChannel)
                    font.bold: true
                    font.pixelSize: 11
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        root.activeChannel = (root.activeChannel + 1) % 8
                    }
                }
            }

            Rectangle { width: 1; Layout.preferredHeight: 20; color: ScopeTheme.border }

            // Δt
            Row {
                spacing: 4
                Layout.alignment: Qt.AlignVCenter
                Text { text: "Δt:"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 11 }
                Text {
                    text: root.formatTime(root.dtSeconds)
                    color: "#58A6FF"
                    font.bold: true
                    font.family: ScopeTheme.fontMono
                    font.pixelSize: 12
                }
            }

            Rectangle { width: 1; Layout.preferredHeight: 20; color: ScopeTheme.border }

            // 1/Δt (Frequência)
            Row {
                spacing: 4
                Layout.alignment: Qt.AlignVCenter
                Text { text: "1/Δt:"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 11 }
                Text {
                    text: root.formatFreq(root.freqHz)
                    color: "#7EE787"
                    font.bold: true
                    font.family: ScopeTheme.fontMono
                    font.pixelSize: 12
                }
            }

            Rectangle { width: 1; Layout.preferredHeight: 20; color: ScopeTheme.border }

            // ΔV
            Row {
                spacing: 4
                Layout.alignment: Qt.AlignVCenter
                Text { text: "Δ" + root.levelSymbol + ":"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 11 }
                Text {
                    objectName: "cursorLevelDelta"
                    text: root.formatLevel(root.dvVolts)
                    color: "#FFE600"
                    font.bold: true
                    font.family: ScopeTheme.fontMono
                    font.pixelSize: 12
                }
            }

            // V1 e V2 detalhados se houver espaço (largura >= 640)
            Row {
                visible: root.width >= 640
                spacing: 8
                Layout.alignment: Qt.AlignVCenter
                Text {
                    text: root.levelSymbol + "1: " + root.formatLevel(root.v1Volts)
                    color: "#E5E580"
                    font.family: ScopeTheme.fontMono
                    font.pixelSize: 10
                }
                Text {
                    text: root.levelSymbol + "2: " + root.formatLevel(root.v2Volts)
                    color: "#80E5A0"
                    font.family: ScopeTheme.fontMono
                    font.pixelSize: 10
                }
            }
        }
    }
}
