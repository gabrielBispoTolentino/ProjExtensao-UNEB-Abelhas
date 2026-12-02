#pragma once

#include "sensorpayload.h"

#include <QDateTime>
#include <QList>
#include <QPair>
#include <QSqlDatabase>
#include <QString>
#include <QVariant>
#include <QVariantMap>

class QIODevice;

// Uma linha da tabela local sensor_readings.
struct StoredSensorReading
{
    qint64 id = 0;
    QString recordedAt;
    double tempDht = 0.0;
    double humidity = 0.0;
    QString deviceId;
    QString deviceName;
};

// Banco SQLite local: espelho do Supabase + cópia dos registros recebidos
// por Bluetooth que ainda não subiram. Estatísticas e gráficos leem daqui.
class SensorReadingStore
{
public:
    SensorReadingStore();
    ~SensorReadingStore();

    bool open(const QString &path, QString *errorMessage);

    // ── Gravação ───────────────────────────────────────────────────────────
    // Guarda um registro. fromCloud: veio do Supabase, então já está
    // sincronizado; senão (Bluetooth) fica aguardando envio.
    // *inserted é false quando o registro já existia (mesmo
    // device/boot/seq); se a cópia veio da nuvem, ele passa a sincronizado.
    bool insertReading(const SensorPayload &reading, bool fromCloud, bool *inserted, QString *errorMessage);
    // O mesmo para um lote vindo da nuvem, numa única transação.
    bool insertCloudReadings(const QList<SensorPayload> &readings, QString *errorMessage);

    // Leitura mais recente de cada placa / de uma placa.
    bool latestReadings(QList<StoredSensorReading> *readings, QString *errorMessage);
    bool latestReading(const QString &deviceId, StoredSensorReading *reading, bool *found,
                       QString *errorMessage);

    // ── Envio ao Supabase ──────────────────────────────────────────────────
    // Registros recebidos por Bluetooth que o Supabase ainda não tem.
    struct PendingUpload {
        qint64  localId = 0;
        QString deviceId;
        QString deviceName;
        QString recordedAt;   // ISO, UTC
        double  temperature = 0.0;
        QVariant humidity;    // pode ser NULL
        qint64  boot = 0;
        qint64  seq = 0;
    };
    bool pendingUploads(int limit, QList<PendingUpload> *uploads, QString *errorMessage);
    bool pendingUploadCount(int *count, QString *errorMessage);
    bool markSynced(const QList<qint64> &localIds, QString *errorMessage);
    // O Supabase recusou este registro (ex.: dado inválido): não tentar de novo.
    bool markRejected(qint64 localId, QString *errorMessage);
    bool rejectedCount(int *count, QString *errorMessage);

    // ── Limpeza ────────────────────────────────────────────────────────────
    // Leituras de uma placa (todas, com deviceId vazio) gravadas antes de
    // `before` (qualquer data, se inválido). *pending: quantas delas nunca
    // foram enviadas ao Supabase.
    bool countReadings(const QString &deviceId, const QDateTime &before, int *count, int *pending,
                       QString *errorMessage);
    // Apaga essas leituras e compacta o arquivo para liberar o espaço.
    bool deleteReadings(const QString &deviceId, const QDateTime &before, int *deleted,
                        QString *errorMessage);

    // Apaga as leituras que já estão na nuvem (ou que ela recusou) de uma
    // placa, de todas (deviceId vazio) ou, com notOwned, das placas que não
    // estão em owned_devices. Os registros ainda não enviados ficam, para
    // subirem. Usado ao trocar de conta e quando uma placa sai da conta.
    bool deleteSyncedReadings(const QString &deviceId, bool notOwned, int *deleted, QString *errorMessage);

    // ── Placas da conta ────────────────────────────────────────────────────
    // Cópia local da lista de placas da conta (device_owners no Supabase),
    // para o app saber o que mostrar também sem internet. historyComplete:
    // o histórico da placa já foi baixado inteiro.
    struct OwnedDevice {
        QString deviceId;
        bool historyComplete = false;
    };
    bool ownedDevices(QList<OwnedDevice> *devices, QString *errorMessage) const;
    bool setOwnedDevice(const QString &deviceId, bool historyComplete, QString *errorMessage);
    bool removeOwnedDevice(const QString &deviceId, QString *errorMessage);
    bool clearOwnedDevices(QString *errorMessage);

    // Tabelinha chave/valor do controle de sincronização (ex.: último id do Supabase).
    QString syncValue(const QString &key) const;
    bool setSyncValue(const QString &key, const QString &value, QString *errorMessage);

    // ── Consultas para a tela ──────────────────────────────────────────────
    // Resumo das leituras de uma placa desde `since` (todas, se inválido):
    // quantidade, período e, para temperatura e umidade, atual, média,
    // mín./máx. (+ quando), desvio padrão, variação e a correlação entre elas.
    // Com temperatura externa guardada, temperature também traz
    // outsideAverage/Min/Max e outsideDifference (média de colmeia - externa).
    bool readingStats(const QString &deviceId, const QDateTime &since,
                      QVariantMap *stats, QString *errorMessage);
    // Menor/maior temperatura de uma placa desde `since` (*count 0 = nenhuma).
    bool temperatureRange(const QString &deviceId, const QDateTime &since,
                          double *min, double *max, int *count, QString *errorMessage);
    // Leituras agrupadas em até maxPoints intervalos de tempo, da mais antiga
    // para a mais nova: {bucketMs, firstMs, lastMs, points: [{t (ms desde a
    // época), temp, hum}]}; firstMs/lastMs são a primeira e a última leitura.
    bool readingSeries(const QString &deviceId, const QDateTime &since, int maxPoints,
                       QVariantMap *series, QString *errorMessage);

    // ── Temperatura externa (Open-Meteo, ver OutsideWeather) ───────────────
    // Uma temperatura por hora cheia (segundos desde a época, UTC) no local
    // do apiário. As leituras usam a hora cheia mais próxima.
    bool saveOutsideTemperatures(const QList<QPair<qint64, double>> &hours, QString *errorMessage);
    bool clearOutsideTemperatures(QString *errorMessage);
    // Primeira e última hora guardadas (segundos; 0 = nenhuma).
    bool outsideTemperatureBounds(qint64 *firstSecs, qint64 *lastSecs, QString *errorMessage);
    // Leitura mais antiga de todas as placas (segundos; 0 = nenhuma): até
    // onde o histórico externo precisa voltar.
    bool oldestReadingSecs(qint64 *secs, QString *errorMessage);
    // Médias em intervalos de bucketMs entre fromMs e toMs, da mais antiga
    // para a mais nova: [{t (ms desde a época), temp}].
    bool outsideSeries(qint64 fromMs, qint64 toMs, qint64 bucketMs, QVariantList *points,
                       QString *errorMessage);

    // ── Exportação ─────────────────────────────────────────────────────────
    // Escreve em CSV as leituras de uma placa (todas, com deviceId vazio)
    // desde `since` (todas, se inválido), no formato que o Excel e o
    // LibreOffice em português abrem direto: UTF-8 com BOM, ";" entre
    // colunas, vírgula decimal. *count: linhas escritas.
    bool exportCsv(QIODevice *device, const QString &deviceId, const QDateTime &since, int *count,
                   QString *errorMessage);
    // Quantas linhas exportCsv escreveria.
    bool countExportRows(const QString &deviceId, const QDateTime &since, int *count, QString *errorMessage);

private:
    bool createSchema(QString *errorMessage);
    bool ensureColumn(const QString &name, const QString &definition, QString *errorMessage,
                      bool *added = nullptr);
    void setSqlError(const QString &context, const QSqlError &error, QString *errorMessage) const;

    QString m_connectionName;
    QSqlDatabase m_database;
};
