// Reference trace (REF): capture, RFC files and the active trace.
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
