import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: root
    title: "Ferramentas de Análise (FFT, Matemática, X-Y, REF)"
    modal: true
    width: Math.min(760, parent.width - 16)
    height: Math.min(520, parent.height - 16)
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
                text: "🔬 Ferramentas de Análise Espectral e Matemática"
                color: "#E0E6ED"
                font.bold: true
                font.pixelSize: 13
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

    property int activeTab: 0

    contentItem: ColumnLayout {
        spacing: 8

        // Barra de Abas Touch (mínimo 44px de altura por alvo)
        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            Repeater {
                model: [
                    { name: "FFT Espectro", icon: "📊" },
                    { name: "Canal Matemático", icon: "∑" },
                    { name: "Modo X-Y", icon: "∿" },
                    { name: "Curva REF", icon: "📌" }
                ]

                TouchButton {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    text: modelData.icon + " " + modelData.name
                    highlighted: root.activeTab === index
                    onClicked: root.activeTab = index
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#37475A"
        }

        // Conteúdo da Aba Ativa
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: contentCol.implicitHeight + 16
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: contentCol
                width: parent.width - 12
                spacing: 10

                // ABA 0: FFT Espectro
                ColumnLayout {
                    visible: root.activeTab === 0
                    Layout.fillWidth: true
                    spacing: 8

                    RowLayout {
                        spacing: 8
                        CheckBox {
                            id: fftToggle
                            palette.windowText: "#E0E6ED"
                            text: "Ativar Análise Espectral FFT"
                            checked: scopeController ? scopeController.spectrum.enabled : false
                            Layout.minimumHeight: 44
                            onToggled: {
                                if (scopeController) scopeController.spectrum.enabled = checked
                            }
                        }
                    }

                    GridLayout {
                        columns: root.width > 560 ? 4 : 2
                        columnSpacing: 8
                        rowSpacing: 6
                        Layout.fillWidth: true

                        Label { text: "Canal:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            currentIndex: scopeController ? scopeController.spectrum.channel : 0
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.spectrum.channel = idx }
                        }

                        Label { text: "Janela:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            objectName: "fftWindowSelector"
                            model: ["Retangular", "Hanning", "Hamming", "Blackman", "Bartlett", "Flat-Top"]
                            currentIndex: scopeController ? scopeController.spectrum.window : 1
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.spectrum.window = idx }
                        }

                        Label { text: "Escala:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            objectName: "fftScaleSelector"
                            model: ["Pico (V)", "Pico (dB re 1 V)", "RMS (dBV)", "RMS (V)"]
                            currentIndex: scopeController ? scopeController.spectrum.scale : 1
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.spectrum.scale = idx }
                        }

                        Label { text: "Tamanho:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            readonly property var sizes: [256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536]
                            model: ["256 pts", "512 pts", "1024 pts", "2048 pts", "4096 pts", "8192 pts", "16384 pts", "32768 pts", "65536 pts"]
                            currentIndex: scopeController ? sizes.indexOf(scopeController.spectrum.size) : 2
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.spectrum.size = sizes[idx] }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 90
                        color: "#121720"
                        border.color: "#2C384B"
                        radius: 4

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 4

                            Text {
                                text: "Métricas Espectrais em Tempo Real:"
                                color: "#58A6FF"
                                font.bold: true
                                font.pixelSize: 11
                            }
                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: scopeController && scopeController.spectrum.valid
                                      ? ("Pico: " + scopeController.spectrum.peakFrequency.toLocaleString(Qt.locale(), 'f', 1) + " Hz @ " +
                                         scopeController.spectrum.peakMagnitude.toLocaleString(Qt.locale(), 'f', 3) +
                                         (scopeController.spectrum.scale === 2 ? " dBV" :
                                          scopeController.spectrum.scale === 1 ? " dB re 1 V" :
                                          scopeController.spectrum.scale === 3 ? " V RMS" : " V"))
                                      : (scopeController ? scopeController.spectrum.statusText : "")
                                color: "#ECEFF1"
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.spectrum.valid
                                      ? ("Espaçamento entre bins: " + scopeController.spectrum.frequencyStep.toLocaleString(Qt.locale(), 'f', 2) +
                                         " Hz | Duração do sinal: " + (scopeController.spectrum.windowDuration * 1000).toLocaleString(Qt.locale(), 'f', 2) + " ms")
                                      : ""
                                color: ScopeTheme.textSecondary
                                font.pixelSize: 10
                            }
                        }
                    }
                    Canvas {
                        id: spectrum
                        objectName: "fftSpectrum"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 144
                        visible: root.opened && scopeController && scopeController.spectrum.valid
                        Accessible.name: "Espectro de frequência"
                        property color traceColor: ScopeTheme.borderHighlight
                        property color gridColor: ScopeTheme.border
                        property color labelColor: ScopeTheme.textSecondary
                        property string unit: scopeController && scopeController.spectrum.scale === 2 ? "dBV" :
                                              scopeController && scopeController.spectrum.scale === 1 ? "dB re 1 V" :
                                              scopeController && scopeController.spectrum.scale === 3 ? "V RMS" : "V"
                        onVisibleChanged: if (visible) requestPaint()
                        onTraceColorChanged: requestPaint()
                        onGridColorChanged: requestPaint()
                        onLabelColorChanged: requestPaint()
                        onUnitChanged: requestPaint()
                        Connections {
                            target: scopeController ? scopeController.spectrum : null
                            enabled: spectrum.visible
                            function onResultUpdated() { spectrum.requestPaint() }
                        }
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            if (!visible || width < 100) return
                            const left = 52, right = width - 10, top = 12, bottom = height - 22
                            const bins = scopeController.spectrum.envelope(Math.floor(right - left))
                            if (bins.length < 2) return
                            let low = Infinity, high = -Infinity
                            for (const point of bins) {
                                low = Math.min(low, point.y)
                                high = Math.max(high, point.y)
                            }
                            if (!isFinite(low) || !isFinite(high)) return
                            if (high === low) {
                                low -= 0.5
                                high += 0.5
                            }
                            ctx.strokeStyle = gridColor
                            ctx.strokeRect(left, top, right - left, bottom - top)
                            ctx.fillStyle = labelColor
                            ctx.font = "10px sans-serif"
                            ctx.textAlign = "left"
                            ctx.fillText(high.toFixed(2), 2, top + 8)
                            ctx.fillText(low.toFixed(2), 2, bottom)
                            ctx.fillText(unit, 2, (top + bottom) / 2)
                            ctx.fillText("0 Hz", left, height - 6)
                            ctx.textAlign = "right"
                            ctx.fillText(scopeController.spectrum.nyquistFrequency.toLocaleString(Qt.locale(), 'f', 1) + " Hz", right, height - 6)
                            ctx.strokeStyle = traceColor
                            ctx.beginPath()
                            for (let i = 0; i < bins.length; ++i) {
                                const x = left + bins[i].x * (right - left)
                                const y = bottom - (bins[i].y - low) * (bottom - top) / (high - low)
                                if (i === 0) ctx.moveTo(x, y)
                                else ctx.lineTo(x, y)
                            }
                            ctx.stroke()
                        }
                    }
                }

                // ABA 1: Canal Matemático
                ColumnLayout {
                    visible: root.activeTab === 1
                    Layout.fillWidth: true
                    spacing: 8

                    RowLayout {
                        spacing: 8
                        CheckBox {
                            id: mathToggle
                            palette.windowText: "#E0E6ED"
                            text: "Ativar Canal Matemático (Trace Magenta)"
                            checked: scopeController ? scopeController.math.enabled : false
                            Layout.minimumHeight: 44
                            onToggled: {
                                if (scopeController) scopeController.math.enabled = checked
                            }
                        }
                    }

                    GridLayout {
                        columns: root.width > 560 ? 4 : 2
                        columnSpacing: 8
                        rowSpacing: 6
                        Layout.fillWidth: true

                        Label { text: "Operação:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            model: ["A + B (Soma)", "A - B (Diferença)", "A × B (Multiplicação)", "A / B (Divisão)"]
                            currentIndex: scopeController ? scopeController.math.operation : 0
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.math.operation = idx }
                        }

                        Label { text: "Canal A:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            currentIndex: scopeController ? scopeController.math.channelA : 0
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.math.channelA = idx }
                        }

                        Label { text: "Fonte B:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            model: ["Canal Analógico", "Constante Escalar"]
                            currentIndex: scopeController && scopeController.math.useScalarB ? 1 : 0
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.math.useScalarB = (idx === 1) }
                        }

                        Label {
                            text: scopeController && scopeController.math.useScalarB ? "Escalar B:" : "Canal B:"
                            color: ScopeTheme.textSecondary
                        }
                        TouchComboBox {
                            visible: !scopeController || !scopeController.math.useScalarB
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            currentIndex: scopeController ? scopeController.math.channelB : 1
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.math.channelB = idx }
                        }
                        TextField {
                            visible: scopeController && scopeController.math.useScalarB
                            text: scopeController ? String(scopeController.math.scalarB) : "1.0"
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onEditingFinished: {
                                if (scopeController) scopeController.math.scalarB = Number(text)
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 90
                        color: "#121720"
                        border.color: "#2C384B"
                        radius: 4

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 4

                            Text {
                                text: "Status e Medições da Matemática:"
                                color: "#E040FB"
                                font.bold: true
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.math.valid
                                      ? ("Status: " + scopeController.math.status + " | Unidade: " + scopeController.math.unit)
                                      : "Canal matemático desativado ou aguardando dados."
                                color: "#ECEFF1"
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.math.valid
                                      ? ("Vpp: " + scopeController.math.measurement("vpp") +
                                         " | Vrms: " + scopeController.math.measurement("vrms") +
                                         " | Vmean: " + scopeController.math.measurement("vmean"))
                                      : ""
                                color: ScopeTheme.textSecondary
                                font.pixelSize: 10
                            }
                        }
                    }
                }

                // ABA 2: Modo X-Y (Lissajous)
                ColumnLayout {
                    visible: root.activeTab === 2
                    Layout.fillWidth: true
                    spacing: 8

                    RowLayout {
                        spacing: 8
                        CheckBox {
                            id: xyToggle
                            palette.windowText: "#E0E6ED"
                            text: "Ativar Modo X-Y (Figura de Lissajous)"
                            checked: scopeController ? scopeController.xy.enabled : false
                            Layout.minimumHeight: 44
                            onToggled: {
                                if (scopeController) scopeController.xy.enabled = checked
                            }
                        }
                    }

                    GridLayout {
                        columns: root.width > 560 ? 4 : 2
                        columnSpacing: 8
                        rowSpacing: 6
                        Layout.fillWidth: true

                        Label { text: "Eixo X (Horizontal):"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            currentIndex: scopeController ? scopeController.xy.channelX : 0
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.xy.channelX = idx }
                        }

                        Label { text: "Eixo Y (Vertical):"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            currentIndex: scopeController ? scopeController.xy.channelY : 1
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.xy.channelY = idx }
                        }

                        Label { text: "Ajuste Deskew:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            objectName: "xyDeskewSelector"
                            model: ["0 ns", "+50 ns", "+100 ns", "+200 ns", "-50 ns", "-100 ns", "-200 ns"]
                            readonly property var deskews: [0.0, 50e-9, 100e-9, 200e-9, -50e-9, -100e-9, -200e-9]
                            readonly property real effectiveSeconds: scopeController ? scopeController.xy.deskewSeconds : 0
                            currentIndex: deskews.indexOf(effectiveSeconds)
                            displayText: currentIndex >= 0 ? currentText : (effectiveSeconds * 1e9).toPrecision(6) + " ns"
                            Layout.fillWidth: true
                            Layout.minimumHeight: 44
                            onActivated: (idx) => { if (scopeController) scopeController.xy.deskewSeconds = deskews[idx] }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 90
                        color: "#121720"
                        border.color: "#2C384B"
                        radius: 4

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 4

                            Text {
                                text: "Análise de Fase e Resposta X-Y:"
                                color: "#00E5FF"
                                font.bold: true
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.xy.phaseValid
                                      ? ("Diferença de Fase (Δϕ): " + scopeController.xy.estimatedPhaseDeg.toLocaleString(Qt.locale(), 'f', 1) + "°")
                                      : (scopeController && scopeController.xy.valid ? "Figura de Lissajous em exibição" : "Modo X-Y desativado.")
                                color: "#ECEFF1"
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.xy.valid
                                      ? ("Unidades: X=" + scopeController.xy.unitX + " | Y=" + scopeController.xy.unitY)
                                      : ""
                                color: ScopeTheme.textSecondary
                                font.pixelSize: 10
                            }
                        }
                    }
                }

                // ABA 3: Curva de Referência (REF)
                ColumnLayout {
                    visible: root.activeTab === 3
                    Layout.fillWidth: true
                    spacing: 8

                    RowLayout {
                        spacing: 8
                        CheckBox {
                            id: refToggle
                            palette.windowText: "#E0E6ED"
                            text: "Exibir Curva de Referência no Gráfico"
                            checked: scopeController ? scopeController.reference.enabled : false
                            Layout.minimumHeight: 44
                            onToggled: {
                                if (scopeController) scopeController.reference.enabled = checked
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Label { text: "Canal:"; color: ScopeTheme.textSecondary }
                        TouchComboBox {
                            id: refCaptureCh
                            model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                            Layout.minimumHeight: 44
                        }

                        TouchButton {
                            text: "Capturar como REF"
                            Layout.minimumHeight: 44
                            primary: true
                            onClicked: {
                                if (scopeController) {
                                    scopeController.reference.capture(refCaptureCh.currentIndex)
                                    scopeController.reference.enabled = true
                                }
                            }
                        }

                        TouchButton {
                            text: "Salvar (.rfc)..."
                            Layout.minimumHeight: 44
                            onClicked: saveRfcDialog.open()
                        }

                        TouchButton {
                            text: "Carregar (.rfc)..."
                            Layout.minimumHeight: 44
                            onClicked: openRfcDialog.open()
                        }
                    }

                    RowLayout {
                        Label { text: "Taxa de importação RFC (Sa/s):"; color: ScopeTheme.textSecondary }
                        TextField {
                            id: rfcSampleRate
                            Layout.minimumHeight: 44
                            placeholderText: "Desconhecida"
                            inputMethodHints: Qt.ImhDigitsOnly
                            validator: IntValidator { bottom: 1; top: 100000000 }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("RFC guarda tensão quantizada. Salve a sessão para preservar a unidade, a taxa e as lacunas da referência.")
                        color: ScopeTheme.textSecondary
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: scopeController ? scopeController.reference.fileError : ""
                        color: ScopeTheme.stateWarning
                        wrapMode: Text.Wrap
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 90
                        color: "#121720"
                        border.color: "#2C384B"
                        radius: 4

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 4

                            Text {
                                text: "Curva de Referência Ativa:"
                                color: "#D8D8D8"
                                font.bold: true
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.reference.valid
                                      ? ("Nome: " + scopeController.reference.name + " (" + scopeController.reference.sourceDescription + ")")
                                      : "Nenhuma curva de referência armazenada."
                                color: "#ECEFF1"
                                font.pixelSize: 11
                            }
                            Text {
                                text: scopeController && scopeController.reference.valid
                                      ? ("Escala: " + scopeController.reference.voltDiv +
                                         (scopeController.reference.unit ? " " + scopeController.reference.unit : "") +
                                         "/div | Offset: " + scopeController.reference.offsetVolts +
                                         (scopeController.reference.unit ? " " + scopeController.reference.unit : "") +
                                         " | " + scopeController.reference.sampleCount + " amostras")
                                      : ""
                                color: ScopeTheme.textSecondary
                                font.pixelSize: 10
                            }
                            Text {
                                visible: scopeController && scopeController.reference.valid
                                text: scopeController && scopeController.reference.sampleRate > 0
                                      ? scopeController.reference.sampleRate.toLocaleString(Qt.locale(), 'f', 0) + " Sa/s"
                                      : "Taxa de amostragem desconhecida"
                                color: ScopeTheme.textSecondary
                                font.pixelSize: 10
                            }
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: openRfcDialog
        title: "Carregar Curva de Referência"
        nameFilters: ["Arquivos de Referência (*.rfc)", "Todos os Arquivos (*.*)"]
        onAccepted: {
            if (scopeController) {
                scopeController.reference.loadRfc(selectedFile.toString(),
                    rfcSampleRate.acceptableInput ? Number.fromLocaleString(Qt.locale(), rfcSampleRate.text) : 0)
            }
        }
    }

    FileDialog {
        id: saveRfcDialog
        title: "Salvar Curva de Referência"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Arquivos de Referência (*.rfc)"]
        onAccepted: {
            if (scopeController) {
                scopeController.reference.saveRfc(selectedFile.toString())
            }
        }
    }
}
