import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import HantekQml 1.0

Dialog {
    id: root
    title: "Ferramentas de Análise (FFT, Matemática, X-Y, REF)"
    modal: true
    width: Math.min(760, parent.width - 16)
    height: Math.min(520, parent.height - 16)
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
                text: "🔬 Ferramentas de Análise Espectral e Matemática"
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

    property int activeTab: 0

    contentItem: ColumnLayout {
        spacing: 8

        // Barra de Abas Touch (mínimo 44px de altura por alvo)
        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            Repeater {
                model: [
                    { name: "FFT Espectro", icon: "📊" },
                    { name: "Canal Matemático", icon: "∑" },
                    { name: "Modo X-Y", icon: "∿" },
                    { name: "Curva REF", icon: "📌" }
                ]

                TouchButton {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    text: modelData.icon + " " + modelData.name
                    highlighted: root.activeTab === index
                    onClicked: root.activeTab = index
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: "#37475A"
        }

        // Conteúdo da Aba Ativa
        Flickable {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: contentCol.implicitHeight + 16
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: contentCol
                width: parent.width - 12
                spacing: 10

                // ABA 0: FFT Espectro
                FftSection {
                    visible: root.activeTab === 0
                    dialogWidth: root.width
                    dialogOpen: root.opened
                }

                // ABA 1: Canal Matemático
                MathSection {
                    visible: root.activeTab === 1
                    dialogWidth: root.width
                    dialogOpen: root.opened
                }

                // ABA 2: Modo X-Y (Lissajous)
                XySection {
                    visible: root.activeTab === 2
                    dialogWidth: root.width
                    dialogOpen: root.opened
                }

                // ABA 3: Curva de Referência (REF)
                ReferenceSection {
                    visible: root.activeTab === 3
                    dialogWidth: root.width
                    dialogOpen: root.opened
                }
            }
        }
    }
}
