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
    readonly property bool singleEnabled: singleModeAvailable && !scopeController.replay.indexing &&
        (scopeController.mode !== 2 || (scopeController.serviceReady && !scopeController.running))
    property bool showCursorsToggle: false
    property bool channelPanelCollapsed: false
    property url selectedCapture
    readonly property var maintenance: typeof captureMaintenance === "undefined" ? null : captureMaintenance
    readonly property var usbCalibration: typeof usbCalibrationTool === "undefined" ? null : usbCalibrationTool
    onClosing: function(event) {
        if (usbCalibration && usbCalibration.busy)
            event.accepted = false
    }

    function openCapture(url) {
        selectedCapture = url
        const file = url.toString()
        if (file.toLowerCase().endsWith(".lsrec")) scopeController.replay.loadLsrec(file)
        else if (file.toLowerCase().endsWith(".json")) scopeController.replay.loadManifest(file)
        else if (file.toLowerCase().endsWith(".csv")) scopeController.replay.loadScopeCsv(file)
        else if (file.toLowerCase().endsWith(".drc") || file.toLowerCase().endsWith(".dfr"))
            scopeController.replay.loadScopeDrc(file)
        else scopeController.loadAmrFile(file)
    }
    title: "Hantek 1008C Native - Qt Quick Scene Graph Oscilloscope (Linux/RPi)"
    color: ScopeTheme.backgroundDark

    Binding {
        target: ScopeTheme
        property: "activeTheme"
        value: scopeController ? scopeController.preferences.theme : "automotive_dark"
    }

    Binding {
        target: I18n
        property: "language"
        value: scopeController ? scopeController.preferences.language : "pt-BR"
    }

    // On a screen smaller than the default size (the Pi's 1024x600 panel), the
    // window opened partly off-screen with the toolbar hidden. Fill the
    // available desktop instead; the compact layout takes over from there.
    Component.onCompleted: {
        const availableWidth = Screen.desktopAvailableWidth
        const availableHeight = Screen.desktopAvailableHeight
        if (availableWidth > 0 && availableHeight > 0 && visibility !== Window.FullScreen &&
                (width > availableWidth || height > availableHeight))
            showMaximized()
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
        onActivated: waveformView.resetZoom()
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
    header: MainToolBar {
        windowWidth: appWindow.width
        fullScreen: appWindow.visibility === Window.FullScreen
        singleModeAvailable: appWindow.singleModeAvailable
        singleEnabled: appWindow.singleEnabled
        showCursors: appWindow.showCursorsToggle
        onCursorsToggled: appWindow.showCursorsToggle = !appWindow.showCursorsToggle
        onKioskToggled: appWindow.toggleKiosk()
        onFunctionRequested: functionDialog.open()
        onFileOpenRequested: fileDialog.open()
        onAnalysisRequested: analysisToolsDialog.open()
        onVehicleRequested: vehicleDiagDialog.open()
        onGeneratorRequested: generatorDialog.open()
        onSessionRequested: sessionDialog.open()
        onReportRequested: reportExportDialog.open()
        onServiceRequested: serviceConfig.open()
    }

    ServiceConfigDialog {
        id: serviceConfig
        objectName: "serviceConfig"
        rateText: appWindow.channelRateText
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

            RowLayout {
                Layout.fillWidth: true
                visible: scopeController && scopeController.mode === 2
                TouchButton {
                    objectName: "startLocalServiceButton"
                    text: scopeController && scopeController.serviceStarting ? "Iniciando serviço…" : "Iniciar serviço"
                    visible: Qt.platform.os === "linux" && scopeController && scopeController.mode === 2 &&
                             !scopeController.serviceReady
                    enabled: scopeController && !scopeController.serviceStarting
                    onClicked: scopeController.startLocalService()
                }
                TouchButton {
                    objectName: "openLastRecordingButton"
                    text: "Abrir última gravação"
                    visible: scopeController && scopeController.mode === 2 && scopeController.lastRecording.length > 0
                    onClicked: appWindow.openCapture(scopeController.lastRecording)
                }
                TouchButton {
                    text: "Mostrar na pasta"
                    visible: appWindow.maintenance && scopeController && scopeController.mode === 2 &&
                             scopeController.lastRecording.length > 0
                    onClicked: Qt.openUrlExternally(appWindow.maintenance.parentFolder(scopeController.lastRecording))
                }
                TouchButton {
                    objectName: "captureMaintenanceButton"
                    text: "Ferramentas da captura"
                    visible: appWindow.maintenance !== null
                    onClicked: maintenanceDialog.open()
                }
            }

            Label {
                Layout.fillWidth: true
                visible: scopeController && scopeController.mode === 2 && scopeController.serviceError.length > 0
                text: visible ? scopeController.serviceError : ""
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: ScopeTheme.textPrimary
            }

            // Canvas Principal do Osciloscópio (Scene Graph Acelerado)
            WaveformView {
                id: waveformView
                compact: appWindow.compact
                windowWidth: appWindow.width
                showCursors: appWindow.showCursorsToggle
            }

            // Banner de Diagnóstico Automotivo em Tempo Real (MeasDll.dll)
            CaptureStatusBar {
                onExportRequested: (timeReference, displayedBlockOnly) => {
                    replayExportFileDialog.timeReference = timeReference
                    replayExportFileDialog.displayedBlockOnly = displayedBlockOnly
                    replayExportFileDialog.open()
                }
            }

            ReplayNavigator {
                onTimeDialogRequested: replayTimeDialog.open()
            }

            // Tabela de Medições Automáticas Inferior
            MeasurementsPanel { compact: appWindow.compact }
        }

        // 3. Barra Lateral Direita: Controles dos Canais Analógicos
        ChannelPanel {
            id: channelPanelContainer
            collapsed: appWindow.channelPanelCollapsed
            onToggleRequested: appWindow.channelPanelCollapsed = !appWindow.channelPanelCollapsed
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
        captureMaintenanceAvailable: appWindow.maintenance !== null
        onSelectCaptureMaintenance: Qt.callLater(maintenanceDialog.open)
        usbCalibrationAvailable: appWindow.usbCalibration !== null
        onSelectUsbCalibration: Qt.callLater(usbCalibrationDialog.open)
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

    ReplayTimeDialog {
        id: replayTimeDialog
        objectName: "replayTimeDialog"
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
        onVisibleChanged: {
            if (!visible || !appWindow.maintenance || !scopeController) return
            const folder = appWindow.maintenance.folderUrl(scopeController.recording.directory)
            if (folder.toString().length) currentFolder = folder
            else if (scopeController.lastRecording.length)
                currentFolder = appWindow.maintenance.parentFolder(scopeController.lastRecording)
        }
        nameFilters: ["Capturas e sessões (*.lsrec *.LSREC *.amr *.AMR *.json *.JSON *.csv *.CSV *.drc *.DRC *.dfr *.DFR)",
                      "CSV nativo do Scope.exe (*.csv *.CSV)", "Todos os Arquivos (*.*)"]
        onAccepted: if (scopeController) appWindow.openCapture(selectedFile)
    }

    CaptureMaintenanceDialog {
        id: maintenanceDialog
        tools: appWindow.maintenance
        currentCapture: appWindow.selectedCapture
        onOpenRequested: (file) => appWindow.openCapture(file)
    }

    UsbCalibrationDialog {
        id: usbCalibrationDialog
        tools: appWindow.usbCalibration
    }

    FileDialog {
        id: replayExportFileDialog
        objectName: "replayExportFileDialog"
        property string timeReference: ""
        property bool displayedBlockOnly: false
        title: displayedBlockOnly ? "Exportar bloco para CSV" : "Exportar captura completa para CSV"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Arquivos CSV (*.csv)"]
        onAccepted: scopeController.replay.exportCsv(selectedFile.toString(), timeReference, displayedBlockOnly)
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
