// Oscilloscope canvas: scene graph waveform, cursors, pan/zoom gestures and zoom buttons.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Rectangle {
    id: waveformView
    property bool compact: false
    property real windowWidth: width
    property bool showCursors: false
    function resetZoom() {
        waveformItem.zoom = 1.0
        waveformItem.pan = 0.0
    }
    Layout.fillWidth: true
    Layout.fillHeight: true
    color: ScopeTheme.gridBackground
    border.color: ScopeTheme.border
    border.width: 1
    clip: true

    WaveformSceneGraphItem {
        id: waveformItem
        objectName: "waveformItem"
        anchors.fill: parent
        controller: scopeController
        showGrid: scopeController ? scopeController.preferences.showGrid : true
    }

    Row {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: 4
        spacing: 3
        Repeater {
            model: 8
            Rectangle {
                id: channelLabel
                width: 26
                height: 15
                radius: 2
                color: ScopeTheme.getChannelColor(index)
                visible: scopeController ? scopeController.isChannelActive(index) : false
                Connections {
                    target: scopeController
                    function onChannelConfigChanged(ch) {
                        if (ch === index) channelLabel.visible = scopeController.isChannelActive(ch)
                    }
                }
                Text {
                    anchors.centerIn: parent
                    text: "CH" + (index + 1)
                    color: ScopeTheme.getChannelTextColor(index)
                    font.bold: true
                    font.pixelSize: 10
                }
            }
        }
    }

    // MouseArea para Zoom e Pan Interativos (com suporte a Roda e âncora)
    MouseArea {
        id: scopeGestureArea
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        property real lastX: 0
        onPressed: (mouse) => { lastX = mouse.x }
        onPositionChanged: (mouse) => {
            if (!pinchHandler.active && pressed && (mouse.buttons & Qt.LeftButton)) {
                var dx = (mouse.x - lastX) / width
                waveformItem.pan = waveformItem.pan - dx
                lastX = mouse.x
            }
        }
        // Double tap restores the full view. This MouseArea holds the touch
        // grab for panning, so a TapHandler on the parent never saw the taps.
        onDoubleClicked: (mouse) => {
            if (mouse.button !== Qt.LeftButton) return
            waveformItem.zoom = 1.0
            waveformItem.pan = 0.0
        }
        onWheel: (wheel) => {
            var factor = wheel.angleDelta.y > 0 ? 1.15 : (1.0 / 1.15)
            waveformItem.zoomAt(waveformItem.zoom * factor, wheel.x / width)
        }
    }

    WaveformCursors {
        id: waveformCursors
        objectName: "waveformCursors"
        anchors.fill: parent
        controller: scopeController
        waveformItem: waveformItem
        showCursors: waveformView.showCursors
    }

    PinchHandler {
        id: pinchHandler
        target: null
        property real initialZoom: 1.0

        onGrabChanged: (transition, point) => {
            if (transition === PointerDevice.GrabExclusive || transition === PointerDevice.GrabPassive) {
                initialZoom = waveformItem.zoom
            }
        }
        onScaleChanged: (delta) => {
            var targetZoom = Math.max(0.1, Math.min(50.0, initialZoom * scale))
            var centerNorm = (waveformItem.width > 0) ? (centroid.position.x / waveformItem.width) : 0.5
            waveformItem.zoomAt(targetZoom, centerNorm)
        }
    }

    Row {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 4
        spacing: 2
        visible: waveformView.compact || waveformView.windowWidth <= 1280

        TouchIconButton {
            objectName: "zoomOutButton"
            width: 48; height: 44
            iconText: "−"
            iconPixelSize: 22
            Accessible.name: "Reduzir zoom"
            onClicked: waveformItem.zoomAt(waveformItem.zoom / 1.5, 0.5)
        }
        TouchIconButton {
            objectName: "zoomInButton"
            width: 48; height: 44
            iconText: "+"
            iconPixelSize: 22
            Accessible.name: "Ampliar sinal"
            onClicked: waveformItem.zoomAt(waveformItem.zoom * 1.5, 0.5)
        }
    }
}
