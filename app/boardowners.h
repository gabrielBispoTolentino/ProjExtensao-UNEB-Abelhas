#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVariantList>

#include <functional>

class Account;
class QNetworkReply;

// Donos de uma placa, pelas funções do Supabase (supabase/schema.sql):
//
//  * claim(): a conta de quem está no app vira dona de uma placa conectada
//    por Bluetooth;
//  * load() / owners: os donos de uma placa (só para um dono dela);
//  * invite(): adiciona outra conta, pelo e-mail, como dona;
//  * remove(): tira um dono (ou a própria conta, para sair da placa).
//
// Todos os donos têm os mesmos direitos. Cada mudança aceita emite
// ownershipChanged, para o CloudSync conferir na hora as placas da conta (e
// baixar o histórico de uma placa nova).
class BoardOwners : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString deviceId READ deviceId NOTIFY ownersChanged)
    // [{userId, email, isMe, since (ms desde a época)}]
    Q_PROPERTY(QVariantList owners READ owners NOTIFY ownersChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY stateChanged)

public:
    explicit BoardOwners(Account *account, QObject *parent = nullptr);

    QString deviceId() const { return m_deviceId; }
    QVariantList owners() const { return m_owners; }
    bool loading() const { return m_loading; }
    bool busy() const { return m_busy; }
    QString message() const { return m_message; }
    bool failed() const { return m_failed; }

    Q_INVOKABLE void load(const QString &deviceId);
    Q_INVOKABLE void claim(const QString &deviceId);
    Q_INVOKABLE void invite(const QString &deviceId, const QString &email);
    Q_INVOKABLE void remove(const QString &deviceId, const QString &userId);
    Q_INVOKABLE void clearMessage();

signals:
    void ownersChanged();
    void stateChanged();
    void ownershipChanged();
    void claimFinished(const QString &deviceId, bool ok);
    void logMessage(const QString &message);

private:
    using Handler = std::function<void(int status, const QString &code, const QByteArray &body)>;

    // Chama uma função do Supabase (/rest/v1/rpc/<function>). Um token
    // vencido (401) é renovado e o pedido vai de novo, uma vez.
    void call(const QString &function, const QJsonObject &args, Handler handler, bool retried = false);
    QString errorText(int status, const QString &code) const;
    void setLoading(bool loading);
    void setBusy(bool busy);
    void setMessage(const QString &message, bool failed);

    Account *m_account;
    QNetworkAccessManager m_network;

    QString m_deviceId;
    QVariantList m_owners;
    int m_loadGeneration = 0;   // descarta respostas de uma placa aberta antes
    bool m_loading = false;
    bool m_busy = false;
    QString m_message;
    bool m_failed = false;
};
