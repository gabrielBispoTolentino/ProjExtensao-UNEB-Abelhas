#pragma once

#include <QBluetoothDeviceDiscoveryAgent>
#include <QBluetoothDeviceInfo>
#include <QJsonObject>
#include <QLowEnergyController>
#include <QLowEnergyService>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTimer>

class SensorReadingStore;

// Recebe as leituras das ESP32 por Bluetooth Low Energy.
//
// O firmware expõe um Nordic UART Service (NUS) e envia cada leitura como uma
// linha JSON terminada em '\n', dividida em notificações de 20 bytes. Este
// cliente procura placas que anunciam esse serviço (ou se chamam
// "Colmeia-XXXX"), mantém uma conexão por placa, remonta as linhas e emite
// cada uma com a chave da conexão para o SensorMonitor.
//
// Comandos (ex.: configurar Wi-Fi) são escritos na característica RX do NUS
// como linhas JSON; as respostas da placa trazem um campo "type" e saem por
// controlMessageReceived, em vez de serem tratadas como leituras.
//
// Firmware 2.0.0 em diante: uma característica a mais recebe um firmware
// novo em pedaços binários (startFirmwareTransfer; o BoardControl conduz a
// atualização com os comandos otaBegin / otaEnd).
//
// Ao conectar, o cliente acerta o relógio da placa ("time") e pede os
// registros guardados no SD ("dump"); o SensorMonitor confirma cada lote
// depois de guardá-lo (ver o despejo no firmware).
//
// Alguns celulares Android não reconhecem a ESP32 na busca: o UUID do serviço
// vai na resposta ao scan, que eles não pedem, e uma placa renomeada não tem
// mais o prefixo "Colmeia-". Para eles, o cliente lista todos os aparelhos
// BLE por perto (nearbyDevices()) e o usuário escolhe a placa, ou digita o
// endereço dela (mostrado no portal do hotspot e no Serial). O cliente
// conecta direto pelo endereço e o guarda no banco para tentar de novo a cada
// busca.
class BleSensorClient : public QObject
{
    Q_OBJECT

public:
    explicit BleSensorClient(SensorReadingStore *store, QObject *parent = nullptr);
    ~BleSensorClient() override;

    // O que o Bluetooth está fazendo, para a interface.
    enum class State {
        Starting, Scanning, Connected, NotFound, BluetoothOff, NoPermission, LocationOff, Error
    };

    void start();
    void stop();
    void scanNow();

    State state() const { return m_state; }
    int connectedCount() const;   // placas cujas leituras estão chegando

    // Placas com o serviço UART pronto para comandos: chave -> nome BLE.
    QMap<QString, QString> readyDevices() const;
    bool sendCommand(const QString &key, const QJsonObject &command);

    // Manda um firmware novo para a característica de atualização da placa
    // (depois de {"cmd":"otaBegin"} e da resposta "ready"), um pedaço do MTU
    // por vez, cada um com confirmação. false: placa sem essa característica
    // (firmware antigo) ou não conectada.
    bool startFirmwareTransfer(const QString &key, const QByteArray &image);
    void cancelFirmwareTransfer(const QString &key);

    // Conexão direta pelo endereço (ver acima). addDirectAddress() devolve a
    // chave da placa (o endereço normalizado) ou "" se o texto não é um
    // endereço válido; a conexão começa na hora.
    static bool supportsDirectConnect();   // macOS/iOS escondem o endereço
    static QString normalizeAddress(const QString &text);
    QString addDirectAddress(const QString &text);
    void removeDirectAddress(const QString &address);
    QStringList directAddresses() const { return m_directAddresses; }

    // Todos os aparelhos BLE vistos na busca, placas ou não. Um aparelho que
    // some de uma busca inteira sai da lista.
    struct NearbyDevice {
        QString address;        // a chave da conexão
        QString name;           // vazio se o aparelho não anuncia nome
        int     rssi = 0;       // dBm (0: desconhecido)
        bool    isBoard = false;   // reconhecido como placa pelo anúncio
    };
    QList<NearbyDevice> nearbyDevices() const;

signals:
    void statusChanged(const QString &status);
    void rawMessageReceived(const QString &key, const QByteArray &payload);
    void controlMessageReceived(const QString &key, const QJsonObject &message);
    void devicesChanged();
    void stateChanged();          // state() ou connectedCount() mudou
    void directAddressesChanged();
    void connectionFailed(const QString &key);   // a conexão caiu com erro (ou nem chegou a abrir)
    void notABoard(const QString &key);          // conectou, mas o aparelho não tem o serviço da placa
    void nearbyDevicesChanged();
    void firmwareTransferProgress(const QString &key, qint64 sent, qint64 total);
    void firmwareTransferFinished(const QString &key, bool ok);   // ok: todos os pedaços confirmados

private slots:
    void startScan();
    void onDeviceDiscovered(const QBluetoothDeviceInfo &info);
    void onScanFinished();
    void onScanError(QBluetoothDeviceDiscoveryAgent::Error error);

private:
    struct Connection {
        QBluetoothDeviceInfo  info;
        QLowEnergyController *controller = nullptr;
        QLowEnergyService    *service    = nullptr;
        QByteArray            buffer;    // linha parcial até chegar o '\n'
        bool                  linked     = false;  // notificações ligadas: leituras chegam
        bool                  ready      = false;  // notificações ligadas e RX encontrado
        QList<QByteArray>     writeQueue;          // pedaços de comando ainda não escritos
        bool                  writing    = false;  // uma escrita no RX por vez
        QByteArray            firmware;            // firmware sendo enviado (vazio: nenhum)
        qint64                firmwareSent = 0;    // bytes já confirmados pela placa
        qint64                firmwareInFlight = 0;   // tamanho do pedaço esperando confirmação (0: nenhum)
    };

    struct Seen {
        QBluetoothDeviceInfo info;
        bool                 thisScan = true;   // visto na busca em andamento
    };

    void requestPermissionThenScan();
    void rememberNearby(const QBluetoothDeviceInfo &info);
    void connectDirectAddresses();
    void connectDirect(const QString &address);
    void saveDirectAddresses();
    void connectToDevice(const QBluetoothDeviceInfo &info);
    void setupService(const QString &key);
    void handleNotification(const QString &key, const QByteArray &chunk);
    void pumpWrites(const QString &key);
    void pumpFirmware(const QString &key);
    void failFirmwareTransfer(const QString &key);
    void dropConnection(const QString &key);
    void scheduleRescan();
    void setStatus(const QString &status);
    void setState(State state);
    void updateConnectedStatus();

    static bool isSensorDevice(const QBluetoothDeviceInfo &info);
    static QString deviceKey(const QBluetoothDeviceInfo &info);

    SensorReadingStore             *m_store;
    QBluetoothDeviceDiscoveryAgent *m_agent = nullptr;
    QMap<QString, Connection>       m_connections;
    QStringList                     m_directAddresses;   // "AA:BB:CC:DD:EE:FF", guardados no banco
    QMap<QString, Seen>             m_nearby;            // aparelhos BLE por perto, pela chave
    QTimer                          m_rescanTimer;
    bool                            m_stopped = true;
    State                           m_state = State::Starting;
};
