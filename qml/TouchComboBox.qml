import QtQuick
import QtQuick.Controls

ComboBox {
    id: control

    implicitHeight: 44
    implicitWidth: Math.max(120, contentItem.implicitWidth + indicator.width + 24)

    font.pixelSize: ScopeTheme.fontSizeSmall
    focusPolicy: Qt.StrongFocus

    delegate: ItemDelegate {
        id: itemDelegate
        width: ListView.view.width
        implicitHeight: 44
        highlighted: control.highlightedIndex === index
        focusPolicy: Qt.NoFocus

        contentItem: Text {
            text: control.textRole ? (Array.isArray(control.model) ? modelData[control.textRole] : model[control.textRole]) : modelData
            color: itemDelegate.highlighted ? ScopeTheme.borderHighlight : ScopeTheme.textPrimary
            font: control.font
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
            leftPadding: 12
        }

        background: Rectangle {
            color: itemDelegate.highlighted ? "#21262D" : (itemDelegate.pressed ? "#30363D" : "#161B22")
            border.color: itemDelegate.highlighted ? ScopeTheme.borderHighlight : "transparent"
            border.width: 1
        }
    }

    indicator: Canvas {
        id: canvas
        x: control.width - width - 10
        y: control.topPadding + (control.availableHeight - height) / 2
        width: 12
        height: 8
        contextType: "2d"

        Connections {
            target: control
            function onPressedChanged() { canvas.requestPaint() }
        }

        onPaint: {
            var painter = getContext("2d")
            if (!painter) return
            painter.reset()
            painter.moveTo(0, 0)
            painter.lineTo(width, 0)
            painter.lineTo(width / 2, height)
            painter.closePath()
            painter.fillStyle = control.pressed ? ScopeTheme.borderHighlight : ScopeTheme.textSecondary
            painter.fill()
        }
    }

    contentItem: Text {
        leftPadding: 10
        rightPadding: control.indicator.width + 12
        text: control.displayText
        font: control.font
        color: control.enabled ? ScopeTheme.textPrimary : ScopeTheme.textMuted
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        implicitWidth: control.implicitWidth
        implicitHeight: control.implicitHeight
        color: control.pressed ? "#21262D" : "#161B22"
        border.color: control.visualFocus ? ScopeTheme.borderHighlight : (control.down ? ScopeTheme.borderLight : ScopeTheme.border)
        border.width: control.visualFocus ? 2 : 1
        radius: ScopeTheme.radiusSmall
    }

    popup: Popup {
        y: control.height + 2
        width: Math.max(control.width, 160)
        implicitHeight: Math.min(260, contentItem.implicitHeight + 12)
        padding: 4

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
                width: 8
            }
        }

        background: Rectangle {
            color: "#161B22"
            border.color: ScopeTheme.borderLight
            border.width: 1
            radius: ScopeTheme.radiusSmall
        }
    }
}
