// Firmware das placas publicado no GitHub (FirmwareRelease), com um servidor
// local no lugar da API (BEEDUINO_FIRMWARE_API_URL): escolha da versão pelas
// tags firmware-vX.Y.Z, pulando rascunhos (404), pré-versões e versões sem o
// .bin; comparação com a versão da placa;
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

    // Tags firmware-v... do repositório e a versão publicada de cada uma
    // (sem entrada: tag sem versão publicada, ou rascunho, que o GitHub
    // responde com 404 para quem não tem acesso).
    QStringList tags;
    QMap<QString, QJsonObject> releases;

    void publishDefaults()
    {
        tags = QStringList{"firmware-v1.9.0", "firmware-v2.1.0", "firmware-v2.0.5", "firmware-v2.0.1",
                           "firmware-vbeta"};
        releases.clear();
        releases["firmware-v2.0.5"] = release("firmware-v2.0.5", {"ColmeiaMonitor-2.0.5.bin"}, false, true);
        releases["firmware-v2.0.1"] = release("firmware-v2.0.1", {"ColmeiaMonitor-2.0.1-usb.bin",
                                                                  "ColmeiaMonitor-2.0.1.bin"});
        releases["firmware-v1.9.0"] = release("firmware-v1.9.0", {"ColmeiaMonitor-1.9.0.bin"});
    }

    QByteArray tagRefs() const
    {
        QJsonArray list;
        for (const QString &tag : tags) list.append(QJsonObject{{"ref", "refs/tags/" + tag}});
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
        publishDefaults();
        server.handler = [this](const FakeRequest &request) {
            if (request.path == "/git/matching-refs/tags/firmware-v") return FakeResponse{200, tagRefs()};
            if (request.path.startsWith("/releases/tags/")) {
                const QString tag = request.path.mid(15);
                return releases.contains(tag) ? FakeResponse{200, QJsonDocument(releases[tag]).toJson()}
                                              : FakeResponse{404, R"({"message":"Not Found"})"};
            }
            if (request.path == "/download/ColmeiaMonitor-2.0.1.bin") {
                ++downloads;
                return FakeResponse{downloadStatus, servedImage, "application/octet-stream"};
            }
            return FakeResponse{404, {}, "text/plain"};
        };
        qputenv("BEEDUINO_FIRMWARE_API_URL", server.baseUrl().toUtf8());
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
        // Tags, depois 2.1.0 (404), 2.0.5 (pré-versão) e 2.0.1.
        QCOMPARE(server.requests.size(), 4);
    }

    void releaseWithoutTheBinIsSkipped()
    {
        tags << "firmware-v2.2.0";
        releases["firmware-v2.2.0"] = release("firmware-v2.2.0", {"notas.txt"});
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QCOMPARE(firmware.latestVersion(), QStringLiteral("2.0.1"));
    }

    void givesUpAfterFiveTagsWithoutARelease()
    {
        tags = QStringList{"firmware-v3.0.0", "firmware-v2.9.0", "firmware-v2.8.0", "firmware-v2.7.0",
                           "firmware-v2.6.0", "firmware-v2.0.1"};
        FirmwareRelease firmware;
        QVERIFY(checkNow(firmware));
        QVERIFY(firmware.latestVersion().isEmpty());
        QCOMPARE(server.requests.size(), 6);   // as tags + as 5 mais altas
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
        tags.clear();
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
