// Ferramentas da placa por Bluetooth (ver boardcontrol.h).

#include "boardcontrol.h"

#include "blesensorclient.h"
#include "firmwarerelease.h"

#include <QJsonArray>

#include <algorithm>
#include <utility>

namespace {

// Tempos limite das respostas. A placa responde entre outras tarefas: a
// busca de redes leva alguns segundos, uma rede é abandonada após 20 s e um
// envio ao Supabase pode ocupá-la por até ~10 s. Os limites só pegam uma
// placa que nunca responde; respostas que chegam depois ainda valem (ver
// onControlMessage).
constexpr int scanTimeoutMs    = 30000;
constexpr int connectTimeoutMs = 45000;
constexpr int replyTimeoutMs   = 20000;  // nome / intervalo / reinício

// Uma placa reiniciada volta ao Bluetooth em alguns segundos; procurá-la
// nessa hora em vez de esperar a próxima busca periódica.
constexpr int rescanAfterRestartMs = 8000;

constexpr int maxNameBytes = 24;  // mesmo limite do firmware (cabe na resposta de busca BLE)

// O Android avisa cada anúncio visto, várias vezes por segundo com muitos
// aparelhos por perto: a lista na tela muda no máximo uma vez por segundo.
constexpr int nearbyRefreshMs = 1000;

// Atualização do firmware. A placa responde ao otaBegin na hora; o envio
// pode levar minutos, então o limite vale para cada pedaço (sem nenhuma
// confirmação nesse tempo, a conexão travou). Conferir o MD5 e a imagem leva
// alguns segundos; depois do "done", a placa reinicia em 1,5 s.
constexpr int otaStartTimeoutMs  = 20000;
constexpr int otaStallTimeoutMs  = 40000;
constexpr int otaVerifyTimeoutMs = 30000;
constexpr int otaRestartWaitMs   = 15000;

QJsonObject command(const QString &name)
{
    return QJsonObject{{QStringLiteral("cmd"), name}};
}

// Sinal em faixas, para a tela e para ordenar a lista sem que ela fique
// pulando a cada variação de poucos dBm. 3 = forte (perto) ... 0 = desconhecido.
int signalBand(int rssi)
{
    if (rssi == 0)   return 0;
    if (rssi >= -65) return 3;
    if (rssi >= -80) return 2;
    return 1;
}

} // namespace

BoardControl::BoardControl(BleSensorClient *bleClient, FirmwareRelease *firmware, QObject *parent)
    : QObject(parent)
    , m_ble(bleClient)
    , m_firmware(firmware)
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this]() {
        if (m_operation == Operation::Firmware) {
            handleFirmwareTimeout();
            return;
        }
        finishOperation();
        setMessage(QStringLiteral("A placa não respondeu. Verifique se ela está por perto e tente de novo."), true);
    });

    connect(m_ble, &BleSensorClient::devicesChanged, this, &BoardControl::onBleDevicesChanged);
    connect(m_ble, &BleSensorClient::connectionFailed, this, &BoardControl::onConnectionFailed);
    connect(m_ble, &BleSensorClient::controlMessageReceived, this, &BoardControl::onControlMessage);
    connect(m_ble, &BleSensorClient::directAddressesChanged, this, &BoardControl::directAddressesChanged);
    connect(m_ble, &BleSensorClient::notABoard, this, &BoardControl::onNotABoard);

    m_nearbyThrottle.setSingleShot(true);
    m_nearbyThrottle.setInterval(nearbyRefreshMs);
    connect(&m_nearbyThrottle, &QTimer::timeout, this, &BoardControl::nearbyDevicesChanged);
    const auto refreshNearby = [this]() {
        if (!m_nearbyThrottle.isActive()) {
            m_nearbyThrottle.start();
        }
    };
    connect(m_ble, &BleSensorClient::nearbyDevicesChanged, this, refreshNearby);
    connect(m_ble, &BleSensorClient::devicesChanged, this, refreshNearby);   // "conectada" na lista

    connect(m_ble, &BleSensorClient::firmwareTransferProgress, this, &BoardControl::onFirmwareTransferProgress);
    connect(m_ble, &BleSensorClient::firmwareTransferFinished, this, &BoardControl::onFirmwareTransferFinished);
    connect(m_firmware, &FirmwareRelease::imageReady, this, &BoardControl::onFirmwareImageReady);
    connect(m_firmware, &FirmwareRelease::downloadFailed, this, &BoardControl::onFirmwareDownloadFailed);
    // Uma versão nova publicada muda o aviso de cada placa.
    connect(m_firmware, &FirmwareRelease::changed, this, &BoardControl::devicesChanged);
}

void BoardControl::setOwnerCheck(std::function<bool(const QString &)> isOwner)
{
    m_isOwner = std::move(isOwner);
}

QVariantList BoardControl::devices() const
{
    QVariantList list;
    const QMap<QString, QString> ready = m_ble->readyDevices();
    for (auto it = ready.cbegin(); it != ready.cend(); ++it) {
        list.append(deviceEntry(it.key(), it.value()));
    }
    return list;
}

QVariantMap BoardControl::selectedDevice() const
{
    const QMap<QString, QString> ready = m_ble->readyDevices();
    if (m_selectedKey.isEmpty() || !ready.contains(m_selectedKey)) {
        return {};
    }
    return deviceEntry(m_selectedKey, ready.value(m_selectedKey));
}

QVariantList BoardControl::networks() const
{
    return m_networks;
}

bool BoardControl::busy() const
{
    return m_operation != Operation::None;
}

bool BoardControl::scanning() const
{
    return m_operation == Operation::Scan;
}

bool BoardControl::connecting() const
{
    return m_operation == Operation::Wifi;
}

bool BoardControl::renaming() const
{
    return m_operation == Operation::Rename;
}

bool BoardControl::restarting() const
{
    return m_operation == Operation::Restart;
}

bool BoardControl::savingInterval() const
{
    return m_operation == Operation::Interval;
}

bool BoardControl::updatingFirmware() const
{
    return m_operation == Operation::Firmware;
}

// Depois do "done" a placa já trocou de programa; antes do envio terminar
// ainda dá para desistir sem mudar nada.
bool BoardControl::canCancelFirmware() const
{
    return m_firmwareStage == QLatin1String("downloading") || m_firmwareStage == QLatin1String("starting")
           || m_firmwareStage == QLatin1String("sending");
}

QString BoardControl::message() const
{
    return m_message;
}

bool BoardControl::messageIsError() const
{
    return m_messageIsError;
}

bool BoardControl::canConnectByAddress() const
{
    return BleSensorClient::supportsDirectConnect();
}

QStringList BoardControl::directAddresses() const
{
    return m_ble->directAddresses();
}

// Placas reconhecidas primeiro, depois do sinal mais forte (mais perto) ao
// mais fraco; dentro da mesma faixa, aparelhos com nome antes, em ordem
// alfabética, para a lista não reordenar à toa.
QVariantList BoardControl::nearbyDevices() const
{
    QList<BleSensorClient::NearbyDevice> devices = m_ble->nearbyDevices();
    std::sort(devices.begin(), devices.end(),
              [](const BleSensorClient::NearbyDevice &a, const BleSensorClient::NearbyDevice &b) {
        if (a.isBoard != b.isBoard)
            return a.isBoard;
        if (signalBand(a.rssi) != signalBand(b.rssi))
            return signalBand(a.rssi) > signalBand(b.rssi);
        if (a.name.isEmpty() != b.name.isEmpty())
            return !a.name.isEmpty();
        const int byName = a.name.compare(b.name, Qt::CaseInsensitive);
        return byName != 0 ? byName < 0 : a.address < b.address;
    });

    const QMap<QString, QString> ready = m_ble->readyDevices();
    QVariantList list;
    for (const BleSensorClient::NearbyDevice &device : std::as_const(devices)) {
        QVariantMap entry;
        entry.insert(QStringLiteral("address"),   device.address);
        entry.insert(QStringLiteral("name"),      device.name);
        entry.insert(QStringLiteral("signal"),    signalBand(device.rssi));
        entry.insert(QStringLiteral("isBoard"),   device.isBoard);
        entry.insert(QStringLiteral("connected"), ready.contains(device.address));
        list.append(entry);
    }
    return list;
}

// ── Ações vindas da interface ──────────────────────────────────────────────
void BoardControl::searchDevices()
{
    m_ble->scanNow();
    setMessage(QStringLiteral("Procurando placas por perto..."));
}

// Conecta direto pelo endereço, sem a busca (ver BleSensorClient).
void BoardControl::connectByAddress(const QString &address)
{
    const QString key = BleSensorClient::normalizeAddress(address);
    if (key.isEmpty()) {
        setMessage(QStringLiteral("Endereço inválido. Ele tem 12 letras e números, "
                                  "como A4:CF:12:34:56:7A."), true);
        return;
    }

    if (m_ble->readyDevices().contains(key)) {
        m_pendingAddress.clear();
        m_ble->addDirectAddress(key);
        selectDevice(key);
        setMessage(QStringLiteral("Essa placa já está conectada."));
        return;
    }

    // Antes de conectar: uma falha imediata (ex.: sem permissão) já chega aqui.
    m_pendingAddress = key;
    setMessage(QStringLiteral("Conectando a %1... A placa precisa estar ligada e perto do celular.").arg(key));
    m_ble->addDirectAddress(key);
}

void BoardControl::forgetAddress(const QString &address)
{
    if (address == m_pendingAddress) {
        m_pendingAddress.clear();
        setMessage(QString());
    }
    m_ble->removeDirectAddress(address);
}

void BoardControl::selectDevice(const QString &key)
{
    // Durante a atualização do firmware, a placa escolhida não muda.
    if (key == m_selectedKey || m_operation == Operation::Firmware) {
        return;
    }

    finishOperation();
    m_selectedKey = key;
    m_networks.clear();
    emit networksChanged();
    emit devicesChanged();
    setMessage(QString());

    send(command(QStringLiteral("status")));
}

// Cada tela do menu começa limpa, sem o resultado da ferramenta anterior.
void BoardControl::clearMessage()
{
    if (!busy()) {
        setMessage(QString());
    }
}

void BoardControl::scanNetworks()
{
    if (busy()) {
        return;
    }
    if (send(command(QStringLiteral("scan")))) {
        startOperation(Operation::Scan, scanTimeoutMs);
        setMessage(QStringLiteral("A placa está procurando redes Wi-Fi..."));
    }
}

void BoardControl::connectToWifi(const QString &ssid, const QString &password)
{
    if (busy()) {
        return;
    }

    const QString trimmedSsid = ssid.trimmed();
    if (trimmedSsid.isEmpty()) {
        setMessage(QStringLiteral("Escolha ou digite o nome de uma rede."), true);
        return;
    }
    if (trimmedSsid.toUtf8().size() > 32 || password.toUtf8().size() > 63) {
        setMessage(QStringLiteral("O nome da rede ou a senha é longo demais."), true);
        return;
    }

    QJsonObject wifi = command(QStringLiteral("wifi"));
    wifi.insert(QStringLiteral("ssid"), trimmedSsid);
    wifi.insert(QStringLiteral("pass"), password);
    if (send(wifi)) {
        startOperation(Operation::Wifi, connectTimeoutMs);
        setMessage(QStringLiteral("Enviando a rede para a placa..."));
    }
}

void BoardControl::renameBoard(const QString &name)
{
    if (busy()) {
        return;
    }

    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        setMessage(QStringLiteral("Digite um nome para a placa."), true);
        return;
    }
    if (trimmed.toUtf8().size() > maxNameBytes) {
        setMessage(QStringLiteral("O nome é longo demais (máximo de %1 caracteres).").arg(maxNameBytes), true);
        return;
    }
    if (trimmed.contains(QLatin1Char('"')) || trimmed.contains(QLatin1Char('\\'))) {
        setMessage(QStringLiteral("O nome não pode conter \" nem \\."), true);
        return;
    }

    QJsonObject rename = command(QStringLiteral("name"));
    rename.insert(QStringLiteral("name"), trimmed);
    if (send(rename)) {
        startOperation(Operation::Rename, replyTimeoutMs);
        setMessage(QStringLiteral("Renomeando a placa..."));
    }
}

void BoardControl::restartBoard()
{
    if (busy()) {
        return;
    }
    if (send(command(QStringLiteral("restart")))) {
        startOperation(Operation::Restart, replyTimeoutMs);
        setMessage(QStringLiteral("Pedindo para a placa reiniciar..."));
    }
}

void BoardControl::setRecordInterval(int minutes)
{
    if (busy()) {
        return;
    }
    if (minutes < 1 || minutes > 60) {
        setMessage(QStringLiteral("O intervalo deve ser de 1 a 60 minutos."), true);
        return;
    }

    QJsonObject interval = command(QStringLiteral("interval"));
    interval.insert(QStringLiteral("minutes"), minutes);
    if (send(interval)) {
        startOperation(Operation::Interval, replyTimeoutMs);
        setMessage(QStringLiteral("Salvando o intervalo na placa..."));
    }
}

// ── Mensagens das placas ───────────────────────────────────────────────────
void BoardControl::onBleDevicesChanged()
{
    const QMap<QString, QString> ready = m_ble->readyDevices();

    // Esquece as placas que sumiram.
    for (auto it = m_status.begin(); it != m_status.end();) {
        it = ready.contains(it.key()) ? std::next(it) : m_status.erase(it);
    }

    if (!m_selectedKey.isEmpty() && !ready.contains(m_selectedKey)) {
        const Operation interrupted = m_operation;
        const QString firmwareStage = m_firmwareStage;
        const QString firmwareVersion = m_firmwareVersion;
        finishOperation();
        m_selectedKey.clear();
        m_networks.clear();
        emit networksChanged();

        if (interrupted == Operation::Firmware && firmwareStage == QLatin1String("restarting")) {
            // Desconectou para reiniciar com o firmware novo: o esperado.
            setMessage(QStringLiteral("A placa está reiniciando com o firmware %1. Ela volta a se "
                                      "conectar em alguns segundos.").arg(firmwareVersion));
            QTimer::singleShot(rescanAfterRestartMs, m_ble, &BleSensorClient::scanNow);
        } else if (interrupted == Operation::Firmware) {
            setMessage(QStringLiteral("A conexão Bluetooth caiu durante a atualização. A placa continua "
                                      "com o firmware anterior; aproxime o celular dela e tente de novo."), true);
        } else if (interrupted == Operation::Restart) {
            // A placa reiniciou antes da resposta chegar: também é sucesso.
            setMessage(QStringLiteral("A placa está reiniciando. Ela volta a se conectar em alguns segundos."));
            QTimer::singleShot(rescanAfterRestartMs, m_ble, &BleSensorClient::scanNow);
        } else if (interrupted != Operation::None) {
            setMessage(QStringLiteral("A placa se desconectou. Aproxime-a e tente de novo."), true);
        }
    }

    // Pergunta a cada placa nova como ela está (Wi-Fi, nome).
    for (auto it = ready.cbegin(); it != ready.cend(); ++it) {
        if (!m_status.contains(it.key())) {
            m_status.insert(it.key(), BoardStatus());
            m_ble->sendCommand(it.key(), command(QStringLiteral("status")));
        }
    }

    if (m_selectedKey.isEmpty() && ready.size() == 1) {
        m_selectedKey = ready.firstKey();
    }

    // A placa pedida pelo endereço chegou: já fica escolhida.
    if (!m_pendingAddress.isEmpty() && ready.contains(m_pendingAddress)) {
        const QString key = m_pendingAddress;
        m_pendingAddress.clear();
        if (!busy()) {
            selectDevice(key);
        }
        setMessage(QStringLiteral("Placa conectada pelo endereço."));
    }

    emit devicesChanged();
}

void BoardControl::onConnectionFailed(const QString &key)
{
    if (key != m_pendingAddress) {
        return;
    }
    m_pendingAddress.clear();
    setMessage(QStringLiteral("Não foi possível conectar a %1. Confira o endereço e se a placa está "
                              "ligada e perto do celular; o app segue tentando sozinho.").arg(key), true);
}

// O aparelho escolhido conectou, mas não é uma placa (o endereço já foi esquecido).
void BoardControl::onNotABoard(const QString &key)
{
    if (key != m_pendingAddress) {
        return;
    }
    m_pendingAddress.clear();
    setMessage(QStringLiteral("%1 não é uma placa BeeDuino. Escolha outro aparelho da lista; "
                              "a placa costuma ser o de sinal mais forte quando você está ao lado dela.")
                   .arg(key), true);
}

void BoardControl::onControlMessage(const QString &key, const QJsonObject &message)
{
    const QString type = message.value(QStringLiteral("type")).toString();

    if (type == QLatin1String("status")) {
        BoardStatus &status = m_status[key];
        status.known     = true;
        status.deviceId  = message.value(QStringLiteral("deviceId")).toString();
        status.name      = message.value(QStringLiteral("name")).toString();
        status.bleAddress = message.value(QStringLiteral("bleAddress")).toString();
        status.wifi      = message.value(QStringLiteral("wifi")).toBool();
        status.ssid      = message.value(QStringLiteral("ssid")).toString();
        status.ip        = message.value(QStringLiteral("ip")).toString();
        status.savedSsid = message.value(QStringLiteral("savedSsid")).toString();
        status.cloud     = message.value(QStringLiteral("cloud")).toBool();
        status.interval  = message.value(QStringLiteral("interval")).toInt();
        status.firmware  = message.value(QStringLiteral("fw")).toString();
        status.otaMax    = message.value(QStringLiteral("otaMax")).toInteger();
        checkUpdatedFirmware(status);
        emit devicesChanged();
        return;
    }

    if (type == QLatin1String("ota")) {
        handleOtaReply(key, message);
        return;
    }

    // Mudanças confirmadas pela placa valem mesmo com resposta atrasada
    // (depois do tempo limite) ou de uma placa que não está mais selecionada.
    if (type == QLatin1String("name")) {
        m_status[key].name = message.value(QStringLiteral("name")).toString();
        emit devicesChanged();
    } else if (type == QLatin1String("interval")) {
        m_status[key].interval = message.value(QStringLiteral("minutes")).toInt();
        emit devicesChanged();
    }

    if (key != m_selectedKey) {
        return;
    }
    // Resposta a esta operação, ou resposta atrasada sem outra operação em curso.
    const auto answers = [this](Operation operation) {
        return m_operation == operation || m_operation == Operation::None;
    };

    if (type == QLatin1String("networks") && answers(Operation::Scan)) {
        handleNetworks(message);
    } else if (type == QLatin1String("wifi")) {
        handleWifiResult(key, message);
    } else if (type == QLatin1String("name") && answers(Operation::Rename)) {
        finishOperation();
        setMessage(QStringLiteral("Agora a placa se chama \"%1\".").arg(m_status[key].name));
    } else if (type == QLatin1String("interval") && answers(Operation::Interval)) {
        finishOperation();
        const int minutes = m_status[key].interval;
        setMessage(minutes == 1
                       ? QStringLiteral("Pronto: a placa grava um registro por minuto.")
                       : QStringLiteral("Pronto: a placa grava um registro a cada %1 minutos.").arg(minutes));
    } else if (type == QLatin1String("restart") && m_operation == Operation::Restart) {
        finishOperation();
        setMessage(QStringLiteral("A placa está reiniciando. Ela volta a se conectar em alguns segundos."));
        QTimer::singleShot(rescanAfterRestartMs, m_ble, &BleSensorClient::scanNow);
    } else if (type == QLatin1String("error")) {
        finishOperation();
        setMessage(message.value(QStringLiteral("message")).toString(), true);
    }
}

void BoardControl::handleNetworks(const QJsonObject &message)
{
    finishOperation();

    if (message.contains(QStringLiteral("error"))) {
        setMessage(QStringLiteral("A placa não conseguiu procurar redes: %1")
                       .arg(message.value(QStringLiteral("error")).toString()), true);
        return;
    }

    m_networks.clear();
    const QJsonArray list = message.value(QStringLiteral("networks")).toArray();
    for (const QJsonValue &value : list) {
        const QJsonObject network = value.toObject();
        QVariantMap entry;
        entry.insert(QStringLiteral("ssid"),   network.value(QStringLiteral("ssid")).toString());
        entry.insert(QStringLiteral("rssi"),   network.value(QStringLiteral("rssi")).toInt());
        entry.insert(QStringLiteral("secure"), network.value(QStringLiteral("secure")).toBool(true));
        m_networks.append(entry);
    }
    emit networksChanged();

    setMessage(m_networks.isEmpty()
                   ? QStringLiteral("Nenhuma rede encontrada. Você ainda pode digitar o nome abaixo.")
                   : QStringLiteral("Escolha a rede que a placa deve usar."));
}

void BoardControl::handleWifiResult(const QString &key, const QJsonObject &message)
{
    const QString state = message.value(QStringLiteral("state")).toString();
    const QString ssid  = message.value(QStringLiteral("ssid")).toString();

    if (state == QLatin1String("connecting")) {
        setMessage(QStringLiteral("A placa está se conectando a \"%1\"...").arg(ssid));
        return;
    }

    // O resultado da placa vale mesmo se chegou depois do nosso tempo limite.
    if (m_operation != Operation::Wifi && m_operation != Operation::None) {
        return;   // resposta atrasada durante outra operação: a atualização de estado dela cobre
    }
    finishOperation();

    if (state == QLatin1String("connected")) {
        const QString ip = message.value(QStringLiteral("ip")).toString();
        BoardStatus &status = m_status[key];
        status.wifi      = true;
        status.ssid      = ssid;
        status.ip        = ip;
        status.savedSsid = ssid;
        emit devicesChanged();
        setMessage(QStringLiteral("Conectada a \"%1\" (IP %2). As leituras agora vão pela internet.")
                       .arg(ssid, ip));
        return;
    }

    const QString reason = message.value(QStringLiteral("reason")).toString();
    QString text;
    if (reason == QLatin1String("wrong_password")) {
        text = QStringLiteral("Senha incorreta para \"%1\".").arg(ssid);
    } else if (reason == QLatin1String("not_found")) {
        text = QStringLiteral("A placa não encontrou \"%1\". Confira o nome e se a rede é de 2,4 GHz.").arg(ssid);
    } else {
        text = QStringLiteral("Não foi possível conectar a \"%1\". Confira a senha e tente de novo.").arg(ssid);
    }
    setMessage(text, true);

    // A placa voltou para a rede anterior; atualiza o que ela informa.
    send(command(QStringLiteral("status")));
}

// ── Auxiliares ─────────────────────────────────────────────────────────────
QVariantMap BoardControl::deviceEntry(const QString &key, const QString &bleName) const
{
    const BoardStatus status = m_status.value(key);

    QVariantMap entry;
    entry.insert(QStringLiteral("key"),         key);
    // O que a placa informa é mais recente que o nome visto na busca.
    entry.insert(QStringLiteral("name"),        status.name.isEmpty() ? bleName : status.name);
    entry.insert(QStringLiteral("statusKnown"), status.known);
    entry.insert(QStringLiteral("deviceId"),    status.deviceId);
    // Para anotar e conectar outro celular que não ache a placa na busca.
    entry.insert(QStringLiteral("bleAddress"),  status.bleAddress.isEmpty()
                                                    ? BleSensorClient::normalizeAddress(key)
                                                    : status.bleAddress);
    entry.insert(QStringLiteral("wifi"),        status.wifi);
    entry.insert(QStringLiteral("ssid"),        status.ssid);
    entry.insert(QStringLiteral("ip"),          status.ip);
    entry.insert(QStringLiteral("savedSsid"),   status.savedSsid);
    entry.insert(QStringLiteral("cloud"),       status.cloud);
    entry.insert(QStringLiteral("interval"),    status.interval);
    // Firmware: a versão da placa e se há uma mais nova publicada. Uma placa
    // sem área de atualização (gravada com o esquema antigo, ou firmware
    // anterior à 2.0.0) só atualiza pelo USB.
    const bool newer = status.known && m_firmware->isNewerThan(status.firmware);
    entry.insert(QStringLiteral("firmware"),         status.firmware);
    entry.insert(QStringLiteral("latestFirmware"),   m_firmware->latestVersion());
    entry.insert(QStringLiteral("firmwareUpdate"),   newer && status.otaMax > 0);
    entry.insert(QStringLiteral("firmwareNeedsUsb"), newer && status.otaMax <= 0);
    entry.insert(QStringLiteral("selected"),    key == m_selectedKey);
    return entry;
}

bool BoardControl::send(const QJsonObject &command)
{
    if (m_selectedKey.isEmpty() || !m_ble->sendCommand(m_selectedKey, command)) {
        setMessage(QStringLiteral("Conecte-se a uma placa por Bluetooth primeiro."), true);
        return false;
    }
    return true;
}

void BoardControl::startOperation(Operation operation, int timeoutMs)
{
    m_operation = operation;
    m_timeout.start(timeoutMs);
    emit busyChanged();
}

void BoardControl::finishOperation()
{
    m_timeout.stop();
    if (m_operation == Operation::None) {
        return;
    }
    if (m_operation == Operation::Firmware) {
        m_ble->cancelFirmwareTransfer(m_firmwareKey);
        m_firmwareKey.clear();
        m_firmwareProgress = 0.0;
        m_firmwareStage.clear();
        emit firmwareChanged();
    }
    m_operation = Operation::None;
    emit busyChanged();
}

void BoardControl::setMessage(const QString &message, bool isError)
{
    if (m_message == message && m_messageIsError == isError) {
        return;
    }
    m_message        = message;
    m_messageIsError = isError;
    emit messageChanged();
}

// ── Atualização do firmware ────────────────────────────────────────────────
bool BoardControl::isOwner(const QString &deviceId) const
{
    return !deviceId.isEmpty() && m_isOwner && m_isOwner(deviceId);
}

void BoardControl::updateFirmware()
{
    if (busy()) {
        return;
    }
    if (m_selectedKey.isEmpty() || !m_ble->readyDevices().contains(m_selectedKey)) {
        setMessage(QStringLiteral("Conecte-se a uma placa por Bluetooth primeiro."), true);
        return;
    }
    const BoardStatus status = m_status.value(m_selectedKey);
    if (!status.known) {
        send(command(QStringLiteral("status")));
        setMessage(QStringLiteral("A placa ainda não informou a versão dela. Espere alguns segundos e "
                                  "tente de novo."), true);
        return;
    }
    if (!isOwner(status.deviceId)) {
        setMessage(QStringLiteral("Só os donos da placa podem atualizar o firmware. Adicione a placa à "
                                  "sua conta primeiro."), true);
        return;
    }
    if (m_firmware->latestVersion().isEmpty()) {
        m_firmware->check();
        setMessage(QStringLiteral("Procurando o firmware mais recente... Tente de novo em alguns segundos."), true);
        return;
    }
    if (!m_firmware->isNewerThan(status.firmware)) {
        setMessage(QStringLiteral("A placa já está com o firmware mais recente (%1).").arg(status.firmware));
        return;
    }
    if (status.otaMax <= 0) {
        setMessage(QStringLiteral("Esta placa precisa ser gravada pelo USB uma vez (veja \"Atualizar o "
                                  "firmware\" no README). Depois disso, as próximas versões chegam pelo app."),
                   true);
        return;
    }

    m_firmwareKey = m_selectedKey;
    m_firmwareVersion = m_firmware->latestVersion();
    m_firmwareProgress = 0.0;
    m_operation = Operation::Firmware;
    emit busyChanged();
    setFirmwareStage(QStringLiteral("downloading"));
    setMessage(QStringLiteral("Baixando o firmware %1...").arg(m_firmwareVersion));
    m_firmware->download();   // onFirmwareImageReady / onFirmwareDownloadFailed
}

void BoardControl::cancelFirmwareUpdate()
{
    if (m_operation != Operation::Firmware || !canCancelFirmware()) {
        return;
    }
    const bool boardStarted = m_firmwareStage != QLatin1String("downloading");
    if (!boardStarted) {
        m_firmware->cancelDownload();
    } else {
        m_ble->sendCommand(m_firmwareKey, command(QStringLiteral("otaAbort")));
    }
    finishOperation();
    setMessage(QStringLiteral("Atualização cancelada. A placa continua com o firmware anterior."));
}

void BoardControl::setFirmwareStage(const QString &stage)
{
    m_firmwareStage = stage;
    emit firmwareChanged();
}

// tellBoard: a placa já começou a receber; avisa para ela descartar o que chegou.
void BoardControl::failFirmware(const QString &message, bool tellBoard)
{
    if (tellBoard && !m_firmwareKey.isEmpty()) {
        m_ble->cancelFirmwareTransfer(m_firmwareKey);
        m_ble->sendCommand(m_firmwareKey, command(QStringLiteral("otaAbort")));
    }
    finishOperation();
    setMessage(message, true);
}

void BoardControl::onFirmwareImageReady()
{
    if (m_operation != Operation::Firmware || m_firmwareStage != QLatin1String("downloading")) {
        return;
    }
    // A versão publicada mudou enquanto baixava: instala a que foi baixada.
    m_firmwareVersion = m_firmware->imageVersion();
    const QByteArray image = m_firmware->image();
    const BoardStatus status = m_status.value(m_firmwareKey);
    if (image.size() > status.otaMax) {
        failFirmware(QStringLiteral("O firmware %1 (%2 KB) não cabe na área de atualização da placa (%3 KB). "
                                    "Grave-o pelo USB.")
                         .arg(m_firmwareVersion).arg(image.size() / 1024).arg(status.otaMax / 1024), false);
        return;
    }

    QJsonObject begin = command(QStringLiteral("otaBegin"));
    begin.insert(QStringLiteral("size"),    qint64(image.size()));
    begin.insert(QStringLiteral("md5"),     QString::fromLatin1(m_firmware->imageMd5Hex()));
    begin.insert(QStringLiteral("version"), m_firmwareVersion);
    if (!m_ble->sendCommand(m_firmwareKey, begin)) {
        failFirmware(QStringLiteral("A placa se desconectou. Aproxime-a e tente de novo."), false);
        return;
    }
    setFirmwareStage(QStringLiteral("starting"));
    setMessage(QStringLiteral("Preparando a placa para receber o firmware %1...").arg(m_firmwareVersion));
    m_timeout.start(otaStartTimeoutMs);
}

void BoardControl::onFirmwareDownloadFailed(const QString &message)
{
    if (m_operation == Operation::Firmware && m_firmwareStage == QLatin1String("downloading")) {
        failFirmware(message, false);
    }
}

void BoardControl::onFirmwareTransferProgress(const QString &key, qint64 sent, qint64 total)
{
    if (m_operation != Operation::Firmware || key != m_firmwareKey || total <= 0) {
        return;
    }
    m_timeout.start(otaStallTimeoutMs);   // a conexão segue andando
    const double progress = double(sent) / double(total);
    // Uma atualização da tela a cada 0,5 %, não a cada pedaço.
    if (progress - m_firmwareProgress >= 0.005 || sent == total) {
        m_firmwareProgress = progress;
        emit firmwareChanged();
    }
}

void BoardControl::onFirmwareTransferFinished(const QString &key, bool ok)
{
    if (m_operation != Operation::Firmware || key != m_firmwareKey
        || m_firmwareStage != QLatin1String("sending")) {
        return;
    }
    if (!ok) {
        // Conexão caída: onBleDevicesChanged avisa (a placa desiste sozinha).
        if (m_ble->readyDevices().contains(key)) {
            failFirmware(QStringLiteral("O envio do firmware falhou. A placa continua com o firmware "
                                        "anterior; tente de novo."), true);
        }
        return;
    }
    if (!m_ble->sendCommand(key, command(QStringLiteral("otaEnd")))) {
        failFirmware(QStringLiteral("A placa se desconectou. Aproxime-a e tente de novo."), false);
        return;
    }
    setFirmwareStage(QStringLiteral("verifying"));
    setMessage(QStringLiteral("A placa está conferindo o firmware recebido..."));
    m_timeout.start(otaVerifyTimeoutMs);
}

void BoardControl::handleOtaReply(const QString &key, const QJsonObject &message)
{
    if (m_operation != Operation::Firmware || key != m_firmwareKey) {
        return;
    }
    const QString state = message.value(QStringLiteral("state")).toString();

    if (state == QLatin1String("ready") && m_firmwareStage == QLatin1String("starting")) {
        if (!m_ble->startFirmwareTransfer(key, m_firmware->image())) {
            failFirmware(QStringLiteral("Esta placa não aceita atualização pelo Bluetooth. Grave o firmware "
                                        "pelo USB."), true);
            return;
        }
        setFirmwareStage(QStringLiteral("sending"));
        setMessage(QStringLiteral("Enviando o firmware %1. Mantenha o celular perto da placa e o app "
                                  "aberto; leva alguns minutos.").arg(m_firmwareVersion));
        m_timeout.start(otaStallTimeoutMs);
    } else if (state == QLatin1String("done") && m_firmwareStage == QLatin1String("verifying")) {
        // Gravado e conferido: a placa reinicia em seguida. A versão que ela
        // informar ao voltar confirma a troca.
        m_awaitDeviceId = m_status.value(key).deviceId;
        m_awaitVersion = m_firmwareVersion;
        setFirmwareStage(QStringLiteral("restarting"));
        setMessage(QStringLiteral("Firmware %1 gravado. A placa está reiniciando...").arg(m_firmwareVersion));
        m_timeout.start(otaRestartWaitMs);
    } else if (state == QLatin1String("failed")) {
        const QString reason = message.value(QStringLiteral("reason")).toString();
        const QString detail = message.value(QStringLiteral("detail")).toString();
        QString text;
        if (reason == QLatin1String("no_partition")) {
            text = QStringLiteral("Esta placa precisa ser gravada pelo USB uma vez (veja \"Atualizar o "
                                  "firmware\" no README). Depois disso, as próximas versões chegam pelo app.");
        } else if (reason == QLatin1String("too_big")) {
            text = QStringLiteral("O firmware novo não cabe na área de atualização da placa. Grave-o pelo USB.");
        } else if (reason == QLatin1String("busy")) {
            text = QStringLiteral("A placa já está recebendo uma atualização. Espere um minuto e tente de novo.");
        } else if (reason == QLatin1String("verify")) {
            text = QStringLiteral("A placa recusou o firmware recebido (não conferiu%1). Ela continua com o "
                                  "firmware anterior; tente de novo.")
                       .arg(detail.isEmpty() ? QString() : QString(QStringLiteral(": ") + detail));
        } else if (reason == QLatin1String("write") || reason == QLatin1String("begin")) {
            text = QStringLiteral("A placa não conseguiu gravar o firmware%1. Ela continua com o firmware "
                                  "anterior.")
                       .arg(detail.isEmpty() ? QString() : QString(QStringLiteral(" (") + detail + QLatin1Char(')')));
        } else {
            text = QStringLiteral("A atualização foi interrompida. A placa continua com o firmware anterior; "
                                  "tente de novo.");
        }
        // A placa já descartou o que recebeu: não precisa de otaAbort.
        m_ble->cancelFirmwareTransfer(key);
        failFirmware(text, false);
    }
}

void BoardControl::handleFirmwareTimeout()
{
    if (m_firmwareStage == QLatin1String("restarting")) {
        // A placa demorou a desconectar; a troca já foi feita.
        const QString version = m_firmwareVersion;
        finishOperation();
        setMessage(QStringLiteral("A placa está reiniciando com o firmware %1. Ela volta a se conectar em "
                                  "alguns segundos.").arg(version));
        QTimer::singleShot(rescanAfterRestartMs, m_ble, &BleSensorClient::scanNow);
        return;
    }
    failFirmware(QStringLiteral("A placa parou de responder durante a atualização. Ela continua com o "
                                "firmware anterior; aproxime o celular dela e tente de novo."),
                 m_firmwareStage != QLatin1String("downloading"));
}

// A placa atualizada voltou: a versão informada diz se o firmware novo
// pegou ou se a placa voltou para o anterior (o novo não iniciou direito).
void BoardControl::checkUpdatedFirmware(const BoardStatus &status)
{
    if (m_awaitDeviceId.isEmpty() || status.deviceId != m_awaitDeviceId) {
        return;
    }
    const QString expected = m_awaitVersion;
    m_awaitDeviceId.clear();
    m_awaitVersion.clear();
    if (busy()) {
        return;
    }
    const QString name = status.name.isEmpty() ? status.deviceId : status.name;
    if (status.firmware == expected) {
        setMessage(QStringLiteral("Pronto: \"%1\" está com o firmware %2.").arg(name, expected));
    } else {
        setMessage(QStringLiteral("\"%1\" voltou para o firmware %2: a versão %3 não iniciou direito na placa. "
                                  "Avise quem cuida do firmware.")
                       .arg(name, status.firmware.isEmpty() ? QStringLiteral("anterior") : status.firmware,
                            expected),
                   true);
    }
}
