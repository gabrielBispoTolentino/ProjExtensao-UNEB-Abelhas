#pragma once

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class BleSensorClient;
class FirmwareRelease;

// Controla uma ESP32 pelo Bluetooth: coloca na internet (pede a lista de
// redes Wi-Fi e envia o SSID/senha escolhidos), renomeia, reinicia, define
// de quanto em quanto tempo ela grava um registro e instala um firmware
// novo. Cada ferramenta do menu lateral do app usa este objeto.
//
// Protocolo (linhas JSON pelo Nordic UART Service, ver o firmware):
//   {"cmd":"status"}                        -> {"type":"status", ...}
//   {"cmd":"scan"}                          -> {"type":"networks","networks":[...]}
//   {"cmd":"wifi","ssid":"..","pass":".."}  -> {"type":"wifi","state":"connecting|connected|failed"}
//   {"cmd":"name","name":".."}              -> {"type":"name","name":".."}
//   {"cmd":"restart"}                       -> {"type":"restart"}, e a placa reinicia
//   {"cmd":"interval","minutes":N}          -> {"type":"interval","minutes":N}
//   {"cmd":"otaBegin","size":N,"md5":"..","version":".."} -> {"type":"ota","state":"ready"}
//   (pedaços binários na característica de atualização)
//   {"cmd":"otaEnd"}                        -> {"type":"ota","state":"done"}, e a placa reinicia
//   {"cmd":"otaAbort"}                      -> {"type":"ota","state":"failed",...}
//
// Atualização do firmware: só para as placas da conta (setOwnerCheck), com a
// versão publicada no GitHub (FirmwareRelease). A placa confere o MD5 antes
// de trocar de programa e volta sozinha para o anterior se o novo não
// iniciar direito; depois de reiniciar, a versão que ela informa confirma o
// resultado.
class BoardControl : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantMap selectedDevice READ selectedDevice NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList networks READ networks NOTIFY networksChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY busyChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY busyChanged)
    Q_PROPERTY(bool renaming READ renaming NOTIFY busyChanged)
    Q_PROPERTY(bool restarting READ restarting NOTIFY busyChanged)
    Q_PROPERTY(bool savingInterval READ savingInterval NOTIFY busyChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY messageChanged)
    // Conexão pelo endereço Bluetooth, para celulares que não acham a placa na busca.
    Q_PROPERTY(bool canConnectByAddress READ canConnectByAddress CONSTANT)
    Q_PROPERTY(QStringList directAddresses READ directAddresses NOTIFY directAddressesChanged)
    // Todos os aparelhos Bluetooth por perto, para escolher a placa na lista.
    Q_PROPERTY(QVariantList nearbyDevices READ nearbyDevices NOTIFY nearbyDevicesChanged)
    // Atualização do firmware da placa escolhida.
    Q_PROPERTY(bool updatingFirmware READ updatingFirmware NOTIFY busyChanged)
    // "", "downloading", "starting", "sending", "verifying" ou "restarting".
    Q_PROPERTY(QString firmwareStage READ firmwareStage NOTIFY firmwareChanged)
    Q_PROPERTY(double firmwareProgress READ firmwareProgress NOTIFY firmwareChanged)   // 0..1, no envio
    Q_PROPERTY(bool canCancelFirmware READ canCancelFirmware NOTIFY firmwareChanged)

public:
    BoardControl(BleSensorClient *bleClient, FirmwareRelease *firmware, QObject *parent = nullptr);

    // Diz se a placa (deviceId) é da conta; sem isso, ninguém atualiza o firmware.
    void setOwnerCheck(std::function<bool(const QString &deviceId)> isOwner);

    QVariantList devices() const;
    QVariantMap selectedDevice() const;
    QVariantList networks() const;
    bool busy() const;
    bool scanning() const;
    bool connecting() const;
    bool renaming() const;
    bool restarting() const;
    bool savingInterval() const;
    QString message() const;
    bool messageIsError() const;
    bool canConnectByAddress() const;
    QStringList directAddresses() const;
    QVariantList nearbyDevices() const;
    bool updatingFirmware() const;
    QString firmwareStage() const { return m_firmwareStage; }
    double firmwareProgress() const { return m_firmwareProgress; }
    bool canCancelFirmware() const;

    Q_INVOKABLE void searchDevices();
    Q_INVOKABLE void connectByAddress(const QString &address);
    Q_INVOKABLE void forgetAddress(const QString &address);
    Q_INVOKABLE void selectDevice(const QString &key);
    Q_INVOKABLE void clearMessage();
    Q_INVOKABLE void scanNetworks();
    Q_INVOKABLE void connectToWifi(const QString &ssid, const QString &password);
    Q_INVOKABLE void renameBoard(const QString &name);
    Q_INVOKABLE void restartBoard();
    Q_INVOKABLE void setRecordInterval(int minutes);
    Q_INVOKABLE void updateFirmware();
    Q_INVOKABLE void cancelFirmwareUpdate();

signals:
    void devicesChanged();
    void networksChanged();
    void busyChanged();
    void messageChanged();
    void directAddressesChanged();
    void nearbyDevicesChanged();
    void firmwareChanged();

private:
    enum class Operation { None, Scan, Wifi, Rename, Restart, Interval, Firmware };

    // Último estado que a placa informou sobre si mesma.
    struct BoardStatus {
        bool    known = false;
        QString deviceId;
        QString name;
        QString bleAddress;      // vazio em firmware antigo
        bool    wifi = false;
        QString ssid;
        QString ip;
        QString savedSsid;
        bool    cloud = false;   // o último envio ao Supabase deu certo
        int     interval = 0;    // intervalo de registro em minutos (0 = desconhecido / firmware antigo)
        QString firmware;        // versão do firmware (vazio: anterior à 2.0.0)
        qint64  otaMax = 0;      // maior firmware que cabe na área de atualização (0: só pelo USB)
    };

    void onBleDevicesChanged();
    void onConnectionFailed(const QString &key);
    void onNotABoard(const QString &key);
    void onControlMessage(const QString &key, const QJsonObject &message);
    void handleNetworks(const QJsonObject &message);
    void handleWifiResult(const QString &key, const QJsonObject &message);
    QVariantMap deviceEntry(const QString &key, const QString &bleName) const;
    bool send(const QJsonObject &command);
    void startOperation(Operation operation, int timeoutMs);
    void finishOperation();
    void setMessage(const QString &message, bool isError = false);
    // Atualização do firmware
    void onFirmwareImageReady();
    void onFirmwareDownloadFailed(const QString &message);
    void onFirmwareTransferProgress(const QString &key, qint64 sent, qint64 total);
    void onFirmwareTransferFinished(const QString &key, bool ok);
    void handleOtaReply(const QString &key, const QJsonObject &message);
    void handleFirmwareTimeout();
    void setFirmwareStage(const QString &stage);
    void failFirmware(const QString &message, bool tellBoard);
    void checkUpdatedFirmware(const BoardStatus &status);
    bool isOwner(const QString &deviceId) const;

    BleSensorClient           *m_ble;
    QMap<QString, BoardStatus> m_status;
    QString                    m_selectedKey;
    QString                    m_pendingAddress;   // conexão pelo endereço pedida, ainda sem resposta
    QVariantList               m_networks;
    Operation                  m_operation = Operation::None;
    QString                    m_message;
    bool                       m_messageIsError = false;
    QTimer                     m_timeout;
    QTimer                     m_nearbyThrottle;   // junta as muitas atualizações da busca

    FirmwareRelease           *m_firmware;
    std::function<bool(const QString &)> m_isOwner;
    QString                    m_firmwareStage;
    double                     m_firmwareProgress = 0.0;
    QString                    m_firmwareKey;       // placa sendo atualizada
    QString                    m_firmwareVersion;   // versão sendo instalada
    // Placa que reiniciou com um firmware novo: a versão que ela informar ao
    // voltar diz se a troca deu certo (ou se ela voltou para o anterior).
    QString                    m_awaitDeviceId;
    QString                    m_awaitVersion;
};
