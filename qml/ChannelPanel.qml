// Right-hand panel with the analog channel controls; collapses to a narrow strip.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Rectangle {
    id: channelPanelContainer
    property bool collapsed: false
    signal toggleRequested()
    anchors.right: parent.right
    anchors.top: parent.top
    anchors.bottom: parent.bottom
    width: channelPanelContainer.collapsed ? 60 : 264
    color: ScopeTheme.surfaceDark
    border.color: ScopeTheme.border
    radius: 3
    visible: scopeController ? scopeController.preferences.showSidebar : true

    RowLayout {
        id: channelPanelHeader
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 6
        Text {
            visible: !channelPanelContainer.collapsed
            text: I18n.tr("canais_analogicos", "Canais Analógicos")
            color: ScopeTheme.textPrimary
            font.bold: true
            font.pixelSize: 12
            Layout.fillWidth: true
        }
        TouchIconButton {
            objectName: "channelPanelToggle"
            Layout.minimumWidth: 44
            Layout.minimumHeight: 44
            Layout.alignment: Qt.AlignHCenter
            iconText: channelPanelContainer.collapsed ? "◀" : "▶"
            iconPixelSize: 16
            padding: 0
            Accessible.name: channelPanelContainer.collapsed ? "Expandir painel de canais" : "Recolher painel de canais"
            onClicked: channelPanelContainer.toggleRequested()
        }
    }

    Flickable {
        id: channelPanel
        objectName: "channelPanel"
        anchors.top: channelPanelHeader.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 6
        clip: true
        contentWidth: width
        contentHeight: channelControls.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ColumnLayout {
            id: channelControls
            width: channelPanel.width - 6
            spacing: 6

            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: ScopeTheme.border }

            // Lista de Controles dos 8 Canais
            Repeater {
                model: 8
                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 44
                    implicitHeight: 44
                    spacing: 4

                    Connections {
                        target: scopeController
                        function onChannelConfigChanged(ch) {
                            if (ch !== index) return
                            channelToggle.checked = scopeController.isChannelActive(ch)
                            scaleSelector.syncScale()
                            scaleSelector.syncUnit()
                        }
                        function onMeasurementsUpdated() { scaleSelector.syncUnit() }
                    }
                    CheckBox {
                        id: channelToggle
                        enabled: scopeController && (scopeController.mode !== 2 ||
                            (scopeController.serviceChannelMask & (1 << index)) !== 0)
                        Layout.minimumHeight: 44
                        leftPadding: 2
                        rightPadding: 0
                        text: (channelPanelContainer.collapsed ? "" : "CH") + (index + 1)
                        Accessible.name: "CH" + (index + 1)
                        checked: scopeController ? scopeController.isChannelActive(index) : false
                        palette.windowText: scopeController ? scopeController.getChannelColor(index) : "white"
                        onToggled: {
                            if (scopeController) scopeController.setChannelActive(index, checked)
                        }
                    }

                    TouchComboBox {
                        id: scaleSelector
                        objectName: "channelScale" + index
                        readonly property var divisions: [0.1, 0.5, 1.0, 2.0, 5.0]
                        property real effectiveScale: 1.0
                        property string physicalUnit: "V"
                        function syncUnit() {
                            if (scopeController) physicalUnit = scopeController.getChannelUnit(index)
                        }
                        function formatScale(value) {
                            if (physicalUnit === "V" && value < 1)
                                return (value * 1000).toLocaleString(Qt.locale(), 'g', 3) + " mV"
                            return value.toLocaleString(Qt.locale(), 'g', 3) +
                                (physicalUnit ? " " + physicalUnit : "")
                        }
                        function syncScale() {
                            if (!scopeController) return
                            effectiveScale = scopeController.getChannelVoltDiv(index)
                            currentIndex = divisions.indexOf(effectiveScale)
                        }
                        visible: !channelPanelContainer.collapsed
                        Layout.minimumWidth: 88
                        Layout.minimumHeight: 44
                        leftPadding: 0
                        rightPadding: 0
                        model: divisions.map(value => formatScale(value))
                        displayText: formatScale(effectiveScale)
                        onModelChanged: syncScale()
                        Component.onCompleted: {
                            syncScale()
                            syncUnit()
                        }
                        Layout.fillWidth: true
                        onActivated: (comboIdx) => {
                            if (scopeController) scopeController.setChannelVoltDiv(index, divisions[comboIdx])
                        }
                    }

                    Row {
                        visible: !channelPanelContainer.collapsed
                        spacing: 2
                        TouchIconButton {
                            objectName: "increaseChannelOffset" + index
                            iconText: "▲"
                            iconPixelSize: 10
                            padding: 0
                            Accessible.name: "Offset + CH" + (index + 1)
                            onClicked: {
                                if (scopeController) scopeController.setChannelOffset(index, scopeController.getChannelOffset(index) + 0.5)
                            }
                        }
                        TouchIconButton {
                            objectName: "decreaseChannelOffset" + index
                            iconText: "▼"
                            iconPixelSize: 10
                            padding: 0
                            Accessible.name: "Offset - CH" + (index + 1)
                            onClicked: {
                                if (scopeController) scopeController.setChannelOffset(index, scopeController.getChannelOffset(index) - 0.5)
                            }
                        }
                    }
                }
            }

            Text {
                visible: !channelPanelContainer.collapsed && scopeController &&
                         (scopeController.mode !== 2 || scopeController.triggerChannel >= 0)
                text: scopeController && scopeController.mode === 2
                    ? "Disparo CH" + (scopeController.triggerChannel + 1) + " · " + scopeController.triggerLevel.toLocaleString(Qt.locale(), 'g', 6) + " V " + (scopeController.triggerSlope ? "↘" : "↗")
                    : "Disparo"
                color: ScopeTheme.textSecondary
                font.bold: true
                font.pixelSize: 11
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !channelPanelContainer.collapsed && scopeController && scopeController.mode !== 2
                TouchComboBox {
                    Layout.minimumHeight: 44
                    model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"]
                    currentIndex: scopeController ? scopeController.triggerChannel : 0
                    Layout.fillWidth: true
                    onActivated: (idx) => {
                        if (scopeController) scopeController.triggerChannel = idx
                    }
                }
                TouchComboBox {
                    Layout.minimumHeight: 44
                    model: ["Subida ↗", "Descida ↘"]
                    currentIndex: scopeController ? scopeController.triggerSlope : 0
                    Layout.fillWidth: true
                    onActivated: (idx) => {
                        if (scopeController) scopeController.triggerSlope = idx
                    }
                }
            }
        }
    }
}
