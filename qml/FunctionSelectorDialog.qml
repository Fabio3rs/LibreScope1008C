import QtQuick
import QtQuick.Controls

Dialog {
    id: root
    title: "Menu de Funções"
    modal: true
    width: Math.min(740, parent.width - 20)
    height: Math.min(500, parent.height - 20)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)

    background: Rectangle {
        color: "#181E29"
        border.color: "#37475A"
        border.width: 1
        radius: 6
    }

    header: Rectangle {
        height: 44
        color: "#1F2837"
        border.color: "#37475A"
        border.width: 1

        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 16
            spacing: 8
            Text {
                text: "☰ Funções e Ferramentas do Instrumento"
                color: "#E0E6ED"
                font.bold: true
                font.pixelSize: 14
            }
        }

        Button {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 8
            width: 38
            height: 34
            text: "✕"
            font.pixelSize: 14
            font.bold: true
            onClicked: root.close()
        }
    }

    signal selectOscilloscope()
    signal selectAnalysisTools()
    signal selectVehicleDiagnosis()
    signal selectGenerator()
    signal selectOpenFile()
    signal selectCaptureMaintenance()
    signal selectUsbCalibration()
    property bool captureMaintenanceAvailable: false
    property bool usbCalibrationAvailable: false

    footer: DialogButtonBox {
        visible: root.captureMaintenanceAvailable || root.usbCalibrationAvailable
        TouchButton {
            text: "Ferramentas da captura"
            visible: root.captureMaintenanceAvailable
            onClicked: { root.selectCaptureMaintenance(); root.close(); }
        }
        TouchButton {
            text: qsTr("Calibração USB")
            visible: root.usbCalibrationAvailable
            onClicked: { root.selectUsbCalibration(); root.close(); }
        }
    }
    signal selectExportCsv()
    signal selectExportReport()
    signal selectSession()
    signal selectAcquisition()
    signal selectToggleKiosk()
    signal selectToggleCursors()
    signal selectPreferences()

    contentItem: Flickable {
        clip: true
        contentWidth: width
        contentHeight: cardsGrid.implicitHeight + 20
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        Grid {
            id: cardsGrid
            anchors.horizontalCenter: parent.horizontalCenter
            columns: root.width > 680 ? 4 : (root.width > 500 ? 3 : 2)
            spacing: 12
            topPadding: 10

            // Cartão 1: Osciloscópio
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardOsc.pressed ? "#FFE600" : "#4A6572"
                border.width: cardOsc.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#2E7D32"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "📈"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Osciloscópio"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardOsc
                    anchors.fill: parent
                    onClicked: { root.selectOscilloscope(); root.close(); }
                }
            }

            // Cartão 2: Ferramentas de Análise (FFT, Math, X-Y, REF)
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardAnalysis.pressed ? "#E040FB" : "#4A6572"
                border.width: cardAnalysis.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#6A1B9A"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "🔬"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Análises / FFT"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardAnalysis
                    anchors.fill: parent
                    onClicked: { root.selectAnalysisTools(); root.close(); }
                }
            }

            // Cartão 3: Cursores T / V
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardCursors.pressed ? "#FFE600" : "#4A6572"
                border.width: cardCursors.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#E65100"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "📐"
                            font.pixelSize: 24
                        }
                    }
                    Text {
                        text: "Cursores T / V"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardCursors
                    anchors.fill: parent
                    onClicked: { root.selectToggleCursors(); root.close(); }
                }
            }

            // Cartão 4: Vehicle Diagnosis
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardVeh.pressed ? "#00E5FF" : "#4A6572"
                border.width: cardVeh.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#007ACC"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "🚗"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Diagnóstico"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardVeh
                    anchors.fill: parent
                    onClicked: { root.selectVehicleDiagnosis(); root.close(); }
                }
            }

            // Cartão 5: Gerador 8-Ch
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardGen.pressed ? "#FF007F" : "#4A6572"
                border.width: cardGen.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#D81B60"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "⚡"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Gerador 8-Ch"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardGen
                    anchors.fill: parent
                    onClicked: { root.selectGenerator(); root.close(); }
                }
            }

            // Cartão 6: Configuração de Aquisição USB
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardAcq.pressed ? "#2979FF" : "#4A6572"
                border.width: cardAcq.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#0D47A1"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "⚙"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Config. Aquisição"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardAcq
                    anchors.fill: parent
                    onClicked: { root.selectAcquisition(); root.close(); }
                }
            }

            // Cartão 7: Gerenciar Sessão (Salvar / Restaurar)
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardSession.pressed ? "#58A6FF" : "#4A6572"
                border.width: cardSession.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#1565C0"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "💾"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Sessões / Ajustes"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardSession
                    anchors.fill: parent
                    onClicked: { root.selectSession(); root.close(); }
                }
            }

            // Cartão 8: Exportar Relatórios e Imagens
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardReport.pressed ? "#00E676" : "#4A6572"
                border.width: cardReport.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#1B5E20"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "📄"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Relatórios / PDF"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardReport
                    anchors.fill: parent
                    onClicked: { root.selectExportReport(); root.close(); }
                }
            }

            // Cartão 9: Abrir Arquivo AMR / LSREC
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardFile.pressed ? "#FF9100" : "#4A6572"
                border.width: cardFile.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#E65100"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "📁"
                            font.pixelSize: 22
                        }
                    }
                    Text {
                        text: "Abrir Captura..."
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardFile
                    anchors.fill: parent
                    onClicked: { root.selectOpenFile(); root.close(); }
                }
            }

            // Cartão 10: Modo Kiosk (Tela Cheia)
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardKiosk.pressed ? "#00E5FF" : "#4A6572"
                border.width: cardKiosk.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#4A148C"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "⛶"
                            font.pixelSize: 24
                        }
                    }
                    Text {
                        text: "Modo Kiosk"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardKiosk
                    anchors.fill: parent
                    onClicked: { root.selectToggleKiosk(); root.close(); }
                }
            }

            // Cartão 11: Preferências e Aparência (G35)
            Rectangle {
                width: 130
                height: 120
                color: "#1E2736"
                border.color: cardPref.pressed ? "#FFE600" : "#4A6572"
                border.width: cardPref.pressed ? 2 : 1
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 44
                        height: 44
                        radius: 8
                        color: "#37474F"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "⚙"
                            font.pixelSize: 24
                        }
                    }
                    Text {
                        text: "Preferências"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    id: cardPref
                    anchors.fill: parent
                    onClicked: { root.selectPreferences(); root.close(); }
                }
            }
        }
    }
}
