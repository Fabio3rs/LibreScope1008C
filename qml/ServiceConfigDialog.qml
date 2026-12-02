// Acquisition service configuration: device, mode, rate, inputs, ranges, trigger and recording.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: serviceConfig
    // Formats a per-channel rate for the rate selector (set by MainWindow).
    property var rateText: function(hz) { return String(hz) }
    property int selectedMask: 0
    property int triggerChannel: 0
    property var ranges: ({})
    property string recordingDirectory: ""
    // Service device ids sent to the daemon; the combo shows Portuguese labels.
    readonly property var deviceIds: ["sim", "usb"]
    readonly property string deviceId: deviceIds[Math.max(0, remoteDevice.currentIndex)]
    readonly property bool showRanges: serviceConfig.deviceId === "usb" && scopeController
        && scopeController.serviceSettings.channel_ranges !== undefined
    readonly property bool usbTrigger: serviceConfig.deviceId === "usb" && remoteMode.currentText === "triggered"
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
    // Without a palette the Basic style drew this dialog white inside the dark theme.
    palette.window: ScopeTheme.surfaceDark
    palette.windowText: ScopeTheme.textPrimary
    palette.base: ScopeTheme.backgroundDark
    palette.text: ScopeTheme.textPrimary
    palette.button: ScopeTheme.surfaceRaised
    palette.buttonText: ScopeTheme.textPrimary
    palette.light: ScopeTheme.surfaceRaised
    palette.mid: ScopeTheme.border
    palette.dark: ScopeTheme.borderLight
    standardButtons: Dialog.Ok | Dialog.Cancel
    function selectRates(preferred) {
        remoteRate.model = scopeController.serviceRateOptions(serviceConfig.deviceId, remoteMode.currentText, preTrigger.value)
        const row = remoteRate.indexOfValue(preferred)
        remoteRate.currentIndex = row >= 0 ? row : 0
    }
    function selectMode(preferred) {
        remoteMode.model = serviceConfig.deviceId === "usb" ? ["triggered", "roll", "scan"] : ["triggered", "roll"]
        remoteMode.currentIndex = Math.max(0, remoteMode.find(preferred))
    }
    onAboutToShow: {
        selectedMask = scopeController.serviceChannelMask
        remoteDevice.currentIndex = scopeController.serviceDevice === "usb" ? 1 : 0
        selectMode(scopeController.serviceMode)
        preTrigger.value = scopeController.serviceSettings.pre_trigger_percent ?? 50
        recordingDirectory = scopeController.recording.directory
        recordingSegment.value = scopeController.recording.segmentMiB
        recordingSegmentTime.value = scopeController.recording.segmentSeconds
        recordingDiskReserve.value = scopeController.recording.diskReserveMiB
        recordingSync.checked = scopeController.recording.syncOnClose
        recordingFlush.value = scopeController.recording.flushMs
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
                model: ["simulado", "usb"]
                onActivated: {
                    const rate = remoteRate.currentValue
                    serviceConfig.selectMode(serviceConfig.deviceId === scopeController.serviceDevice ? scopeController.serviceMode : "triggered")
                    serviceConfig.selectRates(rate)
                }
            }
            CheckBox {
                id: rawStorage
                objectName: "serviceRawStorage"
                visible: serviceConfig.deviceId === "usb"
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
        Label { text: serviceConfig.deviceId === "sim" ? "Taxa por canal" : "Taxa agregada" }
        RowLayout {
            TouchComboBox {
                id: remoteRate
                objectName: "serviceAcquisitionRate"
                textRole: "label"
                valueRole: "id"
            }
            Label {
                objectName: "serviceDraftChannelRate"
                visible: serviceConfig.deviceId === "usb"
                readonly property real hz: visible && scopeController && remoteRate.currentIndex >= 0
                    ? scopeController.usbChannelRate(remoteMode.currentText, remoteRate.currentValue,
                                                     serviceConfig.selectedMask) : 0
                text: serviceConfig.rateText(hz)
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
        Label { text: "Pasta de gravação" }
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: serviceConfig.recordingDirectory || "Pasta padrão do serviço"
                elide: Text.ElideMiddle
            }
            TouchButton {
                text: "Escolher…"
                visible: typeof captureMaintenance !== "undefined"
                onClicked: folderDialog.open()
            }
            TouchButton {
                text: "Usar padrão"
                visible: serviceConfig.recordingDirectory.length > 0
                onClicked: serviceConfig.recordingDirectory = ""
            }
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
    FolderDialog {
        id: folderDialog
        title: "Escolher pasta de gravação"
        onVisibleChanged: if (visible && serviceConfig.recordingDirectory.length > 0)
                           currentFolder = captureMaintenance.folderUrl(serviceConfig.recordingDirectory)
        onAccepted: serviceConfig.recordingDirectory = captureMaintenance.localFolder(selectedFolder)
    }

    onAccepted: {
        scopeController.recording.directory = serviceConfig.recordingDirectory
        scopeController.recording.segmentMiB = recordingSegment.value
        scopeController.recording.segmentSeconds = recordingSegmentTime.value
        scopeController.recording.diskReserveMiB = recordingDiskReserve.value
        scopeController.recording.syncOnClose = recordingSync.checked
        scopeController.recording.flushMs = recordingFlush.value
        let settings = {}
        if (showRanges) settings.channel_ranges = ranges
        if (serviceConfig.deviceId === "usb") settings.storage = rawStorage.checked ? "raw" : "volts"
        if (usbTrigger) {
            settings.trigger = triggerMode.currentIndex === 1 ? "normal" : "auto"
            settings.trigger_edge = triggerEdge.currentIndex === 1 ? "falling" : "rising"
            settings.trigger_channel = triggerChannel
            settings.trigger_level_volts = triggerLevel.volts
            settings.pre_trigger_percent = preTrigger.value
        }
        scopeController.configureServiceMask(serviceConfig.deviceId, selectedMask,
            remoteRate.currentValue, remoteMode.currentText, settings)
    }
}
