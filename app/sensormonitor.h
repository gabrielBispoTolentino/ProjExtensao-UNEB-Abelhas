#pragma once

#include "account.h"
#include "boardowners.h"
#include "cloudsync.h"
#include "outsideweather.h"
#include "sensorreadingstore.h"

#ifdef HAVE_QT_BLUETOOTH
#include "blesensorclient.h"
#endif

#include <QJsonObject>
#include <QObject>
#include <QMap>
#include <QSet>
#include <QUrl>
#include <QVariantList>

// Junta as leituras do Supabase (via CloudSync) e das placas por perto (via
// Bluetooth), mantém o banco local - espelho do Supabase mais os registros do
// Bluetooth ainda não enviados - e entrega ao QML a mais recente de cada placa.
//
// Tudo depende da conta (Account): sem ela, nada sincroniza nem procura
// placas. A lista mostra as placas da conta e, para poder adicioná-las, as
// placas conectadas por Bluetooth que ainda não são dela (owned: false).
// Ao sair da conta ou entrar com outra, o que veio da nuvem é apagado deste
// aparelho; os registros do Bluetooth ainda não enviados ficam, para subir.
class SensorMonitor : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    // Estado das conexões mostrado ao usuário (texto + estado para os ícones).
    Q_PROPERTY(bool cloudConnected READ cloudConnected NOTIFY connectionChanged)
    Q_PROPERTY(QString cloudStatusText READ cloudStatusText NOTIFY connectionChanged)
    Q_PROPERTY(bool bleConnected READ bleConnected NOTIFY connectionChanged)
    Q_PROPERTY(QString bleStatusText READ bleStatusText NOTIFY connectionChanged)
    // Tela "Limpar dados".
    Q_PROPERTY(bool cloudConfigured READ cloudConfigured CONSTANT)
    Q_PROPERTY(bool cleaning READ cleaning NOTIFY cleanupChanged)
    Q_PROPERTY(QString cleanupMessage READ cleanupMessage NOTIFY cleanupChanged)
    Q_PROPERTY(bool cleanupFailed READ cleanupFailed NOTIFY cleanupChanged)

public:
    explicit SensorMonitor(QObject *parent = nullptr);

    void start(const QString &databasePath);
    Account *account() { return &m_account; }
    BoardOwners *boardOwners() { return &m_owners; }
#ifdef HAVE_QT_BLUETOOTH
    BleSensorClient *bleClient() { return &m_bleClient; }
#endif
    OutsideWeather *outsideWeather() { return &m_weather; }
    // A placa é da conta (só os donos atualizam o firmware dela).
    bool isOwnedDevice(const QString &deviceId) const { return m_owned.contains(deviceId); }

    // Tela da placa: estatísticas e dados do gráfico. rangeHours <= 0 = todas as leituras.
    Q_INVOKABLE QVariantMap deviceStats(const QString &deviceId, int rangeHours);
    Q_INVOKABLE QVariantMap deviceSeries(const QString &deviceId, int rangeHours, int maxPoints);

    // Limpeza: leituras de uma placa ("" = todas) mais antigas que
    // olderThanDays (0 = todas), neste aparelho e/ou no Supabase.
    // localDataCount: {count, pending (nunca enviados)} neste aparelho.
    Q_INVOKABLE QVariantMap localDataCount(const QString &deviceId, int olderThanDays);
    Q_INVOKABLE void cleanData(const QString &deviceId, int olderThanDays, bool local, bool cloud);
    Q_INVOKABLE void clearCleanupMessage();

    // Exportação: leituras de uma placa ("" = todas) das últimas rangeHours
    // (0 = todas) num arquivo CSV escolhido pelo usuário (no Android, uma
    // URL content:// do seletor de arquivos). Devolve {ok, message}.
    Q_INVOKABLE QVariantMap exportCsv(const QUrl &file, const QString &deviceId, int rangeHours);
    Q_INVOKABLE int exportCount(const QString &deviceId, int rangeHours);
    bool cloudConfigured() const;
    bool cleaning() const { return m_cleaning; }
    QString cleanupMessage() const { return m_cleanupMessage; }
    bool cleanupFailed() const { return m_cleanupFailed; }

    QVariantList devices() const;
    bool cloudConnected() const;
    QString cloudStatusText() const;
    bool bleConnected() const;
    QString bleStatusText() const;
    // Resumo curto para a notificação do Android (AndroidBackground).
    QString backgroundStatusText() const;
    // O pedido de permissão do Bluetooth já foi respondido (ou não existe).
    bool blePermissionAnswered() const;

signals:
    void connectionChanged();
    void devicesChanged();
    void deviceReadingAdded(const QString &deviceId);   // um registro novo foi guardado
    void cleanupChanged();
    void dataCleaned();                                 // leituras foram apagadas
private slots:
    void setStatus(const QString &status);
    void logMessage(const QString &message);
    void handleBleMessage(const QString &key, const QByteArray &payload);
    void handleBleControl(const QString &key, const QJsonObject &message);
    void handleBleDevicesChanged();
    void handleCloudReadings(const QList<SensorPayload> &readings);
    void handleRemoteDeleteFinished(CloudSync::DeleteResult result, qint64 deleted, int httpStatus);
    void handleOwnersRefreshed(const QStringList &added, const QStringList &removed);
    void handleSignedInChanged();

private:
    // Serviços que só rodam com a conta aberta (nuvem, Bluetooth, clima).
    void startServices();
    // Outra conta neste aparelho: apaga o que veio da nuvem e recomeça a sincronização.
    void prepareForAccount();
    void forgetCloudData();
    void loadOwnedDevices();
    bool isVisible(const QString &deviceId) const;
    bool isNearby(const QString &deviceId) const;
    // Apaga localmente as leituras da limpeza em curso; *deleted, ou false + mensagem.
    bool deleteLocalReadings(int *deleted, QString *errorMessage);
    void finishCleanup(const QString &message, bool failed);
    void loadLatestReadings();
    void showLatestOf(const QString &deviceId, const QString &source);
    void refreshRange(const QString &deviceId);
    void applyReading(const StoredSensorReading &reading, const QString &source);

    QMap<QString, StoredSensorReading> m_devices;   // leitura mais recente de cada placa
    QMap<QString, QString> m_deviceSources;         // deviceId -> "CLOUD" / "BLE"
    QSet<QString> m_owned;                          // placas da conta (cópia local)
    QMap<QString, QString> m_bleDevices;            // conexão Bluetooth -> deviceId
    // Temperatura mín./máx. dos registros das últimas 24 h, por placa (a faixa
    // de cada cartão). Atualizada quando chega um registro, não a cada valor ao vivo.
    struct TemperatureRange { double min = 0.0; double max = 0.0; };
    QMap<QString, TemperatureRange> m_ranges;
    // Despejo do SD pelo Bluetooth, por conexão. O lote só é confirmado se
    // todos os registros dele chegaram e foram guardados; senão a placa o
    // manda de novo depois do tempo limite.
    struct DumpState {
        int received = 0;        // registros de lotes já confirmados (para a tela)
        int sdRecords = 0;       // registros com "sd": true desde o último fim de lote
        int allRecords = 0;      // todos os registros desde então (firmware antigo, sem "sd")
        bool sdFlagSeen = false; // a placa marca os registros do despejo
        bool storeFailed = false;
    };
    QMap<QString, DumpState> m_dumps;
    int dumpReceivedTotal() const;
    Account m_account;
    SensorReadingStore m_store;
    CloudSync m_cloud;
    BoardOwners m_owners;
    OutsideWeather m_weather;
#ifdef HAVE_QT_BLUETOOTH
    BleSensorClient m_bleClient;
#endif
    QString m_status;   // última mensagem do log (não repete a mesma)
    bool m_storeOpen = false;
    bool m_servicesStarted = false;

    // Limpeza em andamento (primeiro a parte da nuvem, depois a local).
    bool m_cleaning = false;
    bool m_cleanupLocal = false;
    QString m_cleanupDeviceId;
    QDateTime m_cleanupBefore;
    QString m_cleanupMessage;
    bool m_cleanupFailed = false;
};
