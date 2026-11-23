import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

ApplicationWindow {
    id: appWindow
    visible: true
    width: 1240
    height: 780
    minimumWidth: 900
    minimumHeight: 600
    title: "Hantek 1008C Native - Qt Quick Scene Graph Oscilloscope (Linux/RPi)"
    color: "#0D1117"

    // 1. Barra Superior de Controle e Menu Principal
    header: ToolBar {
        background: Rectangle {
            color: "#161B22"
            border.color: "#30363D"
            border.width: 1
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 8

            Button {
                text: "☰ Funções"
                onClicked: functionDialog.open()
            }

            Rectangle { width: 1; height: 24; color: "#30363D" }

            ComboBox {
                model: ["Simulador", "Replay AMR", "Serviço local"]
                currentIndex: scopeController ? scopeController.mode : 0
                onActivated: (index) => {
                    if (index === 1) fileDialog.open()
                    else scopeController.mode = index
                }
            }

            Button {
                id: runBtn
                text: scopeController && scopeController.mode === 2
                      ? (scopeController.running ? "Parar gravação" : (scopeController.serviceReady ? "Iniciar" : "Conectar"))
                      : (scopeController && scopeController.running ? "⏸ Pausar" : "▶ Iniciar")
                highlighted: scopeController && scopeController.running
                onClicked: {
                    if (!scopeController) return
                    if (scopeController.running) scopeController.stop()
                    else scopeController.start()
                }
            }

            Button {
                visible: scopeController && scopeController.mode !== 2
                text: "Single"
                onClicked: {
                    if (scopeController) scopeController.single()
                }
            }

            Rectangle { width: 1; height: 24; color: "#30363D" }

            Text {
                text: "Base de Tempo:"
                color: "#8B949E"
                font.pixelSize: 11
            }

            ComboBox {
                id: timebaseCombo
                enabled: scopeController && scopeController.mode !== 2
                model: [
                    "2.4 MSa/s", "800 kSa/s", "400 kSa/s", "200 kSa/s",
                    "80 kSa/s", "40 kSa/s", "20 kSa/s", "8 kSa/s", "4 kSa/s", "2 kSa/s"
                ]
                currentIndex: scopeController ? scopeController.timebaseIndex : 3
                onActivated: (index) => {
                    if (scopeController) scopeController.timebaseIndex = index
                }
            }

            Rectangle { width: 1; height: 24; color: "#30363D" }

            Button {
                text: "Diagnóstico 🚗"
                onClicked: vehicleDiagDialog.open()
            }

            Button {
                text: "Gerador ⚡"
                onClicked: generatorDialog.open()
            }

            Button {
                text: "Abrir AMR..."
                onClicked: fileDialog.open()
            }

            Button {
                text: "Aquisição"
                visible: scopeController && scopeController.mode === 2
                enabled: scopeController && scopeController.serviceReady && !scopeController.running
                onClicked: serviceConfig.open()
            }

            Item { Layout.fillWidth: true }

            Text {
                text: scopeController ? (scopeController.mode === 2 ? scopeController.serviceDevice + " · " + scopeController.serviceStatus : scopeController.currentPresetName) : ""
                color: "#58A6FF"
                font.bold: true
                font.pixelSize: 12
                elide: Text.ElideLeft
            }
        }
    }

    Dialog {
        id: serviceConfig
        title: "Configurar aquisição do serviço"
        anchors.centerIn: parent
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: GridLayout {
            columns: 2
            Label { text: "Dispositivo" }
            ComboBox { id: remoteDevice; model: ["sim", "usb"] }
            Label { text: "Canais a partir de CH1" }
            SpinBox { id: remoteChannels; from: 1; to: 8; value: 4 }
            Label { text: "Taxa agregada" }
            ComboBox { id: remoteRate; model: timebaseCombo.model; currentIndex: 3 }
        }
        onAccepted: scopeController.configureService(remoteDevice.currentText, remoteChannels.value, remoteRate.currentIndex)
    }

    // 2. Área Central com Divisão: Osciloscópio (Esquerda) + Utility (Direita)
    RowLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 6

            // Canvas Principal do Osciloscópio (Scene Graph Acelerado)
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#080B10"
                border.color: "#30363D"
                border.width: 1
                clip: true

                WaveformSceneGraphItem {
                    id: waveformItem
                    anchors.fill: parent
                    controller: scopeController
                }

                // Overlay de Marcadores de Terra dos Canais (CH1 a CH8)
                Column {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 24

                    Repeater {
                        model: 8
                        Item {
                            width: 24
                            height: parent.height / 8
                            visible: scopeController ? scopeController.isChannelActive(index) : false
                            Rectangle {
                                width: 18
                                height: 14
                                radius: 2
                                color: scopeController ? scopeController.getChannelColor(index) : "yellow"
                                anchors.verticalCenter: parent.verticalCenter
                                Text {
                                    anchors.centerIn: parent
                                    text: (index + 1)
                                    color: "#000000"
                                    font.bold: true
                                    font.pixelSize: 10
                                }
                            }
                        }
                    }
                }

                // MouseArea para Zoom e Pan Interativos
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton

                    property real lastX: 0
                    onPressed: (mouse) => { lastX = mouse.x }
                    onPositionChanged: (mouse) => {
                        if (pressed && (mouse.buttons & Qt.LeftButton)) {
                            var dx = (mouse.x - lastX) / width
                            waveformItem.pan = waveformItem.pan - dx
                            lastX = mouse.x
                        }
                    }
                    onWheel: (wheel) => {
                        if (wheel.angleDelta.y > 0) {
                            waveformItem.zoom = waveformItem.zoom * 1.15
                        } else {
                            waveformItem.zoom = waveformItem.zoom / 1.15
                        }
                    }
                }
            }

            // Banner de Diagnóstico Automotivo em Tempo Real (MeasDll.dll)
            Rectangle {
                Layout.fillWidth: true
                height: 30
                color: "#161B22"
                border.color: "#30363D"
                radius: 3

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8

                    Text {
                        text: "Diagnóstico:"
                        color: "#8B949E"
                        font.bold: true
                        font.pixelSize: 11
                    }

                    Text {
                        text: scopeController ? scopeController.diagnosticText : "Aguardando sinal..."
                        color: "#58A6FF"
                        font.family: "Monospace"
                        font.pixelSize: 11
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                }
            }

            // Tabela de Medições Automáticas Inferior
            Rectangle {
                Layout.fillWidth: true
                height: 120
                color: "#161B22"
                border.color: "#30363D"
                radius: 3
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 4
                    spacing: 2

                    // Cabeçalho da Tabela
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Text { text: "Canal"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.preferredWidth: 50 }
                        Text { text: "Vpp"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vmax"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vmin"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vmean"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vrms"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Freq"; color: "#8B949E"; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                    }

                    // Linhas dos Canais 1 a 4
                    Repeater {
                        model: 4
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 4

                            Text {
                                text: "CH" + (index + 1)
                                color: scopeController ? scopeController.getChannelColor(index) : "white"
                                font.bold: true
                                font.pixelSize: 10
                                Layout.preferredWidth: 50
                            }

                            Text {
                                text: scopeController ? scopeController.getMeasurement(index, "vpp") : "---"
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                            }
                            Text {
                                text: scopeController ? scopeController.getMeasurement(index, "vmax") : "---"
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                            }
                            Text {
                                text: scopeController ? scopeController.getMeasurement(index, "vmin") : "---"
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                            }
                            Text {
                                text: scopeController ? scopeController.getMeasurement(index, "vmean") : "---"
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                            }
                            Text {
                                text: scopeController ? scopeController.getMeasurement(index, "vrms") : "---"
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                            }
                            Text {
                                text: scopeController ? scopeController.getMeasurement(index, "freq") : "---"
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
            }
        }

        // 3. Barra Lateral Direita: Controles dos Canais Analógicos
        Rectangle {
            Layout.preferredWidth: 220
            Layout.fillHeight: true
            color: "#161B22"
            border.color: "#30363D"
            radius: 3

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 6

                Text {
                    text: "Canais Analógicos (CH1 - CH8)"
                    color: "#ECEFF1"
                    font.bold: true
                    font.pixelSize: 12
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: "#30363D" }

                // Lista de Controles dos 8 Canais
                Repeater {
                    model: 8
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4

                        CheckBox {
                            text: "CH" + (index + 1)
                            checked: scopeController ? scopeController.isChannelActive(index) : false
                            palette.windowText: scopeController ? scopeController.getChannelColor(index) : "white"
                            onToggled: {
                                if (scopeController) scopeController.setChannelActive(index, checked)
                            }
                        }

                        ComboBox {
                            model: ["100 mV", "500 mV", "1.0 V", "2.0 V", "5.0 V"]
                            currentIndex: 2 // 1.0 V por padrão
                            Layout.fillWidth: true
                            onActivated: (comboIdx) => {
                                var divs = [0.1, 0.5, 1.0, 2.0, 5.0]
                                if (scopeController) scopeController.setChannelVoltDiv(index, divs[comboIdx])
                            }
                        }
                    }
                }

                Item { Layout.fillHeight: true }

                Text {
                    text: "Trigger:"
                    color: "#8B949E"
                    font.bold: true
                    font.pixelSize: 11
                }

                RowLayout {
                    Layout.fillWidth: true
                    ComboBox {
                        model: ["CH1", "CH2", "CH3", "CH4"]
                        Layout.fillWidth: true
                        onActivated: (idx) => {
                            if (scopeController) scopeController.triggerChannel = idx
                        }
                    }
                    ComboBox {
                        model: ["Subida ↗", "Descida ↘"]
                        Layout.fillWidth: true
                        onActivated: (idx) => {
                            if (scopeController) scopeController.triggerSlope = idx
                        }
                    }
                }
            }
        }
    }

    // Diálogos Modais
    FunctionSelectorDialog {
        id: functionDialog
        objectName: "functionDialog"
        onSelectOscilloscope: {}
        onSelectVehicleDiagnosis: vehicleDiagDialog.open()
        onSelectGenerator: generatorDialog.open()
    }

    VehicleDiagnosisDialog {
        id: vehicleDiagDialog
        objectName: "vehicleDiagDialog"
    }

    GeneratorDialog {
        id: generatorDialog
        objectName: "generatorDialog"
    }

    FileDialog {
        id: fileDialog
        title: "Abrir Captura AMR"
        currentFolder: "file:Hantek1008C/Auto/wfm"
        nameFilters: ["Arquivos AMR Hantek (*.amr)", "Todos os Arquivos (*.*)"]
        onAccepted: {
            if (scopeController) {
                var path = selectedFile.toString().replace("file:///", "")
                scopeController.loadAmrFile(path)
            }
        }
    }
}
