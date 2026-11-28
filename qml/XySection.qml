// X-Y (Lissajous) mode: channels, deskew, phase and status.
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
        columns: section.dialogWidth > 560 ? 4 : 2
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
