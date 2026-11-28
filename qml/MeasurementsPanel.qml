// Automatic measurements table under the canvas (collapsible).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Rectangle {
    id: measurementsBox
    Layout.fillWidth: true
    property bool collapsed: false
    visible: scopeController ? scopeController.preferences.showMeasurements : true
    Layout.preferredHeight: collapsed ? 32 : 120
    color: ScopeTheme.surfaceDark
    border.color: ScopeTheme.border
    radius: 3
    clip: true

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 2

        // Cabeçalho da Tabela com botão de recolher
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Text { text: "Canal"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.preferredWidth: 50 }
            Text { text: "Vpp"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
            Text { text: "Vmax"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
            Text { text: "Vmin"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
            Text { text: "Vmean"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
            Text { text: "Vrms"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
            Text { text: "Freq"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.fillWidth: true }
            TouchIconButton {
                implicitWidth: 32
                implicitHeight: 24
                iconText: measurementsBox.collapsed ? "▲" : "▼"
                iconPixelSize: 10
                padding: 0
                Accessible.name: measurementsBox.collapsed ? "Expandir medições" : "Recolher medições"
                onClicked: measurementsBox.collapsed = !measurementsBox.collapsed
            }
        }

        Flickable {
            objectName: "measurementsPanel"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: measurementRows.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: measurementRows
                width: parent.width
                spacing: 2
                Repeater {
                    model: 8
                    RowLayout {
                        id: measurementRow
                        readonly property int channel: index
                        Layout.fillWidth: true
                        spacing: 4

                        Text {
                            text: "CH" + (index + 1)
                            color: scopeController ? scopeController.getChannelColor(index) : "white"
                            font.bold: true
                            font.pixelSize: 10
                            Layout.preferredWidth: 50
                        }

                        Repeater {
                            model: ["vpp", "vmax", "vmin", "vmean", "vrms", "freq"]
                            Text {
                                id: reading
                                color: "#ECEFF1"
                                font.pixelSize: 10
                                Layout.fillWidth: true
                                function refresh() {
                                    text = scopeController ? scopeController.getMeasurement(measurementRow.channel, modelData) : "---"
                                }
                                Component.onCompleted: refresh()
                                Connections {
                                    target: scopeController
                                    function onMeasurementsUpdated() { reading.refresh() }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
