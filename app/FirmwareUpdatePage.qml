import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Instala na placa a versão mais recente do firmware publicada no GitHub,
// pelo Bluetooth (ver BoardControl::updateFirmware). Só para as placas da
// conta; com confirmação, porque a placa reinicia no fim.
BoardPage {
    id: root

    readonly property string boardVersion: board.firmware || ""
    readonly property string latest: firmwareRelease.latestVersion
    readonly property bool updating: boardControl.updatingFirmware
    readonly property string stage: boardControl.firmwareStage

    // A placa escolhida é da conta? (as placas por perto de outras contas aparecem com owned: false)
    readonly property bool owned: {
        const devices = sensorMonitor.devices
        for (let i = 0; i < devices.length; ++i) {
            if (devices[i].deviceId === board.deviceId)
                return devices[i].owned
        }
        return false
    }

    function megabytes(bytes) {
        return Number(bytes / (1024 * 1024)).toLocaleString(Qt.locale(), "f", 1) + " MB"
    }

    function stageText() {
        switch (root.stage) {
        case "downloading":
            return "Baixando o firmware " + root.latest + " da internet..."
        case "starting":
            return "Preparando a placa..."
        case "sending":
            return "Enviando para a placa: " + Math.floor(boardControl.firmwareProgress * 100) + "%"
        case "verifying":
            return "A placa está conferindo o firmware..."
        case "restarting":
            return "A placa está reiniciando com a versão nova..."
        }
        return ""
    }

    BoardPicker {
        Layout.fillWidth: true
        enabled: !root.updating
    }

    SectionHeading {
        text: "2. Atualize"
        dimmed: !root.hasBoard
    }

    // Versões: a da placa e a publicada.
    HelpText {
        visible: root.hasBoard && board.statusKnown
        text: "Firmware da placa: " + (root.boardVersion || "anterior à 2.0.0")
              + "\nVersão mais recente: "
              + (root.latest || (firmwareRelease.checking ? "procurando..." : "desconhecida (sem internet?)"))
    }

    HelpText {
        visible: root.hasBoard && !board.statusKnown
        text: "Lendo a versão da placa..."
    }

    // Por que não dá para atualizar (quando não dá).
    HelpText {
        visible: root.hasBoard && board.statusKnown && !root.updating && text !== ""
        color: Theme.sting
        text: !root.owned
              ? "Esta placa não está na sua conta. Só os donos da placa podem atualizar o firmware; "
                + "adicione-a à sua conta na lista de colmeias."
              : board.firmwareNeedsUsb
                ? "Esta placa precisa ser gravada pelo USB uma vez, com o esquema de partição novo "
                  + "(veja \"Atualizar o firmware\" no README). Depois disso, as próximas versões chegam "
                  + "por aqui."
                : ""
    }

    HelpText {
        visible: root.hasBoard && board.statusKnown && root.owned && !root.updating
                 && root.latest !== "" && !board.firmwareUpdate && !board.firmwareNeedsUsb
        text: "A placa já está com o firmware mais recente."
    }

    ActionButton {
        Layout.fillWidth: true
        visible: !root.updating
        kind: "primary"
        text: board.firmwareUpdate ? "Atualizar para a versão " + root.latest : "Atualizar placa"
        enabled: root.hasBoard && !root.busy && root.owned && !!board.firmwareUpdate
        onClicked: confirmDialog.open()
    }

    // Andamento.
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.updating
        spacing: 8

        Text {
            Layout.fillWidth: true
            text: root.stageText()
            color: Theme.ink
            font.pixelSize: Theme.body
            font.bold: true
            wrapMode: Text.WordWrap
        }

        ProgressBar {
            id: bar
            Layout.fillWidth: true
            from: 0
            to: 1
            value: root.stage === "downloading"
                   ? (firmwareRelease.size > 0 ? firmwareRelease.bytesReceived / firmwareRelease.size : 0)
                   : root.stage === "sending" ? boardControl.firmwareProgress
                   : root.stage === "starting" ? 0 : 1
            Accessible.name: "Andamento da atualização"

            background: Rectangle {
                implicitHeight: 10
                radius: 5
                color: Theme.honeyPale
            }
            contentItem: Item {
                implicitHeight: 10

                Rectangle {
                    width: bar.visualPosition * parent.width
                    height: parent.height
                    radius: 5
                    color: Theme.honey
                }
            }
        }

        HelpText {
            visible: root.stage === "sending"
            text: root.megabytes(boardControl.firmwareProgress * firmwareRelease.size) + " de "
                  + root.megabytes(firmwareRelease.size)
                  + ". Mantenha o celular perto da placa e o app aberto."
        }

        ActionButton {
            Layout.fillWidth: true
            visible: boardControl.canCancelFirmware
            text: "Cancelar"
            onClicked: boardControl.cancelFirmwareUpdate()
        }
    }

    HelpText {
        text: "A atualização leva alguns minutos. A placa continua registrando as leituras no cartão SD "
              + "enquanto isso e reinicia no fim (o nome, a rede Wi-Fi e os registros são mantidos). Se "
              + "a conexão cair no meio, ou se a versão nova não iniciar direito, a placa continua com a "
              + "versão anterior."
    }

    ConfirmDialog {
        id: confirmDialog
        title: "Atualizar o firmware?"
        message: "\"" + (root.board.name || "") + "\" vai receber o firmware " + root.latest
                 + " e reiniciar no fim. Deixe o celular perto da placa até terminar."
        acceptText: "Atualizar"
        onAccepted: boardControl.updateFirmware()
    }
}
