import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: root
    title: "Editor de padrões digitais · Prévia local"
    modal: false
    width: Math.min(800, parent.width - 16)
    height: Math.min(560, parent.height - 16)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    palette.window: ScopeTheme.surfaceDark
    palette.windowText: ScopeTheme.textPrimary
    palette.base: ScopeTheme.backgroundDark
    palette.text: ScopeTheme.textPrimary
    palette.button: ScopeTheme.surfaceRaised
    palette.buttonText: ScopeTheme.textPrimary

    footer: DialogButtonBox {
        Button {
            text: "Fechar"
            implicitHeight: 48
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        onRejected: root.close()
    }

    property string fileError: ""
    property string timingError: ""

    readonly property bool deviceAvailable: scopeController.mode === 0 ||
        (scopeController.mode === 2 && scopeController.serviceReady)
    readonly property bool acquisitionOwnsDevice: scopeController.mode === 2 && scopeController.running
    readonly property bool deviceIdle: deviceAvailable && !acquisitionOwnsDevice &&
        !scopeController.generatorRequestPending
    readonly property bool canConfigure: deviceIdle && !scopeController.generatorOutputUncertain
    readonly property bool canStart: canConfigure && scopeController.generatorConfigured &&
        scopeController.generatorStateOrigin !== "unknown" &&
        scopeController.generatorBackendPoints > 0 && !scopeController.generatorRunning

    readonly property string backendSummary: {
        if (scopeController.generatorStateOrigin === "unknown" ||
                scopeController.generatorBackendPoints <= 0)
            return ""
        const points = scopeController.generatorBackendPoints + " pontos"
        const step = scopeController.generatorBackendStepUs
        return step > 0 ? points + " · último intervalo enviado " +
                         step.toLocaleString(Qt.locale(), "f", 0) + " µs/ponto" : points
    }

    Dialog {
        id: confirmOutput
        objectName: "confirmGeneratorOutput"
        title: scopeController.mode === 0 ? "Ativar gerador simulado" : "Ativar saída do gerador"
        modal: true
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, root.width - 32)
        onAccepted: {
            if (root.canStart)
                scopeController.startGenerator()
        }

        contentItem: Label {
            wrapMode: Text.WordWrap
            text: root.backendSummary.length > 0 ?
                "A ativação usa a tabela do backend. " + root.backendSummary + "." :
                "A ativação usa a tabela já enviada ao dispositivo."
        }
        footer: DialogButtonBox {
            Button {
                text: "Cancelar"
                implicitHeight: 48
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                text: "Ativar"
                implicitHeight: 48
                enabled: root.canStart
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
    }

    function openSqu(path) {
        const loaded = scopeController.loadGeneratorSqu(path)
        fileError = loaded ? "" : scopeController.generatorLastError
        return loaded
    }

    function saveSqu(path) {
        const saved = scopeController.saveGeneratorSqu(path)
        fileError = saved ? "" : "Falha ao salvar o arquivo SQU."
        return saved
    }

    function applyStep(text) {
        let step = NaN
        try {
            step = Number.fromLocaleString(Qt.locale(), text)
        } catch (error) {
            // An invalid localized number leaves the interval unchanged.
        }
        const changed = scopeController.setGeneratorStepUs(step)
        timingError = changed ? "" : "Informe um intervalo de 1 a 30.000.000 µs por ponto."
        return changed
    }

    FileDialog {
        id: openPattern
        title: "Abrir padrão digital"
        nameFilters: ["Padrões Hantek (*.squ)"]
        onAccepted: root.openSqu(selectedFile.toString())
    }

    FileDialog {
        id: savePattern
        title: "Salvar padrão digital"
        nameFilters: ["Padrões Hantek (*.squ)"]
        defaultSuffix: "squ"
        fileMode: FileDialog.SaveFile
        onAccepted: root.saveSqu(selectedFile.toString())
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

            Flow {
                width: parent.width
                spacing: 8

                Button {
                    text: "Abrir SQU"
                    implicitHeight: 48
                    onClicked: openPattern.open()
                }
                Button {
                    text: "Salvar SQU"
                    implicitHeight: 48
                    onClicked: savePattern.open()
                }
                Button {
                    id: devicePanelButton
                    objectName: "generatorDevicePanelButton"
                    text: scopeController.generatorRequestPending ? "Gerador · Aguardando" :
                          root.deviceAvailable && scopeController.generatorRunning &&
                              scopeController.generatorStateOrigin !== "unknown" ?
                              "Gerador · Ativo" : "Controlar gerador"
                    implicitHeight: 48
                    checkable: true
                }
                ComboBox {
                    id: presets
                    implicitHeight: 48
                    textRole: "label"
                    valueRole: "key"
                    displayText: "Predefinições"
                    model: [
                        { label: "Onda quadrada", key: "SquareWave" },
                        { label: "Roda fônica 60-2 + CMP", key: "CKP_60_2" },
                        { label: "Roda fônica 36-1 + CMP", key: "CKP_36_1" },
                        { label: "Motor de passo", key: "StepperHalf" }
                    ]
                    onActivated: scopeController.applyGeneratorPreset(currentValue)
                }
            }

            Column {
                width: parent.width
                spacing: 8
                visible: devicePanelButton.checked

                Label {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: !root.deviceAvailable ? "Gerador indisponível" :
                          root.acquisitionOwnsDevice ? "Pare a aquisição para controlar o gerador" :
                          scopeController.generatorRequestPending ? "Aguardando resposta do gerador…" :
                          scopeController.generatorOutputUncertain ? "Saída incerta · confirme a parada" :
                          scopeController.generatorStateOrigin === "unknown" ? "Estado do gerador desconhecido" :
                          scopeController.generatorRunning ? "Gerador ativo segundo o backend" :
                          scopeController.generatorConfigured ? "Tabela configurada no backend" :
                          "Gerador parado"
                }

                Label {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: root.deviceAvailable && root.backendSummary.length > 0
                    text: "Tabela no backend · " + root.backendSummary
                }

                Flow {
                    width: parent.width
                    spacing: 8

                    Button {
                        objectName: "uploadGeneratorButton"
                        text: "Enviar tabela"
                        implicitHeight: 48
                        enabled: root.canConfigure && !scopeController.generatorRunning
                        onClicked: scopeController.uploadGeneratorPattern()
                    }
                    Button {
                        objectName: "readGeneratorButton"
                        text: "Ler para o editor"
                        implicitHeight: 48
                        enabled: root.canConfigure && scopeController.generatorHardwareReadbackSupported
                        onClicked: scopeController.readbackGeneratorPattern()
                    }
                    Button {
                        objectName: "startGeneratorButton"
                        text: scopeController.mode === 0 ? "Ativar simulação" : "Ativar saída"
                        implicitHeight: 48
                        enabled: root.canStart
                        onClicked: confirmOutput.open()
                    }
                    Button {
                        objectName: "stopGeneratorButton"
                        text: "Parar gerador"
                        implicitHeight: 48
                        enabled: root.deviceIdle && (scopeController.generatorRunning ||
                            scopeController.generatorOutputUncertain ||
                            scopeController.generatorStateOrigin === "unknown")
                        onClicked: scopeController.stopGenerator()
                    }
                }

                Label {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    visible: text.length > 0
                    text: scopeController.generatorLastError
                }
            }

            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                text: "Editor · " + scopeController.generatorPresetName + "  |  " +
                      scopeController.generatorPointCount + " pontos  |  " +
                      scopeController.generatorStepUs.toLocaleString(Qt.locale(), "f", 3) + " µs/ponto"
            }

            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                visible: text.length > 0
                text: root.fileError
            }

            Flow {
                width: parent.width
                spacing: 8

                Label { text: "De"; topPadding: 14 }
                SpinBox {
                    id: firstPoint
                    objectName: "generatorFirstPoint"
                    implicitHeight: 48
                    from: 1
                    to: scopeController.generatorPointCount
                    editable: true
                    Accessible.name: "Primeiro ponto"
                }
                Label { text: "Até"; topPadding: 14 }
                SpinBox {
                    id: lastPoint
                    objectName: "generatorLastPoint"
                    implicitHeight: 48
                    from: firstPoint.value
                    to: scopeController.generatorPointCount
                    editable: true
                    Accessible.name: "Último ponto"
                }
                Label { text: "Trilha D"; topPadding: 14 }
                SpinBox {
                    id: editTrack
                    implicitHeight: 48
                    from: 0
                    to: Math.max(0, scopeController.generatorTrackCount - 1)
                    editable: true
                    Accessible.name: "Trilha digital"
                }
                Button {
                    objectName: "generatorSetHigh"
                    text: "Alto"
                    Accessible.name: "Definir nível alto"
                    implicitHeight: 48
                    onClicked: scopeController.setGeneratorRange(firstPoint.value - 1,
                        lastPoint.value - 1, editTrack.value, true)
                }
                Button {
                    objectName: "generatorSetLow"
                    text: "Baixo"
                    Accessible.name: "Definir nível baixo"
                    implicitHeight: 48
                    onClicked: scopeController.setGeneratorRange(firstPoint.value - 1,
                        lastPoint.value - 1, editTrack.value, false)
                }
            }

            // Barra de leitura dos cursores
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
                height: Math.max(120, Math.min(228, root.height - 255))
                color: "#080B10"
                border.color: "#2C384B"
                radius: 3
                clip: true

                GeneratorSceneGraphItem {
                    id: genSceneGraph
                    anchors.fill: parent
                    controller: generatorController
                }

                Rectangle {
                    readonly property real pointWidth: parent.width /
                        Math.max(1, scopeController.generatorPointCount)
                    x: (firstPoint.value - 1) * pointWidth
                    y: editTrack.value * parent.height / 8
                    width: Math.max(1, (lastPoint.value - firstPoint.value + 1) * pointWidth)
                    height: parent.height / 8
                    color: "#2644A5FF"
                    border.color: "#78B9FF"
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
                                text: "D" + index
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

            Flow {
                width: parent.width
                spacing: 8

                TextField {
                    id: stepInput
                    implicitHeight: 48
                    placeholderText: "µs por ponto"
                    Accessible.name: placeholderText
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                    onAccepted: {
                        if (root.applyStep(text)) clear()
                    }
                }
                Button {
                    text: "Aplicar intervalo"
                    implicitHeight: 48
                    enabled: stepInput.text.length > 0
                    onClicked: {
                        if (root.applyStep(stepInput.text)) stepInput.clear()
                    }
                }
            }

            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                visible: text.length > 0
                text: root.timingError
            }

        }
    }
}
