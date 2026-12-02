// O caminho do Bluetooth no SensorMonitor: o que chega da placa é guardado
// (registros) ou só mostrado (valores ao vivo), e cada lote do despejo do SD
// só é confirmado à placa depois de guardado. A confirmação é observada pela
// contagem de "registros guardados recebidos" na notificação do Android
// (backgroundStatusText), que só sobe quando o lote é confirmado.

#include "sensormonitor.h"
#include "testutil.h"

#ifdef HAVE_QT_BLUETOOTH
#include "boardcontrol.h"
#endif

#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTest>

using namespace testutil;

namespace {

const QString key = QStringLiteral("AA:BB:CC:DD:EE:FF");

void bleLine(SensorMonitor &monitor, const QByteArray &line)
{
    QVERIFY(QMetaObject::invokeMethod(&monitor, "handleBleMessage", Q_ARG(QString, key), Q_ARG(QByteArray, line)));
}

void bleControl(SensorMonitor &monitor, const QJsonObject &message)
{
    QVERIFY(QMetaObject::invokeMethod(&monitor, "handleBleControl", Q_ARG(QString, key), Q_ARG(QJsonObject, message)));
}

QJsonObject batchEnd(int pos, int count)
{
    return {{"type", "dump"}, {"pos", pos}, {"count", count}, {"left", 0}};
}

int stored(SensorMonitor &monitor)
{
    return monitor.localDataCount(QString(), 0).value("count").toInt();
}

int pendingStored(SensorMonitor &monitor)
{
    return monitor.localDataCount(QString(), 0).value("pending").toInt();
}

} // namespace

class TestMonitor : public QObject
{
    Q_OBJECT

    QTemporaryDir dir;

private slots:
    void liveValueUpdatesCardOnly()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("live.db"));
        bleLine(monitor, liveLine(32.5, 50.7, secsAgo(1)));
        QCOMPARE(stored(monitor), 0);
        const QVariantList devices = monitor.devices();
        QCOMPARE(devices.size(), 1);
        QCOMPARE(devices[0].toMap().value("tempDht").toDouble(), 32.5);
        QCOMPARE(devices[0].toMap().value("source").toString(), QStringLiteral("BLE"));
    }

    void recordIsStoredForUpload()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("record.db"));
        bleLine(monitor, recordLine(20, 1, 32.5, 50.7, secsAgo(60)));
        QCOMPARE(stored(monitor), 1);
        QCOMPARE(pendingStored(monitor), 1);
        bleLine(monitor, recordLine(20, 1, 32.5, 50.7, secsAgo(60)));   // repetido
        QCOMPARE(stored(monitor), 1);
    }

    void brokenLineIsIgnored()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("broken.db"));
        bleLine(monitor, "{\"deviceId\":\"X\",\"tempD");
        QCOMPARE(stored(monitor), 0);
        QVERIFY(monitor.devices().isEmpty());
    }

    void olderRecordDoesNotReplaceNewerCard()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("order.db"));
        bleLine(monitor, recordLine(20, 5, 33.0, 50, secsAgo(60)));
        bleLine(monitor, recordLine(20, 1, 29.0, 50, secsAgo(3600)));   // do despejo, mais antigo
        QCOMPARE(stored(monitor), 2);
        QCOMPARE(monitor.devices()[0].toMap().value("tempDht").toDouble(), 33.0);
    }

    void dumpBatchIsAcknowledgedAfterStoring()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("dump.db"));
        for (int seq = 1; seq <= 3; ++seq) {
            bleLine(monitor, sdLine(20, seq, 32, 50, secsAgo(600 - seq)));
        }
        bleControl(monitor, batchEnd(300, 3));
        QCOMPARE(stored(monitor), 3);
        QVERIFY2(monitor.backgroundStatusText().contains("registros guardados na placa (3)"),
                 qPrintable(monitor.backgroundStatusText()));

        for (int seq = 4; seq <= 5; ++seq) {
            bleLine(monitor, sdLine(20, seq, 32, 50, secsAgo(600 - seq)));
        }
        bleControl(monitor, batchEnd(500, 2));
        QVERIFY(monitor.backgroundStatusText().contains("(5)"));

        bleControl(monitor, {{"type", "dump"}, {"done", true}});
        QVERIFY2(!monitor.backgroundStatusText().contains("guardados na placa"), qPrintable(monitor.backgroundStatusText()));
        QCOMPARE(stored(monitor), 5);
        QCOMPARE(pendingStored(monitor), 5);
    }

    void resentBatchDoesNotDuplicate()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("resend.db"));
        for (int round = 0; round < 2; ++round) {
            for (int seq = 1; seq <= 3; ++seq) {
                bleLine(monitor, sdLine(20, seq, 32, 50, secsAgo(600 - seq)));
            }
            bleControl(monitor, batchEnd(300, 3));
        }
        QCOMPARE(stored(monitor), 3);
    }

    void batchIsNotAcknowledgedWhenStoringFails()
    {
        SensorMonitor monitor;
        const QString path = dir.filePath("fail.db");
        monitor.start(path);
        // Banco quebrado por fora (ex.: disco cheio): os INSERTs falham.
        {
            QSqlDatabase other = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("breaker"));
            other.setDatabaseName(path);
            QVERIFY(other.open());
            QVERIFY(QSqlQuery(other).exec(QStringLiteral("DROP TABLE sensor_readings")));
            other.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("breaker"));

        bleLine(monitor, sdLine(20, 1, 32, 50, secsAgo(60)));
        bleControl(monitor, batchEnd(100, 1));
        QVERIFY2(!monitor.backgroundStatusText().contains("guardados na placa"),
                 "a batch that was not stored must not be acknowledged");
    }

    void wifiAnswerIsNotABatch()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("wifi.db"));
        bleControl(monitor, {{"type", "dump"}, {"state", "wifi"}});
        QVERIFY(!monitor.backgroundStatusText().contains("guardados na placa"));
    }

    void batchWithAMissingRecord()
    {
        // Uma linha se perdeu no caminho (pedaço corrompido): o lote diz
        // count = 3 mas só chegaram 2. Sem confirmação, a placa reenvia.
        SensorMonitor monitor;
        monitor.start(dir.filePath("missing.db"));
        bleLine(monitor, sdLine(20, 1, 32, 50, secsAgo(300)));
        bleLine(monitor, "{\"deviceId\":\"3076F590C1D0\",\"tem");   // registro 2 corrompido
        bleLine(monitor, sdLine(20, 3, 32, 50, secsAgo(100)));
        bleControl(monitor, batchEnd(300, 3));
        QCOMPARE(stored(monitor), 2);
        QVERIFY2(!monitor.backgroundStatusText().contains("guardados na placa"), "incomplete batch acknowledged");

        // O reenvio chega completo: confirmado.
        for (int seq = 1; seq <= 3; ++seq) {
            bleLine(monitor, sdLine(20, seq, 32, 50, secsAgo(400 - 100 * seq)));
        }
        bleControl(monitor, batchEnd(300, 3));
        QCOMPARE(stored(monitor), 3);
        QVERIFY(monitor.backgroundStatusText().contains("guardados na placa (3)"));
    }

    void liveRecordDoesNotHideAMissingOne()
    {
        // Um registro novo (ao vivo) chega no meio do lote: não pode contar
        // no lugar do registro do SD que se perdeu.
        SensorMonitor monitor;
        monitor.start(dir.filePath("mixed.db"));
        bleLine(monitor, sdLine(20, 1, 32, 50, secsAgo(300)));
        bleLine(monitor, recordLine(20, 9, 32, 50, secsAgo(1)));        // ao vivo, sem "sd"
        bleLine(monitor, sdLine(20, 3, 32, 50, secsAgo(100)));          // o 2 se perdeu
        bleControl(monitor, batchEnd(300, 3));
        QVERIFY2(!monitor.backgroundStatusText().contains("guardados na placa"), "live record counted as a dump record");
    }

    void oldFirmwareWithoutSdFlag()
    {
        // Firmware 1.4.0 e anteriores não marcam os registros do despejo:
        // contam todos os registros do lote.
        SensorMonitor monitor;
        monitor.start(dir.filePath("oldfw.db"));
        for (int seq = 1; seq <= 3; ++seq) {
            bleLine(monitor, recordLine(20, seq, 32, 50, secsAgo(600 - seq)));
        }
        bleControl(monitor, batchEnd(300, 3));
        QVERIFY(monitor.backgroundStatusText().contains("guardados na placa (3)"));
    }

#ifdef HAVE_QT_BLUETOOTH
    // Endereço digitado para conectar direto, sem a busca (celulares que não acham a placa).
    void bluetoothAddressIsNormalized()
    {
        const QString address = QStringLiteral("A4:CF:12:34:56:7A");
        QCOMPARE(BleSensorClient::normalizeAddress("a4:cf:12:34:56:7a"), address);
        QCOMPARE(BleSensorClient::normalizeAddress(" A4-CF-12-34-56-7A "), address);
        QCOMPARE(BleSensorClient::normalizeAddress("a4cf1234567a"), address);
        QVERIFY(BleSensorClient::normalizeAddress("A4:CF:12:34:56").isEmpty());
        QVERIFY(BleSensorClient::normalizeAddress("A4:CF:12:34:56:7A:00").isEmpty());
        QVERIFY(BleSensorClient::normalizeAddress("A4:CF:12:34:56:7G").isEmpty());
        QVERIFY(BleSensorClient::normalizeAddress("00:00:00:00:00:00").isEmpty());
        QVERIFY(BleSensorClient::normalizeAddress("").isEmpty());
    }

    void directAddressesAreRemembered()
    {
        const QString path = dir.filePath("direct.db");
        const QStringList saved{QStringLiteral("A4:CF:12:34:56:7A")};
        {
            SensorMonitor monitor;
            monitor.start(path);
            BleSensorClient *ble = monitor.bleClient();
            QCOMPARE(ble->addDirectAddress("a4cf1234567a"), saved.first());
            QVERIFY(ble->addDirectAddress("not an address").isEmpty());
            QCOMPARE(ble->addDirectAddress("A4:CF:12:34:56:7A"), saved.first());   // repetido
            QCOMPARE(ble->directAddresses(), saved);
        }
        {
            SensorMonitor monitor;
            monitor.start(path);
            QCOMPARE(monitor.bleClient()->directAddresses(), saved);
            monitor.bleClient()->removeDirectAddress(saved.first());
        }
        SensorMonitor monitor;
        monitor.start(path);
        QVERIFY(monitor.bleClient()->directAddresses().isEmpty());
    }

    // Lista de aparelhos por perto (para escolher a placa quando ela não é
    // reconhecida): a busca é simulada chamando os slots do cliente.
    void nearbyDevicesAreListed()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("nearby.db"));
        BleSensorClient *ble = monitor.bleClient();
        BoardControl control(ble);

        const auto discover = [ble](const QString &address, const QString &name, qint16 rssi) {
            QBluetoothDeviceInfo info(QBluetoothAddress(address), name, 0);
            info.setCoreConfigurations(QBluetoothDeviceInfo::LowEnergyCoreConfiguration);
            info.setRssi(rssi);
            QVERIFY(QMetaObject::invokeMethod(ble, "onDeviceDiscovered", Q_ARG(QBluetoothDeviceInfo, info)));
        };
        const auto addresses = [&control]() {
            QStringList list;
            for (const QVariant &entry : control.nearbyDevices())
                list.append(entry.toMap().value("address").toString());
            return list;
        };

        discover("11:00:00:00:00:04", "Relógio", -85);
        discover("11:00:00:00:00:02", "", -45);
        discover("11:00:00:00:00:01", "Fone", -50);
        discover("11:00:00:00:00:03", "Colmeia-ABCD", -90);
        discover("11:00:00:00:00:01", "", -52);   // visto de novo sem o nome: fica o anterior

        // Placa primeiro; depois sinal forte antes de fraco; com nome antes de sem nome.
        QCOMPARE(addresses(), (QStringList{"11:00:00:00:00:03", "11:00:00:00:00:01",
                                           "11:00:00:00:00:02", "11:00:00:00:00:04"}));
        const QVariantMap board = control.nearbyDevices().at(0).toMap();
        QVERIFY(board.value("isBoard").toBool());
        QCOMPARE(board.value("signal").toInt(), 1);   // fraco
        const QVariantMap phone = control.nearbyDevices().at(1).toMap();
        QCOMPARE(phone.value("name").toString(), QStringLiteral("Fone"));
        QCOMPARE(phone.value("signal").toInt(), 3);   // forte
        QVERIFY(!phone.value("isBoard").toBool());

        // Nova busca em que só o fone aparece: os outros saem ao fim dela.
        QVERIFY(QMetaObject::invokeMethod(ble, "startScan"));
        discover("11:00:00:00:00:01", "Fone", -50);
        QVERIFY(QMetaObject::invokeMethod(ble, "onScanFinished"));
        QCOMPARE(addresses(), QStringList{"11:00:00:00:00:01"});
    }
#endif

    void statusTextForTheNotification()
    {
        SensorMonitor monitor;
        monitor.start(dir.filePath("status.db"));
        // Supabase dos testes não está rodando: tudo "para enviar".
        bleLine(monitor, recordLine(20, 1, 32, 50, secsAgo(60)));
        bleLine(monitor, recordLine(20, 2, 32, 50, secsAgo(30)));
        QTRY_VERIFY_WITH_TIMEOUT(monitor.backgroundStatusText().contains("2 registros"), 5000);
    }
};

QTEST_MAIN(TestMonitor)
#include "tst_monitor.moc"
