// MATH channel: operation, operands, status and measurements.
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
        columns: section.dialogWidth > 560 ? 4 : 2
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
