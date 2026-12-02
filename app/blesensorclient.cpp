// Cliente Bluetooth LE das placas (ver blesensorclient.h).

#include "blesensorclient.h"

#include "sensorreadingstore.h"

#include <QBluetoothUuid>
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonDocument>
#include <QLowEnergyCharacteristic>
#include <QLowEnergyConnectionParameters>
#include <QLowEnergyDescriptor>
#include <QPermissions>
#include <QStringList>

#ifdef Q_OS_ANDROID
#include <QtCore/qcoreapplication_platform.h>
#endif

namespace {

// Nordic UART Service, mesmos UUIDs do firmware da ESP32.
const QBluetoothUuid nusServiceUuid(QStringLiteral("6E400001-B5A3-F393-E0A9-E50E24DCCA9E"));
const QBluetoothUuid nusTxUuid(QStringLiteral("6E400003-B5A3-F393-E0A9-E50E24DCCA9E")); // ESP32 -> app
const QBluetoothUuid nusRxUuid(QStringLiteral("6E400002-B5A3-F393-E0A9-E50E24DCCA9E")); // app -> ESP32
// Firmware novo, em pedaços binários (firmware 2.0.0 em diante).
const QBluetoothUuid otaUuid(QStringLiteral("6E400010-B5A3-F393-E0A9-E50E24DCCA9E"));

constexpr auto deviceNamePrefix = "Colmeia-";

constexpr int scanTimeoutMs   = 10000;
constexpr int rescanDelayMs   = 30000;  // procura placas novas / perdidas de tempos em tempos
constexpr int maxLineBytes    = 4096;   // proteção contra um fluxo sem '\n' (a lista de redes Wi-Fi tem ~1 KB)
constexpr int minChunkBytes   = 20;     // carga ATT com o MTU padrão de 23
constexpr int maxChunkBytes   = 180;
constexpr int maxFirmwareChunkBytes = 509;   // maior carga de uma escrita com o MTU máximo (512)

// Endereços das placas conectadas direto, separados por vírgula (sync_state).
constexpr auto directAddressesKey = "ble_direct_addresses";

} // namespace

BleSensorClient::BleSensorClient(SensorReadingStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    m_rescanTimer.setSingleShot(true);
    m_rescanTimer.setInterval(rescanDelayMs);
    connect(&m_rescanTimer, &QTimer::timeout, this, &BleSensorClient::startScan);
}

BleSensorClient::~BleSensorClient()
{
    // O dono pode já estar sendo destruído; não chamar de volta.
    blockSignals(true);
    stop();
}

void BleSensorClient::start()
{
    m_stopped = false;
    m_directAddresses = m_store->syncValue(QString::fromLatin1(directAddressesKey))
                            .split(QLatin1Char(','), Qt::SkipEmptyParts);
    emit directAddressesChanged();
    requestPermissionThenScan();
}

void BleSensorClient::stop()
{
    m_stopped = true;
    m_rescanTimer.stop();
    if (m_agent) {
        m_agent->stop();
    }
    for (const QString &key : m_connections.keys()) {
        dropConnection(key);
    }
    if (!m_nearby.isEmpty()) {
        m_nearby.clear();
        emit nearbyDevicesChanged();
    }
}

// Procura agora, sem esperar a próxima busca periódica (ex.: "Procurar de novo").
void BleSensorClient::scanNow()
{
    m_rescanTimer.stop();
    requestPermissionThenScan();
}

QMap<QString, QString> BleSensorClient::readyDevices() const
{
    QMap<QString, QString> devices;
    for (auto it = m_connections.cbegin(); it != m_connections.cend(); ++it) {
        if (it->ready) {
            devices.insert(it.key(), it->info.name());
        }
    }
    return devices;
}

// Enfileira uma linha JSON para o RX da placa, dividida para caber no MTU.
bool BleSensorClient::sendCommand(const QString &key, const QJsonObject &command)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end() || !it->ready) {
        return false;
    }

    const QByteArray line = QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n';
    const int chunkSize = qBound(minChunkBytes, it->controller->mtu() - 3, maxChunkBytes);
    for (qsizetype i = 0; i < line.size(); i += chunkSize) {
        it->writeQueue.append(line.mid(i, chunkSize));
    }

    pumpWrites(key);
    return true;
}

// Uma escrita por vez, para os pedaços chegarem em ordem em qualquer plataforma.
void BleSensorClient::pumpWrites(const QString &key)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end() || it->writing || it->writeQueue.isEmpty() || !it->service) {
        return;
    }

    const QLowEnergyCharacteristic rx = it->service->characteristic(nusRxUuid);
    if (!rx.isValid()) {
        it->writeQueue.clear();
        return;
    }

    it->writing = true;
    it->service->writeCharacteristic(rx, it->writeQueue.takeFirst(),
                                     QLowEnergyService::WriteWithResponse);
}

// ── Firmware novo para a placa ─────────────────────────────────────────────
bool BleSensorClient::startFirmwareTransfer(const QString &key, const QByteArray &image)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end() || !it->ready || !it->service || image.isEmpty()
        || !it->service->characteristic(otaUuid).isValid()) {
        return false;
    }
    it->firmware = image;
    it->firmwareSent = 0;
    it->firmwareInFlight = 0;
#ifdef Q_OS_ANDROID
    // Intervalo de conexão curto (7,5 a 15 ms): a transferência fica várias
    // vezes mais rápida. Os outros sistemas não deixam o app pedir isso.
    QLowEnergyConnectionParameters parameters;
    parameters.setIntervalRange(7.5, 15);
    parameters.setLatency(0);
    parameters.setSupervisionTimeout(4000);
    it->controller->requestConnectionUpdate(parameters);
#endif
    pumpFirmware(key);
    return true;
}

void BleSensorClient::cancelFirmwareTransfer(const QString &key)
{
    auto it = m_connections.find(key);
    if (it != m_connections.end()) {
        // Um pedaço já enviado ainda pode ser confirmado; sem firmware, a
        // confirmação é ignorada.
        it->firmware.clear();
        it->firmwareSent = 0;
    }
}

// Um pedaço por vez, cada um com resposta: a placa grava o pedaço na flash
// antes de confirmar, e o próximo só sai depois disso.
void BleSensorClient::pumpFirmware(const QString &key)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end() || it->firmware.isEmpty() || it->firmwareInFlight > 0 || !it->service) {
        return;
    }
    if (it->firmwareSent >= it->firmware.size()) {
        it->firmware.clear();
        emit firmwareTransferFinished(key, true);
        return;
    }
    const QLowEnergyCharacteristic characteristic = it->service->characteristic(otaUuid);
    if (!characteristic.isValid()) {
        failFirmwareTransfer(key);
        return;
    }
    const int chunkSize = qBound(minChunkBytes, it->controller->mtu() - 3, maxFirmwareChunkBytes);
    const QByteArray chunk = it->firmware.mid(it->firmwareSent, chunkSize);
    it->firmwareInFlight = chunk.size();
    it->service->writeCharacteristic(characteristic, chunk, QLowEnergyService::WriteWithResponse);
}

void BleSensorClient::failFirmwareTransfer(const QString &key)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end() || it->firmware.isEmpty()) {
        return;
    }
    it->firmware.clear();
    it->firmwareSent = 0;
    it->firmwareInFlight = 0;
    emit firmwareTransferFinished(key, false);
}

// ── Conexão direta pelo endereço ───────────────────────────────────────────
// O Android conecta a um endereço que nunca apareceu na busca supondo que
// ele é público, como o da ESP32 (o firmware fixa o endereço público).
bool BleSensorClient::supportsDirectConnect()
{
#ifdef Q_OS_DARWIN
    return false;
#else
    return true;
#endif
}

// Aceita "a4:cf:12:34:56:7a", "A4-CF-12-34-56-7A" ou "A4CF1234567A" e
// devolve "A4:CF:12:34:56:7A" (o formato da chave das conexões); "" se não
// é um endereço.
QString BleSensorClient::normalizeAddress(const QString &text)
{
    QString hex;
    for (const QChar c : text) {
        if (c.isDigit() || (c.toUpper() >= QLatin1Char('A') && c.toUpper() <= QLatin1Char('F'))) {
            hex.append(c.toUpper());
        } else if (c != QLatin1Char(':') && c != QLatin1Char('-') && !c.isSpace()) {
            return {};
        }
    }
    if (hex.size() != 12) {
        return {};
    }

    QStringList bytes;
    for (int i = 0; i < 12; i += 2) {
        bytes.append(hex.mid(i, 2));
    }
    const QBluetoothAddress address(bytes.join(QLatin1Char(':')));
    return address.isNull() ? QString() : address.toString();
}

QString BleSensorClient::addDirectAddress(const QString &text)
{
    const QString address = normalizeAddress(text);
    if (address.isEmpty() || !supportsDirectConnect()) {
        return {};
    }
    if (!m_directAddresses.contains(address)) {
        m_directAddresses.append(address);
        saveDirectAddresses();
        emit directAddressesChanged();
    }
    connectDirect(address);
    return address;
}

// Para de procurar a placa pelo endereço. Uma conexão já aberta continua.
void BleSensorClient::removeDirectAddress(const QString &address)
{
    if (!m_directAddresses.removeOne(address)) {
        return;
    }
    saveDirectAddresses();
    emit directAddressesChanged();

    auto it = m_connections.find(address);
    if (it != m_connections.end() && !it->linked) {
        dropConnection(address);
    }
}

void BleSensorClient::saveDirectAddresses()
{
    QString errorMessage;
    if (!m_store->setSyncValue(QString::fromLatin1(directAddressesKey),
                               m_directAddresses.join(QLatin1Char(',')), &errorMessage)) {
        setStatus(QStringLiteral("BLE: could not save board addresses - %1").arg(errorMessage));
    }
}

// A cada busca, tenta de novo as placas guardadas que não estão conectadas.
void BleSensorClient::connectDirectAddresses()
{
    for (const QString &address : std::as_const(m_directAddresses)) {
        connectDirect(address);
    }
}

void BleSensorClient::connectDirect(const QString &address)
{
    if (m_stopped || m_connections.contains(address)) {
        return;
    }
    // Escolhido na lista de aparelhos por perto: usa o que a busca viu.
    // Senão, sem o nome do anúncio: até a placa responder ao "status",
    // aparece o endereço.
    const auto seen = m_nearby.constFind(address);
    QBluetoothDeviceInfo info = seen != m_nearby.cend()
                                    ? seen->info
                                    : QBluetoothDeviceInfo(QBluetoothAddress(address), address, 0);
    if (info.name().isEmpty()) {
        info.setName(address);
    }
    info.setCoreConfigurations(QBluetoothDeviceInfo::LowEnergyCoreConfiguration);
    connectToDevice(info);
}

// ── Permissões ─────────────────────────────────────────────────────────────
// Android 12+ pede BLUETOOTH_SCAN/CONNECT em tempo de execução; versões
// anteriores pedem localização precisa para procurar dispositivos.
void BleSensorClient::requestPermissionThenScan()
{
    if (m_stopped) {
        return;
    }

#if QT_CONFIG(permissions)
    QBluetoothPermission bluetooth;
    bluetooth.setCommunicationModes(QBluetoothPermission::Access);
    switch (qApp->checkPermission(bluetooth)) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(bluetooth, this, [this](const QPermission &permission) {
            if (permission.status() == Qt::PermissionStatus::Granted) {
                requestPermissionThenScan();
            } else {
                setStatus(QStringLiteral("BLE: Bluetooth permission denied"));
                setState(State::NoPermission);
            }
        });
        return;
    case Qt::PermissionStatus::Denied:
        setStatus(QStringLiteral("BLE: Bluetooth permission denied"));
        setState(State::NoPermission);
        return;
    case Qt::PermissionStatus::Granted:
        break;
    }

#ifdef Q_OS_ANDROID
    if (QNativeInterface::QAndroidApplication::sdkVersion() < 31) {
        QLocationPermission location;
        location.setAccuracy(QLocationPermission::Precise);
        switch (qApp->checkPermission(location)) {
        case Qt::PermissionStatus::Undetermined:
            qApp->requestPermission(location, this, [this](const QPermission &permission) {
                if (permission.status() == Qt::PermissionStatus::Granted) {
                    requestPermissionThenScan();
                } else {
                    setStatus(QStringLiteral("BLE: location permission denied (needed to scan)"));
                    setState(State::NoPermission);
                }
            });
            return;
        case Qt::PermissionStatus::Denied:
            setStatus(QStringLiteral("BLE: location permission denied (needed to scan)"));
            setState(State::NoPermission);
            return;
        case Qt::PermissionStatus::Granted:
            break;
        }
    }
#endif
#endif

    startScan();
}

// ── Busca de placas ────────────────────────────────────────────────────────
void BleSensorClient::startScan()
{
    if (m_stopped) {
        return;
    }

    if (!m_agent) {
        m_agent = new QBluetoothDeviceDiscoveryAgent(this);
        m_agent->setLowEnergyDiscoveryTimeout(scanTimeoutMs);
        connect(m_agent, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered,
                this, &BleSensorClient::onDeviceDiscovered);
        connect(m_agent, &QBluetoothDeviceDiscoveryAgent::finished,
                this, &BleSensorClient::onScanFinished);
        connect(m_agent, &QBluetoothDeviceDiscoveryAgent::errorOccurred,
                this, &BleSensorClient::onScanError);
        // O Android avisa por aqui quando vê de novo um aparelho (sinal novo).
        connect(m_agent, &QBluetoothDeviceDiscoveryAgent::deviceUpdated, this,
                [this](const QBluetoothDeviceInfo &info) { rememberNearby(info); });
    }

    // As placas guardadas não dependem da busca (ver connectDirect()).
    connectDirectAddresses();

    if (m_agent->isActive()) {
        return;
    }

    for (Seen &seen : m_nearby) {
        seen.thisScan = false;
    }

    if (connectedCount() == 0) {
        setStatus(QStringLiteral("BLE: scanning for sensors..."));
        setState(State::Scanning);
    }
    m_agent->start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
}

void BleSensorClient::onDeviceDiscovered(const QBluetoothDeviceInfo &info)
{
    rememberNearby(info);
    if (!isSensorDevice(info) || m_connections.contains(deviceKey(info))) {
        return;
    }
    connectToDevice(info);
}

// Guarda qualquer aparelho BLE na lista de "por perto". O nome pode chegar
// numa visão e faltar na seguinte (anúncio x resposta ao scan): fica o último
// conhecido.
void BleSensorClient::rememberNearby(const QBluetoothDeviceInfo &info)
{
    if (!(info.coreConfigurations() & QBluetoothDeviceInfo::LowEnergyCoreConfiguration)) {
        return;
    }
    const QString key = deviceKey(info);
    Seen &seen = m_nearby[key];
    const QString knownName = seen.info.name();
    const QList<QBluetoothUuid> knownUuids = seen.info.serviceUuids();
    seen.info = info;
    seen.thisScan = true;
    if (info.name().isEmpty()) {
        seen.info.setName(knownName);
    }
    if (info.serviceUuids().isEmpty()) {
        seen.info.setServiceUuids(knownUuids);
    }
    emit nearbyDevicesChanged();
}

QList<BleSensorClient::NearbyDevice> BleSensorClient::nearbyDevices() const
{
    QList<NearbyDevice> devices;
    for (auto it = m_nearby.cbegin(); it != m_nearby.cend(); ++it) {
        NearbyDevice device;
        device.address = it.key();
        device.name    = it->info.name();
        device.rssi    = it->info.rssi();
        device.isBoard = isSensorDevice(it->info);
        devices.append(device);
    }
    return devices;
}

void BleSensorClient::onScanFinished()
{
    // Sai da lista quem não apareceu nesta busca inteira.
    bool removed = false;
    for (auto it = m_nearby.begin(); it != m_nearby.end();) {
        if (it->thisScan) {
            ++it;
        } else {
            it = m_nearby.erase(it);
            removed = true;
        }
    }
    if (removed) {
        emit nearbyDevicesChanged();
    }

    // Conexões diretas ainda tentando não contam como placa encontrada.
    if (connectedCount() == 0) {
        setStatus(QStringLiteral("BLE: no sensor found. Retrying in %1s...")
                      .arg(rescanDelayMs / 1000));
        setState(State::NotFound);
    }
    scheduleRescan();
}

void BleSensorClient::onScanError(QBluetoothDeviceDiscoveryAgent::Error error)
{
    switch (error) {
    case QBluetoothDeviceDiscoveryAgent::PoweredOffError:
        setStatus(QStringLiteral("BLE: Bluetooth is turned off"));
        setState(State::BluetoothOff);
        break;
    case QBluetoothDeviceDiscoveryAgent::MissingPermissionsError:
        setStatus(QStringLiteral("BLE: missing Bluetooth permission"));
        setState(State::NoPermission);
        break;
    case QBluetoothDeviceDiscoveryAgent::LocationServiceTurnedOffError:
        setStatus(QStringLiteral("BLE: turn on Location to scan for sensors"));
        setState(State::LocationOff);
        break;
    default:
        setStatus(QStringLiteral("BLE: scan error - %1").arg(m_agent->errorString()));
        if (m_connections.isEmpty()) {
            setState(State::Error);
        }
        break;
    }
    scheduleRescan();
}

void BleSensorClient::scheduleRescan()
{
    if (!m_stopped && !m_rescanTimer.isActive()) {
        m_rescanTimer.start();
    }
}

// ── Conexão com cada placa ─────────────────────────────────────────────────
void BleSensorClient::connectToDevice(const QBluetoothDeviceInfo &info)
{
    const QString key = deviceKey(info);
    setStatus(QStringLiteral("BLE: connecting to %1...").arg(info.name()));

    auto *controller = QLowEnergyController::createCentral(info, this);

    Connection connection;
    connection.info = info;
    connection.controller = controller;
    m_connections.insert(key, connection);

    connect(controller, &QLowEnergyController::connected, this, [this, key, controller]() {
        // Conexão direta: o nome que o sistema conhece, se houver, no lugar do endereço.
        auto it = m_connections.find(key);
        if (it != m_connections.end() && it->info.name() == key && !controller->remoteName().isEmpty()) {
            it->info.setName(controller->remoteName());
        }
        controller->discoverServices();
    });
    connect(controller, &QLowEnergyController::discoveryFinished, this, [this, key]() {
        setupService(key);
    });
    connect(controller, &QLowEnergyController::disconnected, this, [this, key, info]() {
        setStatus(QStringLiteral("BLE: %1 disconnected").arg(info.name()));
        dropConnection(key);
        scheduleRescan();
    });
    connect(controller, &QLowEnergyController::errorOccurred, this,
            [this, key, info, controller](QLowEnergyController::Error) {
        setStatus(QStringLiteral("BLE: %1 - %2").arg(info.name(), controller->errorString()));
        dropConnection(key);
        emit connectionFailed(key);
        scheduleRescan();
    });

    controller->connectToDevice();
}

void BleSensorClient::setupService(const QString &key)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end()) {
        return;
    }

    QLowEnergyController *controller = it->controller;
    QLowEnergyService *service = controller->createServiceObject(nusServiceUuid, controller);
    if (!service) {
        // Não é uma placa (ex.: escolhido errado na lista de aparelhos por
        // perto): esquece o endereço para não conectar de novo a cada busca.
        setStatus(QStringLiteral("BLE: %1 has no UART service").arg(it->info.name()));
        if (m_directAddresses.removeOne(key)) {
            saveDirectAddresses();
            emit directAddressesChanged();
        }
        dropConnection(key);
        emit notABoard(key);
        return;
    }
    it->service = service;

    connect(service, &QLowEnergyService::stateChanged, this,
            [this, service, key](QLowEnergyService::ServiceState state) {
        if (state != QLowEnergyService::RemoteServiceDiscovered) {
            return;
        }

        const QLowEnergyCharacteristic tx = service->characteristic(nusTxUuid);
        const QLowEnergyDescriptor cccd = tx.isValid() ? tx.clientCharacteristicConfiguration()
                                                       : QLowEnergyDescriptor();
        if (!cccd.isValid()) {
            setStatus(QStringLiteral("BLE: sensor TX characteristic not found"));
            return;
        }

        // Liga as notificações: cada leitura chega em characteristicChanged.
        service->writeDescriptor(cccd, QLowEnergyCharacteristic::CCCDEnableNotification);

        auto it = m_connections.find(key);
        if (it != m_connections.end()) {
            it->linked = true;
        }

        // Firmwares antigos não têm RX gravável: leituras funcionam, comandos não.
        if (it != m_connections.end() && service->characteristic(nusRxUuid).isValid()) {
            it->ready = true;
            // Passa o relógio do celular para a placa, para ela datar as
            // leituras mesmo sem internet (NTP). Depois pede o que ficou no
            // SD: sem Wi-Fi, a placa manda os registros por aqui (com a
            // hora já acertada, os registros deste boot saem datados).
            sendCommand(key, QJsonObject{
                {QStringLiteral("cmd"), QStringLiteral("time")},
                {QStringLiteral("ts"),  QDateTime::currentSecsSinceEpoch()},
            });
            sendCommand(key, QJsonObject{{QStringLiteral("cmd"), QStringLiteral("dump")}});
            emit devicesChanged();
        }
        updateConnectedStatus();
    });

    connect(service, &QLowEnergyService::characteristicWritten, this,
            [this, key](const QLowEnergyCharacteristic &characteristic, const QByteArray &) {
        auto it = m_connections.find(key);
        if (it == m_connections.end()) {
            return;
        }
        if (characteristic.uuid() == nusRxUuid) {
            it->writing = false;
            pumpWrites(key);
        } else if (characteristic.uuid() == otaUuid) {
            const qint64 written = it->firmwareInFlight;
            it->firmwareInFlight = 0;
            if (it->firmware.isEmpty()) {
                return;   // transferência cancelada
            }
            it->firmwareSent += written;
            const qint64 sent = it->firmwareSent;
            const qint64 total = it->firmware.size();
            emit firmwareTransferProgress(key, sent, total);
            pumpFirmware(key);   // o emit pode ter cancelado: pumpFirmware confere de novo
        }
    });

    connect(service, &QLowEnergyService::errorOccurred, this,
            [this, key](QLowEnergyService::ServiceError error) {
        auto it = m_connections.find(key);
        if (it == m_connections.end() || error != QLowEnergyService::CharacteristicWriteError) {
            return;
        }
        // O erro não diz qual escrita falhou: com um pedaço do firmware no
        // ar, é ele (os comandos ficam parados durante a atualização).
        if (it->firmwareInFlight > 0) {
            setStatus(QStringLiteral("BLE: failed to send firmware to %1").arg(it->info.name()));
            failFirmwareTransfer(key);
            return;
        }
        // Descarta o resto do comando; o tempo limite de quem pediu avisa a falha.
        it->writeQueue.clear();
        it->writing = false;
        setStatus(QStringLiteral("BLE: failed to send command to %1").arg(it->info.name()));
    });

    connect(service, &QLowEnergyService::characteristicChanged, this,
            [this, key](const QLowEnergyCharacteristic &characteristic, const QByteArray &value) {
        if (characteristic.uuid() == nusTxUuid) {
            handleNotification(key, value);
        }
    });

    service->discoverDetails();
}

// O firmware divide cada linha JSON em notificações de 20 bytes; aqui elas
// são remontadas e cada linha completa vira uma mensagem.
void BleSensorClient::handleNotification(const QString &key, const QByteArray &chunk)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end()) {
        return;
    }

    it->buffer.append(chunk);

    qsizetype newline;
    while ((newline = it->buffer.indexOf('\n')) >= 0) {
        const QByteArray line = it->buffer.left(newline).trimmed();
        it->buffer.remove(0, newline + 1);
        if (!line.isEmpty()) {
            // Respostas a comandos têm "type"; leituras não.
            const QJsonDocument document = QJsonDocument::fromJson(line);
            if (document.isObject() && document.object().contains(QLatin1String("type"))) {
                emit controlMessageReceived(key, document.object());
            } else {
                emit rawMessageReceived(key, line);
            }
            // O emit pode reentrar aqui; o iterador deixa de ser confiável.
            it = m_connections.find(key);
            if (it == m_connections.end()) {
                return;
            }
        }
    }

    if (it->buffer.size() > maxLineBytes) {
        it->buffer.clear();
    }
}

void BleSensorClient::dropConnection(const QString &key)
{
    auto it = m_connections.find(key);
    if (it == m_connections.end()) {
        return;
    }

    QLowEnergyController *controller = it->controller;
    const bool wasReady = it->ready;
    const bool wasSendingFirmware = !it->firmware.isEmpty();
    m_connections.erase(it);

    controller->disconnect(this);
    if (QLowEnergyService *service = controller->findChild<QLowEnergyService *>()) {
        service->disconnect(this);
    }
    controller->disconnectFromDevice();
    controller->deleteLater();   // apaga também o serviço (objeto filho)

    updateConnectedStatus();
    if (wasSendingFirmware) {
        emit firmwareTransferFinished(key, false);
    }
    if (wasReady) {
        emit devicesChanged();
    }
}

// ── Auxiliares ─────────────────────────────────────────────────────────────
void BleSensorClient::updateConnectedStatus()
{
    if (m_connections.isEmpty()) {
        // Há uma nova busca agendada; até lá, nenhuma placa por perto.
        setState(m_state == State::Connected ? State::NotFound : m_state);
        emit stateChanged();   // connectedCount() mudou
        return;
    }
    if (connectedCount() > 0) {
        setState(State::Connected);
    }
    emit stateChanged();       // connectedCount() pode ter mudado

    QStringList names;
    for (const Connection &c : std::as_const(m_connections)) {
        if (c.linked) {
            names.append(c.info.name());
        }
    }
    if (names.isEmpty()) {
        return;   // só conexões ainda abrindo
    }
    setStatus(QStringLiteral("BLE: connected to %1").arg(names.join(QStringLiteral(", "))));
}

void BleSensorClient::setStatus(const QString &status)
{
    emit statusChanged(status);
}

void BleSensorClient::setState(State state)
{
    if (m_state == state) {
        return;
    }
    m_state = state;
    emit stateChanged();
}

int BleSensorClient::connectedCount() const
{
    int count = 0;
    for (const Connection &c : m_connections) {
        count += c.linked ? 1 : 0;
    }
    return count;
}

bool BleSensorClient::isSensorDevice(const QBluetoothDeviceInfo &info)
{
    if (!(info.coreConfigurations() & QBluetoothDeviceInfo::LowEnergyCoreConfiguration)) {
        return false;
    }
    return info.serviceUuids().contains(nusServiceUuid)
           || info.name().startsWith(QLatin1String(deviceNamePrefix));
}

// macOS/iOS escondem o endereço MAC e mostram um UUID por computador.
QString BleSensorClient::deviceKey(const QBluetoothDeviceInfo &info)
{
    return info.address().isNull() ? info.deviceUuid().toString() : info.address().toString();
}
