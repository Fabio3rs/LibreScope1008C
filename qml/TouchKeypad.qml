import QtQuick
import QtQuick.Controls

Rectangle {
    id: root

    property string currentValue: "0"
    property string title: "Entrada Numérica"
    property string unit: "V"
    property real minimumValue: -1000
    property real maximumValue: 1000

    signal accepted(string value)
    signal canceled()

    function validateAndAccept() {
        var str = root.currentValue.trim()
        if (str === "" || str === "-" || str === "." || str === "-.") {
            str = "0"
        }
        var num = Number(str)
        if (isNaN(num)) {
            num = 0
        }
        num = Math.max(root.minimumValue, Math.min(root.maximumValue, num))
        root.currentValue = num.toString()
        root.accepted(root.currentValue)
    }

    implicitWidth: 260
    implicitHeight: 320
    radius: ScopeTheme.radiusMedium
    color: ScopeTheme.surfaceRaised
    border.color: ScopeTheme.border
    border.width: 1

    Column {
        anchors.fill: parent
        anchors.margins: ScopeTheme.spacingSmall
        spacing: 6

        // Cabeçalho com título e display do valor
        Row {
            width: parent.width
            height: 24
            Text {
                text: root.title
                font.bold: true
                font.pixelSize: ScopeTheme.fontSizeSmall
                color: ScopeTheme.textSecondary
                anchors.verticalCenter: parent.verticalCenter
            }
        }

        Rectangle {
            width: parent.width
            height: 44
            color: ScopeTheme.backgroundDark
            border.color: ScopeTheme.borderHighlight
            border.width: 1
            radius: ScopeTheme.radiusSmall

            Text {
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: 12
                text: root.currentValue + " " + root.unit
                font.family: ScopeTheme.fontMono
                font.pixelSize: ScopeTheme.fontSizeLarge
                font.bold: true
                color: ScopeTheme.textPrimary
            }
        }

        // Grade de Teclas Numéricas (4x4)
        Grid {
            width: parent.width
            columns: 3
            spacing: 4

            Repeater {
                model: [
                    "7", "8", "9",
                    "4", "5", "6",
                    "1", "2", "3",
                    "±", "0", "."
                ]

                TouchButton {
                    width: (parent.width - 8) / 3
                    implicitHeight: 44
                    text: modelData
                    font.bold: true
                    font.pixelSize: 16
                    onClicked: {
                        if (modelData === "±") {
                            if (root.currentValue.startsWith("-")) {
                                root.currentValue = root.currentValue.substring(1)
                            } else if (root.currentValue !== "0" && root.currentValue !== "") {
                                root.currentValue = "-" + root.currentValue
                            }
                        } else if (modelData === ".") {
                            if (!root.currentValue.includes(".")) {
                                root.currentValue = (root.currentValue === "" ? "0" : root.currentValue) + "."
                            }
                        } else {
                            if (root.currentValue === "0") root.currentValue = modelData
                            else root.currentValue += modelData
                        }
                    }
                }
            }
        }

        // Ações de Apagar, Confirmar, Cancelar
        Row {
            width: parent.width
            spacing: 4

            TouchButton {
                width: (parent.width - 8) / 3
                implicitHeight: 44
                text: "⌫"
                font.pixelSize: 16
                danger: true
                onClicked: {
                    if (root.currentValue.length > 1) {
                        root.currentValue = root.currentValue.slice(0, -1)
                    } else {
                        root.currentValue = "0"
                    }
                }
            }

            TouchButton {
                width: (parent.width - 8) / 3
                implicitHeight: 44
                text: "Cancelar"
                font.pixelSize: 11
                onClicked: root.canceled()
            }

            TouchButton {
                width: (parent.width - 8) / 3
                implicitHeight: 44
                text: "OK ✓"
                font.pixelSize: 13
                success: true
                onClicked: root.validateAndAccept()
            }
        }
    }
}
