import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Donos de uma placa: quem vê os dados dela. Todos os donos têm os mesmos
// direitos: adicionar outra conta pelo e-mail, remover um dono e sair da
// placa. As mudanças valem na hora para todos os aparelhos de cada conta.
Item {
    id: root

    property string deviceId
    property string deviceName

    // A própria conta saiu da placa: o Main volta para a lista.
    signal leftBoard()

    property bool leaving: false
    property string pendingUserId: ""
    property string pendingEmail: ""

    readonly property var owners: boardOwners.deviceId === deviceId ? boardOwners.owners : []
    readonly property bool onlyOwner: owners.length === 1 && owners[0].isMe

    function sinceText(ms) {
        return ms ? "Dono desde " + Qt.formatDate(new Date(ms), "dd/MM/yyyy") : ""
    }

    Component.onCompleted: {
        boardOwners.clearMessage()
        boardOwners.load(deviceId)
    }
    // A mensagem de saída vai junto para a lista; as outras ficam aqui.
    Component.onDestruction: {
        if (!leaving)
            boardOwners.clearMessage()
    }

    Connections {
        target: boardOwners
        function onOwnershipChanged() {
            emailField.text = ""
            if (root.leaving)
                root.leftBoard()
        }
        function onStateChanged() {
            if (!boardOwners.busy && boardOwners.failed)
                root.leaving = false
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        MessageBanner {
            text: boardOwners.message
            failed: boardOwners.failed
            busy: boardOwners.busy
        }

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: body.implicitHeight + 24
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: body
                width: flick.width
                spacing: 12

                // ── Lista ──────────────────────────────────────────────────
                SectionHeading {
                    Layout.topMargin: 0
                    text: "Donos de \"" + root.deviceName + "\""
                }
                HelpText {
                    text: "Todos os donos veem os mesmos dados desta placa, inclusive os de antes de "
                          + "entrarem, e podem adicionar e remover donos e apagar os dados dela na nuvem."
                }

                HelpText {
                    visible: root.owners.length === 0
                    text: boardOwners.loading ? "Carregando os donos..."
                                              : "Não foi possível carregar os donos agora."
                }
                ActionButton {
                    visible: root.owners.length === 0 && !boardOwners.loading
                    text: "Tentar de novo"
                    onClicked: boardOwners.load(root.deviceId)
                }

                Repeater {
                    model: root.owners

                    delegate: Rectangle {
                        id: ownerRow
                        required property var modelData

                        Layout.fillWidth: true
                        implicitHeight: ownerLine.implicitHeight + 24
                        radius: Theme.radius
                        color: Theme.paper

                        RowLayout {
                            id: ownerLine
                            anchors.fill: parent
                            anchors.margins: 12
                            anchors.leftMargin: 16
                            spacing: 12

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Text {
                                    Layout.fillWidth: true
                                    text: ownerRow.modelData.email + (ownerRow.modelData.isMe ? " (você)" : "")
                                    color: Theme.ink
                                    font.pixelSize: Theme.body
                                    font.bold: ownerRow.modelData.isMe
                                    elide: Text.ElideMiddle
                                }
                                Text {
                                    Layout.fillWidth: true
                                    visible: text !== ""
                                    text: root.sinceText(ownerRow.modelData.since)
                                    color: Theme.inkSoft
                                    font.pixelSize: Theme.small
                                }
                            }
                            ActionButton {
                                visible: !ownerRow.modelData.isMe
                                enabled: !boardOwners.busy
                                text: "Remover"
                                onClicked: {
                                    root.pendingUserId = ownerRow.modelData.userId
                                    root.pendingEmail = ownerRow.modelData.email
                                    removeDialog.open()
                                }
                            }
                        }
                    }
                }

                // ── Adicionar ──────────────────────────────────────────────
                SectionHeading {
                    text: "Adicionar um dono"
                }
                HelpText {
                    text: "A pessoa precisa já ter criado a conta dela no BeeDuino. Digite o e-mail "
                          + "dessa conta: a placa aparece na lista dela na hora."
                }
                TextField {
                    id: emailField
                    Layout.fillWidth: true
                    implicitHeight: Theme.touch
                    enabled: !boardOwners.busy
                    placeholderText: "E-mail da conta, ex.: pedro@exemplo.com"
                    inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    Accessible.name: "E-mail do novo dono"
                    onAccepted: if (addButton.enabled) addButton.clicked()
                }
                ActionButton {
                    id: addButton
                    Layout.fillWidth: true
                    kind: "primary"
                    enabled: !boardOwners.busy && emailField.text.trim() !== ""
                    text: "Adicionar como dono"
                    onClicked: boardOwners.invite(root.deviceId, emailField.text)
                }
                HelpText {
                    text: "Quem estiver perto da placa também pode adicioná-la à própria conta pelo "
                          + "Bluetooth, na lista de colmeias."
                }

                // ── Sair ───────────────────────────────────────────────────
                SectionHeading {
                    text: "Sair desta placa"
                }
                HelpText {
                    text: "A placa sai da sua conta e os dados dela são apagados deste aparelho. "
                          + (root.onlyOwner
                             ? "Você é o único dono: depois, ninguém vê os dados dela até alguém "
                               + "adicioná-la de novo pelo Bluetooth."
                             : "Os outros donos continuam vendo tudo.")
                }
                ActionButton {
                    Layout.fillWidth: true
                    kind: "danger"
                    enabled: !boardOwners.busy && root.owners.length > 0
                    text: "Sair desta placa"
                    onClicked: leaveDialog.open()
                }
            }
        }
    }

    ConfirmDialog {
        id: removeDialog
        title: "Remover dono?"
        danger: true
        acceptText: "Remover"
        message: root.pendingEmail + " deixa de ver os dados de \"" + root.deviceName
                 + "\". Qualquer dono pode adicioná-lo de novo depois."
        onAccepted: boardOwners.remove(root.deviceId, root.pendingUserId)
    }

    ConfirmDialog {
        id: leaveDialog
        title: "Sair desta placa?"
        danger: true
        acceptText: "Sair"
        message: "\"" + root.deviceName + "\" sai da sua conta e os dados dela são apagados deste aparelho."
                 + (root.onlyOwner ? "\n\nVocê é o único dono: ninguém mais verá os dados dela até alguém "
                                     + "adicioná-la de novo pelo Bluetooth." : "")
        onAccepted: {
            const me = root.owners.find(o => o.isMe)
            if (!me)
                return
            root.leaving = true
            boardOwners.remove(root.deviceId, me.userId)
        }
    }
}
