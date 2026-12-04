// Replay block/frame navigation for indexed captures.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import HantekQml 1.0

RowLayout {
    id: replayNavigator
    signal timeDialogRequested()
    visible: scopeController && scopeController.replay.blockCount > 0
    enabled: scopeController && !scopeController.replay.indexing
    Label {
        color: ScopeTheme.textPrimary
        text: scopeController && scopeController.replay.drcLoaded ? "Quadro DRC" : "Bloco da sessão"
    }
    TouchSpinBox {
        objectName: "replayBlockSelector"
        from: 1
        to: scopeController ? Math.max(1, scopeController.replay.blockCount) : 1
        value: scopeController ? Math.max(1, scopeController.replay.blockNumber) : 1
        editable: true
        onValueModified: {
            if (!scopeController.replay.seekBlock(value))
                value = Qt.binding(() => Math.max(1, scopeController.replay.blockNumber))
        }
        Accessible.name: "Ir ao bloco da sessão"
    }
    Label {
        color: ScopeTheme.textPrimary
        text: scopeController ? "/ " + scopeController.replay.blockCount : ""
    }
    TouchButton {
        objectName: "replayTimeButton"
        Layout.minimumHeight: 48
        enabled: scopeController && scopeController.replay.durationSeconds > 0
        text: I18n.tr("ir_ao_tempo")
        onClicked: replayNavigator.timeDialogRequested()
    }
    Label {
        objectName: "replayCacheUsage"
        color: ScopeTheme.textSecondary
        readonly property double bytes: scopeController ? scopeController.replay.cacheBytes : 0
        text: bytes >= 1048576 ? "Cache " + (bytes / 1048576).toFixed(1) + " MiB"
                               : "Cache " + Math.ceil(bytes / 1024) + " KiB"
    }
    Label {
        color: ScopeTheme.textSecondary
        visible: sessionOverview.visible
        text: scopeController ? "CH" + scopeController.replay.overviewChannel : ""
    }
    Canvas {
        id: sessionOverview
        objectName: "replaySessionOverview"
        Layout.fillWidth: true
        Layout.preferredHeight: 44
        visible: bins.length > 0
        property var bins: scopeController ? scopeController.replay.overview : []
        property color traceColor: ScopeTheme.borderHighlight
        property color gapColor: ScopeTheme.stateWarning
        onBinsChanged: requestPaint()
        onTraceColorChanged: requestPaint()
        onGapColorChanged: requestPaint()
        onWidthChanged: requestPaint()
        Accessible.name: "Visão geral da sessão"
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.fillStyle = gapColor
            for (let i = 0; i < bins.length; ++i) {
                if (bins[i][2] === true)
                    ctx.fillRect(width * i / bins.length, 0, Math.max(2, width / bins.length), 3)
            }
            const hasEnvelope = bin => Number.isFinite(bin[0]) && Number.isFinite(bin[1])
            let low = Infinity, high = -Infinity
            for (const bin of bins) {
                if (!hasEnvelope(bin)) continue
                low = Math.min(low, bin[0])
                high = Math.max(high, bin[1])
            }
            if (!isFinite(low) || !isFinite(high)) return
            const y = volts => high === low ? height / 2 : 3 + (high - volts) / (high - low) * (height - 6)
            ctx.strokeStyle = traceColor
            ctx.beginPath()
            for (let i = 0; i < bins.length; ++i) {
                const bin = bins[i]
                if (!hasEnvelope(bin)) continue
                const x = width * (i + 0.5) / bins.length
                ctx.moveTo(x, y(bin[1]))
                ctx.lineTo(x, Math.max(y(bin[0]), y(bin[1]) + 1))
            }
            ctx.stroke()
        }
        TapHandler {
            onTapped: (point) => {
                const bin = Math.min(sessionOverview.bins.length - 1,
                                     Math.floor(point.position.x / sessionOverview.width * sessionOverview.bins.length))
                scopeController.replay.seekOverviewBin(bin)
            }
        }
    }
}
