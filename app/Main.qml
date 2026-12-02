import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Janela principal: faixa do topo, lista de colmeias, menu lateral e as
// outras telas (carregadas sob demanda no Loader). Sem conta, só a tela de
// entrada (LoginPage).
Window {
    id: window
    width: 720
    height: 760
    visible: true
    title: "BeeDuino"
    color: Theme.wing

    // Cores dos controles Basic (caixas de seleção, campos de texto, listas...).
    palette {
        window: Theme.wing
        windowText: Theme.ink
        base: Theme.paper
        alternateBase: Theme.wing
        text: Theme.ink
        button: Theme.paper
        buttonText: Theme.ink
        brightText: Theme.paper
        highlight: Theme.ink
        highlightedText: Theme.paper
        light: Theme.honeyPale
        midlight: Theme.rule
        mid: Theme.inkFaint
        dark: Theme.ink
        shadow: Theme.ink
        placeholderText: Theme.inkFaint
        link: Theme.sky
    }

    // Janela do tamanho de celular: margens menores.
    readonly property bool compact: width < 600
    readonly property real gutter: compact ? 16 : 24
    // Texto e leituras continuam legíveis em janelas largas: uma coluna
    // centralizada, compartilhada pela faixa do topo e pelo conteúdo.
    readonly property real contentMaxWidth: 760
    readonly property real columnX: page.safeLeft
        + Math.max(gutter, (width - page.safeLeft - page.safeRight - contentMaxWidth) / 2)
    readonly property real columnWidth: Math.min(width - page.safeLeft - page.safeRight - 2 * gutter,
                                                 contentMaxWidth)

    // No celular o menu abre deslizando da direita; no computador, pelo botão ☰.
    readonly property bool isMobile: Qt.platform.os === "android" || Qt.platform.os === "ios"

    // Ferramentas da placa exigem Bluetooth (boardControl é null sem o Qt Bluetooth).
    readonly property bool hasBoardTools: boardControl !== null

    // Ferramentas do menu lateral; "" é a própria lista de colmeias.
    readonly property var tools: [
        { page: "wifi",     title: "Configurar Wi-Fi",      detail: "Conectar uma placa à internet" },
        { page: "name",     title: "Nome da placa",         detail: "Renomear uma placa" },
        { page: "interval", title: "Intervalo de registro", detail: "Com que frequência a placa grava" },
        { page: "restart",  title: "Reiniciar placa",       detail: "Reiniciar uma placa à distância" },
        { page: "firmware", title: "Atualizar firmware",
          detail: window.boardsWithFirmwareUpdate > 0
                  ? "Firmware " + firmwareRelease.latestVersion + " disponível"
                  : "Instalar a versão nova do programa da placa" }
    ]

    // Placas da conta, conectadas por Bluetooth, com um firmware mais novo publicado.
    readonly property int boardsWithFirmwareUpdate: {
        if (!hasBoardTools)
            return 0
        const owned = sensorMonitor.devices
        let count = 0
        for (const board of boardControl.devices) {
            if (board.firmwareUpdate && owned.some(d => d.owned && d.deviceId === board.deviceId))
                ++count
        }
        return count
    }

    // A placa conectada por Bluetooth com este deviceId (ou null). `boards`
    // é boardControl.devices, passado para a ligação acompanhar as mudanças.
    function bleBoardFor(deviceId, boards) {
        for (const board of boards) {
            if (board.deviceId === deviceId)
                return board
        }
        return null
    }

    // "Atualizar placa" no cartão: escolhe a placa e abre a ferramenta, que confirma.
    function openFirmwareUpdate(key) {
        if (!boardControl.busy)
            boardControl.selectDevice(key)
        openPage("firmware")
    }
    // Ferramentas de dados: funcionam sem Bluetooth.
    readonly property var dataTools: [
        { page: "export",  title: "Exportar dados",    detail: "Salvar as leituras numa planilha (CSV)" },
        { page: "weather", title: "Local do apiário",  detail: "Cidade da temperatura externa" },
        { page: "cleanup", title: "Limpar dados",      detail: "Apagar leituras do aparelho ou da nuvem" }
    ]
    property string currentPage: ""

    // Placa cuja tela de estatísticas/gráfico (página "device") está aberta.
    property string selectedDeviceId: ""
    property string selectedDeviceName: ""

    // Uma placa grava a cada 1 a 60 minutos: só depois disso (mais o tempo
    // de envio) vale avisar que ela ficou em silêncio.
    readonly property real staleMs: 65 * 60 * 1000
    // Relógio dos textos "há 5 min".
    property real now: Date.now()
    Timer {
        interval: 15000
        running: true
        repeat: true
        onTriggered: window.now = Date.now()
    }

    function openPage(pageName) {
        currentPage = pageName
        sideMenu.close()
    }

    function openDevice(deviceId, name) {
        selectedDeviceId = deviceId
        selectedDeviceName = name
        currentPage = "device"
    }

    // Voltar: dos donos para a placa; do resto, para a lista de colmeias.
    function goBack() {
        currentPage = currentPage === "owners" ? "device" : ""
    }

    function pageTitle(pageName) {
        if (pageName === "device")
            return selectedDeviceName
        if (pageName === "owners")
            return "Donos da placa"
        for (const tool of tools.concat(dataTools)) {
            if (tool.page === pageName)
                return tool.title
        }
        return "BeeDuino"
    }

    // Números em pt-BR (vírgula decimal), ex.: "24,5".
    function number(value, decimals) {
        return Number(value).toLocaleString(Qt.locale(), "f", decimals)
    }

    // "agora", "há 40 s", "há 5 min", "há 3 h", "há 2 dias".
    function ago(ms) {
        const s = Math.max(0, Math.round(ms / 1000))
        if (s < 10)
            return "agora"
        if (s < 60)
            return "há " + s + " s"
        const m = Math.round(s / 60)
        if (m < 60)
            return "há " + m + " min"
        const h = Math.round(m / 60)
        if (h < 48)
            return "há " + h + " h"
        return "há " + Math.round(h / 24) + " dias"
    }

    function capitalized(text) {
        return text.charAt(0).toUpperCase() + text.slice(1)
    }

    // Botão voltar do Android: fecha o menu, depois sai da tela, depois fecha o app.
    onClosing: (close) => {
        if (!account.signedIn)
            return
        if (sideMenu.opened) {
            close.accepted = false
            sideMenu.close()
        } else if (currentPage !== "") {
            close.accepted = false
            goBack()
        }
    }

    // Saiu da conta (ou a sessão terminou): volta ao começo.
    Connections {
        target: account
        function onSignedInChanged() {
            window.currentPage = ""
            sideMenu.close()
        }
    }

    Item {
        id: page
        anchors.fill: parent

        // Espaço das barras de status/navegação do Android (0 no computador).
        readonly property real safeTop: SafeArea.margins.top
        readonly property real safeBottom: SafeArea.margins.bottom
        readonly property real safeLeft: SafeArea.margins.left
        readonly property real safeRight: SafeArea.margins.right
    }

    Component { id: wifiPage;     WifiSetupPage {} }
    Component { id: namePage;     BoardNamePage {} }
    Component { id: restartPage;  RestartBoardPage {} }
    Component { id: intervalPage; RecordIntervalPage {} }
    Component { id: firmwarePage; FirmwareUpdatePage {} }
    Component {
        id: devicePage
        DevicePage {
            deviceId: window.selectedDeviceId
            onOpenPageRequested: (pageName) => window.openPage(pageName)
        }
    }
    Component {
        id: ownersPage
        BoardOwnersPage {
            deviceId: window.selectedDeviceId
            deviceName: window.selectedDeviceName
            onLeftBoard: window.currentPage = ""
        }
    }
    Component { id: cleanupPage;  DataCleanupPage {} }
    Component { id: exportPage;   DataExportPage {} }
    Component { id: weatherPage;  WeatherLocationPage {} }

    // Versão nova no GitHub: o aviso abre sozinho quando ela é encontrada (e
    // quando uma atualização falha); depois, pelo botão no fim do menu.
    UpdateDialog { id: updateDialog }
    Connections {
        target: appUpdater
        function onStateChanged() {
            if ((appUpdater.state === "available" || appUpdater.state === "failed") && !updateDialog.visible)
                updateDialog.open()
        }
    }

    // Estado da nuvem / Bluetooth na faixa do topo: ícone cheio quando conectado.
    component StatusChip: RowLayout {
        property string glyph
        property bool active
        property string text

        spacing: 6

        GlyphIcon {
            glyph: parent.glyph
            size: 16
            color: Theme.ink
            opacity: parent.active ? 1 : 0.4
        }
        Text {
            Layout.fillWidth: true
            text: parent.text
            color: Theme.ink
            font.pixelSize: Theme.small
            wrapMode: Text.WordWrap
        }
    }

    // Um valor ao vivo com a unidade em tamanho menor: "31,4 °C".
    component Reading: Row {
        property real value
        property string unit
        property color tint
        property bool dimmed

        spacing: 4

        Text {
            id: figure
            text: isNaN(parent.value) ? "–" : window.number(parent.value, 1)   // NaN: desconhecida
            color: parent.dimmed ? Theme.inkFaint : parent.tint
            font.pixelSize: Theme.reading
            font.letterSpacing: -1
        }
        Text {
            anchors.baseline: figure.baseline
            text: parent.unit
            color: parent.dimmed ? Theme.inkFaint : Theme.inkSoft
            font.pixelSize: Theme.lead
        }
    }

    // Item do menu lateral para `tools` / `dataTools`: título + linha de detalhe.
    component MenuEntry: ItemDelegate {
        id: entry
        required property var modelData

        Layout.fillWidth: true
        highlighted: window.currentPage === modelData.page
        onClicked: window.openPage(modelData.page)
        topPadding: 10
        bottomPadding: 10
        leftPadding: 20

        background: Rectangle {
            color: entry.highlighted ? Theme.honeyPale : (entry.down ? Theme.wing : "transparent")
            border.width: entry.visualFocus ? 2 : 0
            border.color: Theme.ink

            Rectangle {
                visible: entry.highlighted
                width: 4
                height: parent.height
                color: Theme.honey
            }
        }

        contentItem: Column {
            spacing: 2

            Text {
                text: modelData.title
                color: Theme.ink
                font.pixelSize: Theme.body + 1
                font.bold: entry.highlighted
            }
            Text {
                text: modelData.detail
                color: Theme.inkSoft
                font.pixelSize: Theme.small
            }
        }
    }

    component MenuGroup: Text {
        Layout.leftMargin: 20
        Layout.topMargin: 16
        Layout.bottomMargin: 4
        color: Theme.inkSoft
        font.pixelSize: Theme.small
        font.bold: true
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.bottomMargin: page.safeBottom
        spacing: 0
        visible: account.signedIn

        // ── Faixa do topo (cor de mel, como a abelha) ──────────────────────
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: band.implicitHeight + page.safeTop + 12 + 16
            color: Theme.honey

            ColumnLayout {
                id: band
                x: window.columnX
                y: page.safeTop + 12
                width: window.columnWidth
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    ToolButton {
                        id: backButton
                        visible: window.currentPage !== ""
                        Accessible.name: "Voltar"
                        implicitWidth: 40
                        implicitHeight: Theme.touch
                        Layout.leftMargin: -10
                        onClicked: window.goBack()
                        background: Rectangle {
                            radius: Theme.radius
                            color: backButton.down ? Theme.honeyDeep : "transparent"
                            border.width: backButton.visualFocus ? 2 : 0
                            border.color: Theme.ink
                        }
                        contentItem: Item {
                            GlyphIcon {
                                anchors.centerIn: parent
                                glyph: "back"
                                size: 24
                                color: Theme.ink
                            }
                        }
                    }

                    Image {
                        visible: window.currentPage === ""
                        source: "icons/bee.svg"
                        sourceSize.width: 40
                        sourceSize.height: 40
                        Layout.preferredWidth: 40
                        Layout.preferredHeight: 40
                    }

                    Text {
                        Layout.fillWidth: true
                        text: window.pageTitle(window.currentPage)
                        color: Theme.ink
                        font.pixelSize: Theme.title
                        font.bold: true
                        elide: Text.ElideRight
                    }

                    // ☰ desenhado com três barras para não depender de um caractere da fonte.
                    ToolButton {
                        id: menuButton
                        visible: !window.isMobile
                        Accessible.name: "Menu"
                        implicitWidth: Theme.touch
                        implicitHeight: Theme.touch
                        Layout.rightMargin: -10
                        onClicked: sideMenu.open()
                        background: Rectangle {
                            radius: Theme.radius
                            color: menuButton.down ? Theme.honeyDeep : "transparent"
                            border.width: menuButton.visualFocus ? 2 : 0
                            border.color: Theme.ink
                        }
                        contentItem: Item {
                            Column {
                                anchors.centerIn: parent
                                spacing: 4

                                Repeater {
                                    model: 3
                                    Rectangle {
                                        width: 20
                                        height: 2
                                        radius: 1
                                        color: Theme.ink
                                    }
                                }
                            }
                        }
                    }
                }

                // Como as leituras estão chegando ao app (só na lista de colmeias).
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: window.currentPage === ""
                    spacing: 4

                    StatusChip {
                        Layout.fillWidth: true
                        glyph: "wifi"
                        active: sensorMonitor.cloudConnected
                        text: sensorMonitor.cloudStatusText
                    }
                    StatusChip {
                        Layout.fillWidth: true
                        glyph: "bluetooth"
                        active: sensorMonitor.bleConnected
                        text: sensorMonitor.bleStatusText
                    }
                }
            }
        }

        // ── Conteúdo ───────────────────────────────────────────────────────
        Item {
            id: content
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Deslizar da direita para a esquerda em qualquer lugar abre o menu (o
            // arrasto pela borda do Drawer falha em celulares com navegação por
            // gestos). Desligado nas estatísticas: lá o arrasto move a mira do gráfico.
            DragHandler {
                enabled: account.signedIn && window.isMobile && !sideMenu.opened && window.currentPage !== "device"
                target: null
                yAxis.enabled: false
                onActiveTranslationChanged: {
                    if (active && activeTranslation.x < -60)
                        sideMenu.open()
                }
            }

            Item {
                id: column
                x: window.columnX
                y: window.gutter
                width: window.columnWidth
                height: parent.height - y

                // Outras telas (criadas sob demanda, para senhas digitadas não ficarem na memória).
                Loader {
                    anchors.fill: parent
                    visible: active
                    active: window.currentPage === "device" || window.currentPage === "owners"
                            || window.dataTools.some(t => t.page === window.currentPage)
                            || (window.hasBoardTools && window.currentPage !== "")
                    sourceComponent: window.currentPage === "device" ? devicePage
                                   : window.currentPage === "owners" ? ownersPage
                                   : window.currentPage === "cleanup" ? cleanupPage
                                   : window.currentPage === "export" ? exportPage
                                   : window.currentPage === "weather" ? weatherPage
                                   : window.currentPage === "wifi" ? wifiPage
                                   : window.currentPage === "name" ? namePage
                                   : window.currentPage === "restart" ? restartPage
                                   : window.currentPage === "interval" ? intervalPage
                                   : window.currentPage === "firmware" ? firmwarePage
                                   : null
                }

                // Resultado de "Adicionar à minha conta" (ou de sair de uma
                // placa), no topo da lista; some sozinho depois de um tempo.
                MessageBanner {
                    id: ownersBanner
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: -window.gutter / 2
                    visible: window.currentPage === "" && text !== ""
                    text: boardOwners.message
                    failed: boardOwners.failed
                    busy: boardOwners.busy
                }
                Timer {
                    running: window.currentPage === "" && boardOwners.message !== "" && !boardOwners.busy
                    interval: 8000
                    onTriggered: boardOwners.clearMessage()
                }

                // ── Lista de colmeias: uma linha por placa ─────────────────
                ListView {
                    id: deviceList
                    anchors.fill: parent
                    anchors.topMargin: ownersBanner.visible ? ownersBanner.height : -window.gutter / 2
                    visible: window.currentPage === ""
                    clip: true
                    model: sensorMonitor.devices
                    boundsBehavior: Flickable.StopAtBounds

                    delegate: ItemDelegate {
                        id: row
                        required property var modelData
                        required property int index

                        readonly property real ageMs: window.now - Date.parse(modelData.recordedAt)
                        readonly property bool stale: ageMs > window.staleMs
                        readonly property bool hasRange: modelData.tempMin24h !== undefined
                        // Conectada por Bluetooth e com um firmware mais novo publicado.
                        readonly property var bleBoard: window.hasBoardTools
                                                        ? window.bleBoardFor(modelData.deviceId, boardControl.devices)
                                                        : null
                        readonly property bool firmwareUpdate: modelData.owned && !!bleBoard && bleBoard.firmwareUpdate

                        width: deviceList.width
                        padding: 0
                        topPadding: 16
                        bottomPadding: 18
                        Accessible.name: modelData.name + ", " + window.number(modelData.tempDht, 1) + " graus, "
                                         + (isNaN(modelData.humidity) ? "umidade desconhecida"
                                            : "umidade " + window.number(modelData.humidity, 0) + " por cento")
                                         + (modelData.owned ? ". Abrir estatísticas" : ". Não está na sua conta")
                        // Placa por perto que não é da conta: tocar oferece adicioná-la.
                        onClicked: modelData.owned ? window.openDevice(modelData.deviceId, modelData.name)
                                                   : window.askToClaim(modelData.deviceId, modelData.name)

                        background: Rectangle {
                            color: row.down ? Theme.honeyPale : "transparent"
                            border.width: row.visualFocus ? 2 : 0
                            border.color: Theme.ink
                            radius: row.visualFocus ? Theme.radius : 0

                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: 1
                                color: Theme.rule
                            }
                        }

                        contentItem: ColumnLayout {
                            spacing: 6

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    Layout.fillWidth: true
                                    text: row.modelData.name
                                    color: Theme.ink
                                    font.pixelSize: Theme.lead
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                GlyphIcon {
                                    visible: row.modelData.owned
                                    glyph: "chevron"
                                    size: 20
                                    color: Theme.inkSoft
                                }
                            }

                            // Quando e como chegou o último valor; vermelho se a placa silenciou.
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                GlyphIcon {
                                    visible: !!row.modelData.source && !row.stale
                                    glyph: row.modelData.source === "BLE" ? "bluetooth" : "wifi"
                                    size: 14
                                    color: Theme.inkSoft
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: row.stale
                                          ? "Sem leituras " + window.ago(row.ageMs)
                                          : window.capitalized(window.ago(row.ageMs))
                                            + (row.modelData.source === "BLE" ? ", por Bluetooth"
                                               : row.modelData.source === "CLOUD" ? ", pela internet" : "")
                                    color: row.stale ? Theme.sting : Theme.inkSoft
                                    font.pixelSize: Theme.small
                                    font.bold: row.stale
                                    elide: Text.ElideRight
                                }
                            }

                            Flow {
                                Layout.fillWidth: true
                                Layout.topMargin: 2
                                spacing: 28

                                Reading {
                                    value: row.modelData.tempDht
                                    unit: "°C"
                                    tint: Theme.propolis
                                    dimmed: row.stale
                                }
                                Reading {
                                    value: row.modelData.humidity
                                    unit: "%"
                                    tint: Theme.sky
                                    dimmed: row.stale
                                }
                            }

                            RangeBand {
                                Layout.fillWidth: true
                                Layout.maximumWidth: 460
                                visible: row.hasRange && !row.stale && row.modelData.owned
                                current: row.modelData.tempDht
                                low: row.hasRange ? row.modelData.tempMin24h : 0
                                high: row.hasRange ? row.modelData.tempMax24h : 0
                            }

                            // Firmware novo para esta placa (só as da conta podem atualizar).
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.topMargin: 4
                                visible: row.firmwareUpdate
                                spacing: 12

                                Text {
                                    Layout.fillWidth: true
                                    text: "Firmware " + firmwareRelease.latestVersion + " disponível"
                                    color: Theme.ink
                                    font.pixelSize: Theme.small
                                    font.bold: true
                                    wrapMode: Text.WordWrap
                                }
                                ActionButton {
                                    text: "Atualizar placa"
                                    onClicked: window.openFirmwareUpdate(row.bleBoard.key)
                                }
                            }

                            // Conectada por Bluetooth, mas de outra conta (ou de ninguém).
                            HelpText {
                                visible: !row.modelData.owned
                                text: "Esta placa está conectada por Bluetooth, mas não está na sua conta. "
                                      + "Adicione-a para ver o histórico e guardar os dados dela."
                            }
                            ActionButton {
                                visible: !row.modelData.owned
                                Layout.topMargin: 4
                                kind: "primary"
                                enabled: !boardOwners.busy
                                text: "Adicionar à minha conta"
                                onClicked: window.askToClaim(row.modelData.deviceId, row.modelData.name)
                            }
                        }
                    }

                    // Nada recebido ainda: explica de onde vêm as leituras.
                    ColumnLayout {
                        width: deviceList.width
                        y: window.gutter / 2
                        visible: deviceList.count === 0
                        spacing: 6

                        Text {
                            Layout.fillWidth: true
                            text: "Nenhuma colmeia na sua conta ainda"
                            color: Theme.ink
                            font.pixelSize: Theme.lead
                            font.bold: true
                        }
                        HelpText {
                            text: "Para adicionar uma placa, fique perto dela com o Bluetooth ligado: ela "
                                  + "aparece aqui com o botão \"Adicionar à minha conta\". Se a placa já é "
                                  + "de outra pessoa, ela também pode adicionar você pelo seu e-mail ("
                                  + account.email + "), na tela da placa, em \"Donos da placa\"."
                        }
                    }
                }
            }
        }
    }

    // ── Conta ──────────────────────────────────────────────────────────────
    // Sem conta, só a tela de entrada (criada sob demanda, para senhas
    // digitadas não ficarem na memória depois de entrar).
    Loader {
        anchors.fill: parent
        active: !account.signedIn
        visible: active
        sourceComponent: LoginPage {
            topInset: page.safeTop
            bottomInset: page.safeBottom
        }
    }

    // Placa conectada por Bluetooth que ainda não é da conta.
    property string claimDeviceId: ""
    property string claimDeviceName: ""
    function askToClaim(deviceId, name) {
        claimDeviceId = deviceId
        claimDeviceName = name
        claimDialog.open()
    }
    ConfirmDialog {
        id: claimDialog
        title: "Adicionar à sua conta?"
        acceptText: "Adicionar"
        message: "\"" + window.claimDeviceName + "\" passa a ser sua: você vê todos os dados dela, "
                 + "inclusive os que ela já enviou para a nuvem, e pode adicionar outros donos. "
                 + "Se ela já tem donos, eles continuam vendo tudo."
        onAccepted: boardOwners.claim(window.claimDeviceId)
    }

    ConfirmDialog {
        id: signOutDialog
        title: "Sair da conta?"
        acceptText: "Sair"
        message: "Os dados baixados da nuvem são apagados deste aparelho (continuam na nuvem). "
                 + "Para vê-los de novo, entre com a sua conta."
                 + (sensorMonitor.cloudConnected ? ""
                    : "\n\nRegistros recebidos por Bluetooth que ainda não subiram ficam guardados "
                      + "e são enviados quando alguém entrar numa conta neste aparelho.")
        onAccepted: account.signOut()
    }

    // ── Menu lateral (abre pela direita) ───────────────────────────────────
    Drawer {
        id: sideMenu
        edge: Qt.RightEdge
        interactive: account.signedIn
        width: Math.min(320, window.width * 0.85)
        height: window.height
        // Computador: só o botão ☰ abre (sem arrastos acidentais do mouse).
        dragMargin: window.isMobile ? 32 : 0

        background: Rectangle {
            color: Theme.paper
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.topMargin: page.safeTop + 20
            anchors.bottomMargin: page.safeBottom + 12
            anchors.rightMargin: page.safeRight
            spacing: 0

            Text {
                Layout.leftMargin: 20
                Layout.bottomMargin: 8
                text: "Menu"
                color: Theme.ink
                font.pixelSize: Theme.title
                font.bold: true
            }

            MenuEntry {
                modelData: ({ page: "", title: "Colmeias", detail: "Leituras de cada placa agora" })
            }

            MenuGroup {
                visible: window.hasBoardTools
                text: "Placa, por Bluetooth"
            }

            Repeater {
                model: window.hasBoardTools ? window.tools : []

                delegate: MenuEntry {}
            }

            MenuGroup {
                text: "Dados"
            }

            Repeater {
                model: window.dataTools

                delegate: MenuEntry {}
            }

            Item {
                Layout.fillHeight: true
            }

            // Conta, versão do app e, se o GitHub tem uma mais nova, o botão para atualizar.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.rightMargin: 20
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: "Conta"
                    color: Theme.inkSoft
                    font.pixelSize: Theme.small
                    font.bold: true
                }
                Text {
                    Layout.fillWidth: true
                    text: account.email
                    color: Theme.ink
                    font.pixelSize: Theme.body
                    elide: Text.ElideMiddle
                }
                ActionButton {
                    Layout.fillWidth: true
                    Layout.bottomMargin: 8
                    text: "Sair da conta"
                    onClicked: {
                        sideMenu.close()
                        signOutDialog.open()
                    }
                }

                ActionButton {
                    Layout.fillWidth: true
                    visible: appUpdater.latestVersion !== ""
                    kind: "primary"
                    text: "Atualizar para a versão " + appUpdater.latestVersion
                    onClicked: {
                        sideMenu.close()
                        updateDialog.open()
                    }
                }
                HelpText {
                    text: "Versão " + appUpdater.currentVersion
                }
            }
        }
    }
}
