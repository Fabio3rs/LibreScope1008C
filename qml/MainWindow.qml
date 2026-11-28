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
    minimumWidth: 800
    minimumHeight: 480
    readonly property bool compact: width < 1050 || height < 600
    readonly property bool isVeryNarrow: width < 850
    readonly property bool isShort: height < 550
    readonly property bool singleModeAvailable: scopeController &&
        (scopeController.mode !== 2 || scopeController.serviceMode === "triggered")
    readonly property bool singleEnabled: singleModeAvailable && !scopeController.replayIndexing &&
        (scopeController.mode !== 2 || (scopeController.serviceReady && !scopeController.running))
    property bool showCursorsToggle: false
    property bool channelPanelCollapsed: false
    title: "Hantek 1008C Native - Qt Quick Scene Graph Oscilloscope (Linux/RPi)"
    color: ScopeTheme.backgroundDark

    Binding {
        target: ScopeTheme
        property: "activeTheme"
        value: scopeController ? scopeController.theme : "automotive_dark"
    }

    Binding {
        target: I18n
        property: "language"
        value: scopeController ? scopeController.language : "pt-BR"
    }

    function toggleKiosk() {
        if (visibility === Window.FullScreen) {
            showNormal()
        } else {
            showFullScreen()
        }
    }

    Shortcut {
        sequence: "F11"
        onActivated: appWindow.toggleKiosk()
    }

    Shortcut {
        sequence: "Esc"
        enabled: appWindow.visibility === Window.FullScreen
        onActivated: appWindow.showNormal()
    }

    Shortcut {
        sequence: "Space"
        onActivated: {
            if (!scopeController) return
            if (scopeController.running) scopeController.stop()
            else scopeController.start()
        }
    }

    Shortcut {
        sequence: "S"
        enabled: appWindow.singleEnabled
        onActivated: {
            if (scopeController) scopeController.single()
        }
    }

    Shortcut {
        sequence: "C"
        onActivated: appWindow.showCursorsToggle = !appWindow.showCursorsToggle
    }

    Shortcut {
        sequence: "R"
        onActivated: {
            waveformItem.zoom = 1.0
            waveformItem.pan = 0.0
        }
    }

    Shortcut {
        sequence: "Ctrl+S"
        onActivated: sessionDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+O"
        onActivated: fileDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+P"
        onActivated: reportExportDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+M"
        onActivated: analysisToolsDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+D"
        onActivated: vehicleDiagDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+G"
        onActivated: generatorDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+F"
        onActivated: functionDialog.open()
    }

    Shortcut {
        sequence: "Ctrl+,"
        onActivated: preferencesDialog.open()
    }

    function channelRateText(hz) {
        return I18n.channelRateText(hz)
    }

    // 1. Barra Superior de Controle e Menu Principal
    header: ToolBar {
        implicitHeight: Math.max(48, controls.implicitHeight + 4)
        background: Rectangle {
            color: "#161B22"
            border.color: "#30363D"
            border.width: 1
        }

        RowLayout {
            id: controls
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 6

            TouchButton {
                Layout.minimumHeight: 44
                iconText: "☰"
                text: "Funções"
                onClicked: functionDialog.open()
            }

            Rectangle { width: 1; height: 24; color: ScopeTheme.border }

            TouchComboBox {
                Layout.minimumHeight: 44
                model: ["Simulador", "Replay", "Serviço local"]
                currentIndex: scopeController ? scopeController.mode : 0
                onActivated: (index) => {
                    if (index === 1) fileDialog.open()
                    else scopeController.mode = index
                }
            }

            TouchButton {
                Layout.minimumHeight: 44
                id: runBtn
                objectName: "runButton"
                primary: true
                enabled: scopeController && !scopeController.scopeCsvLoaded && !scopeController.scopeDrcLoaded && !scopeController.replayIndexing
                success: scopeController && scopeController.running
                text: scopeController && scopeController.mode === 2
                      ? (scopeController.running ? "Parar gravação" : (scopeController.serviceReady ? "Iniciar" : "Conectar"))
                      : scopeController && scopeController.canExportReplay
                      ? (scopeController.running ? "⏸ Pausar" : "▶ Reproduzir")
                      : (scopeController && scopeController.running ? "⏸ Pausar" : "▶ Iniciar")
                Accessible.name: scopeController && scopeController.canExportReplay && !scopeController.running
                                 ? "Reproduzir blocos da captura" : text
                highlighted: scopeController && scopeController.running
                onClicked: {
                    if (!scopeController) return
                    if (scopeController.running) scopeController.stop()
                    else scopeController.start()
                }
            }

            TouchButton {
                objectName: "singleButton"
                Layout.minimumHeight: 44
                visible: appWindow.singleModeAvailable && !scopeController.scopeCsvLoaded && !scopeController.scopeDrcLoaded
                enabled: appWindow.singleEnabled
                text: "Single"
                onClicked: {
                    if (scopeController) scopeController.single()
                }
            }

            Rectangle { width: 1; height: 24; color: ScopeTheme.border }

            Text {
                visible: appWindow.width >= 960
                text: "Taxa:"
                color: ScopeTheme.textSecondary
                font.pixelSize: 11
            }

            TouchComboBox {
                Layout.minimumHeight: 44
                id: timebaseCombo
                objectName: "simulatorRateSelector"
                visible: scopeController && scopeController.mode === 0
                model: [
                    "2.4 MSa/s", "800 kSa/s", "400 kSa/s", "200 kSa/s",
                    "80 kSa/s", "40 kSa/s", "20 kSa/s", "8 kSa/s", "4 kSa/s", "2 kSa/s"
                ]
                currentIndex: scopeController ? scopeController.timebaseIndex : 3
                onActivated: (index) => {
                    if (scopeController) scopeController.timebaseIndex = index
                }
            }

            Label {
                objectName: "channelRateReadout"
                visible: scopeController && scopeController.mode !== 0
                readonly property real hz: scopeController && scopeController.sampleTimingAvailable &&
                    (scopeController.mode === 1 || scopeController.serviceReady)
                    ? scopeController.channelSampleRate : 0
                text: (hz > 0 && scopeController.sampleTimingInferred ? "≈ " : "") + appWindow.channelRateText(hz)
                color: ScopeTheme.textPrimary
            }

            Rectangle { width: 1; height: 24; color: ScopeTheme.border; visible: appWindow.width >= 1000 }

            TouchButton {
                id: cursoresBtn
                Layout.minimumHeight: 44
                visible: appWindow.width >= 980
                text: "Cursores 📐"
                highlighted: appWindow.showCursorsToggle
                Accessible.name: "Alternar cursores de medição"
                onClicked: appWindow.showCursorsToggle = !appWindow.showCursorsToggle
            }

            TouchButton {
                Layout.minimumHeight: 44
                visible: appWindow.width >= 1080
                text: "Análises 🔬"
                Accessible.name: "Abrir ferramentas de análise FFT e Matemática"
                onClicked: analysisToolsDialog.open()
            }

            Rectangle { width: 1; height: 24; color: ScopeTheme.border; visible: appWindow.width >= 1180 }

            TouchButton {
                Layout.minimumHeight: 44
                visible: appWindow.width >= 1180
                text: "Diagnóstico 🚗"
                onClicked: vehicleDiagDialog.open()
            }

            TouchButton {
                Layout.minimumHeight: 44
                visible: appWindow.width >= 1240
                text: "Gerador ⚡"
                onClicked: generatorDialog.open()
            }

            Rectangle { width: 1; height: 24; color: ScopeTheme.border; visible: appWindow.width >= 1340 }

            TouchButton {
                Layout.minimumHeight: 44
                visible: appWindow.width >= 1340
                text: "Sessão 💾"
                Accessible.name: "Gerenciar sessões e preferências"
                onClicked: sessionDialog.open()
            }

            TouchButton {
                Layout.minimumHeight: 44
                visible: appWindow.width >= 1340
                text: "Relatório 📄"
                Accessible.name: "Exportar relatórios técnicos e imagens"
                onClicked: reportExportDialog.open()
            }

            TouchButton {
                Layout.minimumHeight: 44
                visible: appWindow.width >= 1440
                text: "Abrir..."
                onClicked: fileDialog.open()
            }

            TouchButton {
                Layout.minimumHeight: 44
                text: "Aquisição"
                visible: scopeController && scopeController.mode === 2
                enabled: scopeController && scopeController.serviceReady && !scopeController.running
                onClicked: serviceConfig.open()
            }

            Item { Layout.fillWidth: true }

            StatusBadge {
                visible: scopeController && scopeController.mode === 2
                stateType: scopeController.running ? "recording" : (scopeController.serviceReady ? "run" : "warning")
                text: scopeController.running ? "Gravando" : (scopeController.serviceReady ? "Conectado" : "Desconectado")
                iconSymbol: scopeController.running ? "●" : (scopeController.serviceReady ? "✓" : "⚠")
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (scopeController && !scopeController.serviceReady) scopeController.start()
                    }
                }
            }

            Text {
                objectName: "sourceStatus"
                visible: scopeController && scopeController.mode !== 1
                text: scopeController ? (scopeController.mode === 2 ? scopeController.serviceDevice + " · " + scopeController.serviceStatus : scopeController.currentPresetName) : ""
                color: "#58A6FF"
                font.bold: true
                font.pixelSize: 12
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                elide: Text.ElideLeft
            }

            TouchButton {
                id: kioskBtn
                objectName: "kioskToggleButton"
                Layout.minimumHeight: 44
                iconText: appWindow.visibility === Window.FullScreen ? "🗗" : "⛶"
                text: appWindow.visibility === Window.FullScreen ? "Janela" : "Kiosk"
                highlighted: appWindow.visibility === Window.FullScreen
                Accessible.name: "Alternar modo kiosk em tela cheia"
                onClicked: appWindow.toggleKiosk()
            }
        }
    }

    Dialog {
        id: serviceConfig
        objectName: "serviceConfig"
        property int selectedMask: 0
        property int triggerChannel: 0
        property var ranges: ({})
        readonly property bool showRanges: remoteDevice.currentText === "usb" && scopeController
            && scopeController.serviceSettings.channel_ranges !== undefined
        readonly property bool usbTrigger: remoteDevice.currentText === "usb" && remoteMode.currentText === "triggered"
        readonly property bool canApply: selectedMask !== 0 && (!usbTrigger || (triggerLevel.acceptableInput && Number.isFinite(triggerLevel.volts)))
        onCanApplyChanged: {
            const ok = standardButton(Dialog.Ok)
            if (ok) ok.enabled = canApply
        }
        title: "Configurar aquisição do serviço"
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        width: Math.min(680, parent.width - 24)
        height: Math.min(520, parent.height - 24)
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        function selectRates(preferred) {
            remoteRate.model = scopeController.serviceRateOptions(remoteDevice.currentText, remoteMode.currentText, preTrigger.value)
            const row = remoteRate.indexOfValue(preferred)
            remoteRate.currentIndex = row >= 0 ? row : 0
        }
        function selectMode(preferred) {
            remoteMode.model = remoteDevice.currentText === "usb" ? ["triggered", "roll", "scan"] : ["triggered", "roll"]
            remoteMode.currentIndex = Math.max(0, remoteMode.find(preferred))
        }
        onAboutToShow: {
            selectedMask = scopeController.serviceChannelMask
            remoteDevice.currentIndex = scopeController.serviceDevice === "usb" ? 1 : 0
            selectMode(scopeController.serviceMode)
            preTrigger.value = scopeController.serviceSettings.pre_trigger_percent ?? 50
            recordingSegment.value = scopeController.recordingSegmentMiB
            recordingSegmentTime.value = scopeController.recordingSegmentSeconds
            recordingDiskReserve.value = scopeController.recordingDiskReserveMiB
            recordingSync.checked = scopeController.recordingSyncOnClose
            recordingFlush.value = scopeController.recordingFlushMs
            selectRates(scopeController.serviceRate)
            const settings = scopeController.serviceSettings
            ranges = settings.channel_ranges || {}
            rawStorage.checked = settings.storage === "raw"
            triggerMode.currentIndex = settings.trigger === "normal" ? 1 : 0
            triggerEdge.currentIndex = settings.trigger_edge === "falling" ? 1 : 0
            triggerChannel = settings.trigger_channel || 0
            triggerLevel.text = String(settings.trigger_level_volts ?? 0)
            standardButton(Dialog.Ok).enabled = canApply
        }
        onSelectedMaskChanged: {
            if (triggerChannel && !(selectedMask & (1 << (triggerChannel - 1)))) triggerChannel = 0
        }
        contentItem: Flickable {
            objectName: "serviceConfigScroll"
            clip: true
            contentWidth: width
            contentHeight: serviceGrid.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            GridLayout {
                id: serviceGrid
                width: parent.width
                columns: 2
                Label { text: "Dispositivo" }
            RowLayout {
                TouchComboBox {
                    id: remoteDevice
                    objectName: "serviceAcquisitionDevice"
                    model: ["sim", "usb"]
                    onActivated: {
                        const rate = remoteRate.currentValue
                        serviceConfig.selectMode(currentText === scopeController.serviceDevice ? scopeController.serviceMode : "triggered")
                        serviceConfig.selectRates(rate)
                    }
                }
                CheckBox {
                    id: rawStorage
                    objectName: "serviceRawStorage"
                    visible: remoteDevice.currentText === "usb"
                    text: "Gravar ADC bruto"
                    Layout.minimumHeight: 44
                }
            }
            Label { text: "Segmento da gravação (MiB)" }
            TouchSpinBox {
                id: recordingSegment
                objectName: "recordingSegment"
                from: 0
                to: 4096
                editable: true
                Layout.minimumHeight: 44
                Accessible.description: "Zero desativa o limite por tamanho"
            }
            Label { text: "Duração do segmento (s)" }
            TouchSpinBox {
                id: recordingSegmentTime
                objectName: "recordingSegmentTime"
                from: 0
                to: 86400
                editable: true
                Layout.minimumHeight: 44
                Accessible.description: "Zero desativa o limite por duração"
            }
            Label {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                visible: scopeController.recordingManifest.length > 0
                text: scopeController.recordingManifest
                wrapMode: Text.WrapAnywhere
                Accessible.name: "Manifesto da gravação"
            }
            Label { text: "Modo" }
            RowLayout {
                TouchComboBox {
                    id: remoteMode
                    objectName: "serviceAcquisitionMode"
                    onActivated: serviceConfig.selectRates(remoteRate.currentValue)
                }
                Label { text: "Pré-disparo (%)"; visible: serviceConfig.usbTrigger }
                TouchSpinBox {
                    id: preTrigger
                    objectName: "servicePreTrigger"
                    Accessible.name: "Pré-disparo em porcentagem"
                    visible: serviceConfig.usbTrigger
                    enabled: remoteRate.currentValue !== 0
                    from: 0
                    to: 100
                    value: 50
                    Layout.minimumHeight: 44
                    onValueModified: {
                        const offersPeakRate = remoteRate.model[0].id === 0
                        if (offersPeakRate !== (value === 50)) serviceConfig.selectRates(remoteRate.currentValue)
                    }
                }
            }
            Label { text: "Canais" }
            GridLayout {
                objectName: "serviceInputs"
                columns: 4
                Repeater {
                    model: 8
                    CheckBox {
                        objectName: "serviceInput" + (index + 1)
                        text: "CH" + (index + 1)
                        Layout.minimumHeight: 44
                        checked: (serviceConfig.selectedMask & (1 << index)) !== 0
                        onToggled: serviceConfig.selectedMask = checked
                            ? serviceConfig.selectedMask | (1 << index)
                            : serviceConfig.selectedMask & ~(1 << index)
                    }
                }
            }
            Label { text: remoteDevice.currentText === "sim" ? "Taxa por canal" : "Taxa agregada" }
            RowLayout {
                TouchComboBox {
                    id: remoteRate
                    objectName: "serviceAcquisitionRate"
                    textRole: "label"
                    valueRole: "id"
                }
                Label {
                    objectName: "serviceDraftChannelRate"
                    visible: remoteDevice.currentText === "usb"
                    readonly property real hz: visible && scopeController && remoteRate.currentIndex >= 0
                        ? scopeController.usbChannelRate(remoteMode.currentText, remoteRate.currentValue,
                                                         serviceConfig.selectedMask) : 0
                    text: appWindow.channelRateText(hz)
                }
            }
            Label {
                objectName: "peakRateNotice"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                visible: serviceConfig.usbTrigger && remoteRate.currentValue === 0
                color: "#E3B341"
                wrapMode: Text.Wrap
                text: qsTr("A 2,4 MSa/s, o sinal de referência do CH1 apresentou pulsos encurtados em capturas dos dois aplicativos.")
            }
            Label { text: "Faixa de entrada"; visible: serviceConfig.showRanges }
            RowLayout {
                visible: serviceConfig.showRanges
                TouchComboBox {
                    id: rangeChannel
                    objectName: "serviceRangeChannel"
                    Accessible.name: "Canal da faixa de entrada"
                    textRole: "label"
                    valueRole: "ch"
                    model: {
                        let inputs = []
                        for (let ch = 1; ch <= 8; ++ch)
                            if (serviceConfig.selectedMask & (1 << (ch - 1))) inputs.push({ch: ch, label: "CH" + ch})
                        return inputs
                    }
                    Layout.minimumHeight: 44
                }
                TouchComboBox {
                    objectName: "serviceInputRange"
                    Accessible.name: "Faixa de tensão do canal"
                    model: ["±400 mV", "±2,5 V", "±20 V"]
                    readonly property var values: ["400mV", "2.5V", "20V"]
                    enabled: rangeChannel.currentIndex >= 0
                    currentIndex: values.indexOf(serviceConfig.ranges[rangeChannel.currentValue] || "20V")
                    onActivated: index => {
                        let next = Object.assign({}, serviceConfig.ranges)
                        next[rangeChannel.currentValue] = values[index]
                        serviceConfig.ranges = next
                    }
                    Layout.minimumHeight: 44
                }
            }
            Label { text: "Disparo"; visible: serviceConfig.usbTrigger }
            RowLayout {
                visible: serviceConfig.usbTrigger
                TouchComboBox {
                    id: triggerMode
                    Accessible.name: "Modo de disparo"
                    model: ["Automático", "Normal"]
                    Layout.minimumHeight: 44
                }
                TouchComboBox {
                    id: triggerEdge
                    Accessible.name: "Borda de disparo"
                    model: ["Subida", "Descida"]
                    Layout.minimumHeight: 44
                }
                TouchComboBox {
                    objectName: "serviceTriggerSource"
                    Accessible.name: "Canal de disparo"
                    model: {
                        let inputs = [{ch: 0, label: "Primeiro ativo"}]
                        for (let ch = 1; ch <= 8; ++ch)
                            if (serviceConfig.selectedMask & (1 << (ch - 1))) inputs.push({ch: ch, label: "CH" + ch})
                        return inputs
                    }
                    textRole: "label"
                    currentIndex: model.findIndex(input => input.ch === serviceConfig.triggerChannel)
                    onActivated: index => serviceConfig.triggerChannel = model[index].ch
                    Layout.minimumHeight: 44
                }
            }
            Label { text: "Nível de disparo (V)"; visible: serviceConfig.usbTrigger }
            RowLayout {
                visible: serviceConfig.usbTrigger
                spacing: 4
                TextField {
                    id: triggerLevel
                    objectName: "serviceTriggerLevel"
                    Accessible.name: "Nível de disparo em volts"
                    visible: serviceConfig.usbTrigger
                    text: "0"
                    readonly property real volts: Number(text.replace(",", "."))
                    validator: RegularExpressionValidator { regularExpression: /[+-]?(?:[0-9]+(?:[.,][0-9]*)?|[.,][0-9]+)(?:[eE][+-]?[0-9]+)?/ }
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                    Layout.minimumHeight: 44
                    Layout.fillWidth: true
                }
                TouchIconButton {
                    implicitWidth: 44
                    implicitHeight: 44
                    iconText: "⌨"
                    font.pixelSize: 14
                    Accessible.name: "Teclado numérico"
                    onClicked: keypadPopup.open()
                }
            }
            Label { text: "Reserva de disco (MiB)" }
            TouchSpinBox {
                id: recordingDiskReserve
                objectName: "recordingDiskReserve"
                from: -1
                to: 1048576
                editable: true
                Layout.minimumHeight: 44
                Accessible.description: "−1 usa o padrão do serviço. Zero desativa a reserva."
            }
            Label {
                Layout.columnSpan: 2
                text: "−1 usa o padrão do serviço. 0 desativa a reserva."
                color: ScopeTheme.textMuted
            }
            Label { text: qsTr("Flush periódico (ms)") }
            TouchSpinBox {
                id: recordingFlush
                objectName: "recordingFlush"
                from: 0
                to: 60000
                stepSize: 50
                editable: true
                Layout.minimumHeight: 44
                Accessible.name: qsTr("Intervalo de flush em milissegundos")
                Accessible.description: qsTr("Zero usa o padrão do serviço.")
            }
            CheckBox {
                id: recordingSync
                Layout.columnSpan: 2
                Layout.minimumHeight: 44
                text: "Sincronizar arquivo ao fechar"
            }
        }
        }

        Popup {
            id: keypadPopup
            x: Math.round((parent.width - width) / 2)
            y: Math.round((parent.height - height) / 2)
            modal: true
            focus: true
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
            padding: 0
            TouchKeypad {
                title: "Nível de Disparo"
                unit: "V"
                currentValue: triggerLevel.text
                onAccepted: (val) => {
                    triggerLevel.text = val
                    keypadPopup.close()
                }
                onCanceled: keypadPopup.close()
            }
        }
        onAccepted: {
            scopeController.recordingSegmentMiB = recordingSegment.value
            scopeController.recordingSegmentSeconds = recordingSegmentTime.value
            scopeController.recordingDiskReserveMiB = recordingDiskReserve.value
            scopeController.recordingSyncOnClose = recordingSync.checked
            scopeController.recordingFlushMs = recordingFlush.value
            let settings = {}
            if (showRanges) settings.channel_ranges = ranges
            if (remoteDevice.currentText === "usb") settings.storage = rawStorage.checked ? "raw" : "volts"
            if (usbTrigger) {
                settings.trigger = triggerMode.currentIndex === 1 ? "normal" : "auto"
                settings.trigger_edge = triggerEdge.currentIndex === 1 ? "falling" : "rising"
                settings.trigger_channel = triggerChannel
                settings.trigger_level_volts = triggerLevel.volts
                settings.pre_trigger_percent = preTrigger.value
            }
            scopeController.configureServiceMask(remoteDevice.currentText, selectedMask,
                remoteRate.currentValue, remoteMode.currentText, settings)
        }
    }

    // 2. Área Central com Divisão: Osciloscópio (Esquerda) + Utility (Direita)
    Item {
        anchors.fill: parent
        anchors.margins: 6

        ColumnLayout {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: channelPanelContainer.visible ? channelPanelContainer.left : parent.right
            anchors.rightMargin: channelPanelContainer.visible ? 6 : 0
            spacing: 6

            // Canvas Principal do Osciloscópio (Scene Graph Acelerado)
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: ScopeTheme.gridBackground
                border.color: ScopeTheme.border
                border.width: 1
                clip: true

                WaveformSceneGraphItem {
                    id: waveformItem
                    objectName: "waveformItem"
                    anchors.fill: parent
                    controller: scopeController
                    showGrid: scopeController ? scopeController.showGrid : true
                }

                Row {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 4
                    spacing: 3
                    Repeater {
                        model: 8
                        Rectangle {
                            id: channelLabel
                            width: 26
                            height: 15
                            radius: 2
                            color: ScopeTheme.getChannelColor(index)
                            visible: scopeController ? scopeController.isChannelActive(index) : false
                            Connections {
                                target: scopeController
                                function onChannelConfigChanged(ch) {
                                    if (ch === index) channelLabel.visible = scopeController.isChannelActive(ch)
                                }
                            }
                            Text {
                                anchors.centerIn: parent
                                text: "CH" + (index + 1)
                                color: ScopeTheme.getChannelTextColor(index)
                                font.bold: true
                                font.pixelSize: 10
                            }
                        }
                    }
                }

                // MouseArea para Zoom e Pan Interativos (com suporte a Roda e âncora)
                MouseArea {
                    id: scopeGestureArea
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton

                    property real lastX: 0
                    onPressed: (mouse) => { lastX = mouse.x }
                    onPositionChanged: (mouse) => {
                        if (!pinchHandler.active && pressed && (mouse.buttons & Qt.LeftButton)) {
                            var dx = (mouse.x - lastX) / width
                            waveformItem.pan = waveformItem.pan - dx
                            lastX = mouse.x
                        }
                    }
                    onWheel: (wheel) => {
                        var factor = wheel.angleDelta.y > 0 ? 1.15 : (1.0 / 1.15)
                        waveformItem.zoomAt(waveformItem.zoom * factor, wheel.x / width)
                    }
                }

                WaveformCursors {
                    id: waveformCursors
                    objectName: "waveformCursors"
                    anchors.fill: parent
                    controller: scopeController
                    waveformItem: waveformItem
                    showCursors: appWindow.showCursorsToggle
                }

                PinchHandler {
                    id: pinchHandler
                    target: null
                    property real initialZoom: 1.0

                    onGrabChanged: (transition, point) => {
                        if (transition === PointerDevice.GrabExclusive || transition === PointerDevice.GrabPassive) {
                            initialZoom = waveformItem.zoom
                        }
                    }
                    onScaleChanged: (delta) => {
                        var targetZoom = Math.max(0.1, Math.min(50.0, initialZoom * scale))
                        var centerNorm = (waveformItem.width > 0) ? (centroid.position.x / waveformItem.width) : 0.5
                        waveformItem.zoomAt(targetZoom, centerNorm)
                    }
                }

                TapHandler {
                    acceptedButtons: Qt.LeftButton
                    onDoubleTapped: {
                        waveformItem.zoom = 1.0
                        waveformItem.pan = 0.0
                    }
                }

                Row {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 4
                    spacing: 2
                    visible: appWindow.compact || appWindow.width <= 1280

                    TouchIconButton {
                        objectName: "zoomOutButton"
                        width: 48; height: 44
                        iconText: "−"
                        iconPixelSize: 22
                        Accessible.name: "Reduzir zoom"
                        onClicked: waveformItem.zoomAt(waveformItem.zoom / 1.5, 0.5)
                    }
                    TouchIconButton {
                        objectName: "zoomInButton"
                        width: 48; height: 44
                        iconText: "+"
                        iconPixelSize: 22
                        Accessible.name: "Ampliar sinal"
                        onClicked: waveformItem.zoomAt(waveformItem.zoom * 1.5, 0.5)
                    }
                }
            }

            // Banner de Diagnóstico Automotivo em Tempo Real (MeasDll.dll)
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Math.max(gapNeighborButton.visible || replayExportButton.visible ? 48 : 30,
                                         captureStatus.implicitHeight + 8)
                color: ScopeTheme.surfaceDark
                border.color: ScopeTheme.border
                radius: 3

                RowLayout {
                    id: diagnosticBannerRow
                    objectName: "diagnosticBannerRow"
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8

                    Text {
                        text: I18n.tr("diagnostico_banner", "Diagnóstico:")
                        color: ScopeTheme.textSecondary
                        font.bold: true
                        font.pixelSize: 11
                    }

                    Text {
                        id: captureStatus
                        objectName: "captureStatus"
                        text: scopeController ? ((scopeController.replayPosition || scopeController.diagnosticText)
                                                  + ((scopeController.canExportReplay || scopeController.replayExportBusy)
                                                     && scopeController.replayExportStatus
                                                     ? " | " + scopeController.replayExportStatus : ""))
                                              : I18n.tr("aguardando_sinal", "Aguardando sinal...")
                        color: ScopeTheme.borderHighlight
                        font.family: "Monospace"
                        font.pixelSize: 11
                        Layout.fillWidth: true
                        // The diagnostic and gap description must stay readable when
                        // the banner is narrow; secondary telemetry gives way first.
                        Layout.minimumWidth: Math.min(implicitWidth, 160)
                        wrapMode: scopeController && scopeController.replayPosition ? Text.Wrap : Text.NoWrap
                        elide: wrapMode === Text.NoWrap ? Text.ElideRight : Text.ElideNone
                    }

                    Label {
                        id: historyTelemetryLabel
                        objectName: "historyTelemetryLabel"
                        visible: scopeController && scopeController.historyBlocksCount > 0 &&
                                 diagnosticBannerRow.width >= 760
                        Layout.maximumWidth: Math.max(0, diagnosticBannerRow.width * 0.35)
                        elide: Text.ElideRight
                        color: ScopeTheme.textSecondary
                        font.pixelSize: 11
                        font.family: "Monospace"
                        text: {
                            if (!scopeController || scopeController.historyBlocksCount === 0) return ""
                            const usedMiB = (scopeController.historyUsedBytes / (1024 * 1024)).toFixed(1)
                            const budgetMiB = Math.round(scopeController.historyBudgetBytes / (1024 * 1024))
                            const dur = scopeController.historyDurationSec.toFixed(1)
                            return "RAM: " + usedMiB + "/" + budgetMiB + " MiB (" + scopeController.historyBlocksCount + " blk, " + dur + "s) | DSP: " + scopeController.analysisWindowPoints + " pts"
                        }
                    }
                    TouchButton {
                        id: replayExportButton
                        objectName: "replayExportButton"
                        Layout.minimumHeight: minTouchHeight
                        visible: scopeController && (scopeController.canExportReplay || scopeController.scopeDrcLoaded ||
                                                     scopeController.replayExportBusy)
                        text: scopeController && scopeController.replayExportBusy ? "Cancelar exportação" : "Exportar captura"
                        onClicked: {
                            if (scopeController.replayExportBusy) scopeController.cancelReplayExport()
                            else if (scopeController.scopeDrcLoaded) replayExportMenu.selectTimeReference("")
                            else replayExportMenu.popup(replayExportButton, 0, replayExportButton.height)
                        }
                        Menu {
                            id: replayExportMenu
                            function selectTimeReference(reference, displayedBlockOnly) {
                                replayExportFileDialog.timeReference = reference
                                replayExportFileDialog.displayedBlockOnly = !!displayedBlockOnly
                                replayExportFileDialog.open()
                            }
                            MenuItem {
                                height: Math.max(44, implicitHeight)
                                text: "Tempo relativo (ou índice)"
                                onTriggered: replayExportMenu.selectTimeReference("")
                            }
                            MenuItem {
                                height: Math.max(44, implicitHeight)
                                text: "Índice de amostra"
                                onTriggered: replayExportMenu.selectTimeReference("sample")
                            }
                            MenuItem {
                                objectName: "replayExportHostTimeItem"
                                height: Math.max(44, implicitHeight)
                                text: "Tempo estimado do host"
                                onTriggered: replayExportMenu.selectTimeReference("absolute")
                            }
                            MenuItem {
                                id: replayExportDisplayedBlockItem
                                objectName: "replayExportDisplayedBlockItem"
                                height: Math.max(44, implicitHeight)
                                enabled: scopeController && scopeController.replayBlockNumber > 0 &&
                                         !scopeController.replayIndexing && !scopeController.running &&
                                         scopeController.analysisWindowPoints > 0
                                text: "Bloco exibido (índice de amostra)"
                                onTriggered: replayExportMenu.selectTimeReference("sample", true)
                            }
                            MenuItem {
                                objectName: "replayExportDisplayedTimeItem"
                                height: Math.max(44, implicitHeight)
                                enabled: replayExportDisplayedBlockItem.enabled && scopeController.sampleTimingAvailable
                                text: "Bloco exibido (tempo relativo)"
                                onTriggered: replayExportMenu.selectTimeReference("", true)
                            }
                        }
                    }
                    TouchButton {
                        id: gapNeighborButton
                        objectName: "gapNeighborButton"
                        Layout.minimumHeight: 44
                        visible: scopeController && scopeController.gapNeighborAction.length > 0
                        enabled: scopeController && !scopeController.replayIndexing
                        text: scopeController ? scopeController.gapNeighborAction : ""
                        onClicked: scopeController.showGapNeighbor()
                    }
                }
            }

            RowLayout {
                visible: scopeController && scopeController.replayBlockCount > 0
                enabled: scopeController && !scopeController.replayIndexing
                Label { text: scopeController && scopeController.scopeDrcLoaded ? "Quadro DRC" : "Bloco da sessão" }
                TouchSpinBox {
                    objectName: "replayBlockSelector"
                    from: 1
                    to: scopeController ? Math.max(1, scopeController.replayBlockCount) : 1
                    value: scopeController ? Math.max(1, scopeController.replayBlockNumber) : 1
                    editable: true
                    onValueModified: {
                        if (!scopeController.seekReplayBlock(value))
                            value = Qt.binding(() => Math.max(1, scopeController.replayBlockNumber))
                    }
                    Accessible.name: "Ir ao bloco da sessão"
                }
                Label { text: scopeController ? "/ " + scopeController.replayBlockCount : "" }
                TouchButton {
                    objectName: "replayTimeButton"
                    Layout.minimumHeight: 48
                    enabled: scopeController && scopeController.replayDurationSeconds > 0
                    text: I18n.tr("ir_ao_tempo")
                    onClicked: replayTimeDialog.open()
                }
                Label {
                    objectName: "replayCacheUsage"
                    readonly property double bytes: scopeController ? scopeController.replayCacheBytes : 0
                    text: bytes >= 1048576 ? "Cache " + (bytes / 1048576).toFixed(1) + " MiB"
                                           : "Cache " + Math.ceil(bytes / 1024) + " KiB"
                }
                Label {
                    visible: sessionOverview.visible
                    text: scopeController ? "CH" + scopeController.replayOverviewChannel : ""
                }
                Canvas {
                    id: sessionOverview
                    objectName: "replaySessionOverview"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 44
                    visible: bins.length > 0
                    property var bins: scopeController ? scopeController.replayOverview : []
                    property color traceColor: ScopeTheme.borderHighlight
                    property color gapColor: ScopeTheme.stateWarning
                    onBinsChanged: requestPaint()
                    onTraceColorChanged: requestPaint()
                    onGapColorChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    Accessible.name: "Visão geral da sessão"
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.fillStyle = gapColor
                        for (let i = 0; i < bins.length; ++i) {
                            if (bins[i][2] === true)
                                ctx.fillRect(width * i / bins.length, 0, Math.max(2, width / bins.length), 3)
                        }
                        const hasEnvelope = bin => Number.isFinite(bin[0]) && Number.isFinite(bin[1])
                        let low = Infinity, high = -Infinity
                        for (const bin of bins) {
                            if (!hasEnvelope(bin)) continue
                            low = Math.min(low, bin[0])
                            high = Math.max(high, bin[1])
                        }
                        if (!isFinite(low) || !isFinite(high)) return
                        const y = volts => high === low ? height / 2 : 3 + (high - volts) / (high - low) * (height - 6)
                        ctx.strokeStyle = traceColor
                        ctx.beginPath()
                        for (let i = 0; i < bins.length; ++i) {
                            const bin = bins[i]
                            if (!hasEnvelope(bin)) continue
                            const x = width * (i + 0.5) / bins.length
                            ctx.moveTo(x, y(bin[1]))
                            ctx.lineTo(x, Math.max(y(bin[0]), y(bin[1]) + 1))
                        }
                        ctx.stroke()
                    }
                    TapHandler {
                        onTapped: (point) => {
                            const bin = Math.min(sessionOverview.bins.length - 1,
                                                 Math.floor(point.position.x / sessionOverview.width * sessionOverview.bins.length))
                            scopeController.seekReplayOverviewBin(bin)
                        }
                    }
                }
            }

            // Tabela de Medições Automáticas Inferior
            Rectangle {
                id: measurementsBox
                Layout.fillWidth: true
                property bool collapsed: false
                visible: scopeController ? scopeController.showMeasurements : true
                Layout.preferredHeight: collapsed ? 32 : 120
                color: ScopeTheme.surfaceDark
                border.color: ScopeTheme.border
                radius: 3
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 4
                    spacing: 2

                    // Cabeçalho da Tabela com botão de recolher
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Text { text: "Canal"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.preferredWidth: 50 }
                        Text { text: "Vpp"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vmax"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vmin"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vmean"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Vrms"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        Text { text: "Freq"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
                        TouchIconButton {
                            implicitWidth: 32
                            implicitHeight: 24
                            iconText: measurementsBox.collapsed ? "▲" : "▼"
                            iconPixelSize: 10
                            padding: 0
                            Accessible.name: measurementsBox.collapsed ? "Expandir medições" : "Recolher medições"
                            onClicked: measurementsBox.collapsed = !measurementsBox.collapsed
                        }
                    }

                    Flickable {
                        objectName: "measurementsPanel"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        contentWidth: width
                        contentHeight: measurementRows.implicitHeight
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar {}
                        ColumnLayout {
                            id: measurementRows
                            width: parent.width
                            spacing: 2
                            Repeater {
                                model: 8
                                RowLayout {
                                    id: measurementRow
                                    readonly property int channel: index
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Text {
                                        text: "CH" + (index + 1)
                                        color: scopeController ? scopeController.getChannelColor(index) : "white"
                                        font.bold: true
                                        font.pixelSize: 10
                                        Layout.preferredWidth: 50
                                    }

                                    Repeater {
                                        model: ["vpp", "vmax", "vmin", "vmean", "vrms", "freq"]
                                        Text {
                                            id: reading
                                            color: "#ECEFF1"
                                            font.pixelSize: 10
                                            Layout.fillWidth: true
                                            function refresh() {
                                                text = scopeController ? scopeController.getMeasurement(measurementRow.channel, modelData) : "---"
                                            }
                                            Component.onCompleted: refresh()
                                            Connections {
                                                target: scopeController
                                                function onMeasurementsUpdated() { reading.refresh() }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // 3. Barra Lateral Direita: Controles dos Canais Analógicos
        Rectangle {
            id: channelPanelContainer
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: appWindow.channelPanelCollapsed ? 60 : 264
            color: ScopeTheme.surfaceDark
            border.color: ScopeTheme.border
            radius: 3
            visible: scopeController ? scopeController.showSidebar : true

            RowLayout {
                id: channelPanelHeader
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 6
                Text {
                    visible: !appWindow.channelPanelCollapsed
                    text: I18n.tr("canais_analogicos", "Canais Analógicos")
                    color: ScopeTheme.textPrimary
                    font.bold: true
                    font.pixelSize: 12
                    Layout.fillWidth: true
                }
                TouchIconButton {
                    objectName: "channelPanelToggle"
                    Layout.minimumWidth: 44
                    Layout.minimumHeight: 44
                    Layout.alignment: Qt.AlignHCenter
                    iconText: appWindow.channelPanelCollapsed ? "◀" : "▶"
                    iconPixelSize: 16
                    padding: 0
                    Accessible.name: appWindow.channelPanelCollapsed ? "Expandir painel de canais" : "Recolher painel de canais"
                    onClicked: appWindow.channelPanelCollapsed = !appWindow.channelPanelCollapsed
                }
            }

            Flickable {
                id: channelPanel
                objectName: "channelPanel"
                anchors.top: channelPanelHeader.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 6
                clip: true
                contentWidth: width
                contentHeight: channelControls.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                ColumnLayout {
                    id: channelControls
                    width: channelPanel.width - 6
                    spacing: 6

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: ScopeTheme.border }

                    // Lista de Controles dos 8 Canais
                    Repeater {
                        model: 8
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            implicitHeight: 44
                            spacing: 4

                            Connections {
                                target: scopeController
                                function onChannelConfigChanged(ch) {
                                    if (ch !== index) return
                                    channelToggle.checked = scopeController.isChannelActive(ch)
                                    scaleSelector.syncScale()
                                    scaleSelector.syncUnit()
                                }
                                function onMeasurementsUpdated() { scaleSelector.syncUnit() }
                            }
                            CheckBox {
                                id: channelToggle
                                enabled: scopeController && (scopeController.mode !== 2 ||
                                    (scopeController.serviceChannelMask & (1 << index)) !== 0)
                                Layout.minimumHeight: 44
                                leftPadding: 2
                                rightPadding: 0
                                text: (appWindow.channelPanelCollapsed ? "" : "CH") + (index + 1)
                                Accessible.name: "CH" + (index + 1)
                                checked: scopeController ? scopeController.isChannelActive(index) : false
                                palette.windowText: scopeController ? scopeController.getChannelColor(index) : "white"
                                onToggled: {
                                    if (scopeController) scopeController.setChannelActive(index, checked)
                                }
                            }

                            TouchComboBox {
                                id: scaleSelector
                                objectName: "channelScale" + index
                                readonly property var divisions: [0.1, 0.5, 1.0, 2.0, 5.0]
                                property real effectiveScale: 1.0
                                property string physicalUnit: "V"
                                function syncUnit() {
                                    if (scopeController) physicalUnit = scopeController.getChannelUnit(index)
                                }
                                function formatScale(value) {
                                    if (physicalUnit === "V" && value < 1)
                                        return (value * 1000).toLocaleString(Qt.locale(), 'g', 3) + " mV"
                                    return value.toLocaleString(Qt.locale(), 'g', 3) +
                                        (physicalUnit ? " " + physicalUnit : "")
                                }
                                function syncScale() {
                                    if (!scopeController) return
                                    effectiveScale = scopeController.getChannelVoltDiv(index)
                                    currentIndex = divisions.indexOf(effectiveScale)
                                }
                                visible: !appWindow.channelPanelCollapsed
                                Layout.minimumWidth: 88
                                Layout.minimumHeight: 44
                                leftPadding: 0
                                rightPadding: 0
                                model: divisions.map(value => formatScale(value))
                                displayText: formatScale(effectiveScale)
                                onModelChanged: syncScale()
                                Component.onCompleted: {
                                    syncScale()
                                    syncUnit()
                                }
                                Layout.fillWidth: true
                                onActivated: (comboIdx) => {
                                    if (scopeController) scopeController.setChannelVoltDiv(index, divisions[comboIdx])
                                }
                            }

                            Row {
                                visible: !appWindow.channelPanelCollapsed
                                spacing: 2
                                TouchIconButton {
                                    objectName: "increaseChannelOffset" + index
                                    iconText: "▲"
                                    iconPixelSize: 10
                                    padding: 0
                                    Accessible.name: "Offset + CH" + (index + 1)
                                    onClicked: {
                                        if (scopeController) scopeController.setChannelOffset(index, scopeController.getChannelOffset(index) + 0.5)
                                    }
                                }
                                TouchIconButton {
                                    objectName: "decreaseChannelOffset" + index
                                    iconText: "▼"
                                    iconPixelSize: 10
                                    padding: 0
                                    Accessible.name: "Offset - CH" + (index + 1)
                                    onClicked: {
                                        if (scopeController) scopeController.setChannelOffset(index, scopeController.getChannelOffset(index) - 0.5)
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: !appWindow.channelPanelCollapsed && scopeController &&
                                 (scopeController.mode !== 2 || scopeController.triggerChannel >= 0)
                        text: scopeController && scopeController.mode === 2
                            ? "Disparo CH" + (scopeController.triggerChannel + 1) + " · " + scopeController.triggerLevel.toLocaleString(Qt.locale(), 'g', 6) + " V " + (scopeController.triggerSlope ? "↘" : "↗")
                            : "Disparo"
                        color: ScopeTheme.textSecondary
                        font.bold: true
                        font.pixelSize: 11
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: !appWindow.channelPanelCollapsed && scopeController && scopeController.mode !== 2
                        TouchComboBox {
                            Layout.minimumHeight: 44
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            currentIndex: scopeController ? scopeController.triggerChannel : 0
                            Layout.fillWidth: true
                            onActivated: (idx) => {
                                if (scopeController) scopeController.triggerChannel = idx
                            }
                        }
                        TouchComboBox {
                            Layout.minimumHeight: 44
                            model: ["Subida ↗", "Descida ↘"]
                            currentIndex: scopeController ? scopeController.triggerSlope : 0
                            Layout.fillWidth: true
                            onActivated: (idx) => {
                                if (scopeController) scopeController.triggerSlope = idx
                            }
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
        onSelectAnalysisTools: analysisToolsDialog.open()
        onSelectVehicleDiagnosis: vehicleDiagDialog.open()
        onSelectGenerator: generatorDialog.open()
        onSelectOpenFile: fileDialog.open()
        onSelectExportCsv: exportFileDialog.open()
        onSelectExportReport: reportExportDialog.open()
        onSelectSession: sessionDialog.open()
        onSelectAcquisition: serviceConfig.open()
        onSelectPreferences: preferencesDialog.open()
        onSelectToggleKiosk: appWindow.toggleKiosk()
        onSelectToggleCursors: appWindow.showCursorsToggle = !appWindow.showCursorsToggle
    }

    PreferencesDialog {
        id: preferencesDialog
        objectName: "preferencesDialog"
    }

    AnalysisToolsDialog {
        id: analysisToolsDialog
        objectName: "analysisToolsDialog"
    }

    SessionDialog {
        id: sessionDialog
        objectName: "sessionDialog"
    }

    Dialog {
        id: replayTimeDialog
        objectName: "replayTimeDialog"
        title: I18n.tr("tempo_da_gravacao")
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(400, appWindow.width - 24)
        property bool invalidTime: false
        readonly property string errorText: invalidTime ? I18n.tr("tempo_fora_da_gravacao") : ""
        onOpened: {
            invalidTime = false
            replayTimeInput.text = ""
            replayTimeInput.forceActiveFocus()
        }

        function seek() {
            const input = replayTimeInput.text.trim().replace(",", ".")
            const seconds = /^(\d+([.]\d*)?|[.]\d+)$/.test(input) ? Number(input) : NaN
            if (Number.isFinite(seconds) && scopeController && scopeController.seekReplayTime(seconds))
                close()
            else
                invalidTime = true
        }

        contentItem: Column {
            spacing: 6

            Label {
                width: parent.width
                text: I18n.tr("tempo_sem_lacunas")
                wrapMode: Text.WordWrap
            }
            Label {
                objectName: "replayTimeDuration"
                width: parent.width
                text: scopeController ? I18n.tr("duracao_gravada")
                    .arg(scopeController.replayDurationSeconds.toLocaleString(Qt.locale(I18n.language), "g", 8)) : ""
                wrapMode: Text.WordWrap
            }
            TextField {
                id: replayTimeInput
                objectName: "replayTimeInput"
                width: parent.width
                height: Math.max(48, implicitHeight)
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                Accessible.name: I18n.tr("tempo_em_segundos")
                onAccepted: replayTimeDialog.seek()
            }
            Label {
                width: parent.width
                visible: replayTimeDialog.errorText.length > 0
                text: replayTimeDialog.errorText
                wrapMode: Text.WordWrap
            }
            TouchButton {
                text: I18n.tr("localizar_bloco")
                width: parent.width
                height: Math.max(48, implicitHeight)
                onClicked: replayTimeDialog.seek()
            }
        }
    }

    ReportExportDialog {
        id: reportExportDialog
        objectName: "reportExportDialog"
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
        objectName: "captureFileDialog"
        title: "Abrir captura"
        currentFolder: "file:Hantek1008C/Auto/wfm"
        nameFilters: ["Capturas e sessões (*.lsrec *.LSREC *.amr *.AMR *.json *.JSON *.csv *.CSV *.drc *.DRC *.dfr *.DFR)",
                      "CSV nativo do Scope.exe (*.csv *.CSV)", "Todos os Arquivos (*.*)"]
        onAccepted: {
            if (scopeController) {
                var file = selectedFile.toString()
                if (file.toLowerCase().endsWith(".lsrec")) scopeController.loadLsrecFile(file)
                else if (file.toLowerCase().endsWith(".json")) scopeController.loadReplayManifest(file)
                else if (file.toLowerCase().endsWith(".csv")) scopeController.loadScopeCsvFile(file)
                else if (file.toLowerCase().endsWith(".drc") || file.toLowerCase().endsWith(".dfr"))
                    scopeController.loadScopeDrcFile(file)
                else scopeController.loadAmrFile(file)
            }
        }
    }

    FileDialog {
        id: replayExportFileDialog
        objectName: "replayExportFileDialog"
        property string timeReference: ""
        property bool displayedBlockOnly: false
        title: displayedBlockOnly ? "Exportar bloco para CSV" : "Exportar captura completa para CSV"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Arquivos CSV (*.csv)"]
        onAccepted: scopeController.exportReplayCsv(selectedFile.toString(), timeReference, displayedBlockOnly)
    }

    FileDialog {
        id: exportFileDialog
        title: "Exportar dados para CSV"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Arquivos CSV (*.csv)"]
        onAccepted: {
            if (scopeController) {
                scopeController.exportCsv(selectedFile.toString())
            }
        }
    }
}
