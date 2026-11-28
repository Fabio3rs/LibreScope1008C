// Jump to a time position in the open recording.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Dialog {
    id: replayTimeDialog
    objectName: "replayTimeDialog"
    title: I18n.tr("tempo_da_gravacao")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: Math.min(400, (Overlay.overlay ? Overlay.overlay.width : 424) - 24)
    property bool invalidTime: false
    readonly property string errorText: invalidTime ? I18n.tr("tempo_fora_da_gravacao") : ""
    onOpened: {
        invalidTime = false
        replayTimeInput.text = ""
        replayTimeInput.forceActiveFocus()
    }

    function seek() {
        const input = replayTimeInput.text.trim().replace(",", ".")
        const seconds = /^(\d+([.]\d*)?|[.]\d+)$/.test(input) ? Number(input) : NaN
        if (Number.isFinite(seconds) && scopeController && scopeController.replay.seekTime(seconds))
            close()
        else
            invalidTime = true
    }

    contentItem: Column {
        spacing: 6

        Label {
            width: parent.width
            text: I18n.tr("tempo_sem_lacunas")
            wrapMode: Text.WordWrap
        }
        Label {
            objectName: "replayTimeDuration"
            width: parent.width
            text: scopeController ? I18n.tr("duracao_gravada")
                .arg(scopeController.replay.durationSeconds.toLocaleString(Qt.locale(I18n.language), "g", 8)) : ""
            wrapMode: Text.WordWrap
        }
        TextField {
            id: replayTimeInput
            objectName: "replayTimeInput"
            width: parent.width
            height: Math.max(48, implicitHeight)
            inputMethodHints: Qt.ImhFormattedNumbersOnly
            Accessible.name: I18n.tr("tempo_em_segundos")
            onAccepted: replayTimeDialog.seek()
        }
        Label {
            width: parent.width
            visible: replayTimeDialog.errorText.length > 0
            text: replayTimeDialog.errorText
            wrapMode: Text.WordWrap
        }
        TouchButton {
            text: I18n.tr("localizar_bloco")
            width: parent.width
            height: Math.max(48, implicitHeight)
            onClicked: replayTimeDialog.seek()
        }
    }
}
