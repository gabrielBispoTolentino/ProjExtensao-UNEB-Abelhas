#pragma once

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QUrl>

class QNetworkReply;

// A versão mais recente do firmware das placas, publicada no GitHub
// (repositório ProjExtensao-UNEB-Abelhas, aba Releases) pelo workflow
// .github/workflows/firmware.yml: tag firmware-vX.Y.Z com o arquivo
// ColmeiaMonitor-X.Y.Z.bin.
//
// O app consulta as versões ao abrir (e a cada 6 h): as tags
// firmware-vX.Y.Z e, da mais alta, a versão publicada com o arquivo. Quando uma placa
// conectada por Bluetooth informa uma versão mais antiga (ou nenhuma, firmware
// de antes da 2.0.0), o BoardControl oferece a atualização e pede o arquivo a
// este objeto: ele baixa o .bin para a memória (cerca de 1,4 MB), confere o
// tamanho e o SHA-256 informados pelo GitHub e calcula o MD5 que a placa usa
// para conferir o que recebeu.
//
// Os firmwares publicados nunca são a versão "Latest" do repositório (essa é
// a do app, ver AppUpdater): por isso a consulta é pelas tags.
class FirmwareRelease : public QObject
{
    Q_OBJECT
    // Versão publicada mais recente ("" enquanto não se sabe).
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(qint64 size READ size NOTIFY changed)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(qint64 bytesReceived READ bytesReceived NOTIFY progressChanged)

public:
    explicit FirmwareRelease(QObject *parent = nullptr);

    // Ao abrir o app: consulta agora e de 6 em 6 horas.
    void start();
    Q_INVOKABLE void check();

    // A versão publicada é mais nova que a da placa? Sem versão (firmware
    // antigo, que não informa) conta como mais antiga.
    Q_INVOKABLE bool isNewerThan(const QString &boardVersion) const;

    // Baixa e confere o .bin da versão publicada: imageReady() ou
    // downloadFailed(). Se já está na memória, imageReady() logo em seguida.
    void download();
    void cancelDownload();
    bool hasImage() const { return !m_image.isEmpty() && m_imageVersion == m_latestVersion; }
    QByteArray image() const { return m_image; }
    QString imageVersion() const { return m_imageVersion; }
    QByteArray imageMd5Hex() const { return m_imageMd5Hex; }

    QString latestVersion() const { return m_latestVersion; }
    qint64 size() const { return m_assetSize; }
    bool checking() const;
    bool downloading() const;
    qint64 bytesReceived() const { return m_bytesReceived; }

signals:
    void changed();
    void progressChanged();
    void imageReady();
    void downloadFailed(const QString &message);

private:
    QNetworkRequest apiRequest(const QString &path) const;
    void onTagsFinished(QNetworkReply *reply);
    void requestNextRelease();
    void onReleaseFinished(QNetworkReply *reply, const QString &version);
    void onDownloadFinished(QNetworkReply *reply);

    QNetworkAccessManager   m_network;
    QPointer<QNetworkReply> m_checkReply;
    QPointer<QNetworkReply> m_downloadReply;
    QTimer                  m_recheck;
    QStringList             m_candidates;   // versões (das tags) ainda por conferir, da mais alta

    QString                 m_latestVersion;
    QUrl                    m_assetUrl;
    qint64                  m_assetSize = 0;
    QByteArray              m_assetSha256;   // vazio se o GitHub não informou

    QByteArray              m_image;
    QString                 m_imageVersion;
    QByteArray              m_imageMd5Hex;
    qint64                  m_bytesReceived = 0;
};
