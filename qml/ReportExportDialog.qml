import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: root
    property string exportError: ""
    readonly property double selectionStart: scopeController
        ? Math.max(0, Math.min(scopeController.cursors.time1, scopeController.cursors.time2)) : 0
    readonly property double selectionEnd: scopeController
        ? Math.max(scopeController.cursors.time1, scopeController.cursors.time2) : 0
    readonly property bool temporalSelection: scopeController && scopeController.sampleTimingAvailable
        && (scopeController.cursors.mode === 1 || scopeController.cursors.mode === 3
            || scopeController.cursors.mode === 4) && selectionEnd > selectionStart
    onOpened: {
        exportError = ""
        selectionCheck.checked = false
    }
    title: "Exportar Imagens e Relatórios Técnicos"
    // Without a palette the Basic style drew dark checkbox labels on the dark background.
    palette.window: ScopeTheme.surfaceDark
    palette.windowText: ScopeTheme.textPrimary
    palette.base: ScopeTheme.backgroundDark
    palette.text: ScopeTheme.textPrimary
    palette.button: ScopeTheme.surfaceRaised
    palette.buttonText: ScopeTheme.textPrimary
    modal: true
    width: Math.min(720, parent.width - 16)
    height: Math.min(540, parent.height - 16)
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
                text: "📄 Exportação e Geração de Relatórios Técnicos"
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

    contentItem: Flickable {
        clip: true
        contentWidth: width
        contentHeight: exportCol.implicitHeight + 16
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: exportCol
            width: parent.width - 12
            spacing: 12

            // Seletor de Formato de Exportação
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    text: "Formato:"
                    color: ScopeTheme.textSecondary
                    font.bold: true
                }

                TouchComboBox {
                    id: formatCombo
                    objectName: "reportFormat"
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    model: [
                        "Relatório Técnico A4 (PDF)",
                        "Página Web Autocontida (HTML5)",
                        "Imagem da Forma de Onda (PNG)",
                        "Imagem da Forma de Onda (JPEG)",
                        "Dados Tabulares Científicos (CSV)",
                        "Dados Tabulados com Metadados (TXT)"
                    ]
                    currentIndex: 0
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#37475A"
            }

            // Metadados do Relatório (PDF / HTML)
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: formatCombo.currentIndex <= 1

                Label {
                    text: "Título do Relatório:"
                    color: ScopeTheme.textSecondary
                }
                TextField {
                    id: reportTitle
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    text: "Relatório de Ensaio — LibreScope 1008C"
                    color: "#FFFFFF"
                }

                Label {
                    text: "Técnico / Responsável:"
                    color: ScopeTheme.textSecondary
                }
                TextField {
                    id: reportAuthor
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    text: "Oficina Mecânica / Laboratório de Testes"
                    color: "#FFFFFF"
                }

                Label {
                    text: "Laudo / Observações Técnicas:"
                    color: ScopeTheme.textSecondary
                }
                TextArea {
                    id: reportNotes
                    Layout.fillWidth: true
                    implicitHeight: 70
                    text: "Ensaio e verificação das formas de onda com 20 parâmetros físicos e análise de calibração."
                    color: "#FFFFFF"
                    wrapMode: Text.Wrap
                    background: Rectangle {
                        color: "#121720"
                        border.color: "#37475A"
                        radius: 4
                    }
                }
            }

            // Opção de Fundo Amigável para Impressão
            RowLayout {
                Layout.fillWidth: true
                visible: formatCombo.currentIndex <= 3

                CheckBox {
                    id: printFriendlyCheck
                    text: "Modo Econômico para Impressão (Fundo Branco e Alto Contraste)"
                    checked: true
                    Layout.minimumHeight: 44
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: "#37475A"
            }

            CheckBox {
                id: selectionCheck
                objectName: "reportUseTimeSelection"
                Layout.fillWidth: true
                Layout.minimumHeight: 44
                enabled: root.temporalSelection
                text: "Exportar somente entre os cursores de tempo"
            }

            Label {
                Layout.fillWidth: true
                visible: root.exportError.length > 0
                text: root.exportError
                textFormat: Text.PlainText
                color: "#FFB4AB"
                wrapMode: Text.WordWrap
            }

            // Botão de Exportação
            TouchButton {
                Layout.fillWidth: true
                Layout.minimumHeight: 44
                primary: true
                iconText: "🚀"
                text: "Exportar Documento..."
                onClicked: {
                    const idx = formatCombo.currentIndex
                    root.exportError = ""
                    saveDocDialog.defaultSuffix = ["pdf", "html", "png", "jpg", "csv", "txt"][idx]
                    if (idx === 0) {
                        saveDocDialog.title = "Exportar Relatório PDF"
                        saveDocDialog.nameFilters = ["Documentos PDF (*.pdf)"]
                        saveDocDialog.open()
                    } else if (idx === 1) {
                        saveDocDialog.title = "Exportar Relatório HTML"
                        saveDocDialog.nameFilters = ["Documentos HTML (*.html)"]
                        saveDocDialog.open()
                    } else if (idx === 2) {
                        saveDocDialog.title = "Exportar Imagem PNG"
                        saveDocDialog.nameFilters = ["Imagens PNG (*.png)"]
                        saveDocDialog.open()
                    } else if (idx === 3) {
                        saveDocDialog.title = "Exportar Imagem JPEG"
                        saveDocDialog.nameFilters = ["Imagens JPEG (*.jpg *.jpeg)"]
                        saveDocDialog.open()
                    } else if (idx === 4) {
                        saveDocDialog.title = "Exportar Dados CSV"
                        saveDocDialog.nameFilters = ["Arquivos CSV (*.csv)"]
                        saveDocDialog.open()
                    } else {
                        saveDocDialog.title = "Exportar Dados Tabulados"
                        saveDocDialog.nameFilters = ["Arquivos de Texto (*.txt)"]
                        saveDocDialog.open()
                    }
                }
            }
        }
    }

    FileDialog {
        id: saveDocDialog
        objectName: "reportDestinationDialog"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            const p = selectedFile.toString()
            const idx = formatCombo.currentIndex
            if (selectionCheck.checked && !root.temporalSelection) {
                root.exportError = "Posicione os dois cursores de tempo para definir o intervalo."
                return
            }
            const selected = selectionCheck.checked
            const start = selected ? root.selectionStart : 0
            const end = selected ? root.selectionEnd : -1
            let saved = false

            if (scopeController && (idx === 0 || idx === 1)) {
                const options = {
                    title: reportTitle.text,
                    technician_name: reportAuthor.text,
                    notes: reportNotes.text,
                    print_friendly: printFriendlyCheck.checked,
                    start_time_s: start,
                    end_time_s: end
                }
                saved = idx === 0 ? scopeController.exportPdfReport(p, options)
                                  : scopeController.exportHtmlReport(p, options)
            } else if (scopeController && (idx === 2 || idx === 3)) {
                saved = scopeController.exportImage(p, 1280, 720, printFriendlyCheck.checked, start, end)
            } else if (scopeController) {
                saved = scopeController.exportData(p, idx === 4 ? "csv" : "txt", start, end)
            }
            if (saved)
                root.close()
            else {
                const detail = scopeController ? scopeController.lastReportExportError() : ""
                root.exportError = detail || "Falha ao exportar. Verifique o destino e tente novamente."
            }
        }
    }
}
