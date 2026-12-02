#pragma once

// Periféricos simulados da ESP32 (ver Arduino.h): Wi-Fi, cartão SD, NVS,
// DHT22, HTTPS para o Supabase, portal web e NimBLE. Os cabeçalhos com os
// nomes das bibliotecas de verdade (WiFi.h, SD.h...) incluem este.

#include "Arduino.h"

// ── Wi-Fi ───────────────────────────────────────────────────────────────────
struct IPAddress
{
    String toString() const { return String("192.168.4.1"); }
};

enum { WL_IDLE_STATUS = 0, WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
enum { WIFI_MODE_NULL = 0, WIFI_MODE_STA = 1, WIFI_MODE_AP = 2, WIFI_MODE_APSTA = 3 };
enum { WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 };
enum { WIFI_AUTH_OPEN = 0 };
enum {
    WIFI_REASON_AUTH_FAIL = 202, WIFI_REASON_NO_AP_FOUND = 201,
    WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 15, WIFI_REASON_HANDSHAKE_TIMEOUT = 204,
};
enum WiFiEvent_t { ARDUINO_EVENT_WIFI_STA_DISCONNECTED = 21 };
struct WiFiEventInfo_t { struct { uint8_t reason = 0; } wifi_sta_disconnected; };

struct WiFiClass
{
    int modeValue = WIFI_STA;
    int status() const { return sim::wifiBegun && sim::networkInRange ? WL_CONNECTED : WL_DISCONNECTED; }
    void mode(int m) { modeValue = m; }
    int getMode() const { return modeValue; }
    void begin(const char *, const char *) { sim::wifiBegun = true; }
    void reconnect() { ++sim::wifiReconnects; sim::wifiBegun = true; }
    void disconnect() { sim::wifiBegun = false; }
    bool softAP(const char *, const char *) { return true; }
    void softAPdisconnect(bool) {}
    int softAPgetStationNum() const { return 0; }
    IPAddress softAPIP() const { return {}; }
    IPAddress localIP() const { return {}; }
    String macAddress() const { return String("30:76:F5:90:C1:D0"); }
    String SSID(int = 0) const { return String("RedeTeste"); }
    int RSSI(int = 0) const { return -55; }
    int encryptionType(int) const { return 3; }
    int scanNetworks() { return 0; }
    void scanDelete() {}
    void onEvent(std::function<void(WiFiEvent_t, WiFiEventInfo_t)>, WiFiEvent_t) {}
};
inline WiFiClass WiFi;

// ── HTTPS para o Supabase ───────────────────────────────────────────────────
struct WiFiClientSecure
{
    void setInsecure() {}
    int lastError(char *buffer, size_t size) { std::snprintf(buffer, size, "sim"); return 0; }
};

struct HTTPClient
{
    String reply;
    bool begin(WiFiClientSecure &, const String &) { return true; }
    void setTimeout(int) {}
    void addHeader(const char *, const char *) {}
    void addHeader(const char *, const String &) {}
    int POST(const String &body)
    {
        if (sim::cloudStatus < 0) return sim::cloudStatus;   // sem conexão
        sim::cloudBodies.push_back(body.s);
        reply = sim::cloudStatus >= 300 ? String("{\"message\":\"sim error\"}") : String();
        return sim::cloudStatus;
    }
    String getString() { return reply; }
    String errorToString(int code) { return String("connection refused (") + String(code) + ")"; }
    void end() {}
};

// ── Portal de configuração (não usado nos testes) ───────────────────────────
enum HTTPMethod { HTTP_GET, HTTP_POST };
struct WebServer
{
    explicit WebServer(int) {}
    void on(const char *, HTTPMethod, std::function<void()>) {}
    void onNotFound(std::function<void()>) {}
    void begin() {}
    void stop() {}
    void handleClient() {}
    String arg(const char *) { return String(); }
    void send(int, const char *, const char *) {}
    void send(int, const char *, const String &) {}
    void send_P(int, const char *, const char *) {}
    void sendHeader(const char *, const String &, bool = false) {}
};
struct DNSServer
{
    bool start(int, const char *, const IPAddress &) { return true; }
    void stop() {}
    void processNextRequest() {}
};

// ── DHT22 ───────────────────────────────────────────────────────────────────
#define DHT22 22
struct DHT
{
    DHT(int, int) {}
    void begin() {}
    float readTemperature() { return float(sim::temperature); }
    float readHumidity() { return float(sim::humidity); }
};

// ── NVS (Preferences) ───────────────────────────────────────────────────────
struct Preferences
{
    std::string ns;
    bool begin(const char *name, bool = false) { ns = name; return true; }
    void end() {}
    std::string key(const char *k) const { return ns + "/" + k; }
    bool isKey(const char *k) const { return sim::prefs.count(key(k)) > 0; }
    String getString(const char *k, const char *fallback) const
    {
        const auto it = sim::prefs.find(key(k));
        return it == sim::prefs.end() ? String(fallback) : String(it->second);
    }
    uint32_t getUInt(const char *k, uint32_t fallback) const
    {
        const auto it = sim::prefs.find(key(k));
        return it == sim::prefs.end() ? fallback : uint32_t(std::strtoul(it->second.c_str(), nullptr, 10));
    }
    uint16_t getUShort(const char *k, uint16_t fallback) const { return uint16_t(getUInt(k, fallback)); }
    size_t putString(const char *k, const String &v) { sim::prefs[key(k)] = v.s; sim::savePrefs(); return v.length(); }
    size_t putUInt(const char *k, uint32_t v) { sim::prefs[key(k)] = std::to_string(v); sim::savePrefs(); return 4; }
    size_t putUShort(const char *k, uint16_t v) { return putUInt(k, v); }
};

// ── Cartão SD (uma pasta do PC) ─────────────────────────────────────────────
#define FILE_READ "rb"
#define FILE_WRITE "wb"
#define FILE_APPEND "ab"
enum { CARD_NONE = 0, CARD_SD = 2 };

class File
{
public:
    File() = default;
    explicit File(std::FILE *f) : m_f(f) {}
    explicit operator bool() const { return m_f != nullptr; }
    void close() { if (m_f) std::fclose(m_f); m_f = nullptr; }
    size_t size() const
    {
        const long here = std::ftell(m_f);
        std::fseek(m_f, 0, SEEK_END);
        const long end = std::ftell(m_f);
        std::fseek(m_f, here, SEEK_SET);
        return size_t(end);
    }
    size_t position() const { return size_t(std::ftell(m_f)); }
    bool seek(uint32_t pos) { return std::fseek(m_f, long(pos), SEEK_SET) == 0; }
    int available() const { return int(size() - position()); }
    String readStringUntil(char terminator)
    {
        std::string out;
        int c;
        while ((c = std::fgetc(m_f)) != EOF && c != terminator) out += char(c);
        return String(out);
    }
    // Print::println do Arduino termina a linha com "\r\n".
    size_t println(const String &line) { return std::fwrite((line.s + "\r\n").data(), 1, line.length() + 2, m_f); }
    size_t println(const char *line) { return println(String(line)); }

private:
    std::FILE *m_f = nullptr;
};

struct SDClass
{
    std::string path(const char *p) const { return sim::sdDir + p; }
    bool begin(int) { return sim::sdPresent; }
    int cardType() const { return sim::sdPresent ? CARD_SD : CARD_NONE; }
    bool exists(const char *p) const
    {
        std::FILE *f = std::fopen(path(p).c_str(), "rb");
        if (f) std::fclose(f);
        return f != nullptr;
    }
    File open(const char *p, const char *mode) { return File(std::fopen(path(p).c_str(), mode)); }
    bool remove(const char *p) { return std::remove(path(p).c_str()) == 0; }
};
inline SDClass SD;
struct SPIClass { void begin(int, int, int, int) {} };
inline SPIClass SPI;

// ── I2C com um DS3231 simulado (endereço 0x68) ──────────────────────────────
// Registradores 0x00-0x06: hora em BCD (UTC); 0x0F: estado (bit 7 = OSF).
struct TwoWire
{
    uint8_t address = 0;
    uint8_t pointer = 0;
    std::vector<uint8_t> tx;
    std::deque<uint8_t> rx;

    static uint8_t bcd(int v) { return uint8_t(((v / 10) << 4) | (v % 10)); }
    static int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
    bool present() const { return address == 0x68 && sim::rtcPresent; }

    uint8_t reg(uint8_t r) const
    {
        const time_t now = time_t(sim::rtcEpochAtZero + int64_t(sim::nowMs / 1000));
        struct tm t;
        gmtime_s(&t, &now);
        switch (r) {
        case 0: return bcd(t.tm_sec);
        case 1: return bcd(t.tm_min);
        case 2: return bcd(t.tm_hour);
        case 3: return bcd(t.tm_wday + 1);
        case 4: return bcd(t.tm_mday);
        case 5: return bcd(t.tm_mon + 1);
        case 6: return bcd(t.tm_year - 100);
        case 0x0F: return sim::rtcOscillatorStopped ? 0x80 : 0x00;
        default: return 0;
        }
    }

    bool begin(int, int) { return true; }
    void beginTransmission(int a) { address = uint8_t(a); tx.clear(); }
    size_t write(uint8_t b) { tx.push_back(b); return 1; }
    uint8_t endTransmission(bool = true)
    {
        if (!present()) return 2;   // NACK: ninguém neste endereço
        if (tx.empty()) return 0;
        pointer = tx[0];
        if (pointer == 0x00 && tx.size() >= 8) {
            struct tm t{};
            t.tm_sec = unbcd(tx[1]);
            t.tm_min = unbcd(tx[2]);
            t.tm_hour = unbcd(tx[3] & 0x3F);
            t.tm_mday = unbcd(tx[5]);
            t.tm_mon = unbcd(tx[6] & 0x1F) - 1;
            t.tm_year = unbcd(tx[7]) + 100;
            sim::rtcEpochAtZero = int64_t(_mkgmtime(&t)) - int64_t(sim::nowMs / 1000);
            ++sim::rtcWrites;
        } else if (pointer == 0x0F && tx.size() >= 2) {
            sim::rtcOscillatorStopped = (tx[1] & 0x80) != 0;
        }
        return 0;
    }
    uint8_t requestFrom(int a, int count)
    {
        rx.clear();
        if (a != 0x68 || !sim::rtcPresent) return 0;
        for (int i = 0; i < count; ++i) rx.push_back(reg(uint8_t(pointer + i)));
        return uint8_t(count);
    }
    int available() const { return int(rx.size()); }
    int read()
    {
        if (rx.empty()) return -1;
        const int b = rx.front();
        rx.pop_front();
        return b;
    }
};
inline TwoWire Wire;

// ── NTP ─────────────────────────────────────────────────────────────────────
inline void (*sntpCallback)(struct timeval *) = nullptr;
inline void sntp_set_time_sync_notification_cb(void (*cb)(struct timeval *)) { sntpCallback = cb; }

// ── NimBLE: um único celular, ligado ao teste ───────────────────────────────
class NimBLEServer;
class NimBLECharacteristic;

struct NimBLEConnInfo
{
    uint16_t mtu = 23;
    uint16_t getMTU() const { return mtu; }
    uint16_t getConnHandle() const { return 1; }
};

struct NimBLEAttValue
{
    std::string bytes;
    size_t length() const { return bytes.size(); }
    const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(bytes.data()); }
};

namespace NIMBLE_PROPERTY {
enum : uint32_t { READ = 0x02, WRITE = 0x08, WRITE_NR = 0x04, NOTIFY = 0x10 };
}

class NimBLECharacteristicCallbacks
{
public:
    virtual ~NimBLECharacteristicCallbacks() = default;
    virtual void onWrite(NimBLECharacteristic *, NimBLEConnInfo &) {}
};

class NimBLECharacteristic
{
public:
    std::string uuid;
    std::string value;
    NimBLECharacteristicCallbacks *callbacks = nullptr;

    void setCallbacks(NimBLECharacteristicCallbacks *cb) { callbacks = cb; }
    void setValue(const uint8_t *data, size_t length) { value.assign(reinterpret_cast<const char *>(data), length); }
    void setValue(const String &text) { value = text.s; }
    NimBLEAttValue getValue() const { return {value}; }
    bool notify(const uint8_t *data, size_t length, uint16_t = 0xFFFF)
    {
        ++sim::notifyCalls;
        if (sim::notifyFailures > 0
            || (sim::notifyFailEvery > 0 && sim::notifyCalls % sim::notifyFailEvery == 0)) {
            if (sim::notifyFailures > 0) --sim::notifyFailures;
            ++sim::notifyFailed;
            return false;   // sem buffer livre: o pedaço não saiu
        }
        sim::biggestNotify = std::max(sim::biggestNotify, length);
        if (sim::onNotify) sim::onNotify(data, length);
        return true;
    }
    bool notify(uint16_t handle = 0xFFFF) { return notify(reinterpret_cast<const uint8_t *>(value.data()), value.size(), handle); }
};

class NimBLEServerCallbacks
{
public:
    virtual ~NimBLEServerCallbacks() = default;
    virtual void onConnect(NimBLEServer *, NimBLEConnInfo &) {}
    virtual void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int) {}
    virtual void onMTUChange(uint16_t, NimBLEConnInfo &) {}
};

namespace sim {
inline uint16_t connIntervalRequested = 0;   // updateConnParams (unidades de 1,25 ms)
inline NimBLEServerCallbacks *bleServerCallbacks = nullptr;
inline std::map<std::string, NimBLECharacteristic *> characteristics;   // por UUID
}

class NimBLEService
{
public:
    NimBLECharacteristic *createCharacteristic(const char *uuid, uint32_t)
    {
        auto *c = new NimBLECharacteristic;
        c->uuid = uuid;
        sim::characteristics[uuid] = c;
        return c;
    }
};

class NimBLEServer
{
public:
    void setCallbacks(NimBLEServerCallbacks *cb) { sim::bleServerCallbacks = cb; }
    NimBLEService *createService(const char *) { return new NimBLEService; }
    void start() {}
    bool updateConnParams(uint16_t, uint16_t minInterval, uint16_t, uint16_t, uint16_t) const
    {
        sim::connIntervalRequested = minInterval;
        return true;
    }
};

#define BLE_HS_ADV_F_DISC_GEN   0x02
#define BLE_HS_ADV_F_BREDR_UNSUP 0x04
#define BLE_OWN_ADDR_PUBLIC     0

struct NimBLEUUID
{
    explicit NimBLEUUID(const char *) {}
};

struct NimBLEAddress
{
    std::string toString() const { return "a4:cf:12:34:56:7a"; }
};

class NimBLEAdvertisementData
{
public:
    bool setFlags(uint8_t) { return true; }
    bool setName(const std::string &) { return true; }
    bool addServiceUUID(const NimBLEUUID &) { return true; }
};

class NimBLEAdvertising
{
public:
    void enableScanResponse(bool) {}
    bool setAdvertisementData(const NimBLEAdvertisementData &) { return true; }
    bool setScanResponseData(const NimBLEAdvertisementData &) { return true; }
};

class NimBLEDevice
{
public:
    static bool init(const char *) { return true; }
    static bool setOwnAddrType(uint8_t) { return true; }
    static NimBLEAddress getAddress() { return {}; }
    static NimBLEServer *createServer() { static NimBLEServer server; return &server; }
    static NimBLEAdvertising *getAdvertising() { static NimBLEAdvertising adv; return &adv; }
    static bool startAdvertising() { return true; }
    static bool setDeviceName(const char *) { return true; }
};

// ── Atualização do firmware (Update + esp_ota_ops) ──────────────────────────
namespace sim {

// MD5 (RFC 1321), para conferir o firmware recebido como a ESP32 confere.
inline std::string md5Hex(const std::string &input)
{
    static const uint32_t k[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int r[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                              5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                              4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                              6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
    std::string msg = input;
    const uint64_t bits = uint64_t(input.size()) * 8;
    msg += char(0x80);
    while (msg.size() % 64 != 56) msg += char(0);
    for (int i = 0; i < 8; ++i) msg += char((bits >> (8 * i)) & 0xff);
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[16];
        for (int i = 0; i < 16; ++i) {
            const auto *b = reinterpret_cast<const uint8_t *>(msg.data() + off + 4 * i);
            w[i] = b[0] | (b[1] << 8) | (b[2] << 16) | (uint32_t(b[3]) << 24);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i) {
            uint32_t f, g;
            if (i < 16)      { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) % 16; }
            else             { f = c ^ (b | ~d);       g = (7 * i) % 16; }
            const uint32_t t = d;
            d = c;
            c = b;
            const uint32_t x = a + f + k[i] + w[g];
            b = b + ((x << r[i]) | (x >> (32 - r[i])));
            a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }
    char out[33];
    for (int i = 0; i < 16; ++i) std::snprintf(out + 2 * i, 3, "%02x", (h[i / 4] >> (8 * (i % 4))) & 0xff);
    return out;
}

inline uint32_t otaPartitionSize = 0x1E0000;   // "Minimal SPIFFS"; 0 = "Huge APP" (sem área de atualização)
inline std::string flashedImage;               // firmware gravado e aceito por Update.end()
inline bool runningPendingVerify = false;      // este boot é de um firmware novo, ainda não confirmado
inline bool firmwareMarkedValid = false;
inline int updateWrites = 0;

} // namespace sim

struct esp_partition_t { uint32_t size; };
using esp_err_t = int;
#define ESP_OK 0
enum esp_ota_img_states_t { ESP_OTA_IMG_VALID = 2, ESP_OTA_IMG_PENDING_VERIFY = 1 };
inline const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *)
{
    static esp_partition_t partition;
    partition.size = sim::otaPartitionSize;
    return sim::otaPartitionSize ? &partition : nullptr;
}
inline const esp_partition_t *esp_ota_get_running_partition() { static esp_partition_t running{0x1E0000}; return &running; }
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *state)
{
    *state = sim::runningPendingVerify ? ESP_OTA_IMG_PENDING_VERIFY : ESP_OTA_IMG_VALID;
    return ESP_OK;
}
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback()
{
    sim::runningPendingVerify = false;
    sim::firmwareMarkedValid = true;
    return ESP_OK;
}

class UpdateClass
{
public:
    bool begin(size_t size)
    {
        if (size == 0 || size > sim::otaPartitionSize) { m_error = "Bad Size Given"; return false; }
        m_size = size;
        m_data.clear();
        m_md5.clear();
        m_active = true;
        m_error = "No Error";
        return true;
    }
    bool setMD5(const char *md5) { m_md5 = md5 ? md5 : ""; return m_md5.size() == 32; }
    size_t write(uint8_t *data, size_t len)
    {
        ++sim::updateWrites;
        if (!m_active || m_data.size() + len > m_size) { m_error = "Write Error"; return 0; }
        m_data.append(reinterpret_cast<const char *>(data), len);
        return len;
    }
    bool end()
    {
        if (!m_active) { m_error = "Not Started"; return false; }
        m_active = false;
        if (m_data.size() != m_size) { m_error = "Bad Size Given"; return false; }
        if (!m_md5.empty() && sim::md5Hex(m_data) != m_md5) { m_error = "MD5 Check Failed"; return false; }
        if (m_data.empty() || uint8_t(m_data[0]) != 0xE9) { m_error = "Magic Byte Check Failed"; return false; }
        sim::flashedImage = m_data;
        return true;
    }
    void abort() { m_active = false; m_data.clear(); m_error = "Aborted"; }
    bool isRunning() const { return m_active; }
    const char *errorString() const { return m_error.c_str(); }

private:
    std::string m_data, m_md5, m_error = "No Error";
    size_t m_size = 0;
    bool m_active = false;
};
inline UpdateClass Update;
