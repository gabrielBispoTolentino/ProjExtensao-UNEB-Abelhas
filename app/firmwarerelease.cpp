// Firmware das placas publicado no GitHub Releases (ver firmwarerelease.h).

#include "firmwarerelease.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QVersionNumber>

#include <algorithm>
#include <functional>

namespace {

// API do repositório (público: a consulta não precisa de chave). As versões
// do firmware são achadas pelas tags firmware-vX.Y.Z e lidas uma a uma em
// /releases/tags/...: a lista /releases do GitHub demorou mais de meia hora
// para mostrar a primeira versão publicada, e as tags aparecem na hora.
constexpr auto repoApi = "https://api.github.com/repos/gabrielBispoTolentino/ProjExtensao-UNEB-Abelhas";
constexpr int maxReleaseTries = 5;   // tags mais altas sem versão publicada (ou sem o .bin) a pular

constexpr int checkTimeoutMs    = 30000;
constexpr int downloadTimeoutMs = 60000;          // sem receber nenhum byte
constexpr int recheckIntervalMs = 6 * 3600 * 1000;
// Bem acima da área de programa da placa (1,875 MB): protege a memória de
// um arquivo errado; quem confere se cabe na placa é o BoardControl.
constexpr qint64 maxImageBytes  = 4 * 1024 * 1024;

QNetworkRequest githubRequest(const QUrl &url, int timeoutMs)
{
    QNetworkRequest request(url);
    // O GitHub recusa pedidos sem User-Agent.
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("BeeDuino/%1").arg(QStringLiteral(APP_VERSION)));
    request.setTransferTimeout(timeoutMs);
    return request;
}

} // namespace

FirmwareRelease::FirmwareRelease(QObject *parent)
    : QObject(parent)
{
    m_recheck.setInterval(recheckIntervalMs);
    connect(&m_recheck, &QTimer::timeout, this, &FirmwareRelease::check);
}

bool FirmwareRelease::checking() const
{
    return !m_checkReply.isNull();
}

bool FirmwareRelease::downloading() const
{
    return !m_downloadReply.isNull();
}

void FirmwareRelease::start()
{
    check();
    m_recheck.start();
}

bool FirmwareRelease::isNewerThan(const QString &boardVersion) const
{
    const QVersionNumber latest = QVersionNumber::fromString(m_latestVersion);
    if (latest.isNull()) {
        return false;
    }
    const QVersionNumber board = QVersionNumber::fromString(boardVersion);
    return board.isNull() || latest > board;
}

// ── Consulta ao GitHub ─────────────────────────────────────────────────────
void FirmwareRelease::check()
{
    if (m_checkReply) {
        return;
    }
    // 1. As tags firmware-vX.Y.Z; 2. a versão publicada da mais alta (onReleaseFinished).
    QNetworkReply *reply = m_network.get(apiRequest(QStringLiteral("/git/matching-refs/tags/firmware-v")));
    m_checkReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { onTagsFinished(reply); });
    emit changed();
}

QNetworkRequest FirmwareRelease::apiRequest(const QString &path) const
{
    // Endereço trocável só para testes, com um servidor local no lugar do GitHub.
    const QString override = qEnvironmentVariable("BEEDUINO_FIRMWARE_API_URL");
    QNetworkRequest request = githubRequest(
        QUrl((override.isEmpty() ? QString::fromLatin1(repoApi) : override) + path), checkTimeoutMs);
    request.setRawHeader("Accept", "application/vnd.github+json");
    return request;
}

void FirmwareRelease::onTagsFinished(QNetworkReply *reply)
{
    reply->deleteLater();
    m_checkReply = nullptr;

    // Sem internet: fica com o que já sabia e tenta de novo mais tarde.
    if (reply->error() != QNetworkReply::NoError) {
        qWarning().noquote() << QStringLiteral("Firmware check failed: %1").arg(reply->errorString());
        emit changed();
        return;
    }

    static const QRegularExpression tagPattern(QStringLiteral("^refs/tags/firmware-v(\\d+\\.\\d+\\.\\d+)$"));
    QList<QVersionNumber> versions;
    const QJsonArray refs = QJsonDocument::fromJson(reply->readAll()).array();
    for (const QJsonValue &value : refs) {
        const auto match = tagPattern.match(value.toObject().value(QStringLiteral("ref")).toString());
        if (match.hasMatch()) {
            versions.append(QVersionNumber::fromString(match.captured(1)));
        }
    }
    std::sort(versions.begin(), versions.end(), std::greater<QVersionNumber>());
    m_candidates.clear();
    for (const QVersionNumber &version : std::as_const(versions)) {
        if (m_candidates.size() == maxReleaseTries) {
            break;
        }
        m_candidates.append(version.toString());
    }
    requestNextRelease();
}

// A versão publicada da tag mais alta que falta conferir.
void FirmwareRelease::requestNextRelease()
{
    if (m_candidates.isEmpty()) {
        emit changed();   // nenhuma versão publicada com o .bin: fica com o que já sabia
        return;
    }
    const QString version = m_candidates.takeFirst();
    QNetworkReply *reply = m_network.get(apiRequest(QStringLiteral("/releases/tags/firmware-v") + version));
    m_checkReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, version] { onReleaseFinished(reply, version); });
}

void FirmwareRelease::onReleaseFinished(QNetworkReply *reply, const QString &version)
{
    reply->deleteLater();
    m_checkReply = nullptr;

    // Tag sem versão publicada (404, ou ainda rascunho): tenta a anterior.
    // Outro erro (sem internet): fica com o que já sabia.
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError && status != 404) {
        qWarning().noquote() << QStringLiteral("Firmware check failed: %1").arg(reply->errorString());
        m_candidates.clear();
        emit changed();
        return;
    }
    const QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
    QJsonObject asset;
    if (status == 200 && !release.value(QStringLiteral("draft")).toBool()
        && !release.value(QStringLiteral("prerelease")).toBool()) {
        const QString assetName = QStringLiteral("ColmeiaMonitor-%1.bin").arg(version);
        const QJsonArray assets = release.value(QStringLiteral("assets")).toArray();
        for (const QJsonValue &value : assets) {
            if (value.toObject().value(QStringLiteral("name")).toString() == assetName) {
                asset = value.toObject();
                break;
            }
        }
    }
    if (asset.isEmpty()) {
        requestNextRelease();
        return;
    }

    m_candidates.clear();
    if (version != m_latestVersion) {
        m_latestVersion = version;
        m_assetUrl = QUrl(asset.value(QStringLiteral("browser_download_url")).toString());
        m_assetSize = asset.value(QStringLiteral("size")).toInteger();
        m_assetSha256.clear();
        const QString digest = asset.value(QStringLiteral("digest")).toString();
        if (digest.startsWith(QStringLiteral("sha256:"))) {
            m_assetSha256 = QByteArray::fromHex(digest.mid(7).toLatin1());
        }
    }
    emit changed();
}

// ── Download ───────────────────────────────────────────────────────────────
void FirmwareRelease::download()
{
    if (hasImage()) {
        QTimer::singleShot(0, this, &FirmwareRelease::imageReady);
        return;
    }
    if (m_downloadReply) {
        return;
    }
    if (m_latestVersion.isEmpty() || !m_assetUrl.isValid()) {
        QTimer::singleShot(0, this, [this] {
            emit downloadFailed(QStringLiteral("Não foi possível saber qual é o firmware mais recente. "
                                               "Confira a internet e tente de novo."));
        });
        return;
    }
    if (m_assetSize > maxImageBytes) {
        QTimer::singleShot(0, this, [this] {
            emit downloadFailed(QStringLiteral("O firmware publicado é grande demais para a placa."));
        });
        return;
    }

    m_bytesReceived = 0;
    QNetworkReply *reply = m_network.get(githubRequest(m_assetUrl, downloadTimeoutMs));
    m_downloadReply = reply;
    connect(reply, &QNetworkReply::downloadProgress, this, [this, reply](qint64 received, qint64) {
        if (reply != m_downloadReply) {
            return;
        }
        if (received > maxImageBytes) {
            reply->abort();   // finished() trata como falha
            return;
        }
        m_bytesReceived = received;
        emit progressChanged();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { onDownloadFinished(reply); });
    emit changed();
    emit progressChanged();
}

void FirmwareRelease::cancelDownload()
{
    if (!m_downloadReply) {
        return;
    }
    // m_downloadReply limpo antes do abort(): a resposta cancelada é ignorada.
    QNetworkReply *reply = m_downloadReply;
    m_downloadReply = nullptr;
    reply->abort();
    reply->deleteLater();
    emit changed();
}

void FirmwareRelease::onDownloadFinished(QNetworkReply *reply)
{
    if (reply != m_downloadReply) {
        return;   // cancelado
    }
    m_downloadReply = nullptr;
    reply->deleteLater();
    emit changed();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        qWarning().noquote() << QStringLiteral("Firmware download failed (HTTP %1): %2")
                                    .arg(status).arg(reply->errorString());
        emit downloadFailed(QStringLiteral("Não foi possível baixar o firmware %1. "
                                           "Confira a internet e tente de novo.").arg(m_latestVersion));
        return;
    }
    const QByteArray data = reply->readAll();
    if (data.isEmpty() || (m_assetSize > 0 && data.size() != m_assetSize)) {
        emit downloadFailed(QStringLiteral("O download do firmware veio incompleto. Tente de novo."));
        return;
    }
    if (!m_assetSha256.isEmpty()
        && QCryptographicHash::hash(data, QCryptographicHash::Sha256) != m_assetSha256) {
        emit downloadFailed(QStringLiteral("O firmware baixado não confere com o publicado (SHA-256). "
                                           "Tente de novo."));
        return;
    }
    // Todo programa da ESP32 começa com o byte 0xE9; outra coisa (uma página
    // de erro, um arquivo trocado) nem chega à placa.
    if (static_cast<quint8>(data.at(0)) != 0xE9) {
        emit downloadFailed(QStringLiteral("O arquivo publicado não é um firmware da placa."));
        return;
    }

    m_image = data;
    m_imageVersion = m_latestVersion;
    m_imageMd5Hex = QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex();
    m_bytesReceived = data.size();
    emit progressChanged();
    emit imageReady();
}
