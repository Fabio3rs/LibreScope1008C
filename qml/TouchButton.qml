import QtQuick
import QtQuick.Controls

Button {
    id: control

    property string iconText: ""
    property bool primary: false
    property bool success: false
    property bool danger: false
    property color customColor: "transparent"
    property int minTouchHeight: 44
    property int minTouchWidth: 44

    implicitWidth: Math.max(minTouchWidth, contentItem.implicitWidth + 24)
    implicitHeight: Math.max(minTouchHeight, contentItem.implicitHeight + 12)

    focusPolicy: Qt.StrongFocus

    contentItem: Row {
        spacing: 6
        anchors.centerIn: parent

        Text {
            visible: control.iconText.length > 0
            text: control.iconText
            font.pixelSize: control.font.pixelSize > 0 ? control.font.pixelSize + 2 : 14
            color: control.enabled ? (control.checked || control.highlighted ? "#FFFFFF" : ScopeTheme.textPrimary) : ScopeTheme.textMuted
            anchors.verticalCenter: parent.verticalCenter
        }

        Text {
            visible: control.text.length > 0
            text: control.text
            font: control.font
            color: {
                if (!control.enabled) return ScopeTheme.textMuted
                if (control.danger) return "#FFFFFF"
                if (control.success) return "#FFFFFF"
                if (control.primary || control.highlighted || control.checked) return "#FFFFFF"
                return ScopeTheme.textPrimary
            }
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    background: Rectangle {
        id: bgRect
        implicitWidth: control.implicitWidth
        implicitHeight: control.implicitHeight
        radius: ScopeTheme.radiusSmall

        color: {
            if (!control.enabled) return "#21262D"
            if (control.down) {
                if (control.danger) return "#B62324"
                if (control.success) return "#1A7F37"
                if (control.primary) return "#1F6FEB"
                return "#30363D"
            }
            if (control.danger) return ScopeTheme.stateStop
            if (control.success) return ScopeTheme.stateRun
            if (control.primary || control.highlighted || control.checked) return ScopeTheme.borderHighlight
            if (control.customColor !== "transparent") return control.customColor
            return control.hovered ? "#21262D" : "#161B22"
        }

        border.color: {
            if (control.visualFocus) return ScopeTheme.borderHighlight
            if (control.danger) return "#FF7B72"
            if (control.success) return "#56D364"
            if (control.primary || control.checked) return "#79C0FF"
            return control.down ? ScopeTheme.borderLight : ScopeTheme.border
        }
        border.width: control.visualFocus ? 2 : 1

        Behavior on color {
            ColorAnimation { duration: ScopeTheme.animFast }
        }
    }
}
