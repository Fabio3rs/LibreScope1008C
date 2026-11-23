import QtQuick
import QtQuick.Controls
import HantekQml 1.0

Dialog {
    id: root
    title: "Gerador Digital Virtual (8 Canais)"
    modal: false
    width: Math.min(800, parent.width - 16)
    height: Math.min(520, parent.height - 16)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)

    background: Rectangle {
        color: "#141A24"
        border.color: "#37475A"
        border.width: 1
        radius: 6
    }

    header: Rectangle {
        height: 44
        color: "#1C2433"
        border.color: "#37475A"
        border.width: 1

        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 12
            spacing: 8

            Text {
                text: "⚡ Digital Signal Generator — 8 Canais (0° - 720°)"
                color: "#E0E6ED"
                font.bold: true
                font.pixelSize: 13
            }

            Rectangle {
                height: 22
                width: badgeText.implicitWidth + 12
                radius: 4
                color: "#374151"
                border.color: "#6B7280"
                border.width: 1
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    id: badgeText
                    anchors.centerIn: parent
                    text: "Prévia Virtual • Hardware Inativo"
                    color: "#9CA3AF"
                    font.pixelSize: 10
                }
            }
        }

        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 10
            spacing: 8

            Button {
                implicitHeight: 34
                text: generatorController && generatorController.running ? "⏸ Pausar" : "▶ Iniciar"
                highlighted: generatorController && generatorController.running
                onClicked: {
                    if (generatorController) generatorController.toggle()
                }
            }

            Button {
                width: 36
                height: 34
                text: "✕"
                font.pixelSize: 14
                font.bold: true
                onClicked: root.close()
            }
        }
    }

    contentItem: Flickable {
        clip: true
        contentWidth: width
        contentHeight: genContent.implicitHeight + 10
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Column {
            id: genContent
            width: parent.width
            spacing: 8

            // Barra de Leitura dos Cursores T1, T2 e ΔT
            Rectangle {
                width: parent.width
                height: 32
                color: "#0E131B"
                border.color: "#273244"
                radius: 4

                Text {
                    anchors.centerIn: parent
                    text: generatorController ? generatorController.readoutText : ""
                    color: "#64B5F6"
                    font.family: "Monospace"
                    font.pixelSize: 11
                    font.bold: true
                }
            }

            // Área Central: Item Scene Graph das 8 Trilhas Digitais
            Rectangle {
                width: parent.width
                height: Math.min(260, root.height - 210)
                color: "#080B10"
                border.color: "#2C384B"
                radius: 3
                clip: true

                GeneratorSceneGraphItem {
                    id: genSceneGraph
                    anchors.fill: parent
                    controller: generatorController
                }

                // Labels dos 8 canais na lateral esquerda
                Column {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 32

                    Repeater {
                        model: 8
                        Item {
                            width: 32
                            height: parent.height / 8
                            Text {
                                anchors.centerIn: parent
                                text: "D" + (index + 1)
                                color: ["#FFE600", "#00E5FF", "#FF007F", "#00E676", "#FF9100", "#2979FF", "#D500F9", "#ECEFF1"][index]
                                font.bold: true
                                font.pixelSize: 10
                            }
                        }
                    }
                }

                // Alça T1
                Rectangle {
                    width: 34
                    height: 24
                    radius: 3
                    color: "#FF1744"
                    x: generatorController ? Math.max(0, Math.min(parent.width - width, generatorController.cursor1Percent * parent.width - width/2)) : 0
                    y: 2
                    Text {
                        anchors.centerIn: parent
                        text: "T1"
                        font.bold: true
                        font.pixelSize: 10
                        color: "#FFFFFF"
                    }
                }

                // Alça T2
                Rectangle {
                    width: 34
                    height: 24
                    radius: 3
                    color: "#00E5FF"
                    x: generatorController ? Math.max(0, Math.min(parent.width - width, generatorController.cursor2Percent * parent.width - width/2)) : 0
                    y: 28
                    Text {
                        anchors.centerIn: parent
                        text: "T2"
                        font.bold: true
                        font.pixelSize: 10
                        color: "#000000"
                    }
                }

                // Interação com Cursores T1 e T2
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true

                    onPositionChanged: (mouse) => {
                        if (pressed && generatorController) {
                            var p = Math.max(0.0, Math.min(1.0, mouse.x / width))
                            var d1 = Math.abs(p - generatorController.cursor1Percent)
                            var d2 = Math.abs(p - generatorController.cursor2Percent)
                            if (d1 < d2) {
                                generatorController.cursor1Percent = p
                            } else {
                                generatorController.cursor2Percent = p
                            }
                        }
                    }
                }
            }

            // Controles de Padrão e Frequência
            Flow {
                width: parent.width
                spacing: 12

                Row {
                    spacing: 6
                    Text { text: "Padrão:"; color: "#B0BEC5"; anchors.verticalCenter: parent.verticalCenter }
                    ComboBox {
                        implicitHeight: 44
                        model: [
                            "Onda Quadrada Padrão",
                            "Roda Fônica 60-2 (Virabrequim)",
                            "Sensor de Fase (Comando CMP)",
                            "Sincronismo Duplo (60-2 + CMP)",
                            "Sequenciador 8-Fases"
                        ]
                        currentIndex: generatorController ? generatorController.patternType : 1
                        onActivated: (index) => {
                            if (generatorController) generatorController.patternType = index
                        }
                    }
                }

                Row {
                    spacing: 6
                    Text { text: "Frequência:"; color: "#B0BEC5"; anchors.verticalCenter: parent.verticalCenter }
                    SpinBox {
                        implicitHeight: 44
                        from: 10
                        to: 100000
                        stepSize: 100
                        value: generatorController ? generatorController.frequencyHz : 1000
                        onValueModified: {
                            if (generatorController) generatorController.frequencyHz = value
                        }
                    }
                    Text { text: "Hz"; color: "#B0BEC5"; anchors.verticalCenter: parent.verticalCenter }
                }

                Row {
                    spacing: 6
                    Text { text: "Duty:"; color: "#B0BEC5"; anchors.verticalCenter: parent.verticalCenter }
                    SpinBox {
                        implicitHeight: 44
                        from: 1
                        to: 99
                        value: generatorController ? generatorController.dutyCycle : 50
                        onValueModified: {
                            if (generatorController) generatorController.dutyCycle = value
                        }
                    }
                    Text { text: "%"; color: "#B0BEC5"; anchors.verticalCenter: parent.verticalCenter }
                }
            }
        }
    }
}
