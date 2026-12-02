// Monitor das leituras (ver sensormonitor.h).

#include "sensormonitor.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QSet>
#include <QTimeZone>
#include <QVariantMap>

namespace {

// Guardado como texto ISO em UTC ("2026-10-14T16:20:05.000Z"); mostrado no
// fuso do aparelho como "14/10/2026 13:20:05".
QString formatRecordedAt(const QString &iso)
{
    const QDateTime dateTime = QDateTime::fromString(iso, Qt::ISODateWithMs);
    return dateTime.isValid()
               ? dateTime.toLocalTime().toString(QStringLiteral("dd/MM/yyyy HH:mm:ss"))
               : iso;
}

const QString cloudSource = QStringLiteral("CLOUD");
const QString bleSource   = QStringLiteral("BLE");

// "1 registro" / "1.234 registros" (separador de milhar brasileiro).
QString recordsText(qint64 count)
{
    return count == 1 ? QStringLiteral("1 registro")
                      : QStringLiteral("%1 registros").arg(QLocale().toString(count));
}

// "1 registro apagado" / "1.234 registros apagados".
QString deletedText(qint64 count)
{
    return count == 1 ? QStringLiteral("1 registro apagado")
                      : QStringLiteral("%1 registros apagados").arg(QLocale().toString(count));
}

// Data de corte para "mais antigos que N dias"; inválida (= sem limite) para 0.
QDateTime cleanupCutoff(int olderThanDays)
{
    return olderThanDays > 0 ? QDateTime::currentDateTimeUtc().addDays(-olderThanDays) : QDateTime();
}

} // namespace

SensorMonitor::SensorMonitor(QObject *parent)
    : QObject(parent)
    , m_account(this)
    , m_cloud(&m_store, &m_account, this)
    , m_owners(&m_account, this)
    , m_weather(&m_store, this)
#ifdef HAVE_QT_BLUETOOTH
    , m_bleClient(&m_store, this)
#endif
{
    connect(&m_cloud, &CloudSync::readingsReceived, this, &SensorMonitor::handleCloudReadings);
    connect(&m_cloud, &CloudSync::stateChanged, this, &SensorMonitor::connectionChanged);
    connect(&m_cloud, &CloudSync::logMessage, this, &SensorMonitor::logMessage);
    connect(&m_cloud, &CloudSync::remoteDeleteFinished, this, &SensorMonitor::handleRemoteDeleteFinished);
    connect(&m_cloud, &CloudSync::ownersRefreshed, this, &SensorMonitor::handleOwnersRefreshed);
    connect(&m_account, &Account::signedInChanged, this, &SensorMonitor::handleSignedInChanged);
    connect(&m_account, &Account::signedInChanged, this, &SensorMonitor::connectionChanged);
    connect(&m_account, &Account::logMessage, this, &SensorMonitor::logMessage);
    connect(&m_owners, &BoardOwners::logMessage, this, &SensorMonitor::logMessage);
    // Placa adicionada ou dono removido: confere as placas da conta na hora.
    connect(&m_owners, &BoardOwners::ownershipChanged, &m_cloud, &CloudSync::refreshOwners);
#ifdef HAVE_QT_BLUETOOTH
    connect(&m_bleClient, &BleSensorClient::statusChanged, this, &SensorMonitor::logMessage);
    connect(&m_bleClient, &BleSensorClient::rawMessageReceived, this, &SensorMonitor::handleBleMessage);
    connect(&m_bleClient, &BleSensorClient::stateChanged, this, &SensorMonitor::connectionChanged);
    connect(&m_bleClient, &BleSensorClient::controlMessageReceived, this, &SensorMonitor::handleBleControl);
    connect(&m_bleClient, &BleSensorClient::devicesChanged, this, &SensorMonitor::handleBleDevicesChanged);
#endif
}

void SensorMonitor::start(const QString &databasePath)
{
    QString errorMessage;
    if (!m_store.open(databasePath, &errorMessage)) {
        setStatus(errorMessage);
        return;
    }
    m_storeOpen = true;

    // Sem conta, o app só mostra a tela de entrada (handleSignedInChanged
    // começa o resto depois de entrar).
    if (m_account.signedIn()) {
        prepareForAccount();
    }
    loadOwnedDevices();
    loadLatestReadings();
    if (m_account.signedIn()) {
        startServices();
    }
}

void SensorMonitor::startServices()
{
    if (m_servicesStarted) {
        m_cloud.start();
        return;
    }
    m_servicesStarted = true;
    m_cloud.start();
    m_weather.start();
#ifdef HAVE_QT_BLUETOOTH
    m_bleClient.start();
#endif
}

// ── Conta ──────────────────────────────────────────────────────────────────
namespace {
constexpr auto accountKey = "account_user_id";
}

void SensorMonitor::handleSignedInChanged()
{
    if (!m_storeOpen) {
        return;   // start() cuida disso
    }
    if (m_account.signedIn()) {
        prepareForAccount();
        loadOwnedDevices();
        m_devices.clear();
        m_ranges.clear();
        loadLatestReadings();
        emit devicesChanged();
        startServices();
        return;
    }

    // Saiu da conta: para de sincronizar e apaga o que veio da nuvem (num
    // computador compartilhado, o próximo a usar não vê os dados). O
    // Bluetooth continua guardando registros, que sobem na próxima conta.
    m_cloud.stop();
    forgetCloudData();
    QString errorMessage;
    if (!m_store.setSyncValue(QString::fromLatin1(accountKey), QString(), &errorMessage)) {
        setStatus(errorMessage);
    }
}

void SensorMonitor::prepareForAccount()
{
    const QString userId = m_account.userId();
    if (m_store.syncValue(QString::fromLatin1(accountKey)) == userId) {
        return;
    }
    // Outra conta (ou a primeira, vindo de uma versão sem contas, em que todo
    // aparelho baixava todas as placas): recomeça do zero.
    m_cloud.stop();
    forgetCloudData();
    QString errorMessage;
    if (!m_store.setSyncValue(QString::fromLatin1(accountKey), userId, &errorMessage)) {
        setStatus(errorMessage);
    }
}

void SensorMonitor::forgetCloudData()
{
    QString errorMessage;
    int deleted = 0;
    if (!m_store.deleteSyncedReadings(QString(), false, &deleted, &errorMessage)) {
        setStatus(errorMessage);
    }
    m_cloud.resetSyncState();
    m_owned.clear();
    m_devices.clear();
    m_ranges.clear();
    m_deviceSources.clear();
    loadLatestReadings();
    emit devicesChanged();
}

void SensorMonitor::loadOwnedDevices()
{
    QList<SensorReadingStore::OwnedDevice> owned;
    QString errorMessage;
    if (!m_store.ownedDevices(&owned, &errorMessage)) {
        setStatus(errorMessage);
        return;
    }
    m_owned.clear();
    for (const SensorReadingStore::OwnedDevice &device : std::as_const(owned)) {
        m_owned.insert(device.deviceId);
    }
}

// A lista de placas da conta foi conferida no Supabase.
void SensorMonitor::handleOwnersRefreshed(const QStringList &added, const QStringList &removed)
{
    loadOwnedDevices();

    // Registros já enviados de placas que não são da conta (saíram dela, ou
    // placas por perto cujos registros este aparelho só repassou) não ficam aqui.
    int deleted = 0;
    QString errorMessage;
    if (!m_store.deleteSyncedReadings(QString(), true, &deleted, &errorMessage)) {
        setStatus(errorMessage);
    }

    if (added.isEmpty() && removed.isEmpty() && deleted == 0) {
        return;
    }
    for (const QString &deviceId : removed) {
        if (!isNearby(deviceId)) {
            m_devices.remove(deviceId);
            m_deviceSources.remove(deviceId);
        }
        m_ranges.remove(deviceId);
    }
    for (const QString &deviceId : added) {
        showLatestOf(deviceId, QString());   // o que já estava aqui (ex.: recebido por Bluetooth)
    }
    emit devicesChanged();
}

bool SensorMonitor::isNearby(const QString &deviceId) const
{
    for (const QString &id : m_bleDevices) {
        if (id == deviceId) {
            return true;
        }
    }
    return false;
}

bool SensorMonitor::isVisible(const QString &deviceId) const
{
    return m_owned.contains(deviceId) || isNearby(deviceId);
}

bool SensorMonitor::cloudConnected() const
{
    return m_cloud.isOnline() && !m_cloud.hasServerError();
}

QString SensorMonitor::cloudStatusText() const
{
    if (!CloudSync::isConfigured()) {
        return QStringLiteral("Nuvem não configurada");
    }
    if (!m_account.signedIn()) {
        return QStringLiteral("Entre na sua conta para sincronizar");
    }

    const int pending = m_cloud.pendingCount();
    const int rejected = m_cloud.rejectedCount();

    if (!m_cloud.isOnline()) {
        return pending > 0
                   ? QStringLiteral("Sem conexão com a nuvem - %1 guardado(s) para enviar").arg(recordsText(pending))
                   : QStringLiteral("Sem conexão com a nuvem (tentando reconectar...)");
    }
    // O servidor responde, mas recusa os pedidos (chave errada, tabela faltando...).
    if (m_cloud.hasServerError()) {
        return QStringLiteral("A nuvem recusou o acesso - verifique a configuração do Supabase");
    }

    QString text = pending > 0 ? QStringLiteral("Conectado à nuvem - enviando %1").arg(recordsText(pending))
                               : QStringLiteral("Conectado à nuvem");
    if (rejected > 0) {
        text += QStringLiteral(" (%1 recusado(s) pelo servidor)").arg(recordsText(rejected));
    }
    return text;
}

bool SensorMonitor::bleConnected() const
{
#ifdef HAVE_QT_BLUETOOTH
    return m_bleClient.connectedCount() > 0;
#else
    return false;
#endif
}

QString SensorMonitor::bleStatusText() const
{
#ifdef HAVE_QT_BLUETOOTH
    const int count = m_bleClient.connectedCount();
    if (count > 0) {
        QString text = count == 1 ? QStringLiteral("1 placa conectada por Bluetooth")
                                  : QStringLiteral("%1 placas conectadas por Bluetooth").arg(count);
        if (const int received = dumpReceivedTotal(); received > 0) {
            text += QStringLiteral(" - recebendo os registros guardados na placa (%1)")
                        .arg(QLocale().toString(received));
        }
        return text;
    }
    switch (m_bleClient.state()) {
    case BleSensorClient::State::Starting:
    case BleSensorClient::State::Scanning:
    case BleSensorClient::State::Connected:
        return QStringLiteral("Procurando placas por Bluetooth...");
    case BleSensorClient::State::NotFound:
        return QStringLiteral("Nenhuma placa por perto");
    case BleSensorClient::State::BluetoothOff:
        return QStringLiteral("Bluetooth desligado");
    case BleSensorClient::State::NoPermission:
        return QStringLiteral("Sem permissão para usar o Bluetooth");
    case BleSensorClient::State::LocationOff:
        return QStringLiteral("Ative a localização para encontrar as placas");
    case BleSensorClient::State::Error:
        break;
    }
    return QStringLiteral("Erro no Bluetooth");
#else
    return QStringLiteral("Bluetooth indisponível nesta versão");
#endif
}

// "Recebendo os registros guardados na placa (120) · Enviando 45 registros
// para a nuvem · 1 placa conectada por Bluetooth".
QString SensorMonitor::backgroundStatusText() const
{
    QStringList parts;
    if (const int received = dumpReceivedTotal(); received > 0) {
        parts << QStringLiteral("Recebendo os registros guardados na placa (%1)")
                     .arg(QLocale().toString(received));
    }

    if (CloudSync::isConfigured()) {
        const int pending = m_cloud.pendingCount();
        if (!m_account.signedIn()) {
            parts << (pending == 0 ? QStringLiteral("Entre na sua conta no BeeDuino")
                                   : QStringLiteral("%1 para enviar (entre na sua conta no BeeDuino)")
                                         .arg(recordsText(pending)));
        } else if (pending == 0) {
            parts << QStringLiteral("Tudo enviado para a nuvem");
        } else if (cloudConnected()) {
            parts << QStringLiteral("Enviando %1 para a nuvem").arg(recordsText(pending));
        } else {
            parts << QStringLiteral("%1 para enviar quando houver internet").arg(recordsText(pending));
        }
    }

#ifdef HAVE_QT_BLUETOOTH
    const int boards = m_bleClient.connectedCount();
    parts << (boards == 0 ? QStringLiteral("Nenhuma placa conectada")
              : boards == 1 ? QStringLiteral("1 placa conectada por Bluetooth")
                            : QStringLiteral("%1 placas conectadas por Bluetooth").arg(boards));
#endif
    return parts.join(QStringLiteral(" · "));
}

bool SensorMonitor::blePermissionAnswered() const
{
#ifdef HAVE_QT_BLUETOOTH
    return m_bleClient.state() != BleSensorClient::State::Starting;
#else
    return true;
#endif
}

// Uma entrada por placa, com a leitura mais recente. Usada pela lista no QML.
// owned: a placa é da conta; senão, está conectada por Bluetooth e pode ser
// adicionada.
QVariantList SensorMonitor::devices() const
{
    QVariantList list;
    for (const StoredSensorReading &r : m_devices) {
        if (!isVisible(r.deviceId)) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("owned"),      m_owned.contains(r.deviceId));
        entry.insert(QStringLiteral("deviceId"),   r.deviceId);
        entry.insert(QStringLiteral("name"),       r.deviceName.isEmpty() ? r.deviceId : r.deviceName);
        entry.insert(QStringLiteral("recordedAt"), r.recordedAt);
        entry.insert(QStringLiteral("recordedAtText"), formatRecordedAt(r.recordedAt));
        entry.insert(QStringLiteral("tempDht"),    r.tempDht);
        entry.insert(QStringLiteral("humidity"),   r.humidity);
        entry.insert(QStringLiteral("source"),     m_deviceSources.value(r.deviceId));
        const auto range = m_ranges.constFind(r.deviceId);
        if (range != m_ranges.cend()) {
            entry.insert(QStringLiteral("tempMin24h"), range->min);
            entry.insert(QStringLiteral("tempMax24h"), range->max);
        }
        list.append(entry);
    }
    return list;
}

QVariantMap SensorMonitor::deviceStats(const QString &deviceId, int rangeHours)
{
    const QDateTime since = rangeHours > 0
                                ? QDateTime::currentDateTimeUtc().addSecs(-qint64(rangeHours) * 3600)
                                : QDateTime();
    QVariantMap stats;
    QString errorMessage;
    if (!m_store.readingStats(deviceId, since, &stats, &errorMessage)) {
        setStatus(errorMessage);
        return {};
    }
    return stats;
}

QVariantMap SensorMonitor::deviceSeries(const QString &deviceId, int rangeHours, int maxPoints)
{
    const QDateTime since = rangeHours > 0
                                ? QDateTime::currentDateTimeUtc().addSecs(-qint64(rangeHours) * 3600)
                                : QDateTime();
    QVariantMap series;
    QString errorMessage;
    if (!m_store.readingSeries(deviceId, since, maxPoints, &series, &errorMessage)) {
        setStatus(errorMessage);
        return {};
    }
    return series;
}

// ── Exportação ("Exportar dados") ──────────────────────────────────────────
QVariantMap SensorMonitor::exportCsv(const QUrl &fileUrl, const QString &deviceId, int rangeHours)
{
    const auto result = [](bool ok, const QString &message) {
        return QVariantMap{{QStringLiteral("ok"), ok}, {QStringLiteral("message"), message}};
    };
    const QDateTime since = rangeHours > 0
                                ? QDateTime::currentDateTimeUtc().addSecs(-qint64(rangeHours) * 3600)
                                : QDateTime();

    // No Android o seletor devolve content://...; o QFile do Qt abre essas
    // URLs pelo texto completo.
    QFile file(fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return result(false, QStringLiteral("Não foi possível criar o arquivo: %1").arg(file.errorString()));
    }
    int count = 0;
    QString errorMessage;
    const bool ok = m_store.exportCsv(&file, deviceId, since, &count, &errorMessage);
    file.close();
    if (!ok) {
        return result(false, QStringLiteral("A exportação falhou: %1").arg(errorMessage));
    }

    QString message = count == 0 ? QStringLiteral("Nenhum registro nessa seleção: o arquivo só tem o cabeçalho.")
                    : count == 1 ? QStringLiteral("1 registro exportado.")
                                 : QStringLiteral("%1 registros exportados.").arg(QLocale().toString(count));
    if (fileUrl.isLocalFile()) {
        message += QStringLiteral(" Arquivo: %1").arg(QDir::toNativeSeparators(fileUrl.toLocalFile()));
    }
    return result(true, message);
}

int SensorMonitor::exportCount(const QString &deviceId, int rangeHours)
{
    const QDateTime since = rangeHours > 0
                                ? QDateTime::currentDateTimeUtc().addSecs(-qint64(rangeHours) * 3600)
                                : QDateTime();
    int count = 0;
    QString errorMessage;
    if (!m_store.countExportRows(deviceId, since, &count, &errorMessage)) {
        setStatus(errorMessage);
    }
    return count;
}

// ── Limpeza ("Limpar dados") ───────────────────────────────────────────────
bool SensorMonitor::cloudConfigured() const
{
    return CloudSync::isConfigured();
}

QVariantMap SensorMonitor::localDataCount(const QString &deviceId, int olderThanDays)
{
    int count = 0;
    int pending = 0;
    QString errorMessage;
    if (!m_store.countReadings(deviceId, cleanupCutoff(olderThanDays), &count, &pending, &errorMessage)) {
        setStatus(errorMessage);
        return {};
    }
    return {{QStringLiteral("count"), count}, {QStringLiteral("pending"), pending}};
}

void SensorMonitor::cleanData(const QString &deviceId, int olderThanDays, bool local, bool cloud)
{
    if (m_cleaning || (!local && !cloud)) {
        return;
    }
    m_cleaning = true;
    m_cleanupLocal = local;
    m_cleanupDeviceId = deviceId;
    m_cleanupBefore = cleanupCutoff(olderThanDays);   // mesma data de corte nos dois lugares
    m_cleanupMessage = cloud ? QStringLiteral("Apagando na nuvem...") : QStringLiteral("Apagando...");
    m_cleanupFailed = false;
    emit cleanupChanged();

    // Nuvem primeiro: se falhar (offline, placa de outra conta), nada se perde aqui.
    if (cloud) {
        m_cloud.deleteRemote(deviceId, m_cleanupBefore);
        return;
    }

    int deleted = 0;
    QString errorMessage;
    if (!deleteLocalReadings(&deleted, &errorMessage)) {
        finishCleanup(errorMessage, true);
        return;
    }
    finishCleanup(deleted == 0 ? QStringLiteral("Nenhum registro para apagar neste aparelho.")
                               : deletedText(deleted) + QStringLiteral(" deste aparelho."),
                  false);
}

void SensorMonitor::handleRemoteDeleteFinished(CloudSync::DeleteResult result, qint64 deleted, int httpStatus)
{
    if (!m_cleaning) {
        return;
    }

    if (result != CloudSync::DeleteResult::Done) {
        QString reason;
        switch (result) {
        case CloudSync::DeleteResult::Offline:
            reason = QStringLiteral("Sem conexão com a nuvem.");
            break;
        case CloudSync::DeleteResult::NotOwner:
            reason = QStringLiteral("Esta placa não está na sua conta: só os donos apagam os dados dela na nuvem.");
            break;
        case CloudSync::DeleteResult::NotSignedIn:
            reason = QStringLiteral("A sessão da conta precisou ser renovada. Tente de novo.");
            break;
        case CloudSync::DeleteResult::NotInstalled:
            reason = QStringLiteral("A limpeza ainda não foi instalada no Supabase: rode de novo o "
                                    "supabase/schema.sql no SQL Editor.");
            break;
        case CloudSync::DeleteResult::Done:
        case CloudSync::DeleteResult::ServerError:
            reason = QStringLiteral("A nuvem recusou o pedido (HTTP %1).").arg(httpStatus);
            break;
        }
        // Lotes já apagados continuam apagados; o texto avisa.
        const QString done = deleted > 0
                                 ? QStringLiteral(" Só %1 da nuvem; nada foi apagado deste aparelho.")
                                       .arg(deletedText(deleted))
                                 : QStringLiteral(" Nada foi apagado.");
        finishCleanup(reason + done, true);
        return;
    }

    QString message = deleted == 0 ? QStringLiteral("Nenhum registro para apagar na nuvem")
                                   : deletedText(deleted) + QStringLiteral(" da nuvem");
    if (m_cleanupLocal) {
        int localDeleted = 0;
        QString errorMessage;
        if (!deleteLocalReadings(&localDeleted, &errorMessage)) {
            finishCleanup(message + QStringLiteral(", mas falhou neste aparelho: ") + errorMessage, true);
            return;
        }
        message += QStringLiteral(" e %1 deste aparelho").arg(recordsText(localDeleted));
    }
    finishCleanup(message + QLatin1Char('.'), false);
}

bool SensorMonitor::deleteLocalReadings(int *deleted, QString *errorMessage)
{
    if (!m_store.deleteReadings(m_cleanupDeviceId, m_cleanupBefore, deleted, errorMessage)) {
        return false;
    }
    m_cloud.localReadingsDeleted();

    // Cartões: mostra o que sobrou (uma placa sem dados some até enviar de novo).
    m_devices.clear();
    m_ranges.clear();
    loadLatestReadings();
    emit devicesChanged();
    return true;
}

void SensorMonitor::finishCleanup(const QString &message, bool failed)
{
    m_cleaning = false;
    m_cleanupMessage = message;
    m_cleanupFailed = failed;
    logMessage(QStringLiteral("Cleanup: %1").arg(message));
    emit cleanupChanged();
    emit dataCleaned();
}

void SensorMonitor::clearCleanupMessage()
{
    if (m_cleaning || m_cleanupMessage.isEmpty()) {
        return;
    }
    m_cleanupMessage.clear();
    m_cleanupFailed = false;
    emit cleanupChanged();
}

void SensorMonitor::setStatus(const QString &status)
{
    if (m_status == status) {
        return;
    }

    m_status = status;
    qInfo().noquote() << status;
}

// Detalhes técnicos ficam no log; a interface mostra os textos de estado.
void SensorMonitor::logMessage(const QString &message)
{
    qInfo().noquote() << message;
}

// ── Bluetooth: valores ao vivo (a cada 2 s) e registros ────────────────────
void SensorMonitor::handleBleMessage(const QString &key, const QByteArray &payload)
{
    SensorPayload reading;
    QString errorMessage;
    if (!SensorPayload::fromJson(payload, &reading, &errorMessage)) {
        setStatus(QStringLiteral("JSON parse error: %1").arg(errorMessage));
        qWarning().noquote() << QStringLiteral("Raw payload: %1").arg(QString::fromUtf8(payload));
        return;
    }
    if (reading.deviceId.isEmpty()) {
        reading.deviceId = QStringLiteral("unknown");
    }
    // Placa conectada: aparece na lista mesmo se ainda não for da conta.
    if (m_bleDevices.value(key) != reading.deviceId) {
        m_bleDevices.insert(key, reading.deviceId);
        emit devicesChanged();
    }

    if (!reading.recordFlag || !reading.hasRecordId()) {
        // Valor ao vivo (ou leitura de firmware antigo): só atualiza o
        // cartão, não é guardado nem enviado.
        StoredSensorReading live;
        live.deviceId   = reading.deviceId;
        live.deviceName = reading.name;
        live.tempDht    = reading.tempDht;
        live.humidity   = reading.humidity;
        const QDateTime at = reading.timestamp > 0
                                 ? QDateTime::fromSecsSinceEpoch(reading.timestamp, QTimeZone::UTC)
                                 : QDateTime::currentDateTimeUtc();
        live.recordedAt = at.toString(Qt::ISODateWithMs);
        if (live.deviceName.isEmpty()) {
            live.deviceName = m_devices.value(reading.deviceId).deviceName;
        }
        applyReading(live, bleSource);
        return;
    }

    // Conta para conferir o lote do despejo (repetidos também contam: já estão guardados).
    DumpState &dump = m_dumps[key];
    ++dump.allRecords;
    if (reading.fromSd) {
        ++dump.sdRecords;
        dump.sdFlagSeen = true;
    }

    // Registro: guardado localmente e enviado ao Supabase (agora ou quando houver internet).
    bool inserted = false;
    if (!m_store.insertReading(reading, false, &inserted, &errorMessage)) {
        dump.storeFailed = true;
        setStatus(errorMessage);
        return;
    }
    if (!inserted) {
        return;   // já existia (ex.: veio antes pelo Supabase)
    }
    m_cloud.scheduleUpload();
    emit deviceReadingAdded(reading.deviceId);
    showLatestOf(reading.deviceId, bleSource);
}

// ── Bluetooth: despejo do SD da placa ──────────────────────────────────────
// Sem Wi-Fi, a placa manda os registros guardados no SD em lotes; cada lote
// termina com {"type":"dump","pos":N}. Os registros do lote chegaram antes,
// pelo handleBleMessage(), que já os guardou: confirmar libera a placa para
// apagá-los do SD. O envio ao Supabase segue pela fila normal (synced = 0).
void SensorMonitor::handleBleControl(const QString &key, const QJsonObject &message)
{
#ifdef HAVE_QT_BLUETOOTH
    if (message.value(QStringLiteral("type")).toString() != QLatin1String("dump")) {
        return;   // respostas de comandos: BoardControl
    }

    if (message.value(QStringLiteral("done")).toBool()) {
        const int received = m_dumps.take(key).received;
        if (received > 0) {
            logMessage(QStringLiteral("BLE: %1 stored record(s) received from the board").arg(received));
        }
        emit connectionChanged();
        return;
    }
    if (!message.contains(QStringLiteral("pos"))) {
        return;   // "state": "wifi": a placa envia o SD sozinha
    }

    // Sem confirmação, a placa manda o lote de novo depois do tempo limite:
    // um registro não foi guardado, ou chegaram menos que o lote diz (uma
    // linha estragada no caminho seria apagada do SD sem nunca ter chegado).
    DumpState &dump = m_dumps[key];
    const int expected = message.value(QStringLiteral("count")).toInt();
    const int arrived = dump.sdFlagSeen ? dump.sdRecords : dump.allRecords;
    const bool storeFailed = dump.storeFailed;
    dump.sdRecords = 0;
    dump.allRecords = 0;
    dump.storeFailed = false;
    if (storeFailed) {
        logMessage(QStringLiteral("BLE: stored-records batch not saved, waiting for the board to resend it"));
        return;
    }
    if (arrived < expected) {
        logMessage(QStringLiteral("BLE: stored-records batch had %1 record(s) but %2 arrived, "
                                  "waiting for the board to resend it").arg(expected).arg(arrived));
        return;
    }
    m_bleClient.sendCommand(key, QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("dumpAck")},
        {QStringLiteral("pos"), message.value(QStringLiteral("pos"))},
    });
    dump.received += expected;
    emit connectionChanged();
#else
    Q_UNUSED(key)
    Q_UNUSED(message)
#endif
}

int SensorMonitor::dumpReceivedTotal() const
{
    int total = 0;
    for (const DumpState &dump : m_dumps) {
        total += dump.received;
    }
    return total;
}

// Conexão caiu: o despejo dela para (a placa continua de onde parou na próxima).
void SensorMonitor::handleBleDevicesChanged()
{
#ifdef HAVE_QT_BLUETOOTH
    const QMap<QString, QString> ready = m_bleClient.readyDevices();
    // Placa que desconectou e não é da conta sai da lista.
    bool listChanged = false;
    for (auto it = m_bleDevices.begin(); it != m_bleDevices.end();) {
        if (ready.contains(it.key())) {
            ++it;
            continue;
        }
        const QString deviceId = it.value();
        it = m_bleDevices.erase(it);
        if (!isVisible(deviceId)) {
            m_devices.remove(deviceId);
            m_deviceSources.remove(deviceId);
            m_ranges.remove(deviceId);
        }
        listChanged = true;
    }
    if (listChanged) {
        emit devicesChanged();
    }

    bool changed = false;
    for (auto it = m_dumps.begin(); it != m_dumps.end();) {
        if (ready.contains(it.key())) {
            ++it;
        } else {
            changed = changed || it->received > 0;
            it = m_dumps.erase(it);
        }
    }
    if (changed) {
        emit connectionChanged();
    }
#endif
}

// ── Supabase: linhas novas desde a última sincronização ────────────────────
void SensorMonitor::handleCloudReadings(const QList<SensorPayload> &readings)
{
    QString errorMessage;
    if (!m_store.insertCloudReadings(readings, &errorMessage)) {
        setStatus(errorMessage);
        return;
    }

    QSet<QString> deviceIds;
    for (const SensorPayload &reading : readings) {
        deviceIds.insert(reading.deviceId);
    }
    for (const QString &deviceId : std::as_const(deviceIds)) {
        emit deviceReadingAdded(deviceId);
        showLatestOf(deviceId, cloudSource);
    }
}

// ── Cartões ────────────────────────────────────────────────────────────────
void SensorMonitor::loadLatestReadings()
{
    QList<StoredSensorReading> readings;
    QString errorMessage;
    if (!m_store.latestReadings(&readings, &errorMessage)) {
        setStatus(errorMessage);
        return;
    }
    for (const StoredSensorReading &reading : std::as_const(readings)) {
        refreshRange(reading.deviceId);
        applyReading(reading, QString());
    }
}

void SensorMonitor::showLatestOf(const QString &deviceId, const QString &source)
{
    StoredSensorReading reading;
    bool found = false;
    QString errorMessage;
    if (!m_store.latestReading(deviceId, &reading, &found, &errorMessage)) {
        setStatus(errorMessage);
        return;
    }
    if (found) {
        refreshRange(deviceId);
        applyReading(reading, source);
    }
}

void SensorMonitor::refreshRange(const QString &deviceId)
{
    double min = 0.0;
    double max = 0.0;
    int count = 0;
    QString errorMessage;
    if (!m_store.temperatureRange(deviceId, QDateTime::currentDateTimeUtc().addDays(-1),
                                  &min, &max, &count, &errorMessage)) {
        setStatus(errorMessage);
        return;
    }
    if (count >= 2) {
        m_ranges.insert(deviceId, {min, max});
    } else {
        m_ranges.remove(deviceId);   // histórico curto demais para uma faixa
    }
}

void SensorMonitor::applyReading(const StoredSensorReading &reading, const QString &source)
{
    // Dados mais antigos (registros enviados com atraso, um lote da nuvem
    // atrás do valor ao vivo do Bluetooth) são guardados, mas o cartão mantém
    // a leitura mais recente.
    const auto current = m_devices.constFind(reading.deviceId);
    if (current != m_devices.cend() && current->recordedAt > reading.recordedAt) {
        return;
    }

    StoredSensorReading shown = reading;
    if (shown.deviceName.isEmpty() && current != m_devices.cend()) {
        shown.deviceName = current->deviceName;   // linhas antigas podem não ter o nome
    }
    m_devices.insert(reading.deviceId, shown);
    if (!source.isEmpty()) {
        m_deviceSources.insert(reading.deviceId, source);
    }
    emit devicesChanged();
}
