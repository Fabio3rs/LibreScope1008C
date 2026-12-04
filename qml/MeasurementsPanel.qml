// Automatic measurements table under the canvas (collapsible).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Rectangle {
    id: measurementsBox
    Layout.fillWidth: true
    property bool compact: false
    property bool collapsed: false
    visible: scopeController ? scopeController.preferences.showMeasurements : true
    Layout.preferredHeight: collapsed ? 32 : (compact ? 120 :
        Math.max(120, tableHeader.implicitHeight + measurementRows.implicitHeight + 10))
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
            id: tableHeader
            Layout.fillWidth: true
            spacing: 4
            Text { text: "Canal"; color: ScopeTheme.textSecondary; font.bold: true; font.pixelSize: 10; Layout.preferredWidth: 50 }
            Repeater {
                model: ["Vpp", "Vmax", "Vmin", "Vmean", "Vrms", "Freq"]
                Text {
                    text: modelData
                    color: ScopeTheme.textSecondary
                    font.bold: true
                    font.pixelSize: 10
                    elide: Text.ElideRight
                    Layout.preferredWidth: 1
                    Layout.fillWidth: true
                }
            }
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
                        objectName: "measurementRow" + index
                        readonly property int channel: index
                        // Only active channels take a row, so on a 600 px screen
                        // the visible rows show the channels in use.
                        property bool active: scopeController ? scopeController.isChannelActive(index) : true
                        visible: active
                        Layout.fillWidth: true
                        spacing: 4
                        Connections {
                            target: scopeController
                            function onChannelConfigChanged(ch) {
                                if (ch === measurementRow.channel)
                                    measurementRow.active = scopeController.isChannelActive(ch)
                            }
                        }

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
                                elide: Text.ElideRight
                                Layout.preferredWidth: 1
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
                        Item { Layout.preferredWidth: 32 }
                    }
                }
            }
        }
    }
}
