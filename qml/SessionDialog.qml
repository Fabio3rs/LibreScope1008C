import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: root
    property string fileStatus: ""
    property bool fileError: false
    onOpened: fileStatus = ""
    title: "Gerenciamento de Sessão e Configurações"
    modal: true
    width: Math.min(680, parent.width - 16)
    height: Math.min(480, parent.height - 16)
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
                text: "💾 Gerenciamento de Sessão e Configurações"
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

    contentItem: ColumnLayout {
        spacing: 12

        // Ações Principais de Sessão
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TouchButton {
                objectName: "saveSessionButton"
                Layout.fillWidth: true
                Layout.minimumHeight: 48
                primary: true
                iconText: "💾"
                text: "Salvar Sessão..."
                onClicked: saveSessionDialog.open()
            }

            TouchButton {
                objectName: "restoreSessionButton"
                Layout.fillWidth: true
                Layout.minimumHeight: 48
                iconText: "📂"
                text: "Restaurar Sessão..."
                onClicked: restoreSessionDialog.open()
            }

            TouchButton {
                objectName: "resetSessionButton"
                Layout.fillWidth: true
                Layout.minimumHeight: 48
                danger: true
                iconText: "↺"
                text: "Redefinir Padrões"
                onClicked: resetConfirmDialog.open()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#37475A"
        }

        Label {
            Layout.fillWidth: true
            visible: root.fileStatus.length > 0
            text: root.fileStatus
            textFormat: Text.PlainText
            color: root.fileError ? "#FFB4AB" : "#3FB950"
            wrapMode: Text.Wrap
        }

        // Resumo da Sessão e Metadados
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: "#121720"
            border.color: "#2C384B"
            radius: 4

            Flickable {
                anchors.fill: parent
                anchors.margins: 12
                clip: true
                contentWidth: width
                contentHeight: summaryCol.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                ColumnLayout {
                    id: summaryCol
                    width: parent.width
                    spacing: 8

                    Text {
                        text: "Estado da Sessão Atual:"
                        color: "#58A6FF"
                        font.bold: true
                        font.pixelSize: 12
                    }

                    Text {
                        text: "Arquivo Atual: " + (scopeController && scopeController.currentSessionFile.length > 0
                              ? scopeController.currentSessionFile : "Sessão padrão (não salva em arquivo)")
                        color: "#ECEFF1"
                        font.pixelSize: 11
                    }

                    Text {
                        text: "Base de Tempo: " + (scopeController ? scopeController.timebaseString : "—") +
                              " | Disparo: CH" + (scopeController ? (scopeController.triggerChannel + 1) : 1) +
                              " (" + (scopeController ? scopeController.triggerLevel.toFixed(2) : "0") + " V)"
                        color: ScopeTheme.textSecondary
                        font.pixelSize: 11
                    }

                    // Seção de Avisos da Sessão (Migração e Segurança)
                    Repeater {
                        model: scopeController ? scopeController.sessionWarnings : []
                        Rectangle {
                            Layout.fillWidth: true
                            height: warningText.implicitHeight + 12
                            color: "#332B00"
                            border.color: "#E3B341"
                            border.width: 1
                            radius: 4

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 6
                                spacing: 6

                                Text {
                                    text: "⚠"
                                    color: "#E3B341"
                                    font.bold: true
                                    font.pixelSize: 14
                                }

                                Text {
                                    id: warningText
                                    text: modelData
                                    color: "#F0E6D2"
                                    font.pixelSize: 11
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }

                    Text {
                        visible: !scopeController || scopeController.sessionWarnings.length === 0
                        text: "✓ Configurações íntegras e sincronizadas com o instrumento."
                        color: "#3FB950"
                        font.pixelSize: 11
                    }
                }
            }
        }
    }

    FileDialog {
        id: saveSessionDialog
        objectName: "saveSessionFileDialog"
        title: "Salvar Arquivo de Sessão"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Arquivos de Sessão (*.json)"]
        defaultSuffix: "json"
        onAccepted: {
            if (scopeController) {
                root.fileError = !scopeController.saveSession(selectedFile.toString())
                root.fileStatus = root.fileError ? "Falha ao salvar a sessão. Verifique o destino."
                                                : "Sessão salva."
            }
        }
    }

    FileDialog {
        id: restoreSessionDialog
        objectName: "restoreSessionFileDialog"
        title: "Abrir sessão ou ajustes verticais Hantek"
        nameFilters: ["Arquivos compatíveis (*.json *.set)"]
        onAccepted: {
            if (scopeController) {
                const result = scopeController.restoreSession(selectedFile.toString())
                root.fileError = !result.success
                root.fileStatus = !result.success ? result.error :
                    (result.imported_set ? "Ajustes verticais importados." : "Sessão restaurada.")
                if (result.success && result.import_notice)
                    root.fileStatus += " " + result.import_notice
            }
        }
    }

    Dialog {
        id: resetConfirmDialog
        title: "Confirmar Redefinição"
        modal: true
        standardButtons: Dialog.Yes | Dialog.No
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)

        Text {
            text: "Deseja redefinir todas as configurações do osciloscópio para os padrões de fábrica?"
            color: "#ECEFF1"
            font.pixelSize: 12
        }

        onAccepted: {
            if (scopeController) {
                scopeController.resetToDefaults()
            }
        }
    }
}
