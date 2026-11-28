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
        value: scopeController ? scopeController.preferences.theme : "automotive_dark"
    }

    Binding {
        target: I18n
        property: "language"
        value: scopeController ? scopeController.preferences.language : "pt-BR"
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
                    showGrid: scopeController ? scopeController.preferences.showGrid : true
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
                visible: scopeController ? scopeController.preferences.showMeasurements : true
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
