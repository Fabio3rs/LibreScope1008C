import QtQuick
import QtQuick.Controls

Button {
    id: control

    property string iconText: ""
    property int iconPixelSize: 18
    property color iconColor: ScopeTheme.textPrimary
    property bool primary: false
    property bool danger: false
    property bool success: false

    implicitWidth: 44
    implicitHeight: 44

    focusPolicy: Qt.StrongFocus

    contentItem: Text {
        text: control.iconText.length > 0 ? control.iconText : control.text
        font.pixelSize: control.iconPixelSize
        color: {
            if (!control.enabled) return ScopeTheme.textMuted
            if (control.danger || control.success || control.primary) return "#FFFFFF"
            return control.iconColor
        }
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        implicitWidth: control.implicitWidth
        implicitHeight: control.implicitHeight
        radius: ScopeTheme.radiusSmall
        color: {
            if (!control.enabled) return "#1A202C"
            if (control.down) {
                if (control.danger) return "#B62324"
                if (control.success) return "#1A7F37"
                if (control.primary) return "#1F6FEB"
                return "#30363D"
            }
            if (control.danger) return ScopeTheme.stateStop
            if (control.success) return ScopeTheme.stateRun
            if (control.primary || control.checked) return ScopeTheme.borderHighlight
            return control.hovered ? "#21262D" : "#161B22"
        }
        border.color: control.visualFocus ? ScopeTheme.borderHighlight : (control.down ? ScopeTheme.borderLight : ScopeTheme.border)
        border.width: control.visualFocus ? 2 : 1
    }
}
