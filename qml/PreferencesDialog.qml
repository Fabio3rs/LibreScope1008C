import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Dialog {
    id: root
    title: I18n.tr("preferencias", "Preferências e Aparência")
    // Without a palette the Basic style drew dark checkbox labels on the dark background.
    palette.window: ScopeTheme.surfaceDark
    palette.windowText: ScopeTheme.textPrimary
    palette.base: ScopeTheme.backgroundDark
    palette.text: ScopeTheme.textPrimary
    palette.button: ScopeTheme.surfaceRaised
    palette.buttonText: ScopeTheme.textPrimary
    modal: true
    width: Math.min(680, parent.width - 16)
    height: Math.min(500, parent.height - 16)
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)

    background: Rectangle {
        color: ScopeTheme.surfaceDark
        border.color: ScopeTheme.border
        border.width: 1
        radius: 6
    }

    header: Rectangle {
        height: 44
        color: ScopeTheme.surfaceRaised
        border.color: ScopeTheme.border
        border.width: 1

        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 16
            spacing: 8
            Text {
                text: "⚙ " + I18n.tr("preferencias", "Preferências e Aparência Visual")
                color: ScopeTheme.textPrimary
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
        contentHeight: prefCol.implicitHeight + 20
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: prefCol
            width: parent.width - 12
            spacing: 12

            // Seção 1: Idioma e Localização
            Text {
                text: "1. Idioma e Separador Numérico"
                color: ScopeTheme.borderHighlight
                font.bold: true
                font.pixelSize: 12
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    text: "Idioma da Interface:"
                    color: ScopeTheme.textSecondary
                }

                TouchComboBox {
                    id: langCombo
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    model: ["Português (Brasil)", "English (United States)", "Español"]
                    readonly property var codes: ["pt-BR", "en-US", "es-ES"]
                    currentIndex: scopeController ? codes.indexOf(scopeController.preferences.language) : 0
                    onActivated: (idx) => {
                        if (scopeController) {
                            scopeController.preferences.language = codes[idx]
                            I18n.language = codes[idx]
                        }
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: ScopeTheme.border }

            // Seção 2: Tema Visual e Contraste
            Text {
                text: "2. Tema Visual e Contraste de Tela"
                color: ScopeTheme.borderHighlight
                font.bold: true
                font.pixelSize: 12
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Label {
                    text: "Esquema de Cores:"
                    color: ScopeTheme.textSecondary
                }

                TouchComboBox {
                    id: themeCombo
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    model: ["Escuro Automotivo (Padrão)", "Claro (Bancada Ensolarada)", "Alto Contraste (WCAG AAA)"]
                    readonly property var themeKeys: ["automotive_dark", "light", "high_contrast"]
                    currentIndex: scopeController ? Math.max(0, themeKeys.indexOf(scopeController.preferences.theme)) : 0
                    onActivated: (idx) => {
                        if (scopeController) {
                            scopeController.preferences.theme = themeKeys[idx]
                            ScopeTheme.activeTheme = themeKeys[idx]
                        }
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: ScopeTheme.border }

            // Seção 3: Estilo e Intensidade da Grade
            Text {
                text: "3. Retículo e Grade do Osciloscópio"
                color: ScopeTheme.borderHighlight
                font.bold: true
                font.pixelSize: 12
            }

            GridLayout {
                columns: root.width > 560 ? 4 : 2
                columnSpacing: 8
                rowSpacing: 6
                Layout.fillWidth: true

                Label { text: "Estilo da Grade:"; color: ScopeTheme.textSecondary }
                TouchComboBox {
                    id: gridStyleCombo
                    model: ["Contínua (Solid)", "Tracejada (Dashed)", "Pontilhada (Dotted)", "Eixos Centrais / Mira (Crosshairs)"]
                    readonly property var styles: ["solid", "dashed", "dotted", "crosshairs"]
                    currentIndex: scopeController && scopeController.preferences.gridStyle === "cross" ? 3
                        : scopeController ? Math.max(0, styles.indexOf(scopeController.preferences.gridStyle)) : 0
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    onActivated: (idx) => {
                        if (scopeController) scopeController.preferences.gridStyle = styles[idx]
                    }
                }

                Label { text: "Intensidade:"; color: ScopeTheme.textSecondary }
                RowLayout {
                    Layout.fillWidth: true
                    Slider {
                        id: gridIntensitySlider
                        objectName: "gridIntensitySlider"
                        Layout.fillWidth: true
                        Layout.minimumHeight: 48
                        from: 0.05
                        to: 1.0
                        stepSize: 0.01
                        value: scopeController ? scopeController.preferences.gridIntensity : 0.3
                        Accessible.name: "Intensidade da grade"
                        onMoved: { if (scopeController) scopeController.preferences.gridIntensity = value }
                    }
                    Label {
                        text: Math.round(gridIntensitySlider.value * 100) + "%"
                        color: ScopeTheme.textSecondary
                    }
                }
            }

            GridLayout {
                Layout.fillWidth: true
                columns: root.width > 660 ? 3 : 1
                columnSpacing: 12

                CheckBox {
                    text: "Exibir Grade Reticulada"
                    checked: scopeController ? scopeController.preferences.showGrid : true
                    Layout.minimumHeight: 44
                    onToggled: { if (scopeController) scopeController.preferences.showGrid = checked }
                }

                CheckBox {
                    text: "Exibir Painel de Canais"
                    checked: scopeController ? scopeController.preferences.showSidebar : true
                    Layout.minimumHeight: 44
                    onToggled: { if (scopeController) scopeController.preferences.showSidebar = checked }
                }

                CheckBox {
                    text: "Exibir Tabela de Medições"
                    checked: scopeController ? scopeController.preferences.showMeasurements : true
                    Layout.minimumHeight: 44
                    onToggled: { if (scopeController) scopeController.preferences.showMeasurements = checked }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: ScopeTheme.border }

            // Seção 4: Memória e Histórico Contínuo em RAM (C06/C14)
            Text {
                text: "4. Memória e Histórico em RAM (Buffer Pool)"
                color: ScopeTheme.borderHighlight
                font.bold: true
                font.pixelSize: 12
            }

            GridLayout {
                columns: root.width > 560 ? 4 : 2
                columnSpacing: 8
                rowSpacing: 6
                Layout.fillWidth: true

                Label { text: "Orçamento de RAM:"; color: ScopeTheme.textSecondary }
                TouchComboBox {
                    id: historyBudgetCombo
                    objectName: "historyBudgetCombo"
                    readonly property var budgets: [16 * 1024 * 1024, 32 * 1024 * 1024, 64 * 1024 * 1024, 128 * 1024 * 1024, 256 * 1024 * 1024, 512 * 1024 * 1024]
                    model: ["16 MiB", "32 MiB", "64 MiB", "128 MiB", "256 MiB", "512 MiB"]
                    currentIndex: scopeController ? Math.max(0, budgets.indexOf(scopeController.historyBudgetBytes)) : 1
                    enabled: scopeController && (scopeController.mode !== 2 || scopeController.serviceReady)
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    onActivated: (idx) => {
                        if (scopeController) scopeController.historyBudgetBytes = budgets[idx]
                    }
                }

                Label { text: "Uso em Tempo Real:"; color: ScopeTheme.textSecondary }
                Label {
                    color: ScopeTheme.textPrimary
                    font.family: "Monospace"
                    text: scopeController ? ((scopeController.historyUsedBytes / 1048576).toFixed(1) + " MiB (" +
                                             scopeController.historyBlocksCount + " blocos)") : "0.0 MiB"
                }
            }
        }
    }
}
