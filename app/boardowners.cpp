// Donos de uma placa (ver boardowners.h).

#include "boardowners.h"

#include "account.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>

#include <memory>

namespace {

int httpStatus(QNetworkReply *reply)
{
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

} // namespace

BoardOwners::BoardOwners(Account *account, QObject *parent)
    : QObject(parent)
    , m_account(account)
{
    // Outra conta: a lista aberta era da anterior.
    connect(m_account, &Account::signedInChanged, this, [this]() {
        ++m_loadGeneration;
        m_deviceId.clear();
        m_owners.clear();
        emit ownersChanged();
        setLoading(false);
        setMessage(QString(), false);
    });
}

void BoardOwners::call(const QString &function, const QJsonObject &args, Handler handler, bool retried)
{
    QNetworkReply *reply = m_network.post(m_account->apiRequest(QStringLiteral("/rest/v1/rpc/") + function),
                                          QJsonDocument(args).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, function, args, handler, retried]() {
        reply->deleteLater();
        const int status = reply->error() == QNetworkReply::NoError ? 200 : httpStatus(reply);
        const QByteArray body = reply->readAll();
        if (status == 401 && !retried && m_account->signedIn()) {
            // Token vencido (o app ficou dormindo): renova e tenta de novo.
            auto connection = std::make_shared<QMetaObject::Connection>();
            *connection = connect(m_account, &Account::sessionRefreshed, this,
                                  [this, connection, function, args, handler]() {
                                      disconnect(*connection);
                                      call(function, args, handler, true);
                                  });
            m_account->tokenRejected();
            return;
        }
        if (status != 200) {
            emit logMessage(QStringLiteral("Supabase: %1 failed - %2 %3")
                                .arg(function, reply->errorString(), QString::fromUtf8(body)));
        }
        const QString code = QJsonDocument::fromJson(body).object().value(QStringLiteral("code")).toString();
        handler(status, code, body);
    });
}

QString BoardOwners::errorText(int status, const QString &code) const
{
    if (status == 0) {
        return QStringLiteral("Sem conexão com a internet.");
    }
    if (code == QLatin1String("BD001")) {
        return QStringLiteral("Esta placa não está na sua conta.");
    }
    if (code == QLatin1String("BD002")) {
        return QStringLiteral("Nenhuma conta com este e-mail. Peça para a pessoa criar a conta no BeeDuino "
                              "primeiro (com este mesmo e-mail).");
    }
    if (code == QLatin1String("BD003")) {
        return QStringLiteral("Esta placa não tem um identificador válido e não pode ser adicionada.");
    }
    if (code == QLatin1String("PGRST202")) {   // função não encontrada
        return QStringLiteral("As contas ainda não foram instaladas no Supabase: rode de novo o "
                              "supabase/schema.sql no SQL Editor.");
    }
    if (status == 401 || code == QLatin1String("28000")) {
        return QStringLiteral("Sua sessão terminou. Entre de novo.");
    }
    return QStringLiteral("A nuvem recusou o pedido (HTTP %1).").arg(status);
}

// ── Lista de donos ─────────────────────────────────────────────────────────
void BoardOwners::load(const QString &deviceId)
{
    const int generation = ++m_loadGeneration;
    if (m_deviceId != deviceId) {
        m_deviceId = deviceId;
        m_owners.clear();
        emit ownersChanged();
        setMessage(QString(), false);
    }
    setLoading(true);
    call(QStringLiteral("list_device_owners"), {{QStringLiteral("target_device_id"), deviceId}},
         [this, generation](int status, const QString &code, const QByteArray &body) {
             if (generation != m_loadGeneration) {
                 return;
             }
             setLoading(false);
             if (status != 200) {
                 if (!m_busy) {
                     setMessage(errorText(status, code), true);
                 }
                 return;
             }
             QVariantList owners;
             const QJsonArray rows = QJsonDocument::fromJson(body).array();
             for (const QJsonValue &value : rows) {
                 const QJsonObject row = value.toObject();
                 const QString userId = row.value(QStringLiteral("owner_id")).toString();
                 const QDateTime since = QDateTime::fromString(row.value(QStringLiteral("owner_since")).toString(),
                                                               Qt::ISODateWithMs);
                 owners.append(QVariantMap{
                     {QStringLiteral("userId"), userId},
                     {QStringLiteral("email"), row.value(QStringLiteral("owner_email")).toString()},
                     {QStringLiteral("isMe"), userId == m_account->userId()},
                     {QStringLiteral("since"), since.isValid() ? QVariant(since.toMSecsSinceEpoch()) : QVariant()},
                 });
             }
             m_owners = owners;
             emit ownersChanged();
         });
}

// ── Mudanças ───────────────────────────────────────────────────────────────
void BoardOwners::claim(const QString &deviceId)
{
    if (m_busy) {
        return;
    }
    setBusy(true);
    setMessage(QStringLiteral("Adicionando a placa à sua conta..."), false);
    call(QStringLiteral("claim_device"), {{QStringLiteral("target_device_id"), deviceId}},
         [this, deviceId](int status, const QString &code, const QByteArray &) {
             setBusy(false);
             const bool ok = status == 200;
             if (ok) {
                 setMessage(QStringLiteral("Placa adicionada à sua conta. O histórico dela aparece em instantes."),
                            false);
                 emit logMessage(QStringLiteral("Supabase: board %1 added to the account").arg(deviceId));
                 emit ownershipChanged();
             } else {
                 setMessage(errorText(status, code), true);
             }
             emit claimFinished(deviceId, ok);
         });
}

void BoardOwners::invite(const QString &deviceId, const QString &email)
{
    const QString address = email.trimmed();
    if (m_busy) {
        return;
    }
    const qsizetype at = address.indexOf(QLatin1Char('@'));
    if (at <= 0 || at == address.size() - 1) {
        setMessage(QStringLiteral("Digite o e-mail da conta da pessoa, como nome@exemplo.com."), true);
        return;
    }
    setBusy(true);
    setMessage(QStringLiteral("Adicionando %1...").arg(address), false);
    call(QStringLiteral("add_device_owner"),
         {{QStringLiteral("target_device_id"), deviceId}, {QStringLiteral("owner_email"), address}},
         [this, deviceId, address](int status, const QString &code, const QByteArray &) {
             setBusy(false);
             if (status != 200) {
                 setMessage(errorText(status, code), true);
                 return;
             }
             setMessage(QStringLiteral("%1 agora também é dono desta placa e já vê os dados dela.").arg(address),
                        false);
             emit ownershipChanged();
             if (deviceId == m_deviceId) {
                 load(deviceId);
             }
         });
}

void BoardOwners::remove(const QString &deviceId, const QString &userId)
{
    if (m_busy) {
        return;
    }
    QString email;
    for (const QVariant &owner : std::as_const(m_owners)) {
        if (owner.toMap().value(QStringLiteral("userId")).toString() == userId) {
            email = owner.toMap().value(QStringLiteral("email")).toString();
        }
    }
    const bool leaving = userId == m_account->userId();
    setBusy(true);
    setMessage(leaving ? QStringLiteral("Saindo da placa...") : QStringLiteral("Removendo %1...").arg(email), false);
    call(QStringLiteral("remove_device_owner"),
         {{QStringLiteral("target_device_id"), deviceId}, {QStringLiteral("owner_id"), userId}},
         [this, deviceId, email, leaving](int status, const QString &code, const QByteArray &) {
             setBusy(false);
             if (status != 200) {
                 setMessage(errorText(status, code), true);
                 return;
             }
             emit ownershipChanged();
             if (leaving) {
                 setMessage(QStringLiteral("Você saiu desta placa. Os dados dela foram apagados deste aparelho "
                                           "(continuam na nuvem para os outros donos)."), false);
                 if (deviceId == m_deviceId) {
                     ++m_loadGeneration;
                     m_owners.clear();
                     emit ownersChanged();
                 }
                 return;
             }
             setMessage(QStringLiteral("%1 não é mais dono desta placa.").arg(email), false);
             if (deviceId == m_deviceId) {
                 load(deviceId);
             }
         });
}

void BoardOwners::clearMessage()
{
    if (!m_busy) {
        setMessage(QString(), false);
    }
}

// ── Auxiliares ─────────────────────────────────────────────────────────────
void BoardOwners::setLoading(bool loading)
{
    if (m_loading != loading) {
        m_loading = loading;
        emit stateChanged();
    }
}

void BoardOwners::setBusy(bool busy)
{
    if (m_busy != busy) {
        m_busy = busy;
        emit stateChanged();
    }
}

void BoardOwners::setMessage(const QString &message, bool failed)
{
    if (m_message != message || m_failed != failed) {
        m_message = message;
        m_failed = failed;
        emit stateChanged();
    }
}
