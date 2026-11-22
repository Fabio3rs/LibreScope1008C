import QtQuick
import QtQuick.Controls

Dialog {
    id: root
    title: "Vehicle Diagnosis - Presets Automotivos"
    modal: true
    width: 760
    height: 480
    anchors.centerIn: parent

    property var scopeController: null

    background: Rectangle {
        color: "#181E29"
        border.color: "#37475A"
        border.width: 1
        radius: 4
    }

    header: Rectangle {
        height: 36
        color: "#1F2837"
        border.color: "#37475A"
        Text {
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 12
            text: "Vehicle Diagnosis - Presets e Formas de Onda Originais"
            color: "#E0E6ED"
            font.bold: true
            font.pixelSize: 13
        }
    }

    contentItem: Row {
        spacing: 12

        // Lista de Categorias
        Rectangle {
            width: 220
            height: parent.height
            color: "#121720"
            border.color: "#2C384B"
            radius: 2

            ListView {
                id: categoryList
                anchors.fill: parent
                anchors.margins: 6
                model: scopeController ? scopeController.getPresetCategories() : []
                currentIndex: 0
                spacing: 4

                delegate: ItemDelegate {
                    width: categoryList.width - 12
                    height: 32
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
                        radius: 3
                    }

                    onClicked: {
                        categoryList.currentIndex = index
                    }
                }
            }
        }

        // Grade de Presets para a categoria selecionada
        Rectangle {
            width: parent.width - 232
            height: parent.height
            color: "#151B24"
            border.color: "#2C384B"
            radius: 2

            ListView {
                id: presetView
                anchors.fill: parent
                anchors.margins: 8
                spacing: 8
                clip: true

                model: scopeController ? scopeController.getPresetsForCategory(categoryList.currentIndex) : []

                delegate: Rectangle {
                    width: presetView.width - 16
                    height: 54
                    color: "#1E2736"
                    border.color: "#37475A"
                    radius: 4

                    Row {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 12

                        Rectangle {
                            width: 36
                            height: 36
                            color: "#007ACC"
                            radius: 4
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                anchors.centerIn: parent
                                text: "⚡"
                                font.pixelSize: 18
                            }
                        }

                        Column {
                            width: parent.width - 140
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
                        }

                        Button {
                            text: "Carregar"
                            anchors.verticalCenter: parent.verticalCenter
                            onClicked: {
                                if (scopeController) {
                                    scopeController.applyPreset(modelData.id)
                                    root.close()
                                }
                            }
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        z: -1
                        onEntered: parent.border.color = "#00E5FF"
                        onExited: parent.border.color = "#37475A"
                    }
                }
            }
        }
    }
}
