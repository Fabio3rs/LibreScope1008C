import QtQuick
import QtQuick.Controls

Dialog {
    id: root
    title: "Vehicle Diagnosis - Presets Automotivos"
    modal: true
    width: Math.min(760, parent.width - 16)
    height: Math.min(500, parent.height - 16)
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
                text: "🚗 Vehicle Diagnosis — Presets e Sinais Originais"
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

    contentItem: Row {
        spacing: 10

        // Lista de Categorias
        Rectangle {
            width: root.width < 620 ? 150 : 200
            height: parent.height
            color: "#121720"
            border.color: "#2C384B"
            radius: 4

            ListView {
                id: categoryList
                anchors.fill: parent
                anchors.margins: 6
                model: scopeController ? scopeController.automotive.getPresetCategories() : []
                currentIndex: 0
                spacing: 4
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: ItemDelegate {
                    width: categoryList.width - 12
                    implicitHeight: 44
                    highlighted: ListView.isCurrentItem

                    contentItem: Text {
                        text: modelData
                        color: highlighted ? "#00E5FF" : "#ECEFF1"
                        font.pixelSize: 11
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }

                    background: Rectangle {
                        color: highlighted ? "#2A384C" : "transparent"
                        radius: 4
                    }

                    onClicked: {
                        categoryList.currentIndex = index
                    }
                }
            }
        }

        // Grade de Presets para a categoria selecionada
        Rectangle {
            width: parent.width - (root.width < 620 ? 160 : 210)
            height: parent.height
            color: "#151B24"
            border.color: "#2C384B"
            radius: 4

            ListView {
                id: presetView
                anchors.fill: parent
                anchors.margins: 8
                spacing: 8
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                model: scopeController ? scopeController.automotive.getPresetsForCategory(categoryList.currentIndex) : []

                delegate: Rectangle {
                    width: presetView.width - 16
                    implicitHeight: 64
                    color: "#1E2736"
                    border.color: "#37475A"
                    radius: 4

                    Row {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 10

                        Rectangle {
                            width: 38
                            height: 38
                            color: "#007ACC"
                            radius: 6
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                anchors.centerIn: parent
                                text: "⚡"
                                font.pixelSize: 20
                            }
                        }

                        Column {
                            width: parent.width - 146
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 3

                            Text {
                                text: modelData.name
                                color: "#FFE600"
                                font.bold: true
                                font.pixelSize: 12
                                elide: Text.ElideRight
                                width: parent.width
                            }

                            Text {
                                text: modelData.description
                                color: "#B0BEC5"
                                font.pixelSize: 10
                                elide: Text.ElideRight
                                width: parent.width
                            }

                            Row {
                                spacing: 4
                                Rectangle {
                                    height: 16
                                    width: chBadge.implicitWidth + 8
                                    radius: 2
                                    color: "#263238"
                                    Text {
                                        id: chBadge
                                        anchors.centerIn: parent
                                        text: "CH1 • Referência Ativa"
                                        color: "#80DEEA"
                                        font.pixelSize: 9
                                    }
                                }
                            }
                        }

                        Button {
                            text: "Carregar"
                            implicitHeight: 44
                            implicitWidth: 76
                            highlighted: true
                            anchors.verticalCenter: parent.verticalCenter
                            onClicked: {
                                if (scopeController) {
                                    scopeController.applyPreset(modelData.id)
                                    root.close()
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
