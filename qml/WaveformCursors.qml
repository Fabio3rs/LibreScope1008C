import QtQuick
import QtQuick.Controls

Item {
    id: root

    property bool showCursors: false
    property var controller: null
    property real timeSpanSeconds: 0.01 // Calculado a partir da taxa e amostras
    property real voltRange: 8.0 // 8 divisões verticais

    // Posições normalizadas (0.0 a 1.0)
    property real t1Norm: 0.25
    property real t2Norm: 0.75
    property real v1Norm: 0.35 // do topo (0 = max, 1 = min)
    property real v2Norm: 0.65

    visible: showCursors
    anchors.fill: parent

    // Cálculos de valores de engenharia
    readonly property real sampleRate: (controller && controller.channelSampleRate > 0) ? controller.channelSampleRate : 200000
    readonly property real dtSeconds: Math.abs(t2Norm - t1Norm) * (4000.0 / sampleRate)
    readonly property real dtMillis: dtSeconds * 1000.0
    readonly property real freqHz: dtSeconds > 0.000001 ? (1.0 / dtSeconds) : 0.0

    readonly property int activeChannel: (controller && controller.triggerChannel >= 0) ? controller.triggerChannel : 0
    readonly property real voltDiv: controller ? controller.getChannelVoltDiv(activeChannel) : 1.0
    readonly property real v1Volts: (0.5 - v1Norm) * 8.0 * voltDiv
    readonly property real v2Volts: (0.5 - v2Norm) * 8.0 * voltDiv
    readonly property real dvVolts: Math.abs(v1Volts - v2Volts)

    function formatTime(ms) {
        if (ms >= 1000) return (ms / 1000).toFixed(3) + " s"
        if (ms >= 1) return ms.toFixed(3) + " ms"
        return (ms * 1000).toFixed(1) + " µs"
    }

    function formatFreq(hz) {
        if (hz >= 1000000) return (hz / 1000000).toFixed(3) + " MHz"
        if (hz >= 1000) return (hz / 1000).toFixed(2) + " kHz"
        return hz.toFixed(1) + " Hz"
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
            opacity: 0.8
        }

        // Alça tátil superior para arrastar T1
        Rectangle {
            width: 38
            height: 28
            radius: 4
            color: dragT1.pressed ? "#00E5FF" : "#161B22"
            border.color: "#00E5FF"
            border.width: 1
            x: -width / 2 + 1
            y: 4

            Text {
                anchors.centerIn: parent
                text: "T1"
                color: dragT1.pressed ? "#000000" : "#00E5FF"
                font.bold: true
                font.pixelSize: 11
            }

            // Área de toque ampliada (mínimo 48x48px)
            MouseArea {
                id: dragT1
                anchors.centerIn: parent
                width: 52
                height: 52
                cursorShape: Qt.SizeHorCursor

                property real startX: 0
                property real startT: 0
                onPressed: (mouse) => {
                    startX = mouse.x
                    startT = root.t1Norm
                }
                onPositionChanged: (mouse) => {
                    if (pressed) {
                        var dx = (mouse.x - startX) / root.width
                        root.t1Norm = Math.max(0.01, Math.min(0.99, root.t1Norm + dx))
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
            opacity: 0.8
        }

        // Alça tátil superior para arrastar T2
        Rectangle {
            width: 38
            height: 28
            radius: 4
            color: dragT2.pressed ? "#FF007F" : "#161B22"
            border.color: "#FF007F"
            border.width: 1
            x: -width / 2 + 1
            y: 34

            Text {
                anchors.centerIn: parent
                text: "T2"
                color: dragT2.pressed ? "#000000" : "#FF007F"
                font.bold: true
                font.pixelSize: 11
            }

            MouseArea {
                id: dragT2
                anchors.centerIn: parent
                width: 52
                height: 52
                cursorShape: Qt.SizeHorCursor

                property real startX: 0
                onPressed: (mouse) => { startX = mouse.x }
                onPositionChanged: (mouse) => {
                    if (pressed) {
                        var dx = (mouse.x - startX) / root.width
                        root.t2Norm = Math.max(0.01, Math.min(0.99, root.t2Norm + dx))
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
            opacity: 0.7
        }

        // Alça tátil lateral para arrastar V1
        Rectangle {
            width: 32
            height: 26
            radius: 4
            color: dragV1.pressed ? "#FFE600" : "#161B22"
            border.color: "#FFE600"
            border.width: 1
            x: root.width - width - 6
            y: -height / 2 + 1

            Text {
                anchors.centerIn: parent
                text: "V1"
                color: dragV1.pressed ? "#000000" : "#FFE600"
                font.bold: true
                font.pixelSize: 11
            }

            MouseArea {
                id: dragV1
                anchors.centerIn: parent
                width: 48
                height: 48
                cursorShape: Qt.SizeVerCursor

                property real startY: 0
                onPressed: (mouse) => { startY = mouse.y }
                onPositionChanged: (mouse) => {
                    if (pressed) {
                        var dy = (mouse.y - startY) / root.height
                        root.v1Norm = Math.max(0.02, Math.min(0.98, root.v1Norm + dy))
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
            opacity: 0.7
        }

        // Alça tátil lateral para arrastar V2
        Rectangle {
            width: 32
            height: 26
            radius: 4
            color: dragV2.pressed ? "#00E676" : "#161B22"
            border.color: "#00E676"
            border.width: 1
            x: root.width - width - 6
            y: -height / 2 + 1

            Text {
                anchors.centerIn: parent
                text: "V2"
                color: dragV2.pressed ? "#000000" : "#00E676"
                font.bold: true
                font.pixelSize: 11
            }

            MouseArea {
                id: dragV2
                anchors.centerIn: parent
                width: 48
                height: 48
                cursorShape: Qt.SizeVerCursor

                property real startY: 0
                onPressed: (mouse) => { startY = mouse.y }
                onPositionChanged: (mouse) => {
                    if (pressed) {
                        var dy = (mouse.y - startY) / root.height
                        root.v2Norm = Math.max(0.02, Math.min(0.98, root.v2Norm + dy))
                    }
                }
            }
        }
    }

    // 5. Painel Flutuante de Leitura dos Cursores (Δt, ΔV, 1/Δt)
    Rectangle {
        id: cursorReadout
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 8
        width: readoutRow.implicitWidth + 16
        height: 36
        radius: 6
        color: "#E6161B22"
        border.color: "#30363D"
        border.width: 1

        Row {
            id: readoutRow
            anchors.centerIn: parent
            spacing: 12

            Row {
                spacing: 4
                anchors.verticalCenter: parent.verticalCenter
                Text { text: "Δt:"; color: "#8B949E"; font.bold: true; font.pixelSize: 11 }
                Text { text: root.formatTime(root.dtMillis); color: "#58A6FF"; font.bold: true; font.family: "Monospace"; font.pixelSize: 11 }
            }

            Rectangle { width: 1; height: 16; color: "#30363D"; anchors.verticalCenter: parent.verticalCenter }

            Row {
                spacing: 4
                anchors.verticalCenter: parent.verticalCenter
                Text { text: "1/Δt:"; color: "#8B949E"; font.bold: true; font.pixelSize: 11 }
                Text { text: root.formatFreq(root.freqHz); color: "#7EE787"; font.bold: true; font.family: "Monospace"; font.pixelSize: 11 }
            }

            Rectangle { width: 1; height: 16; color: "#30363D"; anchors.verticalCenter: parent.verticalCenter }

            Row {
                spacing: 4
                anchors.verticalCenter: parent.verticalCenter
                Text { text: "ΔV (CH" + (root.activeChannel + 1) + "):"; color: "#8B949E"; font.bold: true; font.pixelSize: 11 }
                Text { text: root.dvVolts.toFixed(3) + " V"; color: "#FFE600"; font.bold: true; font.family: "Monospace"; font.pixelSize: 11 }
            }
        }
    }
}
