// Status strip under the canvas: acquisition/replay status, gap navigation and capture export.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

Rectangle {
    id: captureStatusBar
    // The user chose a time reference for exporting the replayed capture.
    signal exportRequested(string timeReference, bool displayedBlockOnly)
    Layout.fillWidth: true
    implicitHeight: Math.max(gapNeighborButton.visible || replayExportButton.visible ? 48 : 30,
                             captureStatus.implicitHeight + 8)
    color: ScopeTheme.surfaceDark
    border.color: ScopeTheme.border
    radius: 3

    RowLayout {
        id: diagnosticBannerRow
        objectName: "diagnosticBannerRow"
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 8

        Text {
            text: I18n.tr("diagnostico_banner", "Diagnóstico:")
            color: ScopeTheme.textSecondary
            font.bold: true
            font.pixelSize: 11
        }

        Text {
            id: captureStatus
            objectName: "captureStatus"
            text: scopeController ? ((scopeController.replay.position || scopeController.diagnosticText)
                                      + ((scopeController.canExportReplay || scopeController.replay.exportBusy)
                                         && scopeController.replay.exportStatus
                                         ? " | " + scopeController.replay.exportStatus : ""))
                                  : I18n.tr("aguardando_sinal", "Aguardando sinal...")
            color: ScopeTheme.borderHighlight
            font.family: "Monospace"
            font.pixelSize: 11
            Layout.fillWidth: true
            // The diagnostic and gap description must stay readable when
            // the banner is narrow; secondary telemetry gives way first.
            Layout.minimumWidth: Math.min(implicitWidth, 160)
            wrapMode: scopeController && scopeController.replay.position ? Text.Wrap : Text.NoWrap
            elide: wrapMode === Text.NoWrap ? Text.ElideRight : Text.ElideNone
        }

        Label {
            id: historyTelemetryLabel
            objectName: "historyTelemetryLabel"
            visible: scopeController && scopeController.historyBlocksCount > 0 &&
                     diagnosticBannerRow.width >= 760
            Layout.maximumWidth: Math.max(0, diagnosticBannerRow.width * 0.35)
            elide: Text.ElideRight
            color: ScopeTheme.textSecondary
            font.pixelSize: 11
            font.family: "Monospace"
            text: {
                if (!scopeController || scopeController.historyBlocksCount === 0) return ""
                const usedMiB = (scopeController.historyUsedBytes / (1024 * 1024)).toFixed(1)
                const budgetMiB = Math.round(scopeController.historyBudgetBytes / (1024 * 1024))
                const dur = scopeController.historyDurationSec.toFixed(1)
                return "RAM: " + usedMiB + "/" + budgetMiB + " MiB (" + scopeController.historyBlocksCount + " blk, " + dur + "s) | DSP: " + scopeController.analysisWindowPoints + " pts"
            }
        }
        TouchButton {
            id: replayExportButton
            objectName: "replayExportButton"
            Layout.minimumHeight: minTouchHeight
            visible: scopeController && (scopeController.canExportReplay || scopeController.replay.drcLoaded ||
                                         scopeController.replay.exportBusy)
            text: scopeController && scopeController.replay.exportBusy ? "Cancelar exportação" : "Exportar captura"
            onClicked: {
                if (scopeController.replay.exportBusy) scopeController.replay.cancelExport()
                else if (scopeController.replay.drcLoaded) replayExportMenu.selectTimeReference("")
                else replayExportMenu.popup(replayExportButton, 0, replayExportButton.height)
            }
            Menu {
                id: replayExportMenu
                function selectTimeReference(reference, displayedBlockOnly) {
                    captureStatusBar.exportRequested(reference, !!displayedBlockOnly)
                }
                MenuItem {
                    height: Math.max(44, implicitHeight)
                    text: "Tempo relativo (ou índice)"
                    onTriggered: replayExportMenu.selectTimeReference("")
                }
                MenuItem {
                    height: Math.max(44, implicitHeight)
                    text: "Índice de amostra"
                    onTriggered: replayExportMenu.selectTimeReference("sample")
                }
                MenuItem {
                    objectName: "replayExportHostTimeItem"
                    height: Math.max(44, implicitHeight)
                    text: "Tempo estimado do host"
                    onTriggered: replayExportMenu.selectTimeReference("absolute")
                }
                MenuItem {
                    id: replayExportDisplayedBlockItem
                    objectName: "replayExportDisplayedBlockItem"
                    height: Math.max(44, implicitHeight)
                    enabled: scopeController && scopeController.replay.blockNumber > 0 &&
                             !scopeController.replay.indexing && !scopeController.running &&
                             scopeController.analysisWindowPoints > 0
                    text: "Bloco exibido (índice de amostra)"
                    onTriggered: replayExportMenu.selectTimeReference("sample", true)
                }
                MenuItem {
                    objectName: "replayExportDisplayedTimeItem"
                    height: Math.max(44, implicitHeight)
                    enabled: replayExportDisplayedBlockItem.enabled && scopeController.sampleTimingAvailable
                    text: "Bloco exibido (tempo relativo)"
                    onTriggered: replayExportMenu.selectTimeReference("", true)
                }
            }
        }
        TouchButton {
            id: gapNeighborButton
            objectName: "gapNeighborButton"
            Layout.minimumHeight: 44
            visible: scopeController && scopeController.replay.gapNeighborAction.length > 0
            enabled: scopeController && !scopeController.replay.indexing
            text: scopeController ? scopeController.replay.gapNeighborAction : ""
            onClicked: scopeController.replay.showGapNeighbor()
        }
    }
}
