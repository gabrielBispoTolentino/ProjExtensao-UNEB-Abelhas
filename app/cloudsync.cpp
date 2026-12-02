// Sincronização com o Supabase (ver cloudsync.h).

#include "cloudsync.h"

#include "account.h"
#include "sensorreadingstore.h"
#include "supabaseconfig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSet>
#include <QUrl>
#include <QtNumeric>

namespace {

constexpr int pullIntervalMs   = 10000;   // quão atualizados ficam os cartões
constexpr int uploadDelayMs    = 2000;    // junta registros que chegam juntos
constexpr int retryBaseMs      = 30000;   // primeira nova tentativa após falha...
constexpr int retryMaxMs       = 600000;  // ...dobrando até 10 min
constexpr int pageSize         = 1000;    // linhas por download (máximo padrão do Supabase)
constexpr int uploadBatch      = 500;
// Linhas inseridas até este tempo antes da mais recente vista são buscadas de
// novo, caso tenham aparecido depois de linhas com id maior.
constexpr int recheckWindowSecs = 120;

// Linhas apagadas por chamada de delete_readings (cada uma precisa terminar
// nos poucos segundos que o Supabase permite a um pedido).
constexpr int deleteBatch      = 10000;

constexpr auto lastRemoteIdKey     = "supabase_last_id";
constexpr auto latestInsertedAtKey = "supabase_last_inserted_at";
constexpr auto recheckFloorKey     = "supabase_recheck_floor";

const QString readingColumns =
    QStringLiteral("select=id,device_id,device_name,recorded_at,temperature,humidity,boot,seq,inserted_at");

// Código HTTP de uma resposta; 0 quando o servidor nem foi alcançado.
int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

} // namespace

CloudSync::CloudSync(SensorReadingStore *store, Account *account, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_account(account)
    , m_batchLimit(uploadBatch)
    , m_pushRetryMs(retryBaseMs)
{
    m_pullTimer.setInterval(pullIntervalMs);
    connect(&m_pullTimer, &QTimer::timeout, this, &CloudSync::tick);

    m_pushTimer.setSingleShot(true);
    connect(&m_pushTimer, &QTimer::timeout, this, &CloudSync::push);
}

bool CloudSync::isConfigured()
{
    return !QString::fromLatin1(SupabaseConfig::url).contains(QLatin1String("YOUR-PROJECT"))
        && !QString::fromLatin1(SupabaseConfig::key).startsWith(QLatin1String("YOUR-"));
}

bool CloudSync::accountActive() const
{
    return m_account && m_account->signedIn();
}

void CloudSync::start()
{
    if (!isConfigured()) {
        emit logMessage(QStringLiteral("Supabase: not configured (supabaseconfig.h)"));
        return;
    }
    if (m_started) {
        return;
    }
    m_started = true;

    m_lastRemoteId = m_store->syncValue(QString::fromLatin1(lastRemoteIdKey)).toLongLong();
    m_latestInsertedAt = QDateTime::fromString(m_store->syncValue(QString::fromLatin1(latestInsertedAtKey)),
                                               Qt::ISODateWithMs);
    m_recheckFloor = QDateTime::fromString(m_store->syncValue(QString::fromLatin1(recheckFloorKey)),
                                           Qt::ISODateWithMs);
    refreshCounts();
    m_pullTimer.start();
    tick();
    push();
}

void CloudSync::stop()
{
    m_started = false;
    m_pullTimer.stop();
    m_pushTimer.stop();
    ++m_generation;
    m_ownersKnown = false;
    m_backfillDevice.clear();
}

void CloudSync::resetSyncState()
{
    ++m_generation;
    m_lastRemoteId = 0;
    m_latestInsertedAt = QDateTime();
    m_recheckFloor = QDateTime();
    m_pullSent = false;
    m_ownersKnown = false;
    m_backfillDevice.clear();
    QString errorMessage;
    for (const auto key : {lastRemoteIdKey, latestInsertedAtKey, recheckFloorKey}) {
        if (!m_store->setSyncValue(QString::fromLatin1(key), QString(), &errorMessage)) {
            emit logMessage(errorMessage);
        }
    }
    if (!m_store->clearOwnedDevices(&errorMessage)) {
        emit logMessage(errorMessage);
    }
}

void CloudSync::refreshOwners()
{
    if (m_started && accountActive()) {
        fetchOwners();
    }
}

void CloudSync::scheduleUpload()
{
    refreshCounts();
    // Não encurta a espera após uma falha; senão, envia logo.
    if (m_started && isConfigured() && !m_pushing && !m_pushTimer.isActive()) {
        m_pushTimer.start(uploadDelayMs);
    }
}

void CloudSync::localReadingsDeleted()
{
    // Tudo o que foi inserido até a linha mais recente vista já foi baixado,
    // então a conferência pode pular essas linhas. (Um envio que apareça fora
    // de ordem exatamente agora pode ficar de fora; ele continua no Supabase.)
    if (m_latestInsertedAt.isValid()) {
        m_recheckFloor = m_latestInsertedAt.addMSecs(1);
        QString errorMessage;
        if (!m_store->setSyncValue(QString::fromLatin1(recheckFloorKey),
                                   m_recheckFloor.toUTC().toString(Qt::ISODateWithMs), &errorMessage)) {
            emit logMessage(errorMessage);
        }
    }
    ++m_generation;
    m_backfillDevice.clear();   // a página em andamento é descartada: recomeça na próxima volta
    refreshCounts();
}

QNetworkRequest CloudSync::request(const QString &pathAndQuery) const
{
    return m_account->apiRequest(pathAndQuery);
}

// A cada 10 s: placas da conta, linhas novas e histórico pendente.
void CloudSync::tick()
{
    if (!accountActive()) {
        pull();
        return;
    }
    fetchOwners();
    if (m_ownersKnown) {
        pull();
        startBackfill();
    }
}

void CloudSync::handleReadError(QNetworkReply *reply, const QString &what)
{
    const int status = httpStatus(reply);
    emit logMessage(QStringLiteral("Supabase: %1 failed - %2 %3").arg(what, reply->errorString(),
                                                                     QString::fromUtf8(reply->readAll())));
    if (status == 0) {
        setOnline(false);                       // sem internet / servidor inalcançável
    } else if (status == 401 && accountActive()) {
        setOnline(true);
        m_account->tokenRejected();             // token vencido: renova, a próxima volta pede de novo
    } else {
        setOnline(true);                        // alcançado, mas recusou (chave, tabela...)
        setPullError(QStringLiteral("HTTP %1").arg(status));
    }
}

// ── Placas da conta ────────────────────────────────────────────────────────
void CloudSync::fetchOwners()
{
    if (m_fetchingOwners) {
        return;
    }
    m_fetchingOwners = true;
    // O Supabase devolve só as linhas da própria conta.
    QNetworkReply *reply = m_network.get(request(QStringLiteral("/rest/v1/device_owners?select=device_id")));
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation]() {
        onOwnersFinished(reply, generation);
    });
}

void CloudSync::onOwnersFinished(QNetworkReply *reply, int generation)
{
    reply->deleteLater();
    m_fetchingOwners = false;
    if (generation != m_generation || !accountActive()) {
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        handleReadError(reply, QStringLiteral("owners"));
        return;
    }
    setOnline(true);

    QSet<QString> owned;
    const QJsonArray rows = QJsonDocument::fromJson(reply->readAll()).array();
    for (const QJsonValue &row : rows) {
        owned.insert(row.toObject().value(QStringLiteral("device_id")).toString());
    }

    QList<SensorReadingStore::OwnedDevice> stored;
    QString errorMessage;
    if (!m_store->ownedDevices(&stored, &errorMessage)) {
        emit logMessage(errorMessage);
        return;
    }
    QSet<QString> known;
    for (const SensorReadingStore::OwnedDevice &device : std::as_const(stored)) {
        known.insert(device.deviceId);
    }

    // Antes do primeiro download desta sincronização (cursor no zero), o
    // download normal já traz tudo das placas que a conta tem agora; uma
    // placa que entra depois precisa do histórico à parte.
    const bool coveredByPull = m_lastRemoteId == 0 && !m_pullSent;
    QStringList added;
    QStringList removed;
    for (const QString &deviceId : std::as_const(owned)) {
        if (!known.contains(deviceId)) {
            if (!m_store->setOwnedDevice(deviceId, coveredByPull, &errorMessage)) {
                emit logMessage(errorMessage);
                return;
            }
            added.append(deviceId);
        }
    }
    for (const QString &deviceId : std::as_const(known)) {
        if (!owned.contains(deviceId)) {
            if (!m_store->removeOwnedDevice(deviceId, &errorMessage)) {
                emit logMessage(errorMessage);
                return;
            }
            removed.append(deviceId);
            if (m_backfillDevice == deviceId) {
                m_backfillDevice.clear();
                ++m_generation;   // descarta a página de histórico em andamento
            }
        }
    }
    added.sort();
    removed.sort();
    if (!added.isEmpty() || !removed.isEmpty()) {
        emit logMessage(QStringLiteral("Supabase: account boards - added %1, removed %2")
                            .arg(added.join(QLatin1Char(',')), removed.join(QLatin1Char(','))));
    }

    const bool first = !m_ownersKnown;
    m_ownersKnown = true;
    emit ownersRefreshed(added, removed);
    if (first) {
        pull();
    }
    startBackfill();
}

// ── Histórico de uma placa que entrou na conta ─────────────────────────────
void CloudSync::startBackfill()
{
    if (!m_backfillDevice.isEmpty() || !m_ownersKnown || !accountActive()) {
        return;
    }
    QList<SensorReadingStore::OwnedDevice> owned;
    QString errorMessage;
    if (!m_store->ownedDevices(&owned, &errorMessage)) {
        emit logMessage(errorMessage);
        return;
    }
    for (const SensorReadingStore::OwnedDevice &device : std::as_const(owned)) {
        if (!device.historyComplete) {
            m_backfillDevice = device.deviceId;
            m_backfillCursor = 0;
            backfillPage();
            return;
        }
    }
}

void CloudSync::backfillPage()
{
    const QString query = readingColumns
                          + QStringLiteral("&device_id=eq.")
                          + QString::fromLatin1(QUrl::toPercentEncoding(m_backfillDevice))
                          + QStringLiteral("&id=gt.%1&order=id.asc&limit=%2").arg(m_backfillCursor).arg(pageSize);
    QNetworkReply *reply = m_network.get(request(QStringLiteral("/rest/v1/readings?") + query));
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation]() {
        onBackfillFinished(reply, generation);
    });
}

void CloudSync::onBackfillFinished(QNetworkReply *reply, int generation)
{
    reply->deleteLater();
    if (generation != m_generation || m_backfillDevice.isEmpty()) {
        if (generation == m_generation) {
            m_backfillDevice.clear();
        }
        return;   // a placa saiu da conta, ou a conta mudou: a próxima volta recomeça
    }
    if (reply->error() != QNetworkReply::NoError) {
        m_backfillDevice.clear();   // tenta de novo na próxima volta, do começo
        handleReadError(reply, QStringLiteral("history download"));
        return;
    }
    setOnline(true);

    const QJsonArray rows = QJsonDocument::fromJson(reply->readAll()).array();
    QDateTime ignored;
    const QList<SensorPayload> readings = readingsFromRows(rows, &m_backfillCursor, &ignored);
    if (!readings.isEmpty()) {
        emit readingsReceived(readings);
    }
    if (rows.size() == pageSize) {
        backfillPage();
        return;
    }

    const QString deviceId = m_backfillDevice;
    m_backfillDevice.clear();
    QString errorMessage;
    if (!m_store->setOwnedDevice(deviceId, true, &errorMessage)) {
        emit logMessage(errorMessage);
        return;
    }
    emit logMessage(QStringLiteral("Supabase: history of %1 downloaded").arg(deviceId));
    startBackfill();
}

// ── Baixar: linhas novas no Supabase desde a última vista ──────────────────
void CloudSync::pull(bool continuation)
{
    if (m_pulling || (accountActive() && !m_ownersKnown)) {
        return;
    }
    m_pulling = true;
    m_pullSent = true;

    // Linhas novas pelo id; na primeira página, confere também a janela recente.
    QString filter = QStringLiteral("id=gt.%1").arg(m_lastRemoteId);
    if (!continuation && m_latestInsertedAt.isValid()) {
        QDateTime sinceTime = m_latestInsertedAt.addSecs(-recheckWindowSecs);
        if (m_recheckFloor.isValid() && m_recheckFloor > sinceTime) {
            sinceTime = m_recheckFloor;
        }
        const QString since = sinceTime.toUTC().toString(Qt::ISODateWithMs);
        const QString orFilter = QStringLiteral("(id.gt.%1,inserted_at.gte.\"%2\")")
                                     .arg(m_lastRemoteId).arg(since);
        filter = QStringLiteral("or=") + QString::fromLatin1(QUrl::toPercentEncoding(orFilter));
    }

    const QString query = readingColumns + QLatin1Char('&') + filter
                          + QStringLiteral("&order=id.asc&limit=%1").arg(pageSize);

    QNetworkReply *reply = m_network.get(request(QStringLiteral("/rest/v1/readings?") + query));
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation]() {
        onPullFinished(reply, generation);
    });
}

QList<SensorPayload> CloudSync::readingsFromRows(const QJsonArray &rows, qint64 *lastId, QDateTime *latestInsertedAt)
{
    QList<SensorPayload> readings;
    readings.reserve(rows.size());
    for (const QJsonValue &value : rows) {
        const QJsonObject row = value.toObject();
        *lastId = std::max(*lastId, static_cast<qint64>(row.value(QStringLiteral("id")).toDouble()));
        const QDateTime insertedAt = QDateTime::fromString(row.value(QStringLiteral("inserted_at")).toString(),
                                                           Qt::ISODateWithMs);
        if (insertedAt.isValid() && (!latestInsertedAt->isValid() || insertedAt > *latestInsertedAt)) {
            *latestInsertedAt = insertedAt;
        }

        SensorPayload reading;
        reading.deviceId   = row.value(QStringLiteral("device_id")).toString();
        reading.name       = row.value(QStringLiteral("device_name")).toString();
        reading.tempDht    = row.value(QStringLiteral("temperature")).toDouble();
        const QJsonValue humidity = row.value(QStringLiteral("humidity"));
        reading.humidity   = humidity.isDouble() ? humidity.toDouble() : qQNaN();   // NULL: desconhecida
        reading.boot       = static_cast<qint64>(row.value(QStringLiteral("boot")).toDouble());
        reading.seq        = static_cast<qint64>(row.value(QStringLiteral("seq")).toDouble());
        reading.recordFlag = true;   // toda linha do Supabase é um registro
        // O Postgres envia, por exemplo, "2026-10-14T16:20:05+00:00".
        reading.timestamp  = QDateTime::fromString(row.value(QStringLiteral("recorded_at")).toString(),
                                                   Qt::ISODateWithMs).toSecsSinceEpoch();
        readings.append(reading);
    }
    return readings;
}

void CloudSync::onPullFinished(QNetworkReply *reply, int generation)
{
    reply->deleteLater();
    m_pulling = false;

    if (generation != m_generation) {
        return;   // pedido antes de uma limpeza local / troca de conta: o próximo download pede de novo
    }

    if (reply->error() != QNetworkReply::NoError) {
        handleReadError(reply, QStringLiteral("pull"));
        return;
    }
    setOnline(true);
    setPullError(QString());

    const QJsonArray rows = QJsonDocument::fromJson(reply->readAll()).array();
    if (rows.isEmpty()) {
        return;
    }

    qint64 lastId = m_lastRemoteId;
    QDateTime latestInsertedAt = m_latestInsertedAt;
    const QList<SensorPayload> readings = readingsFromRows(rows, &lastId, &latestInsertedAt);

    emit readingsReceived(readings);   // guardadas (duplicatas ignoradas) antes de o cursor andar

    m_lastRemoteId = lastId;
    m_latestInsertedAt = latestInsertedAt;
    QString errorMessage;
    if (!m_store->setSyncValue(QString::fromLatin1(lastRemoteIdKey), QString::number(lastId), &errorMessage)
        || (latestInsertedAt.isValid()
            && !m_store->setSyncValue(QString::fromLatin1(latestInsertedAtKey),
                                      latestInsertedAt.toUTC().toString(Qt::ISODateWithMs), &errorMessage))) {
        emit logMessage(errorMessage);
    }
    refreshCounts();   // cópias da nuvem podem ter coberto registros pendentes

    if (rows.size() == pageSize) {
        pull(true);    // há mais (primeira sincronização, ou muito tempo offline)
    }
}

// ── Enviar: registros do Bluetooth que o Supabase ainda não tem ────────────
void CloudSync::push()
{
    if (m_pushing || !m_started || !isConfigured()) {
        return;
    }

    QList<SensorReadingStore::PendingUpload> uploads;
    QString errorMessage;
    if (!m_store->pendingUploads(m_batchLimit, &uploads, &errorMessage)) {
        emit logMessage(errorMessage);
        return;
    }
    if (uploads.isEmpty()) {
        return;
    }

    QJsonArray rows;
    QList<qint64> localIds;
    for (const SensorReadingStore::PendingUpload &upload : uploads) {
        // Toda linha precisa ter as mesmas chaves (o PostgREST recusa lotes
        // misturados), então valores ausentes vão como null.
        QJsonObject row;
        row.insert(QStringLiteral("device_id"), upload.deviceId);
        row.insert(QStringLiteral("device_name"), upload.deviceName.isEmpty()
                                                      ? QJsonValue(QJsonValue::Null)
                                                      : QJsonValue(upload.deviceName));
        row.insert(QStringLiteral("recorded_at"), upload.recordedAt);
        row.insert(QStringLiteral("temperature"), upload.temperature);
        row.insert(QStringLiteral("humidity"), upload.humidity.isNull()
                                                   ? QJsonValue(QJsonValue::Null)
                                                   : QJsonValue(upload.humidity.toDouble()));
        row.insert(QStringLiteral("boot"), upload.boot);
        row.insert(QStringLiteral("seq"), upload.seq);
        row.insert(QStringLiteral("source"), QStringLiteral("app"));
        rows.append(row);
        localIds.append(upload.localId);
    }

    QNetworkRequest req = request(QStringLiteral("/rest/v1/readings?on_conflict=device_id,boot,seq"));
    // Registros que o Supabase já tem são pulados em vez de falhar o lote.
    req.setRawHeader("Prefer", "resolution=ignore-duplicates,return=minimal");

    m_pushing = true;
    QNetworkReply *reply = m_network.post(req, QJsonDocument(rows).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, localIds]() {
        onPushFinished(reply, localIds);
    });
}

void CloudSync::onPushFinished(QNetworkReply *reply, const QList<qint64> &localIds)
{
    reply->deleteLater();
    m_pushing = false;
    QString errorMessage;

    if (reply->error() == QNetworkReply::NoError) {
        setOnline(true);
        if (!m_store->markSynced(localIds, &errorMessage)) {
            emit logMessage(errorMessage);
            return;
        }
        emit logMessage(QStringLiteral("Supabase: uploaded %1 record(s)").arg(localIds.size()));
        m_batchLimit = std::min(uploadBatch, m_batchLimit * 2);
        m_pushRetryMs = retryBaseMs;
        refreshCounts();
        if (m_pendingCount > 0 && m_started) {
            m_pushTimer.start(0);   // há mais
        }
        return;
    }

    const int status = httpStatus(reply);
    emit logMessage(QStringLiteral("Supabase: upload of %1 record(s) failed - %2 %3")
                        .arg(localIds.size())
                        .arg(reply->errorString(), QString::fromUtf8(reply->readAll())));
    if (!m_started) {
        return;
    }

    if (status == 0) {
        // Sem internet: tenta de novo quando o servidor voltar (ou após a espera).
        setOnline(false);
        m_pushWaitsForNetwork = true;
        retryPushLater();
        return;
    }
    setOnline(true);

    if (status == 401 && accountActive()) {
        // Token vencido: não é culpa dos registros. Renova e tenta logo depois.
        m_account->tokenRejected();
        m_pushTimer.start(uploadDelayMs * 5);
        return;
    }

    const bool dataRefused = status >= 400 && status < 500 && status != 408 && status != 429;
    if (!dataRefused) {
        retryPushLater();   // servidor ocupado / erro temporário
        return;
    }

    if (localIds.size() > 1) {
        // Algum registro do lote foi recusado: divide o lote ao meio até isolá-lo.
        m_batchLimit = std::max(1, int(localIds.size()) / 2);
        m_pushTimer.start(0);
        return;
    }

    // Este registro sozinho foi recusado: separa-o para os outros subirem.
    emit logMessage(QStringLiteral("Supabase: record %1 refused, it will not be retried").arg(localIds.first()));
    if (!m_store->markRejected(localIds.first(), &errorMessage)) {
        emit logMessage(errorMessage);
        retryPushLater();
        return;
    }
    refreshCounts();
    m_pushTimer.start(0);
}

void CloudSync::retryPushLater()
{
    m_pushTimer.start(m_pushRetryMs);
    m_pushRetryMs = std::min(m_pushRetryMs * 2, retryMaxMs);
}

// ── Apagar: leituras removidas do Supabase (só das placas da conta) ────────
void CloudSync::deleteRemote(const QString &deviceId, const QDateTime &before)
{
    if (m_deleting) {
        return;
    }
    m_deleting = true;
    m_deleteDeviceId = deviceId;
    m_deleteBefore = before;
    m_deletedCount = 0;
    deleteRemoteBatch();
}

void CloudSync::deleteRemoteBatch()
{
    QJsonObject args;
    args.insert(QStringLiteral("target_device_id"), m_deleteDeviceId.isEmpty()
                                                        ? QJsonValue(QJsonValue::Null)
                                                        : QJsonValue(m_deleteDeviceId));
    args.insert(QStringLiteral("recorded_before"), m_deleteBefore.isValid()
                                                       ? QJsonValue(m_deleteBefore.toUTC().toString(Qt::ISODateWithMs))
                                                       : QJsonValue(QJsonValue::Null));
    args.insert(QStringLiteral("max_rows"), deleteBatch);

    QNetworkReply *reply = m_network.post(request(QStringLiteral("/rest/v1/rpc/delete_readings")),
                                          QJsonDocument(args).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { onDeleteBatchFinished(reply); });
}

void CloudSync::onDeleteBatchFinished(QNetworkReply *reply)
{
    reply->deleteLater();
    const QByteArray body = reply->readAll();

    const auto finish = [this](DeleteResult result, int status = 0) {
        m_deleting = false;
        emit remoteDeleteFinished(result, m_deletedCount, status);
    };

    if (reply->error() == QNetworkReply::NoError) {
        setOnline(true);
        // A função devolve só um número, ex.: 10000.
        bool ok = false;
        const qint64 deleted = body.trimmed().toLongLong(&ok);
        if (!ok) {
            emit logMessage(QStringLiteral("Supabase: unexpected delete reply - %1").arg(QString::fromUtf8(body)));
            finish(DeleteResult::ServerError, httpStatus(reply));
            return;
        }
        m_deletedCount += deleted;
        if (deleted >= deleteBatch) {
            deleteRemoteBatch();   // ainda há mais
        } else {
            emit logMessage(QStringLiteral("Supabase: deleted %1 reading(s)").arg(m_deletedCount));
            finish(DeleteResult::Done);
        }
        return;
    }

    const int status = httpStatus(reply);
    // Corpo de erro do PostgREST: {"code": "BD001", "message": ...}
    const QString code = QJsonDocument::fromJson(body).object().value(QStringLiteral("code")).toString();
    emit logMessage(QStringLiteral("Supabase: delete failed - %1 %2").arg(reply->errorString(),
                                                                         QString::fromUtf8(body)));
    if (status == 0) {
        setOnline(false);
        finish(DeleteResult::Offline);
    } else if (code == QLatin1String("BD001")) {
        finish(DeleteResult::NotOwner);
    } else if (code == QLatin1String("28000") || status == 401) {
        if (status == 401 && accountActive()) {
            m_account->tokenRejected();
        }
        finish(DeleteResult::NotSignedIn);
    } else if (code == QLatin1String("PGRST202")) {   // função não encontrada
        finish(DeleteResult::NotInstalled);
    } else {
        finish(DeleteResult::ServerError, status);
    }
}

// ── Auxiliares ─────────────────────────────────────────────────────────────
void CloudSync::setOnline(bool online)
{
    if (m_online == online) {
        return;
    }
    m_online = online;
    emit stateChanged();

    // De volta online após falha de rede: envia o que acumulou.
    if (online && m_started && m_pushWaitsForNetwork && m_pendingCount > 0 && !m_pushing) {
        m_pushWaitsForNetwork = false;
        m_pushRetryMs = retryBaseMs;
        m_pushTimer.start(uploadDelayMs);
    }
}

void CloudSync::setPullError(const QString &error)
{
    if (m_pullError == error) {
        return;
    }
    m_pullError = error;
    emit stateChanged();
}

void CloudSync::refreshCounts()
{
    int pending = 0;
    int rejected = 0;
    QString errorMessage;
    if (!m_store->pendingUploadCount(&pending, &errorMessage)
        || !m_store->rejectedCount(&rejected, &errorMessage)) {
        emit logMessage(errorMessage);
        return;
    }
    if (pending != m_pendingCount || rejected != m_rejectedCount) {
        m_pendingCount = pending;
        m_rejectedCount = rejected;
        emit stateChanged();
    }
}
