// Top toolbar: acquisition controls, rate, tools and the menus that open the dialogs.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

ToolBar {
    id: toolBar
    // Window state the toolbar adapts to.
    property real windowWidth: width
    property bool fullScreen: false
    property bool singleModeAvailable: false
    property bool singleEnabled: false
    property bool showCursors: false
    signal cursorsToggled()
    signal kioskToggled()
    signal functionRequested()
    signal fileOpenRequested()
    signal analysisRequested()
    signal vehicleRequested()
    signal generatorRequested()
    signal sessionRequested()
    signal reportRequested()
    signal serviceRequested()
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
            onClicked: toolBar.functionRequested()
        }

        Rectangle { width: 1; height: 24; color: ScopeTheme.border }

        TouchComboBox {
            Layout.minimumHeight: 44
            model: ["Simulador", "Replay", "Serviço local"]
            currentIndex: scopeController ? scopeController.mode : 0
            onActivated: (index) => {
                if (index === 1) toolBar.fileOpenRequested()
                else scopeController.mode = index
            }
        }

        TouchButton {
            Layout.minimumHeight: 44
            id: runBtn
            objectName: "runButton"
            primary: true
            enabled: scopeController && !scopeController.replay.csvLoaded && !scopeController.replay.drcLoaded && !scopeController.replay.indexing
            success: scopeController && scopeController.running
            text: scopeController && scopeController.mode === 2
                  ? (scopeController.running ? (scopeController.isRecording ? "Parar gravação" : "Parar")
                                             : (scopeController.serviceReady ? "Gravar" : "Conectar"))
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

        // Observes the signal continuously without creating a file, like the
        // original software's run mode. Hidden while running: the run button stops.
        TouchButton {
            id: previewBtn
            objectName: "previewButton"
            Layout.minimumHeight: 44
            visible: scopeController && scopeController.mode === 2 && scopeController.serviceReady &&
                     !scopeController.running
            text: "Visualizar"
            Accessible.name: "Visualizar o sinal sem gravar arquivo"
            onClicked: if (scopeController) scopeController.preview()
        }

        TouchButton {
            objectName: "singleButton"
            Layout.minimumHeight: 44
            visible: toolBar.singleModeAvailable && !scopeController.replay.csvLoaded && !scopeController.replay.drcLoaded
            enabled: toolBar.singleEnabled
            text: "Single"
            onClicked: {
                if (scopeController) scopeController.single()
            }
        }

        Rectangle { width: 1; height: 24; color: ScopeTheme.border }

        Text {
            visible: toolBar.windowWidth >= 960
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
            text: (hz > 0 && scopeController.sampleTimingInferred ? "≈ " : "") + I18n.channelRateText(hz)
            color: ScopeTheme.textPrimary
        }

        Rectangle { width: 1; height: 24; color: ScopeTheme.border; visible: cursoresBtn.visible && toolBar.windowWidth >= 1000 }

        TouchButton {
            id: cursoresBtn
            Layout.minimumHeight: 44
            // The service mode needs room for Gravar and Visualizar; at 1024 px the
            // cursors stay in Funções ("Cursores T / V") and the kiosk button on screen.
            visible: toolBar.windowWidth >= (scopeController && scopeController.mode === 2 ? 1100 : 980)
            text: "Cursores 📐"
            highlighted: toolBar.showCursors
            Accessible.name: "Alternar cursores de medição"
            onClicked: toolBar.cursorsToggled()
        }

        TouchButton {
            Layout.minimumHeight: 44
            visible: toolBar.windowWidth >= 1080
            text: "Análises 🔬"
            Accessible.name: "Abrir ferramentas de análise FFT e Matemática"
            onClicked: toolBar.analysisRequested()
        }

        Rectangle { width: 1; height: 24; color: ScopeTheme.border; visible: toolBar.windowWidth >= 1180 }

        TouchButton {
            Layout.minimumHeight: 44
            visible: toolBar.windowWidth >= 1180
            text: "Diagnóstico 🚗"
            onClicked: toolBar.vehicleRequested()
        }

        TouchButton {
            Layout.minimumHeight: 44
            visible: toolBar.windowWidth >= 1240
            text: "Gerador ⚡"
            onClicked: toolBar.generatorRequested()
        }

        Rectangle { width: 1; height: 24; color: ScopeTheme.border; visible: toolBar.windowWidth >= 1340 }

        TouchButton {
            Layout.minimumHeight: 44
            visible: toolBar.windowWidth >= 1340
            text: "Sessão 💾"
            Accessible.name: "Gerenciar sessões e preferências"
            onClicked: toolBar.sessionRequested()
        }

        TouchButton {
            Layout.minimumHeight: 44
            visible: toolBar.windowWidth >= 1340
            text: "Relatório 📄"
            Accessible.name: "Exportar relatórios técnicos e imagens"
            onClicked: toolBar.reportRequested()
        }

        TouchButton {
            Layout.minimumHeight: 44
            visible: toolBar.windowWidth >= 1440
            text: "Abrir..."
            onClicked: toolBar.fileOpenRequested()
        }

        TouchButton {
            Layout.minimumHeight: 44
            text: "Aquisição"
            visible: scopeController && scopeController.mode === 2
            enabled: scopeController && scopeController.serviceReady && !scopeController.running
            onClicked: toolBar.serviceRequested()
        }

        // Without a status label (replay) this spacer keeps the badge and the
        // kiosk button on the right; otherwise the label takes the free width.
        Item { Layout.fillWidth: true; visible: !sourceStatusText.visible }

        StatusBadge {
            visible: scopeController && scopeController.mode === 2
            objectName: "serviceBadge"
            readonly property bool recording: scopeController.running && scopeController.isRecording
            stateType: recording ? "recording" : (scopeController.serviceReady ? "run" : "warning")
            text: recording ? "Gravando" : scopeController.running ? "Ao vivo"
                : (scopeController.serviceReady ? "Conectado" : "Desconectado")
            iconSymbol: recording ? "●" : scopeController.running ? "▶" : (scopeController.serviceReady ? "✓" : "⚠")
            MouseArea {
                anchors.fill: parent
                onClicked: {
                    if (scopeController && !scopeController.serviceReady) scopeController.start()
                }
            }
        }

        Text {
            id: sourceStatusText
            objectName: "sourceStatus"
            visible: scopeController && scopeController.mode !== 1
            text: scopeController ? (scopeController.mode === 2 ? (scopeController.serviceDevice === "sim" ? "simulado" : scopeController.serviceDevice) + " · " + scopeController.serviceStatus : scopeController.currentPresetName) : ""
            color: "#58A6FF"
            font.bold: true
            font.pixelSize: 12
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            // Keep the device ("simulado"/"usb") visible at 1024 px while the
            // recording badge is shown: the device tells a simulated session apart.
            elide: Text.ElideRight
        }

        TouchButton {
            id: kioskBtn
            objectName: "kioskToggleButton"
            Layout.minimumHeight: 44
            iconText: toolBar.fullScreen ? "🗗" : "⛶"
            // At 1024 px the service controls and the recording badge leave no
            // room for the label, which pushed this button off the screen.
            text: toolBar.windowWidth < 1100 ? "" : (toolBar.fullScreen ? "Janela" : "Kiosk")
            highlighted: toolBar.fullScreen
            Accessible.name: "Alternar modo kiosk em tela cheia"
            onClicked: toolBar.kioskToggled()
        }
    }
}
