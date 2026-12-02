import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Passo "qual placa?" de todas as ferramentas: lista as placas conectadas
// por Bluetooth com o estado de cada uma; tocar numa a seleciona. Para os
// celulares que não acham a placa na busca, conecta pelo endereço Bluetooth.
ColumnLayout {
    id: root

    spacing: 10

    property bool addressOpen: false

    function boardSummary(device) {
        if (!device.statusKnown)
            return "Lendo o estado da placa..."
        if (device.wifi)
            return "Online em \"" + device.ssid + "\" (" + device.ip + ")"
                   + (device.cloud ? ", enviando para a nuvem" : "")
                   + root.intervalText(device)
        if (device.savedSsid)
            return "Offline: sem acesso à rede salva \"" + device.savedSsid + "\""
                   + root.intervalText(device)
        return "Offline: nenhuma rede Wi-Fi configurada" + root.intervalText(device)
    }

    function intervalText(device) {
        if (!device.interval)
            return ""
        return device.interval === 1 ? "\nRegistro a cada 1 minuto"
                                     : "\nRegistro a cada " + device.interval + " minutos"
    }

    SectionHeading {
        Layout.topMargin: 0
        text: "1. Escolha a placa"
    }

    HelpText {
        visible: boardControl.devices.length === 0
        text: "Nenhuma placa conectada ainda. Ligue a placa, deixe-a perto do celular "
              + "e verifique se o Bluetooth está ligado.\n" + sensorMonitor.bleStatusText
    }

    ActionButton {
        visible: boardControl.devices.length === 0
        text: "Procurar de novo"
        onClicked: boardControl.searchDevices()
    }

    Repeater {
        model: boardControl.devices

        delegate: ItemDelegate {
            id: entry
            required property var modelData

            Layout.fillWidth: true
            enabled: !boardControl.busy
            padding: 12
            leftPadding: 16
            Accessible.name: modelData.name
            onClicked: boardControl.selectDevice(modelData.key)

            background: Rectangle {
                radius: Theme.radius
                color: entry.modelData.selected ? Theme.honeyPale : (entry.down ? Theme.wing : Theme.paper)
                border.width: entry.modelData.selected || entry.visualFocus ? 2 : 1
                border.color: entry.modelData.selected || entry.visualFocus ? Theme.ink : Theme.rule
            }

            contentItem: Column {
                spacing: 3

                Text {
                    width: parent.width
                    text: entry.modelData.name
                          + (entry.modelData.deviceId ? "  (" + entry.modelData.deviceId + ")" : "")
                    color: Theme.ink
                    font.pixelSize: Theme.body + 1
                    font.bold: true
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: root.boardSummary(entry.modelData)
                          + (entry.modelData.bleAddress ? "\nEndereço Bluetooth: " + entry.modelData.bleAddress : "")
                    color: Theme.inkSoft
                    font.pixelSize: Theme.small
                    wrapMode: Text.WordWrap
                }
            }
        }
    }

    ActionButton {
        Layout.fillWidth: true
        visible: boardControl.canConnectByAddress
        text: root.addressOpen ? "Fechar conexão pelo endereço" : "Não encontra a placa? Conectar pelo endereço"
        onClicked: root.addressOpen = !root.addressOpen
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: boardControl.canConnectByAddress && root.addressOpen
        spacing: 10

        HelpText {
            text: "Alguns celulares não acham a placa na busca do Bluetooth, mas conectam direto "
                  + "pelo endereço dela. Para ver o endereço, entre na rede Wi-Fi \"Colmeia-Setup\" "
                  + "(a placa a abre quando está sem internet) e abra a página que aparece. Ele também "
                  + "sai no Monitor Serial e aparece nesta lista em um celular que encontre a placa."
        }

        TextField {
            id: addressField
            Layout.fillWidth: true
            implicitHeight: Theme.touch
            enabled: !boardControl.busy
            placeholderText: "ex.: A4:CF:12:34:56:7A"
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhPreferUppercase
            maximumLength: 17
            onAccepted: if (addressButton.enabled) addressButton.clicked()
        }

        ActionButton {
            id: addressButton
            Layout.fillWidth: true
            kind: "primary"
            text: "Conectar"
            enabled: !boardControl.busy && addressField.text.trim() !== ""
            onClicked: {
                boardControl.connectByAddress(addressField.text)
                if (!boardControl.messageIsError)
                    addressField.text = ""
            }
        }

        HelpText {
            visible: boardControl.directAddresses.length > 0
            text: "O app tenta conectar sozinho a estes endereços sempre que procura placas:"
        }

        Repeater {
            model: boardControl.directAddresses

            delegate: RowLayout {
                id: saved
                required property string modelData

                Layout.fillWidth: true
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: saved.modelData
                    color: Theme.ink
                    font.pixelSize: Theme.body
                    elide: Text.ElideRight
                }
                ActionButton {
                    text: "Esquecer"
                    onClicked: boardControl.forgetAddress(saved.modelData)
                }
            }
        }
    }
}
