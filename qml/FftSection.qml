// Spectrum analysis (FFT): settings, metrics and the spectrum plot.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

ColumnLayout {
    id: section
    // Width and visibility of the dialog that hosts this section.
    property real dialogWidth: width
    property bool dialogOpen: true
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
        columns: section.dialogWidth > 560 ? 4 : 2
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
        visible: section.dialogOpen && scopeController && scopeController.spectrum.valid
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
