import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Tela de entrada: sem conta, o app não mostra nada além dela. Entrar, criar
// a conta (com o código de confirmação que chega por e-mail) e criar uma senha
// nova quando a antiga foi esquecida (também com um código). Os passos com
// código vêm de account.step; o resto é escolhido aqui (mode).
Rectangle {
    id: root

    // Espaço das barras do Android (0 no computador).
    property real topInset: 0
    property real bottomInset: 0

    property string mode: "signIn"   // "signIn" | "signUp" | "forgot" (sem passo com código)
    property string localError: ""   // erros conferidos aqui (senhas diferentes)

    readonly property string step: account.step
    readonly property string bannerText: localError !== "" ? localError
                                         : account.errorMessage !== "" ? account.errorMessage
                                         : account.infoMessage
    readonly property real gutter: width < 600 ? 16 : 24

    color: Theme.wing

    function switchMode(newMode) {
        mode = newMode
        localError = ""
        account.clearMessages()
        passwordField.text = ""
        repeatField.text = ""
    }

    function submit() {
        localError = ""
        if (step === "confirm") {
            account.confirmSignUp(codeField.text)
        } else if (step === "reset") {
            if (newPasswordField.text !== newRepeatField.text) {
                localError = "As duas senhas não são iguais."
                return
            }
            account.resetPassword(codeField.text, newPasswordField.text)
        } else if (mode === "signIn") {
            account.signIn(emailField.text, passwordField.text)
        } else if (mode === "signUp") {
            if (passwordField.text !== repeatField.text) {
                localError = "As duas senhas não são iguais."
                return
            }
            account.signUp(emailField.text, passwordField.text)
        } else {
            account.requestPasswordReset(emailField.text)
        }
    }

    // Ao chegar num passo com código, começa com os campos dele vazios.
    onStepChanged: {
        localError = ""
        codeField.text = ""
        newPasswordField.text = ""
        newRepeatField.text = ""
        if (step === "")
            mode = "signIn"
    }

    component PasswordField: TextField {
        Layout.fillWidth: true
        implicitHeight: Theme.touch
        enabled: !account.busy
        echoMode: showPasswords.checked ? TextInput.Normal : TextInput.Password
        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
        onAccepted: root.submit()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.bottomMargin: root.bottomInset
        spacing: 0

        // ── Faixa do topo ──────────────────────────────────────────────────
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: band.implicitHeight + root.topInset + 16 + 20
            color: Theme.honey

            RowLayout {
                id: band
                x: root.gutter
                y: root.topInset + 16
                width: parent.width - 2 * root.gutter
                spacing: 12

                Image {
                    source: "icons/bee.svg"
                    sourceSize.width: 48
                    sourceSize.height: 48
                    Layout.preferredWidth: 48
                    Layout.preferredHeight: 48
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    Text {
                        text: "BeeDuino"
                        color: Theme.ink
                        font.pixelSize: Theme.title
                        font.bold: true
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "Monitoramento de colmeias"
                        color: Theme.ink
                        font.pixelSize: Theme.small
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }

        // ── Formulário ─────────────────────────────────────────────────────
        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: form.implicitHeight + 2 * root.gutter
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: form
                width: Math.min(440, flick.width - 2 * root.gutter)
                x: (flick.width - width) / 2
                y: root.gutter
                spacing: 12

                MessageBanner {
                    text: root.bannerText
                    failed: root.localError !== "" || account.errorMessage !== ""
                    busy: account.busy
                }

                SectionHeading {
                    Layout.topMargin: 0
                    text: root.step === "confirm" ? "Confirme seu e-mail"
                        : root.step === "reset" ? "Crie uma senha nova"
                        : root.mode === "signUp" ? "Crie sua conta"
                        : root.mode === "forgot" ? "Esqueci minha senha"
                        : "Entre na sua conta"
                }

                // Entrar / criar conta.
                Flow {
                    Layout.fillWidth: true
                    visible: root.step === "" && root.mode !== "forgot"
                    spacing: 6

                    ChoiceChip {
                        text: "Já tenho conta"
                        checked: root.mode === "signIn"
                        enabled: !account.busy
                        onClicked: root.switchMode("signIn")
                    }
                    ChoiceChip {
                        text: "Criar conta"
                        checked: root.mode === "signUp"
                        enabled: !account.busy
                        onClicked: root.switchMode("signUp")
                    }
                }

                HelpText {
                    visible: root.step === "" && root.mode === "forgot"
                    text: "Digite o e-mail da sua conta. Vamos enviar para ele um código para você criar uma senha nova."
                }
                HelpText {
                    visible: root.step !== ""
                    text: "Digite o código que enviamos para " + account.stepEmail + "."
                          + " Se não chegou, confira a caixa de spam."
                }

                // ── Campos ─────────────────────────────────────────────────
                TextField {
                    id: emailField
                    Layout.fillWidth: true
                    implicitHeight: Theme.touch
                    visible: root.step === ""
                    enabled: !account.busy
                    placeholderText: "E-mail"
                    inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    Accessible.name: "E-mail"
                    onAccepted: root.mode === "forgot" ? root.submit() : passwordField.forceActiveFocus()
                }
                PasswordField {
                    id: passwordField
                    visible: root.step === "" && root.mode !== "forgot"
                    placeholderText: root.mode === "signUp"
                                     ? "Senha (pelo menos " + account.minPasswordLength + " caracteres)"
                                     : "Senha"
                    Accessible.name: "Senha"
                    onAccepted: root.mode === "signUp" ? repeatField.forceActiveFocus() : root.submit()
                }
                PasswordField {
                    id: repeatField
                    visible: root.step === "" && root.mode === "signUp"
                    placeholderText: "Repita a senha"
                    Accessible.name: "Repita a senha"
                }

                TextField {
                    id: codeField
                    Layout.fillWidth: true
                    implicitHeight: Theme.touch
                    visible: root.step !== ""
                    enabled: !account.busy
                    placeholderText: "Código do e-mail"
                    inputMethodHints: Qt.ImhPreferNumbers | Qt.ImhNoPredictiveText
                    Accessible.name: "Código do e-mail"
                    onAccepted: root.step === "reset" ? newPasswordField.forceActiveFocus() : root.submit()
                }
                PasswordField {
                    id: newPasswordField
                    visible: root.step === "reset"
                    placeholderText: "Senha nova (pelo menos " + account.minPasswordLength + " caracteres)"
                    Accessible.name: "Senha nova"
                    onAccepted: newRepeatField.forceActiveFocus()
                }
                PasswordField {
                    id: newRepeatField
                    visible: root.step === "reset"
                    placeholderText: "Repita a senha nova"
                    Accessible.name: "Repita a senha nova"
                }

                CheckBox {
                    id: showPasswords
                    visible: (root.step === "" && root.mode !== "forgot") || root.step === "reset"
                    text: "Mostrar senha"
                }

                // ── Ações ──────────────────────────────────────────────────
                ActionButton {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    kind: "primary"
                    enabled: !account.busy
                    text: account.busy ? "Aguarde..."
                        : root.step === "confirm" ? "Confirmar e entrar"
                        : root.step === "reset" ? "Salvar senha nova e entrar"
                        : root.mode === "signUp" ? "Criar conta"
                        : root.mode === "forgot" ? "Enviar código"
                        : "Entrar"
                    onClicked: root.submit()
                }

                ActionButton {
                    Layout.fillWidth: true
                    visible: root.step === "confirm"
                    enabled: !account.busy
                    text: "Enviar o código de novo"
                    onClicked: account.resendConfirmation()
                }
                ActionButton {
                    Layout.fillWidth: true
                    visible: root.step === "" && root.mode === "signIn"
                    enabled: !account.busy
                    text: "Esqueci minha senha"
                    onClicked: root.switchMode("forgot")
                }
                ActionButton {
                    Layout.fillWidth: true
                    visible: root.step !== "" || root.mode === "forgot"
                    enabled: !account.busy
                    text: "Voltar"
                    onClicked: {
                        if (root.step !== "")
                            account.cancelStep()
                        root.switchMode("signIn")
                    }
                }

                HelpText {
                    Layout.topMargin: 8
                    visible: root.step === ""
                    text: "Sua conta guarda quais placas são suas. Várias pessoas podem ser donas da "
                          + "mesma placa e ver os mesmos dados: cada uma entra com a própria conta. "
                          + "É preciso internet para entrar pela primeira vez; depois, o app abre já "
                          + "na sua conta, mesmo sem internet."
                }
            }
        }
    }
}
