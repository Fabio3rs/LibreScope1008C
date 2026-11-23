import QtQuick

Item {
    id: root

    property string edge: "right" // "right", "left", "bottom"
    property real drawerSize: 260
    property bool open: false
    property alias content: contentContainer.children
    property alias background: bgRect

    signal opened()
    signal closed()

    visible: opacity > 0
    opacity: open || anim.running ? 1 : 0

    anchors.fill: parent

    // Fundo escuro quando aberto
    Rectangle {
        id: dimOverlay
        anchors.fill: parent
        color: "#000000"
        opacity: root.open ? 0.5 : 0.0
        visible: opacity > 0

        Behavior on opacity {
            NumberAnimation { duration: ScopeTheme.animStandard }
        }

        MouseArea {
            anchors.fill: parent
            onClicked: root.open = false
        }
    }

    Rectangle {
        id: bgRect
        color: ScopeTheme.surfaceDark
        border.color: ScopeTheme.border
        border.width: 1

        x: {
            if (root.edge === "left") return root.open ? 0 : -root.drawerSize
            if (root.edge === "right") return root.open ? parent.width - root.drawerSize : parent.width
            return 0
        }
        y: {
            if (root.edge === "bottom") return root.open ? parent.height - root.drawerSize : parent.height
            return 0
        }
        width: root.edge === "bottom" ? parent.width : root.drawerSize
        height: root.edge === "bottom" ? root.drawerSize : parent.height

        Behavior on x {
            NumberAnimation { id: anim; duration: ScopeTheme.animStandard; easing.type: Easing.OutCubic }
        }
        Behavior on y {
            NumberAnimation { duration: ScopeTheme.animStandard; easing.type: Easing.OutCubic }
        }

        Item {
            id: contentContainer
            anchors.fill: parent
            anchors.margins: ScopeTheme.spacingSmall
        }
    }

    function toggle() {
        open = !open
        if (open) opened()
        else closed()
    }
}
