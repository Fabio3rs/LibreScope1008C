import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import HantekQml 1.0

Dialog {
    id: root
    title: qsTr("Calibração USB")
    required property var tools
    property url inputProfile
    property string selectedCoverage: ""
    readonly property real referenceVolts: reference.acceptableInput
        ? Number.fromLocaleString(Qt.locale(), reference.text) / (unit.currentIndex === 0 ? 1000 : 1) : 0
    readonly property bool amplitude: mode.currentIndex === 1
    readonly property bool busy: tools && tools.busy
    readonly property bool acquisitionRunning: scopeController && scopeController.running
    modal: true
    onOpened: {
        if (root.tools && !root.inputProfile.toString().length)
            root.inputProfile = root.tools.savedProfile
        if (root.tools && scopeController && scopeController.serviceReady && !root.acquisitionRunning)
            root.tools.checkTemperature(root.inputProfile)
    }
    width: Math.min(550, parent.width - 24)
    height: Math.min(amplitude ? 480 : 370, parent.height - 24)
    anchors.centerIn: parent
    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    palette.window: ScopeTheme.surfaceDark
    palette.windowText: ScopeTheme.textPrimary
    palette.base: ScopeTheme.backgroundDark
    palette.text: ScopeTheme.textPrimary
    palette.button: ScopeTheme.surfaceRaised
    palette.buttonText: ScopeTheme.textPrimary

    contentItem: ColumnLayout {
        RowLayout {
            visible: scopeController && !scopeController.serviceReady
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("A calibração usa o serviço local de aquisição.")
            }
            Button {
                text: qsTr("Iniciar serviço")
                onClicked: scopeController.startLocalService()
            }
        }
        ComboBox {
            id: mode
            enabled: !root.busy
            model: [qsTr("Ajustar zero"), qsTr("Calibrar amplitude")]
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: root.amplitude
                ? qsTr("Conecte uma fonte DC apenas ao canal escolhido. Meça a tensão no BNC e informe o valor lido. Para ativar a curva, meça um ponto de cada lado de 0 V.")
                : qsTr("Aguarde 20 minutos de aquecimento para o ensaio de precisão. Desconecte os sinais externos. O Hantek vai aterrar internamente as entradas e medir o zero dos oito canais nas três faixas.")
        }
        RowLayout {
            visible: root.amplitude
            enabled: !root.busy
            ComboBox { id: channel; onCurrentIndexChanged: root.refreshCoverage(); model: ["CH1", "CH2", "CH3", "CH4", "CH5", "CH6", "CH7", "CH8"] }
            ComboBox { id: range; onCurrentIndexChanged: root.refreshCoverage(); model: ["±400 mV", "±2,5 V", "±20 V"] }
            TextField {
                id: reference
                Layout.fillWidth: true
                placeholderText: qsTr("Tensão medida")
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                validator: DoubleValidator { notation: DoubleValidator.StandardNotation }
            }
            ComboBox { id: unit; model: ["mV", "V"] }
        }
        Label {
            visible: root.amplitude
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Referências sugeridas: %1. %2")
                .arg([qsTr("−100 e +100 mV"), qsTr("−200 e +500 mV"), qsTr("−7 e +5 V")][range.currentIndex] || "")
                .arg(root.selectedCoverage)
        }
        RowLayout {
            Button { text: qsTr("Abrir perfil…"); enabled: !root.busy; onClicked: openDialog.open() }
            Label { Layout.fillWidth: true; text: root.inputProfile.toString(); elide: Text.ElideMiddle }
        }
        RowLayout {
            Button { text: qsTr("Conferir temperatura"); enabled: !root.busy && !root.acquisitionRunning && root.inputProfile.toString().length > 0; onClicked: root.tools.checkTemperature(root.inputProfile) }
            Button { text: qsTr("Exportar perfil…"); enabled: !root.busy && root.inputProfile.toString().length > 0; onClicked: saveDialog.open() }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: root.acquisitionRunning ? qsTr("Pare a aquisição para calibrar.")
                  : (root.tools ? root.tools.message : "")
        }
        RowLayout {
            visible: scopeController && scopeController.serviceReady
            Button {
                text: qsTr("Usar perfil")
                enabled: root.tools && !root.busy && !root.acquisitionRunning &&
                    (root.tools.savedProfile.toString().length > 0 || root.inputProfile.toString().length > 0)
                onClicked: {
                    const profile = root.inputProfile.toString().length ? root.inputProfile : root.tools.savedProfile
                    scopeController.setUsbCalibrationProfile(root.tools.localPath(profile))
                }
            }
            Button {
                text: qsTr("Usar valores nominais")
                enabled: !root.busy && !root.acquisitionRunning
                onClicked: scopeController.setUsbCalibrationProfile("")
            }
        }
    }
    footer: DialogButtonBox {
        Button {
            text: root.amplitude ? qsTr("Medir ponto") : qsTr("Iniciar ajuste de zero")
            enabled: root.tools && scopeController && scopeController.serviceReady && !root.busy &&
                !root.acquisitionRunning && (!root.amplitude ||
                (root.inputProfile.toString().length > 0 && root.referenceVolts !== 0))
            onClicked: root.tools.measure(root.inputProfile, root.amplitude ? channel.currentIndex + 1 : 0,
                                          range.currentIndex + 1, root.amplitude ? root.referenceVolts : 0)
        }
        Button { text: qsTr("Cancelar"); visible: root.busy; onClicked: root.tools.cancel() }
        Button { text: qsTr("Fechar"); enabled: !root.busy; onClicked: root.close() }
    }
    FileDialog {
        id: openDialog
        title: qsTr("Perfil de calibração")
        nameFilters: [qsTr("Perfis JSON (*.json)")]
        onAccepted: root.inputProfile = selectedFile
    }
    FileDialog {
        id: saveDialog
        title: qsTr("Novo perfil de calibração")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Perfis JSON (*.json)")]
        defaultSuffix: "json"
        onAccepted: root.tools.exportProfile(root.inputProfile, selectedFile)
    }
    function refreshCoverage() {
        if (root.tools && channel && range)
            root.selectedCoverage = root.tools.coverage(root.inputProfile, channel.currentIndex + 1, range.currentIndex + 1)
    }
    onInputProfileChanged: refreshCoverage()
    Connections {
        target: root.tools
        function onSavedProfileChanged() {
            if (!root.busy && root.tools.savedProfile.toString().length)
                root.inputProfile = root.tools.savedProfile
        }
    }
}
