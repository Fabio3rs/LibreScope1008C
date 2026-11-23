import QtQuick

Rectangle {
    id: root

    property string stateType: "neutral" // "run", "stop", "recording", "warning", "info", "neutral"
    property string text: ""
    property string iconSymbol: ""

    implicitHeight: 28
    implicitWidth: badgeRow.implicitWidth + 16
    radius: ScopeTheme.radiusSmall

    color: {
        switch (stateType) {
            case "run": return "#1B4728"
            case "stop": return "#5C1D1D"
            case "recording": return "#661818"
            case "warning": return "#4D3800"
            case "info": return "#0C2D6B"
            default: return "#21262D"
        }
    }

    border.color: {
        switch (stateType) {
            case "run": return ScopeTheme.stateRun
            case "stop": return ScopeTheme.stateStop
            case "recording": return ScopeTheme.stateRecording
            case "warning": return ScopeTheme.stateWarning
            case "info": return ScopeTheme.stateInfo
            default: return ScopeTheme.border
        }
    }
    border.width: 1

    Row {
        id: badgeRow
        anchors.centerIn: parent
        spacing: 6

        Text {
            visible: root.iconSymbol.length > 0
            text: root.iconSymbol
            font.pixelSize: 11
            color: "#FFFFFF"
            anchors.verticalCenter: parent.verticalCenter
        }

        Text {
            text: root.text
            font.pixelSize: ScopeTheme.fontSizeSmall
            font.bold: true
            color: "#FFFFFF"
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
