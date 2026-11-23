import QtQuick
import QtQuick.Controls

SpinBox {
    id: control

    implicitHeight: 44
    implicitWidth: 160

    font.pixelSize: ScopeTheme.fontSizeSmall
    focusPolicy: Qt.StrongFocus

    contentItem: TextInput {
        z: 2
        text: control.textFromValue(control.value, control.locale)
        font: control.font
        color: control.enabled ? ScopeTheme.textPrimary : ScopeTheme.textMuted
        selectionColor: ScopeTheme.borderHighlight
        selectedTextColor: "#FFFFFF"
        horizontalAlignment: Qt.AlignHCenter
        verticalAlignment: Qt.AlignVCenter
        readOnly: !control.editable
        validator: control.validator
        inputMethodHints: control.inputMethodHints
    }

    up.indicator: Rectangle {
        x: control.mirrored ? 0 : control.width - width
        height: control.height
        width: 44
        radius: ScopeTheme.radiusSmall
        color: control.up.pressed ? "#30363D" : (control.up.hovered ? "#21262D" : "#161B22")
        border.color: ScopeTheme.border
        border.width: 1

        Text {
            text: "+"
            font.pixelSize: 18
            font.bold: true
            color: control.up.pressed ? ScopeTheme.borderHighlight : ScopeTheme.textPrimary
            anchors.centerIn: parent
        }
    }

    down.indicator: Rectangle {
        x: control.mirrored ? control.width - width : 0
        height: control.height
        width: 44
        radius: ScopeTheme.radiusSmall
        color: control.down.pressed ? "#30363D" : (control.down.hovered ? "#21262D" : "#161B22")
        border.color: ScopeTheme.border
        border.width: 1

        Text {
            text: "−"
            font.pixelSize: 18
            font.bold: true
            color: control.down.pressed ? ScopeTheme.borderHighlight : ScopeTheme.textPrimary
            anchors.centerIn: parent
        }
    }

    background: Rectangle {
        implicitWidth: control.implicitWidth
        implicitHeight: control.implicitHeight
        color: "#0D1117"
        border.color: control.visualFocus ? ScopeTheme.borderHighlight : ScopeTheme.border
        border.width: control.visualFocus ? 2 : 1
        radius: ScopeTheme.radiusSmall
    }
}
