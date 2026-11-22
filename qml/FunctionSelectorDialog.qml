import QtQuick
import QtQuick.Controls

Dialog {
    id: root
    title: "Select Function"
    modal: true
    width: 680
    height: 440
    anchors.centerIn: parent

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
            text: "Select Function"
            color: "#E0E6ED"
            font.bold: true
            font.pixelSize: 13
        }
    }

    signal selectOscilloscope()
    signal selectVehicleDiagnosis()
    signal selectGenerator()

    contentItem: Row {
        spacing: 12

        // Painel Esquerdo: Árvore de navegação
        Rectangle {
            width: 180
            height: parent.height
            color: "#121720"
            border.color: "#2C384B"
            radius: 2

            Column {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 6

                Text {
                    text: "Categorias:"
                    color: "#90A4AE"
                    font.pixelSize: 11
                    font.bold: true
                }

                Button {
                    width: parent.width
                    text: "Oscilloscope"
                    onClicked: { root.selectOscilloscope(); root.close(); }
                }
                Button {
                    width: parent.width
                    text: "Vehicle Diagnosis"
                    onClicked: { root.selectVehicleDiagnosis(); root.close(); }
                }
                Button {
                    width: parent.width
                    text: "Signal Generator"
                    onClicked: { root.selectGenerator(); root.close(); }
                }
            }
        }

        // Painel Direito: Cartões de ícones grandes (estilo original Hantek)
        Grid {
            columns: 3
            spacing: 16
            anchors.verticalCenter: parent.verticalCenter

            // Cartão 1: Vehicle Diagnosis
            Rectangle {
                width: 130
                height: 130
                color: "#1E2736"
                border.color: "#4A6572"
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 50
                        height: 50
                        radius: 8
                        color: "#007ACC"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "🚗"
                            font.pixelSize: 26
                        }
                    }
                    Text {
                        text: "Vehicle Diagnosis"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onEntered: parent.border.color = "#00E5FF"
                    onExited: parent.border.color = "#4A6572"
                    onClicked: { root.selectVehicleDiagnosis(); root.close(); }
                }
            }

            // Cartão 2: Oscilloscope
            Rectangle {
                width: 130
                height: 130
                color: "#1E2736"
                border.color: "#4A6572"
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 50
                        height: 50
                        radius: 8
                        color: "#2E7D32"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "📈"
                            font.pixelSize: 26
                        }
                    }
                    Text {
                        text: "Oscilloscope"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onEntered: parent.border.color = "#FFE600"
                    onExited: parent.border.color = "#4A6572"
                    onClicked: { root.selectOscilloscope(); root.close(); }
                }
            }

            // Cartão 3: Generator
            Rectangle {
                width: 130
                height: 130
                color: "#1E2736"
                border.color: "#4A6572"
                radius: 6

                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    Rectangle {
                        width: 50
                        height: 50
                        radius: 8
                        color: "#D81B60"
                        anchors.horizontalCenter: parent.horizontalCenter
                        Text {
                            anchors.centerIn: parent
                            text: "⚡"
                            font.pixelSize: 26
                        }
                    }
                    Text {
                        text: "Generator"
                        color: "#ECEFF1"
                        font.pixelSize: 11
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onEntered: parent.border.color = "#FF007F"
                    onExited: parent.border.color = "#4A6572"
                    onClicked: { root.selectGenerator(); root.close(); }
                }
            }
        }
    }
}
