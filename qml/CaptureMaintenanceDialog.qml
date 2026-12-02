import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: root
    objectName: "captureMaintenanceDialog"
    title: "Ferramentas da captura"
    modal: true
    width: Math.min(610, parent.width - 24)
    anchors.centerIn: parent
    standardButtons: Dialog.Close
    property var tools
    property url currentCapture
    property url source
    signal openRequested(url file)

    onAboutToShow: {
        const current = currentCapture.toString().toLowerCase()
        if (tools && !tools.busy && !tools.canSave)
            source = current.endsWith(".lsrec") || current.endsWith(".json") ? currentCapture : ""
    }

    contentItem: ColumnLayout {
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: root.source.toString() || "Selecione um segmento ou manifesto"
                elide: Text.ElideMiddle
            }
            TouchButton {
                text: "Escolher…"
                enabled: root.tools && !root.tools.busy
                onClicked: sourceDialog.open()
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 6
            enabled: root.tools && !root.tools.busy && root.source.toString().length > 0
            TouchButton {
                objectName: "inspectCaptureButton"
                text: "Verificar integridade"
                onClicked: root.tools.inspect(root.source)
            }
            TouchButton {
                objectName: "prepareSessionButton"
                text: "Recuperar sessão"
                onClicked: root.tools.prepareSession(root.source)
            }
            TouchButton {
                objectName: "prepareCopyButton"
                text: "Recuperar arquivo"
                enabled: root.source.toString().toLowerCase().endsWith(".lsrec")
                onClicked: root.tools.prepareCopy(root.source)
            }
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: root.tools && root.tools.busy
            indeterminate: visible
        }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: root.tools ? root.tools.message : ""
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
        RowLayout {
            TouchButton {
                text: "Cancelar operação"
                visible: root.tools && root.tools.busy
                onClicked: root.tools.cancel()
            }
            TouchButton {
                text: "Salvar cópia…"
                visible: root.tools && root.tools.canSave && !root.tools.busy
                onClicked: {
                    destinationDialog.selectedFile = root.tools.suggestedFile
                    destinationDialog.open()
                }
            }
            TouchButton {
                objectName: "openRecoveredCaptureButton"
                text: "Abrir resultado"
                visible: root.tools && root.tools.savedFile.toString().length > 0
                onClicked: {
                    root.openRequested(root.tools.savedFile)
                    root.close()
                }
            }
        }
    }

    FileDialog {
        id: sourceDialog
        title: "Selecionar captura"
        nameFilters: ["Gravações (*.lsrec *.LSREC *.json *.JSON)"]
        onVisibleChanged: {
            if (!visible) return
            const folder = root.tools.parentFolder(root.source)
            if (folder.toString().length) currentFolder = folder
        }
        onAccepted: root.source = selectedFile
    }

    FileDialog {
        id: destinationDialog
        title: "Salvar recuperação"
        fileMode: FileDialog.SaveFile
        onAccepted: root.tools.save(selectedFile)
    }
}
