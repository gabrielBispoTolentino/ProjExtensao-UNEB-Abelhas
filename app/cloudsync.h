#pragma once

#include "sensorpayload.h"

#include <QDateTime>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>
#include <QTimer>

class Account;
class QJsonArray;
class QNetworkReply;
class SensorReadingStore;

// Mantém o banco local em dia com o Supabase, a cópia de referência
// compartilhada por todos os celulares e PCs:
//
//  * placas da conta: a cada poucos segundos confere de quais placas a conta
//    é dona (device_owners) e guarda a lista no banco local. O Supabase só
//    entrega os registros dessas placas;
//  * baixar: busca as linhas novas no Supabase desde a última vista (pelo
//    id, então envios atrasados de leituras antigas também chegam) e as
//    entrega ao SensorMonitor, que guarda e atualiza a tela. As linhas dos
//    últimos ~2 minutos são conferidas de novo: dois envios simultâneos
//    podem aparecer fora da ordem de id, e uma linha pulada pelo cursor
//    nunca chegaria;
//  * histórico: uma placa que entra na conta depois (adicionada por
//    Bluetooth ou por outro dono) tem registros com id menor que o cursor.
//    Eles são baixados à parte, placa por placa;
//  * enviar: sobe os registros que chegaram por Bluetooth enquanto a placa
//    estava sem internet. O Supabase ignora os que já tem (mesmo
//    device/boot/seq), então placa, celular e PC podem enviar o mesmo
//    registro sem problema.
//
// Sem conta aberta (Account::signedIn), os pedidos vão só com a chave
// pública: os envios funcionam, mas o Supabase não entrega nenhum registro.
//
// "Offline" significa que o servidor não foi alcançado. Um servidor que
// responde mas recusa os dados é informado à parte, com novas tentativas cada
// vez mais espaçadas, e um único registro ruim é separado para não travar os
// outros envios. Um token vencido (HTTP 401) não é culpa dos dados: a conta
// o renova e o pedido vai de novo depois.
class CloudSync : public QObject
{
    Q_OBJECT

public:
    CloudSync(SensorReadingStore *store, Account *account, QObject *parent = nullptr);

    static bool isConfigured();

    void start();
    // Para de sincronizar (a conta saiu). Pedidos em andamento são descartados.
    void stop();
    // Esquece o cursor e a lista de placas: a próxima sincronização começa do
    // zero (outra conta).
    void resetSyncState();
    // Confere agora as placas da conta (uma acabou de entrar ou sair).
    void refreshOwners();

    bool isOnline() const { return m_online; }
    bool hasServerError() const { return !m_pullError.isEmpty(); }
    int pendingCount() const { return m_pendingCount; }
    int rejectedCount() const { return m_rejectedCount; }

    // Um registro foi guardado localmente (Bluetooth): enviar em breve.
    void scheduleUpload();

    // Leituras foram apagadas do banco local: não baixá-las de novo (a
    // janela de conferência traria as mais recentes de volta).
    void localReadingsDeleted();

    // Apaga leituras no Supabase pela função delete_readings, que só apaga
    // das placas da conta (supabase/schema.sql). Mesmos filtros de
    // SensorReadingStore::deleteReadings. Termina com remoteDeleteFinished.
    enum class DeleteResult { Done, Offline, NotOwner, NotSignedIn, NotInstalled, ServerError };
    void deleteRemote(const QString &deviceId, const QDateTime &before);

signals:
    void readingsReceived(const QList<SensorPayload> &readings);
    void stateChanged();          // online / erro / pendentes / recusados mudou
    void logMessage(const QString &message);
    // A lista de placas da conta foi conferida (added/removed: o que mudou;
    // ambos vazios quando nada mudou). A cópia local já está atualizada.
    void ownersRefreshed(const QStringList &added, const QStringList &removed);
    // deleted: linhas apagadas, também quando parou no meio (result != Done).
    // httpStatus: preenchido em ServerError.
    void remoteDeleteFinished(CloudSync::DeleteResult result, qint64 deleted, int httpStatus);

private:
    bool accountActive() const;
    void tick();
    void fetchOwners();
    void onOwnersFinished(QNetworkReply *reply, int generation);
    void startBackfill();
    void backfillPage();
    void onBackfillFinished(QNetworkReply *reply, int generation);
    void pull(bool continuation = false);
    void onPullFinished(QNetworkReply *reply, int generation);
    // Converte linhas do Supabase em leituras; *lastId / *latestInsertedAt
    // avançam até as maiores vistas.
    static QList<SensorPayload> readingsFromRows(const QJsonArray &rows, qint64 *lastId, QDateTime *latestInsertedAt);
    // Erro de um pedido de leitura (placas, download, histórico).
    void handleReadError(QNetworkReply *reply, const QString &what);
    void deleteRemoteBatch();
    void onDeleteBatchFinished(QNetworkReply *reply);
    void push();
    void onPushFinished(QNetworkReply *reply, const QList<qint64> &localIds);
    void retryPushLater();
    QNetworkRequest request(const QString &pathAndQuery) const;
    void setOnline(bool online);
    void setPullError(const QString &error);
    void refreshCounts();

    SensorReadingStore    *m_store;
    Account               *m_account;
    QNetworkAccessManager  m_network;
    QTimer                 m_pullTimer;
    QTimer                 m_pushTimer;
    bool                   m_started = false;

    // Cursor do download: maior id visto e inserted_at mais recente visto
    // (para a janela de conferência).
    qint64                 m_lastRemoteId = 0;
    QDateTime              m_latestInsertedAt;
    // A conferência nunca volta antes deste ponto (definido após apagar localmente).
    QDateTime              m_recheckFloor;
    // Muda a cada limpeza local, parada ou troca de conta: respostas de
    // pedidos feitos antes são descartadas.
    int                    m_generation = 0;
    bool                   m_pulling = false;
    bool                   m_pullSent = false;     // algum download já foi pedido nesta sincronização
    QString                m_pullError;

    // Placas da conta. Os downloads só começam depois da primeira conferência.
    bool                   m_fetchingOwners = false;
    bool                   m_ownersKnown = false;
    // Histórico em download: placa e maior id já recebido dela.
    QString                m_backfillDevice;
    qint64                 m_backfillCursor = 0;

    bool                   m_pushing = false;
    int                    m_batchLimit;        // diminui enquanto isola um registro recusado
    int                    m_pushRetryMs;       // cresce a cada envio que falha
    bool                   m_pushWaitsForNetwork = false;

    // Limpeza remota em andamento (um lote por requisição).
    bool                   m_deleting = false;
    QString                m_deleteDeviceId;
    QDateTime              m_deleteBefore;
    qint64                 m_deletedCount = 0;

    bool                   m_online = false;
    int                    m_pendingCount = 0;
    int                    m_rejectedCount = 0;
};
