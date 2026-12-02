// Firmware das placas publicado no GitHub (FirmwareRelease), com um servidor
// local no lugar da API (BEEDUINO_FIRMWARE_API_URL): escolha da versão entre
// as do app, rascunhos e pré-versões; comparação com a versão da placa;
// download conferido (tamanho, SHA-256, byte mágico) e MD5 para a placa.

#include "fakehttpserver.h"
#include "firmwarerelease.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

namespace {

QByteArray fakeImage(int size, char first = char(0xE9))
{
    QByteArray image(size, '\0');
    for (int i = 0; i < size; ++i) image[i] = char((i * 31 + 7) & 0xff);
    image[0] = first;
    return image;
}

} // namespace

class TestFirmwareRelease : public QObject
{
    Q_OBJECT

    FakeHttpServer server;
    QByteArray image;
    QByteArray servedImage;        // o que o servidor entrega (pode diferir do publicado)
    QString digest;                // "sha256:..." no anúncio do arquivo ("" = sem)
    int downloadStatus = 200;
    int downloads = 0;

    QJsonObject release(const QString &tag, const QStringList &assets, bool draft = false, bool pre = false)
    {
        QJsonArray list;
        for (const QString &name : assets) {
            list.append(QJsonObject{
                {"name", name},
                {"size", image.size()},
                {"digest", digest},
                {"browser_download_url", server.baseUrl() + "/download/" + name},
            });
        }
        return QJsonObject{{"tag_name", tag}, {"draft", draft}, {"prerelease", pre}, {"assets", list}};
    }

    QByteArray releases()
    {
        const QJsonArray list{
            release("v1.7.0", {"BeeDuino-1.7.0-android.apk"}),             // o app
            release("firmware-v2.1.0", {"ColmeiaMonitor-2.1.0.bin"}, true),  // rascunho
            release("firmware-v2.0.5", {"ColmeiaMonitor-2.0.5.bin"}, false, true),   // pré-versão
            release("firmware-v2.0.2", {"notas.txt"}),                       // sem o .bin
            release("firmware-v2.0.1", {"ColmeiaMonitor-2.0.1-usb.bin", "ColmeiaMonitor-2.0.1.bin"}),
            release("firmware-v1.9.0", {"ColmeiaMonitor-1.9.0.bin"}),
            release("firmware-beta", {"ColmeiaMonitor-beta.bin"}),
        };
        return QJsonDocument(list).toJson();
    }

    bool checkNow(FirmwareRelease &firmware)
    {
        QSignalSpy changed(&firmware, &FirmwareRelease::changed);
        firmware.check();
        return QTest::qWaitFor([&] { return !firmware.checking(); }, 5000);
    }

private slots:
    void init()
    {
        image = fakeImage(300 * 1024 + 17);
        servedImage = image;
        digest = "sha256:" + QCryptographicHash::hash(image, QCryptographicHash::Sha256).toHex();
        downloadStatus = 200;
        downloads = 0;
        server.requests.clear();
        if (!server.isListening()) QVERIFY(server.start());
        server.handler = [this](const FakeRequest &request) {
            if (request.path == "/releases") return FakeResponse{200, releases()};
            if (request.path == "/download/ColmeiaMonitor-2.0.1.bin") {
                ++downloads;
                return FakeResponse{downloadStatus, servedImage, "application/octet-stream"};
            }
            return FakeResponse{404, {}, "text/plain"};
        };
        qputenv("BEEDUINO_FIRMWARE_API_URL", (server.baseUrl() + "/releases").toUtf8());
    }

    void picksNewestPublishedFirmware()
    {
        FirmwareRelease firmware;
        QVERIFY(!firmware.isNewerThan(QString()));   // ainda não sabe de nenhuma
        QVERIFY(checkNow(firmware));
        QCOMPARE(firmware.latestVersion(), QStringLiteral("2.0.1"));
        QCOMPARE(firmware.size(), qint64(image.size()));
        const FakeRequest request = server.requests.last();
        QVERIFY(request.headers.value("user-agent").startsWith("BeeDuino/"));
    }

    void comparesWithTheBoardVersion()
    {
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QVERIFY(firmware.isNewerThan(QString()));          // firmware antigo, sem versão
        QVERIFY(firmware.isNewerThan(QStringLiteral("2.0.0")));
        QVERIFY(firmware.isNewerThan(QStringLiteral("1.10.3")));
        QVERIFY(!firmware.isNewerThan(QStringLiteral("2.0.1")));
        QVERIFY(!firmware.isNewerThan(QStringLiteral("2.1.0")));   // placa com versão de teste
    }

    void noNetworkKeepsWhatItKnew()
    {
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        server.close();
        QVERIFY(checkNow(firmware));
        QCOMPARE(firmware.latestVersion(), QStringLiteral("2.0.1"));
        QVERIFY(server.start(server.serverPort()) || server.start());
    }

    void downloadIsVerifiedAndHashed()
    {
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QSignalSpy ready(&firmware, &FirmwareRelease::imageReady);
        QSignalSpy failed(&firmware, &FirmwareRelease::downloadFailed);
        firmware.download();
        QVERIFY(firmware.downloading());
        QVERIFY(ready.wait(5000));
        QCOMPARE(failed.count(), 0);
        QVERIFY(firmware.hasImage());
        QCOMPARE(firmware.image(), image);
        QCOMPARE(firmware.imageVersion(), QStringLiteral("2.0.1"));
        QCOMPARE(firmware.imageMd5Hex(), QCryptographicHash::hash(image, QCryptographicHash::Md5).toHex());

        // Na memória: a próxima placa não baixa de novo.
        firmware.download();
        QVERIFY(ready.wait(1000));
        QCOMPARE(downloads, 1);
    }

    void badDownloadsAreRefused_data()
    {
        QTest::addColumn<int>("problem");
        QTest::newRow("sha256 differs") << 0;
        QTest::newRow("incomplete") << 1;
        QTest::newRow("not a firmware") << 2;
        QTest::newRow("http error") << 3;
    }

    void badDownloadsAreRefused()
    {
        QFETCH(int, problem);
        switch (problem) {
        case 0: servedImage[1000] = char(servedImage[1000] ^ 1); break;
        case 1: servedImage.chop(10); break;
        case 2:
            image = fakeImage(4096, '<');
            servedImage = image;
            digest = "sha256:" + QCryptographicHash::hash(image, QCryptographicHash::Sha256).toHex();
            break;
        case 3: downloadStatus = 500; break;
        }
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QSignalSpy ready(&firmware, &FirmwareRelease::imageReady);
        QSignalSpy failed(&firmware, &FirmwareRelease::downloadFailed);
        firmware.download();
        QVERIFY(failed.wait(5000));
        QVERIFY(!failed.first().first().toString().isEmpty());
        QCOMPARE(ready.count(), 0);
        QVERIFY(!firmware.hasImage());
    }

    void downloadWithoutAReleaseFails()
    {
        server.handler = [](const FakeRequest &) { return FakeResponse{200, "[]"}; };
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QVERIFY(firmware.latestVersion().isEmpty());
        QSignalSpy failed(&firmware, &FirmwareRelease::downloadFailed);
        firmware.download();
        QVERIFY(failed.wait(1000));
    }

    void cancelledDownloadIsSilent()
    {
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QSignalSpy ready(&firmware, &FirmwareRelease::imageReady);
        QSignalSpy failed(&firmware, &FirmwareRelease::downloadFailed);
        firmware.download();
        firmware.cancelDownload();
        QVERIFY(!firmware.downloading());
        QTest::qWait(300);
        QCOMPARE(ready.count() + failed.count(), 0);
    }
};

QTEST_MAIN(TestFirmwareRelease)
#include "tst_firmwarerelease.moc"
