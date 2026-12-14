#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#include "ble_js.h"
#include "modules/ble/ble_common.h"

JSValue native_bleScan(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: ble.scan(timeout_seconds)
    // returns: array of objects [{name, address, rssi}, ...]
    int timeout = 5; // default 5 seconds
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) {
        JS_ToInt32(ctx, &timeout, argv[0]);
    }
    if (timeout < 1) timeout = 1;
    if (timeout > 30) timeout = 30;

    BLEDevice::init("");
    NimBLEScan *pScan = BLEDevice::getScan();
    pScan->setActiveScan(true);
    pScan->setInterval(100);
    pScan->setWindow(99);

#if __has_include(<NimBLEExtAdvertising.h>)
    BLEScanResults results = pScan->getResults(timeout * 1000, false);
    int count = results.getCount();
#else
    BLEScanResults results = pScan->start(timeout, false);
    int count = results.getCount();
#endif

    JSValue arr = JS_NewArray(ctx, 0);
    for (int i = 0; i < count; i++) {
#if __has_include(<NimBLEExtAdvertising.h>)
        const NimBLEAdvertisedDevice *dev = results.getDevice(i);
#else
        NimBLEAdvertisedDevice dev_obj = results.getDevice(i);
        NimBLEAdvertisedDevice *dev = &dev_obj;
#endif
        JSValue obj = JS_NewObject(ctx);
        String name = dev->getName().c_str();
        if (name.isEmpty()) name = "<unknown>";
        JS_SetPropertyStr(ctx, obj, "name", JS_NewString(ctx, name.c_str()));
        JS_SetPropertyStr(ctx, obj, "address", JS_NewString(ctx, dev->getAddress().toString().c_str()));
        JS_SetPropertyStr(ctx, obj, "rssi", JS_NewInt32(ctx, dev->getRSSI()));
        JS_SetPropertyUint32(ctx, arr, i, obj);
    }

    pScan->clearResults();
    return arr;
}

JSValue native_bleAdvertise(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: ble.advertise(name_string)
    const char *name = "Bruce-App";
    JSCStringBuf name_buf;
    if (argc > 0 && JS_IsString(ctx, argv[0])) {
        name = JS_ToCString(ctx, argv[0], &name_buf);
    }

    BLEDevice::init(name);
    NimBLEServer *pServer = BLEDevice::createServer();
    pServer->getAdvertising()->start();

    return JS_NewBool(true);
}

JSValue native_bleStopAdvertise(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    NimBLEDevice::getAdvertising()->stop();
    BLEDevice::deinit();
    return JS_UNDEFINED;
}
// ==================== FORK BLE AVANCADO (SCAN + HUNTER + RAW ADV + GATT) ====================
#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <string>
#include <vector>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#define BLE_Q_SIZE 24

struct BlePktSlot {
    char mac[18];
    uint8_t addrType;
    int8_t rssi;
    int8_t txPwr;
    char name[32];
    char mfgHex[65];
    char svcUuid[38];
    char svcData[65];
    char rawHex[125];
};

static portMUX_TYPE s_bleMux = portMUX_INITIALIZER_UNLOCKED;
static BlePktSlot s_bleRing[BLE_Q_SIZE];
static int s_bleHead = 0;
static int s_bleTail = 0;
static int s_bleCount = 0;
static volatile bool s_bleScanOn = false;

static uint32_t s_bleTotal = 0;
static uint32_t s_bleNamed = 0;
static uint32_t s_bleMfg = 0;
static uint32_t s_bleDropped = 0;
static int8_t s_bleLastRssi = -127;
static int8_t s_bleMaxRssi = -127;

// Estado do Hunter BLE
static char s_hunterTarget[18] = {0};
static int s_hunterTargetLen = 0;
static uint32_t s_hunterPkts = 0;
static int8_t s_hunterRssi = -127;
static int8_t s_hunterMaxRssi = -127;
static uint32_t s_hunterLastMs = 0;
static char s_hunterLastMac[18] = {0};
static char s_hunterLastName[32] = {0};
static char s_hunterLastMfg[65] = {0};

// Cliente GATT ativo
static NimBLEClient *s_bleClient = nullptr;

static void bleEnsureInit() {
    if (!NimBLEDevice::isInitialized()) {
        NimBLEDevice::init("");
    }
}

static int bleJsToInt(JSContext *ctx, int argc, JSValue *argv, int idx, int defVal) {
    if (idx >= argc || argv[idx] == JS_UNDEFINED || argv[idx] == JS_NULL) return defVal;
    int v = defVal;
    if (JS_ToInt32(ctx, &v, argv[idx]) != 0) return defVal;
    return v;
}

static bool bleJsGetStr(JSContext *ctx, int argc, JSValue *argv, int idx, std::string &out) {
    out.clear();
    if (idx >= argc || !JS_IsString(ctx, argv[idx])) return false;
    JSCStringBuf buf;
    const char *s = JS_ToCString(ctx, argv[idx], &buf);
    if (!s) return false;
    out = s;
    return true;
}

static void bleUpperMac(const char *in, char *out, size_t outSize) {
    size_t j = 0;
    if (in && outSize > 0) {
        for (size_t i = 0; in[i] != '\0' && j + 1 < outSize; i++) {
            unsigned char c = (unsigned char)in[i];
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f') || c == ':') {
                out[j++] = (char)toupper(c);
            }
        }
    }
    if (outSize > 0) out[j] = '\0';
}

static void bleBytesToHex(const uint8_t *in, size_t len, char *out, size_t outSize) {
    static const char HEXC[] = "0123456789ABCDEF";
    if (!out || outSize == 0) return;
    size_t maxBytes = (outSize - 1) / 2;
    if (len > maxBytes) len = maxBytes;
    for (size_t i = 0; i < len; i++) {
        out[i * 2]     = HEXC[(in[i] >> 4) & 0x0F];
        out[i * 2 + 1] = HEXC[in[i] & 0x0F];
    }
    out[len * 2] = '\0';
}

static size_t bleHexToBytes(const char *hex, uint8_t *out, size_t maxLen) {
    if (!hex || !out || maxLen == 0) return 0;
    size_t count = 0;
    int hi = -1;
    for (size_t i = 0; hex[i] != '\0' && count < maxLen; i++) {
        char c = hex[i];
        int v = -1;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'a' && c <= 'f') v = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') v = 10 + (c - 'A');
        else continue;
        if (hi < 0) {
            hi = v;
        } else {
            out[count++] = (uint8_t)((hi << 4) | v);
            hi = -1;
        }
    }
    return count;
}

static void bleJsonAppendEscaped(std::string &dst, const char *src) {
    if (!src) return;
    for (size_t i = 0; src[i] != '\0'; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst.push_back('\\');
            dst.push_back((char)c);
        } else if (c >= 0x20 && c <= 0x7E) {
            dst.push_back((char)c);
        } else {
            dst.push_back(' ');
        }
    }
}

static void bleJsonAppendEscapedBytes(std::string &dst, const uint8_t *src, size_t len) {
    if (!src) return;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = src[i];
        if (c == '"' || c == '\\') {
            dst.push_back('\\');
            dst.push_back((char)c);
        } else if (c >= 0x20 && c <= 0x7E) {
            dst.push_back((char)c);
        } else {
            dst.push_back('.');
        }
    }
}

static void bleHandleAdvertisedDevice(const NimBLEAdvertisedDevice *dev) {
    if (!dev || !s_bleScanOn) return;

    BlePktSlot slot;
    memset(&slot, 0, sizeof(slot));

    std::string macStr = dev->getAddress().toString();
    bleUpperMac(macStr.c_str(), slot.mac, sizeof(slot.mac));
    slot.addrType = dev->getAddressType();
    slot.rssi = (int8_t)dev->getRSSI();
    slot.txPwr = dev->haveTXPower() ? (int8_t)dev->getTXPower() : (int8_t)127;

    if (dev->haveName()) {
        std::string nm = dev->getName();
        strncpy(slot.name, nm.c_str(), sizeof(slot.name) - 1);
    }
    if (dev->haveManufacturerData()) {
        std::string mfg = dev->getManufacturerData();
        bleBytesToHex((const uint8_t *)mfg.data(), mfg.size(), slot.mfgHex, sizeof(slot.mfgHex));
    }
    if (dev->haveServiceUUID()) {
        std::string su = dev->getServiceUUID().toString();
        strncpy(slot.svcUuid, su.c_str(), sizeof(slot.svcUuid) - 1);
    }
    if (dev->haveServiceData()) {
        std::string sd = dev->getServiceData();
        bleBytesToHex((const uint8_t *)sd.data(), sd.size(), slot.svcData, sizeof(slot.svcData));
    }

    const std::vector<uint8_t> &pl = dev->getPayload();
    if (!pl.empty()) {
        bleBytesToHex(pl.data(), pl.size(), slot.rawHex, sizeof(slot.rawHex));
    }

    uint32_t nowMs = millis();

    portENTER_CRITICAL(&s_bleMux);
    s_bleTotal++;
    if (slot.name[0] != '\0') s_bleNamed++;
    if (slot.mfgHex[0] != '\0') s_bleMfg++;
    s_bleLastRssi = slot.rssi;
    if (slot.rssi > s_bleMaxRssi) s_bleMaxRssi = slot.rssi;

    if (s_hunterTargetLen > 0 && strncmp(slot.mac, s_hunterTarget, s_hunterTargetLen) == 0) {
        s_hunterPkts++;
        s_hunterRssi = slot.rssi;
        if (slot.rssi > s_hunterMaxRssi) s_hunterMaxRssi = slot.rssi;
        s_hunterLastMs = nowMs;
        strncpy(s_hunterLastMac, slot.mac, sizeof(s_hunterLastMac) - 1);
        if (slot.name[0] != '\0') strncpy(s_hunterLastName, slot.name, sizeof(s_hunterLastName) - 1);
        if (slot.mfgHex[0] != '\0') strncpy(s_hunterLastMfg, slot.mfgHex, sizeof(s_hunterLastMfg) - 1);
    }

    if (s_bleCount >= BLE_Q_SIZE) {
        s_bleTail = (s_bleTail + 1) % BLE_Q_SIZE;
        s_bleCount--;
        s_bleDropped++;
    }
    s_bleRing[s_bleHead] = slot;
    s_bleHead = (s_bleHead + 1) % BLE_Q_SIZE;
    s_bleCount++;
    portEXIT_CRITICAL(&s_bleMux);
}

class BruceBleScanCB : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice *advertisedDevice) override {
        bleHandleAdvertisedDevice(advertisedDevice);
    }
};

static BruceBleScanCB s_bleScanCb;

static void bleInternalStopScan() {
    s_bleScanOn = false;
    if (!NimBLEDevice::isInitialized()) return;
    NimBLEScan *pScan = NimBLEDevice::getScan();
    if (pScan) {
        pScan->stop();
        pScan->setScanCallbacks(nullptr, false);
        pScan->clearResults();
    }
}

static int bleFindCachedAddrType(const char *macUpper) {
    int found = -1;
    portENTER_CRITICAL(&s_bleMux);
    for (int i = 0; i < BLE_Q_SIZE; i++) {
        if (s_bleRing[i].mac[0] != '\0' && strcmp(s_bleRing[i].mac, macUpper) == 0) {
            found = (int)s_bleRing[i].addrType;
            break;
        }
    }
    portEXIT_CRITICAL(&s_bleMux);
    return found;
}

extern "C" {

JSValue native_bleScanStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int active = bleJsToInt(ctx, argc, argv, 0, 1);
    int dupFilter = bleJsToInt(ctx, argc, argv, 1, 0);

    bleEnsureInit();
    bleInternalStopScan();

    portENTER_CRITICAL(&s_bleMux);
    s_bleHead = 0;
    s_bleTail = 0;
    s_bleCount = 0;
    s_bleTotal = 0;
    s_bleNamed = 0;
    s_bleMfg = 0;
    s_bleDropped = 0;
    s_bleLastRssi = -127;
    s_bleMaxRssi = -127;
    portEXIT_CRITICAL(&s_bleMux);

    NimBLEScan *pScan = NimBLEDevice::getScan();
    if (!pScan) return JS_NewBool(false);

    bool wantDuplicates = (dupFilter == 0);
    pScan->setActiveScan(active != 0);
    pScan->setInterval(80);
    pScan->setWindow(60);
    pScan->setMaxResults(0);
    pScan->setDuplicateFilter(wantDuplicates ? 0 : 1);
    pScan->setScanCallbacks(&s_bleScanCb, wantDuplicates);

    s_bleScanOn = true;
    bool ok = pScan->start(0, false, true);
    if (!ok) s_bleScanOn = false;
    return JS_NewBool(ok);
}

JSValue native_bleScanStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    bleInternalStopScan();
    return JS_NewBool(true);
}

JSValue native_bleScanRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int withRaw = bleJsToInt(ctx, argc, argv, 0, 0);

    BlePktSlot slot;
    bool hasData = false;

    portENTER_CRITICAL(&s_bleMux);
    if (s_bleCount > 0) {
        slot = s_bleRing[s_bleTail];
        s_bleTail = (s_bleTail + 1) % BLE_Q_SIZE;
        s_bleCount--;
        hasData = true;
    }
    portEXIT_CRITICAL(&s_bleMux);

    if (!hasData) return JS_NewString(ctx, "");

    std::string js;
    js.reserve(320);
    char numBuf[96];
    snprintf(numBuf, sizeof(numBuf),
             "{\"mac\":\"%s\",\"addrType\":%u,\"rssi\":%d,\"txPwr\":%d,\"name\":\"",
             slot.mac, (unsigned)slot.addrType, (int)slot.rssi, (int)slot.txPwr);
    js += numBuf;
    bleJsonAppendEscaped(js, slot.name);
    js += "\",\"mfgHex\":\"";
    js += slot.mfgHex;
    js += "\",\"svcUuid\":\"";
    bleJsonAppendEscaped(js, slot.svcUuid);
    js += "\",\"svcData\":\"";
    js += slot.svcData;
    if (withRaw != 0) {
        js += "\",\"rawHex\":\"";
        js += slot.rawHex;
    }
    js += "\"}";

    return JS_NewString(ctx, js.c_str());
}

JSValue native_bleScanStats(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int reset = bleJsToInt(ctx, argc, argv, 0, 0);

    bool on;
    int q;
    uint32_t total, named, mfg, dropped;
    int8_t lastRssi, maxRssi;

    portENTER_CRITICAL(&s_bleMux);
    on = s_bleScanOn;
    q = s_bleCount;
    total = s_bleTotal;
    named = s_bleNamed;
    mfg = s_bleMfg;
    dropped = s_bleDropped;
    lastRssi = s_bleLastRssi;
    maxRssi = s_bleMaxRssi;
    if (reset != 0) {
        s_bleTotal = 0;
        s_bleNamed = 0;
        s_bleMfg = 0;
        s_bleDropped = 0;
        s_bleLastRssi = -127;
        s_bleMaxRssi = -127;
    }
    portEXIT_CRITICAL(&s_bleMux);

    char out[192];
    snprintf(out, sizeof(out),
             "{\"on\":%d,\"q\":%d,\"total\":%lu,\"named\":%lu,\"mfg\":%lu,\"dropped\":%lu,\"lastRssi\":%d,\"maxRssi\":%d}",
             on ? 1 : 0, q, (unsigned long)total, (unsigned long)named,
             (unsigned long)mfg, (unsigned long)dropped, (int)lastRssi, (int)maxRssi);
    return JS_NewString(ctx, out);
}

JSValue native_bleSetTargetMac(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    std::string macIn;
    bleJsGetStr(ctx, argc, argv, 0, macIn);

    char clean[18];
    bleUpperMac(macIn.c_str(), clean, sizeof(clean));

    portENTER_CRITICAL(&s_bleMux);
    strncpy(s_hunterTarget, clean, sizeof(s_hunterTarget) - 1);
    s_hunterTarget[sizeof(s_hunterTarget) - 1] = '\0';
    s_hunterTargetLen = (int)strlen(s_hunterTarget);
    s_hunterPkts = 0;
    s_hunterRssi = -127;
    s_hunterMaxRssi = -127;
    s_hunterLastMs = 0;
    s_hunterLastMac[0] = '\0';
    s_hunterLastName[0] = '\0';
    s_hunterLastMfg[0] = '\0';
    portEXIT_CRITICAL(&s_bleMux);

    return JS_NewBool(true);
}

JSValue native_bleHunterRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    char target[18], lastMac[18], lastName[32], lastMfg[65];
    uint32_t pkts, lastMs;
    int8_t rssi, maxRssi;
    int tLen;

    portENTER_CRITICAL(&s_bleMux);
    tLen = s_hunterTargetLen;
    strncpy(target, s_hunterTarget, sizeof(target));
    strncpy(lastMac, s_hunterLastMac, sizeof(lastMac));
    strncpy(lastName, s_hunterLastName, sizeof(lastName));
    strncpy(lastMfg, s_hunterLastMfg, sizeof(lastMfg));
    pkts = s_hunterPkts;
    rssi = s_hunterRssi;
    maxRssi = s_hunterMaxRssi;
    lastMs = s_hunterLastMs;
    portEXIT_CRITICAL(&s_bleMux);

    uint32_t ageMs = (pkts > 0) ? (millis() - lastMs) : 999999;

    std::string js;
    js.reserve(256);
    char head[160];
    snprintf(head, sizeof(head),
             "{\"on\":%d,\"mac\":\"%s\",\"pkts\":%lu,\"rssi\":%d,\"maxRssi\":%d,\"ageMs\":%lu,\"mfgHex\":\"%s\",\"name\":\"",
             (tLen > 0) ? 1 : 0, (lastMac[0] ? lastMac : target),
             (unsigned long)pkts, (int)rssi, (int)maxRssi, (unsigned long)ageMs, lastMfg);
    js += head;
    bleJsonAppendEscaped(js, lastName);
    js += "\"}";

    return JS_NewString(ctx, js.c_str());
}

JSValue native_bleAdvertiseRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    std::string advHex, rspHex;
    bleJsGetStr(ctx, argc, argv, 0, advHex);
    bleJsGetStr(ctx, argc, argv, 1, rspHex);
    int intervalMs = bleJsToInt(ctx, argc, argv, 2, 100);

    uint8_t advBytes[31];
    uint8_t rspBytes[31];
    size_t advLen = bleHexToBytes(advHex.c_str(), advBytes, sizeof(advBytes));
    size_t rspLen = bleHexToBytes(rspHex.c_str(), rspBytes, sizeof(rspBytes));

    if (advLen == 0) return JS_NewBool(false);

    bleEnsureInit();
    NimBLEAdvertising *pAdv = NimBLEDevice::getAdvertising();
    if (!pAdv) return JS_NewBool(false);

    pAdv->reset();

    NimBLEAdvertisementData advData;
    advData.addData(advBytes, advLen);
    pAdv->setAdvertisementData(advData);

    if (rspLen > 0) {
        pAdv->enableScanResponse(true);
        NimBLEAdvertisementData rspData;
        rspData.addData(rspBytes, rspLen);
        pAdv->setScanResponseData(rspData);
    } else {
        pAdv->enableScanResponse(false);
    }

    if (intervalMs < 20) intervalMs = 20;
    if (intervalMs > 10000) intervalMs = 10000;
    uint16_t units = (uint16_t)((intervalMs * 1000UL) / 625UL);
    if (units < 0x20) units = 0x20;
    if (units > 0x4000) units = 0x4000;
    pAdv->setMinInterval(units);
    pAdv->setMaxInterval(units);

    bool ok = pAdv->start();
    return JS_NewBool(ok);
}

JSValue native_bleGattConnect(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    std::string macIn;
    if (!bleJsGetStr(ctx, argc, argv, 0, macIn)) return JS_NewBool(false);
    int addrType = bleJsToInt(ctx, argc, argv, 1, -1);
    int timeoutMs = bleJsToInt(ctx, argc, argv, 2, 5000);
    if (timeoutMs < 1000) timeoutMs = 1000;
    if (timeoutMs > 15000) timeoutMs = 15000;

    char cleanMac[18];
    bleUpperMac(macIn.c_str(), cleanMac, sizeof(cleanMac));
    if (strlen(cleanMac) < 17) return JS_NewBool(false);

    bleEnsureInit();
    bleInternalStopScan();

    if (s_bleClient) {
        if (s_bleClient->isConnected()) s_bleClient->disconnect();
        NimBLEDevice::deleteClient(s_bleClient);
        s_bleClient = nullptr;
    }

    s_bleClient = NimBLEDevice::createClient();
    if (!s_bleClient) return JS_NewBool(false);

    s_bleClient->setConnectTimeout((uint32_t)timeoutMs);

    bool connected = false;
    if (addrType == 0 || addrType == 1) {
        NimBLEAddress addr(std::string(cleanMac), (uint8_t)addrType);
        connected = s_bleClient->connect(addr);
    } else {
        int cached = bleFindCachedAddrType(cleanMac);
        uint8_t firstType = (cached == 1) ? 1 : 0;
        uint8_t secondType = (firstType == 1) ? 0 : 1;
        NimBLEAddress addr1(std::string(cleanMac), firstType);
        connected = s_bleClient->connect(addr1);
        if (!connected) {
            NimBLEAddress addr2(std::string(cleanMac), secondType);
            connected = s_bleClient->connect(addr2);
        }
    }

    if (!connected) {
        NimBLEDevice::deleteClient(s_bleClient);
        s_bleClient = nullptr;
        return JS_NewBool(false);
    }
    return JS_NewBool(true);
}

JSValue native_bleGattDisconnect(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (s_bleClient) {
        if (s_bleClient->isConnected()) s_bleClient->disconnect();
        NimBLEDevice::deleteClient(s_bleClient);
        s_bleClient = nullptr;
    }
    return JS_NewBool(true);
}

JSValue native_bleGattDiscover(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!s_bleClient || !s_bleClient->isConnected()) {
        return JS_NewString(ctx, "[]");
    }

    std::string svcUuid;
    bleJsGetStr(ctx, argc, argv, 0, svcUuid);

    std::string js = "[";
    if (svcUuid.empty()) {
        int n = 0;
        const std::vector<NimBLERemoteService *> &svcs = s_bleClient->getServices(true);
        for (size_t i = 0; i < svcs.size() && n < 24; i++) {
            if (!svcs[i]) continue;
            if (n > 0) js += ",";
            js += "\"";
            bleJsonAppendEscaped(js, svcs[i]->getUUID().toString().c_str());
            js += "\"";
            n++;
        }
    } else {
        NimBLERemoteService *pSvc = s_bleClient->getService(svcUuid.c_str());
        if (pSvc) {
            int n = 0;
            const std::vector<NimBLERemoteCharacteristic *> &chrs = pSvc->getCharacteristics(true);
            for (size_t i = 0; i < chrs.size() && n < 32; i++) {
                NimBLERemoteCharacteristic *c = chrs[i];
                if (!c) continue;
                char props[8];
                int pi = 0;
                if (c->canRead()) props[pi++] = 'R';
                if (c->canWrite()) props[pi++] = 'W';
                if (c->canWriteNoResponse()) props[pi++] = 'w';
                if (c->canNotify()) props[pi++] = 'N';
                if (c->canIndicate()) props[pi++] = 'I';
                props[pi] = '\0';
                if (n > 0) js += ",";
                js += "{\"u\":\"";
                bleJsonAppendEscaped(js, c->getUUID().toString().c_str());
                js += "\",\"p\":\"";
                js += props;
                js += "\"}";
                n++;
            }
        }
    }
    js += "]";
    return JS_NewString(ctx, js.c_str());
}

JSValue native_bleGattRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!s_bleClient || !s_bleClient->isConnected()) {
        return JS_NewString(ctx, "{\"ok\":0}");
    }
    std::string svcUuid, chrUuid;
    if (!bleJsGetStr(ctx, argc, argv, 0, svcUuid) || !bleJsGetStr(ctx, argc, argv, 1, chrUuid)) {
        return JS_NewString(ctx, "{\"ok\":0}");
    }

    NimBLERemoteService *pSvc = s_bleClient->getService(svcUuid.c_str());
    if (!pSvc) return JS_NewString(ctx, "{\"ok\":0}");
    NimBLERemoteCharacteristic *pChr = pSvc->getCharacteristic(chrUuid.c_str());
    if (!pChr || !pChr->canRead()) return JS_NewString(ctx, "{\"ok\":0}");

    NimBLEAttValue val = pChr->readValue();
    char hexBuf[257];
    bleBytesToHex(val.data(), val.size(), hexBuf, sizeof(hexBuf));

    std::string js;
    js.reserve(320);
    char head[64];
    snprintf(head, sizeof(head), "{\"ok\":1,\"len\":%u,\"hex\":\"", (unsigned)val.size());
    js += head;
    js += hexBuf;
    js += "\",\"str\":\"";
    bleJsonAppendEscapedBytes(js, val.data(), val.size());
    js += "\"}";

    return JS_NewString(ctx, js.c_str());
}

JSValue native_bleGattWrite(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!s_bleClient || !s_bleClient->isConnected()) return JS_NewBool(false);

    std::string svcUuid, chrUuid, hexData;
    if (!bleJsGetStr(ctx, argc, argv, 0, svcUuid) ||
        !bleJsGetStr(ctx, argc, argv, 1, chrUuid) ||
        !bleJsGetStr(ctx, argc, argv, 2, hexData)) {
        return JS_NewBool(false);
    }
    int withResp = bleJsToInt(ctx, argc, argv, 3, 1);

    NimBLERemoteService *pSvc = s_bleClient->getService(svcUuid.c_str());
    if (!pSvc) return JS_NewBool(false);
    NimBLERemoteCharacteristic *pChr = pSvc->getCharacteristic(chrUuid.c_str());
    if (!pChr) return JS_NewBool(false);

    uint8_t bytes[256];
    size_t len = bleHexToBytes(hexData.c_str(), bytes, sizeof(bytes));
    if (len == 0) return JS_NewBool(false);

    bool ok = pChr->writeValue(bytes, len, withResp != 0);
    return JS_NewBool(ok);
}

} // extern "C"
// ==================== FIM FORK BLE AVANCADO ====================
// ============================================================================
// SUPER FORK BLE v2: GATT Notify/Indicate + BLE HID (Kbd/Media) + GATT Server
// Compativel com NimBLE-Arduino 2.5.x e Micro QuickJS (mquickjs)
// ============================================================================
#include <NimBLEHIDDevice.h>

static portMUX_TYPE s_blev2Mux = portMUX_INITIALIZER_UNLOCKED;

static int blev2_hexDecode(const char *hex, uint8_t *out, int maxLen) {
    if (!hex || !out || maxLen <= 0) return 0;
    int len = 0;
    int hi = -1;
    for (const char *p = hex; *p && len < maxLen; ++p) {
        char c = *p;
        int v = -1;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
        if (v < 0) continue;
        if (hi < 0) hi = v;
        else {
            out[len++] = (uint8_t)((hi << 4) | v);
            hi = -1;
        }
    }
    return len;
}

static void blev2_bytesToHex(const uint8_t *in, size_t len, char *out, size_t outCap) {
    static const char kHex[] = "0123456789ABCDEF";
    size_t pos = 0;
    for (size_t i = 0; i < len && (pos + 2) < outCap; ++i) {
        out[pos++] = kHex[(in[i] >> 4) & 0x0F];
        out[pos++] = kHex[in[i] & 0x0F];
    }
    if (outCap > 0) out[pos] = '\0';
}

static void blev2_bytesToJsonSafe(const uint8_t *in, size_t len, char *out, size_t outCap) {
    size_t pos = 0;
    for (size_t i = 0; i < len && (pos + 2) < outCap; ++i) {
        uint8_t b = in[i];
        if (b == '"' || b == '\\') {
            out[pos++] = '\\';
            out[pos++] = (char)b;
        } else if (b >= 32 && b <= 126) {
            out[pos++] = (char)b;
        } else {
            out[pos++] = '.';
        }
    }
    if (outCap > 0) out[pos] = '\0';
}

// --- Bloco 1: Fila circular de GATT Notify/Indicate (Client RX) ---
#define BLEV2_NTF_SLOTS 24
#define BLEV2_NTF_MAX   128

struct BleV2NotifyItem {
    char uuid[40];
    uint8_t data[BLEV2_NTF_MAX];
    uint16_t len;
    uint32_t ms;
    uint8_t isNotify;
};

static BleV2NotifyItem s_blev2NtfQ[BLEV2_NTF_SLOTS];
static volatile int s_blev2NtfHead = 0;
static volatile int s_blev2NtfTail = 0;
static volatile int s_blev2NtfCount = 0;

static void blev2_ntfClear() {
    portENTER_CRITICAL(&s_blev2Mux);
    s_blev2NtfHead = 0;
    s_blev2NtfTail = 0;
    s_blev2NtfCount = 0;
    portEXIT_CRITICAL(&s_blev2Mux);
}

static void blev2_ntfPush(const char *uuid, const uint8_t *pData, size_t len, bool isNotify) {
    if (!pData) return;
    if (len > BLEV2_NTF_MAX) len = BLEV2_NTF_MAX;
    portENTER_CRITICAL(&s_blev2Mux);
    if (s_blev2NtfCount >= BLEV2_NTF_SLOTS) {
        s_blev2NtfHead = (s_blev2NtfHead + 1) % BLEV2_NTF_SLOTS;
        s_blev2NtfCount--;
    }
    BleV2NotifyItem &it = s_blev2NtfQ[s_blev2NtfTail];
    strncpy(it.uuid, uuid ? uuid : "", sizeof(it.uuid) - 1);
    it.uuid[sizeof(it.uuid) - 1] = '\0';
    memcpy(it.data, pData, len);
    it.len = (uint16_t)len;
    it.ms = millis();
    it.isNotify = isNotify ? 1 : 0;
    s_blev2NtfTail = (s_blev2NtfTail + 1) % BLEV2_NTF_SLOTS;
    s_blev2NtfCount++;
    portEXIT_CRITICAL(&s_blev2Mux);
}

static NimBLEClient *blev2_getActiveClient() {
    if (!NimBLEDevice::isInitialized()) return nullptr;
    std::vector<NimBLEClient *> clients = NimBLEDevice::getConnectedClients();
    for (size_t i = 0; i < clients.size(); ++i) {
        if (clients[i] && clients[i]->isConnected()) return clients[i];
    }
    return nullptr;
}

JSValue native_bleGattSubscribe(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 2) return JS_NewBool(false);
    JSCStringBuf bSvc, bChr;
    const char *svcStr = JS_ToCString(ctx, argv[0], &bSvc);
    const char *chrStr = JS_ToCString(ctx, argv[1], &bChr);
    int isInd = 0;
    if (argc > 2 && argv[2] != JS_UNDEFINED) JS_ToInt32(ctx, &isInd, argv[2]);
    if (!svcStr || !chrStr || !svcStr[0] || !chrStr[0]) return JS_NewBool(false);

    NimBLEClient *cli = blev2_getActiveClient();
    if (!cli) return JS_NewBool(false);

    NimBLERemoteService *svc = cli->getService(NimBLEUUID(std::string(svcStr)));
    if (!svc) return JS_NewBool(false);

    NimBLERemoteCharacteristic *chr = svc->getCharacteristic(NimBLEUUID(std::string(chrStr)));
    if (!chr) return JS_NewBool(false);

    bool useNotify = (isInd == 0);
    if (useNotify && !chr->canNotify() && chr->canIndicate()) useNotify = false;
    if (!useNotify && !chr->canIndicate() && chr->canNotify()) useNotify = true;

    bool ok = chr->subscribe(
        useNotify,
        [](NimBLERemoteCharacteristic *pChr, uint8_t *pData, size_t length, bool isNotify) {
            std::string u = pChr ? pChr->getUUID().toString() : "";
            blev2_ntfPush(u.c_str(), pData, length, isNotify);
        },
        false
    );
    return JS_NewBool(ok);
}

JSValue native_bleGattUnsubscribe(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 2 || argv[0] == JS_UNDEFINED || argv[1] == JS_UNDEFINED) {
        blev2_ntfClear();
        return JS_NewBool(true);
    }
    JSCStringBuf bSvc, bChr;
    const char *svcStr = JS_ToCString(ctx, argv[0], &bSvc);
    const char *chrStr = JS_ToCString(ctx, argv[1], &bChr);
    if (!svcStr || !svcStr[0]) {
        blev2_ntfClear();
        return JS_NewBool(true);
    }

    NimBLEClient *cli = blev2_getActiveClient();
    if (!cli) {
        blev2_ntfClear();
        return JS_NewBool(false);
    }
    NimBLERemoteService *svc = cli->getService(NimBLEUUID(std::string(svcStr)));
    if (!svc) return JS_NewBool(false);
    NimBLERemoteCharacteristic *chr = svc->getCharacteristic(NimBLEUUID(std::string(chrStr)));
    if (!chr) return JS_NewBool(false);

    bool ok = chr->unsubscribe(false);
    return JS_NewBool(ok);
}

JSValue native_bleGattNotifyRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    BleV2NotifyItem it;
    int remain = 0;
    bool has = false;
    portENTER_CRITICAL(&s_blev2Mux);
    if (s_blev2NtfCount > 0) {
        it = s_blev2NtfQ[s_blev2NtfHead];
        s_blev2NtfHead = (s_blev2NtfHead + 1) % BLEV2_NTF_SLOTS;
        s_blev2NtfCount--;
        remain = s_blev2NtfCount;
        has = true;
    }
    portEXIT_CRITICAL(&s_blev2Mux);

    if (!has) return JS_NewString(ctx, "");

    char hexBuf[BLEV2_NTF_MAX * 2 + 2];
    char strBuf[BLEV2_NTF_MAX * 2 + 2];
    blev2_bytesToHex(it.data, it.len, hexBuf, sizeof(hexBuf));
    blev2_bytesToJsonSafe(it.data, it.len, strBuf, sizeof(strBuf));

    char json[700];
    snprintf(json, sizeof(json),
             "{\"u\":\"%s\",\"n\":%u,\"len\":%u,\"ms\":%lu,\"hex\":\"%s\",\"str\":\"%s\",\"q\":%d}",
             it.uuid, (unsigned)it.isNotify, (unsigned)it.len, (unsigned long)it.ms, hexBuf, strBuf, remain);
    return JS_NewString(ctx, json);
}

// --- Blocos 2 e 3: Estado compartilhado de Server / HID / Write RX ---
static NimBLEServer *s_blev2Srv = nullptr;
static NimBLEHIDDevice *s_blev2Hid = nullptr;
static NimBLECharacteristic *s_blev2HidKbd = nullptr;
static NimBLECharacteristic *s_blev2HidMedia = nullptr;
static NimBLECharacteristic *s_blev2SrvChr = nullptr;
static volatile bool s_blev2HidActive = false;
static volatile bool s_blev2SrvActive = false;
static volatile bool s_blev2KeepAdv = false;
static volatile uint16_t s_blev2PeerHandle = BLE_HS_CONN_HANDLE_NONE;

#define BLEV2_SRV_SLOTS 16
#define BLEV2_SRV_MAX   128

struct BleV2WriteEvt {
    char uuid[40];
    uint8_t data[BLEV2_SRV_MAX];
    uint16_t len;
    uint32_t ms;
};

static BleV2WriteEvt s_blev2WrQ[BLEV2_SRV_SLOTS];
static volatile int s_blev2WrHead = 0;
static volatile int s_blev2WrTail = 0;
static volatile int s_blev2WrCount = 0;

static void blev2_wrClear() {
    portENTER_CRITICAL(&s_blev2Mux);
    s_blev2WrHead = 0;
    s_blev2WrTail = 0;
    s_blev2WrCount = 0;
    portEXIT_CRITICAL(&s_blev2Mux);
}

static void blev2_wrPush(const char *uuid, const uint8_t *pData, size_t len) {
    if (!pData) return;
    if (len > BLEV2_SRV_MAX) len = BLEV2_SRV_MAX;
    portENTER_CRITICAL(&s_blev2Mux);
    if (s_blev2WrCount >= BLEV2_SRV_SLOTS) {
        s_blev2WrHead = (s_blev2WrHead + 1) % BLEV2_SRV_SLOTS;
        s_blev2WrCount--;
    }
    BleV2WriteEvt &ev = s_blev2WrQ[s_blev2WrTail];
    strncpy(ev.uuid, uuid ? uuid : "", sizeof(ev.uuid) - 1);
    ev.uuid[sizeof(ev.uuid) - 1] = '\0';
    memcpy(ev.data, pData, len);
    ev.len = (uint16_t)len;
    ev.ms = millis();
    s_blev2WrTail = (s_blev2WrTail + 1) % BLEV2_SRV_SLOTS;
    s_blev2WrCount++;
    portEXIT_CRITICAL(&s_blev2Mux);
}

class BleV2ServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer *pServer, NimBLEConnInfo &connInfo) override {
        s_blev2PeerHandle = connInfo.getConnHandle();
    }
    void onDisconnect(NimBLEServer *pServer, NimBLEConnInfo &connInfo, int reason) override {
        if (s_blev2PeerHandle == connInfo.getConnHandle()) {
            s_blev2PeerHandle = BLE_HS_CONN_HANDLE_NONE;
        }
        if (s_blev2KeepAdv && NimBLEDevice::isInitialized()) {
            NimBLEDevice::startAdvertising();
        }
    }
};

class BleV2CharCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *pChr, NimBLEConnInfo &connInfo) override {
        if (!pChr) return;
        NimBLEAttValue val = pChr->getValue();
        std::string u = pChr->getUUID().toString();
        blev2_wrPush(u.c_str(), val.data(), val.size());
    }
};

static BleV2ServerCallbacks s_blev2SrvCb;
static BleV2CharCallbacks s_blev2ChrCb;

static void blev2_resetStack(const char *devName) {
    s_blev2KeepAdv = false;
    s_blev2HidActive = false;
    s_blev2SrvActive = false;
    s_blev2PeerHandle = BLE_HS_CONN_HANDLE_NONE;
    s_blev2HidKbd = nullptr;
    s_blev2HidMedia = nullptr;
    s_blev2SrvChr = nullptr;
    s_blev2Srv = nullptr;
    if (s_blev2Hid) {
        delete s_blev2Hid;
        s_blev2Hid = nullptr;
    }
    if (NimBLEDevice::isInitialized()) {
        NimBLEDevice::deinit(true);
        delay(50);
    }
    NimBLEDevice::init(devName && devName[0] ? std::string(devName) : std::string("Bruce-BLE"));
}

// Report Map composto: ID 1 = Teclado 8B + ID 2 = Consumer Media 16-bit
static const uint8_t kBleV2HidMap[] = {
    // Report ID 1: Standard Boot Keyboard
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,
    0x85, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
    0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
    0xC0,
    // Report ID 2: Consumer Control (Media / Vol / Camera Shutter)
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01,
    0x85, 0x02,
    0x15, 0x00, 0x26, 0xFF, 0x03,
    0x19, 0x00, 0x2A, 0xFF, 0x03,
    0x75, 0x10, 0x95, 0x01, 0x81, 0x00,
    0xC0
};

JSValue native_bleHidStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    JSCStringBuf bName;
    const char *name = "Bruce-HID";
    if (argc > 0 && argv[0] != JS_UNDEFINED) {
        const char *s = JS_ToCString(ctx, argv[0], &bName);
        if (s && s[0]) name = s;
    }

    blev2_resetStack(name);
    NimBLEDevice::setSecurityAuth(true, false, true);

    s_blev2Srv = NimBLEDevice::createServer();
    if (!s_blev2Srv) return JS_NewBool(false);
    s_blev2Srv->setCallbacks(&s_blev2SrvCb);

    s_blev2Hid = new NimBLEHIDDevice(s_blev2Srv);
    s_blev2HidKbd = s_blev2Hid->getInputReport(1);
    s_blev2HidMedia = s_blev2Hid->getInputReport(2);

    s_blev2Hid->setManufacturer("LilyGO-Bruce");
    s_blev2Hid->setPnp(0x02, 0xE502, 0xA111, 0x0210);
    s_blev2Hid->setHidInfo(0x00, 0x01);
    s_blev2Hid->setReportMap((uint8_t *)kBleV2HidMap, sizeof(kBleV2HidMap));
    s_blev2Hid->setBatteryLevel(100);

    s_blev2Srv->start();

    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    adv->reset();
    adv->setAppearance(0x03C1); // Keyboard
    adv->addServiceUUID(s_blev2Hid->getHidService()->getUUID());
    adv->setName(std::string(name));
    adv->enableScanResponse(true);

    s_blev2KeepAdv = true;
    bool ok = adv->start();
    s_blev2HidActive = ok;
    return JS_NewBool(ok);
}

JSValue native_bleHidStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    s_blev2KeepAdv = false;
    s_blev2HidActive = false;
    if (NimBLEDevice::isInitialized()) {
        NimBLEDevice::getAdvertising()->stop();
        if (s_blev2Srv && s_blev2PeerHandle != BLE_HS_CONN_HANDLE_NONE) {
            s_blev2Srv->disconnect(s_blev2PeerHandle);
        }
    }
    return JS_NewBool(true);
}

JSValue native_bleHidKey(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!s_blev2HidActive || !s_blev2HidKbd || !s_blev2Srv || s_blev2Srv->getConnectedCount() == 0) {
        return JS_NewBool(false);
    }
    int key = 0, mod = 0, holdMs = 25;
    if (argc > 0 && argv[0] != JS_UNDEFINED) JS_ToInt32(ctx, &key, argv[0]);
    if (argc > 1 && argv[1] != JS_UNDEFINED) JS_ToInt32(ctx, &mod, argv[1]);
    if (argc > 2 && argv[2] != JS_UNDEFINED) JS_ToInt32(ctx, &holdMs, argv[2]);
    if (holdMs < 5) holdMs = 5;
    if (holdMs > 1000) holdMs = 1000;

    uint8_t rep[8] = { (uint8_t)(mod & 0xFF), 0x00, (uint8_t)(key & 0xFF), 0, 0, 0, 0, 0 };
    s_blev2HidKbd->setValue(rep, sizeof(rep));
    bool ok = s_blev2HidKbd->notify();
    delay(holdMs);
    uint8_t rel[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    s_blev2HidKbd->setValue(rel, sizeof(rel));
    s_blev2HidKbd->notify();
    return JS_NewBool(ok);
}

JSValue native_bleHidMedia(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!s_blev2HidActive || !s_blev2HidMedia || !s_blev2Srv || s_blev2Srv->getConnectedCount() == 0) {
        return JS_NewBool(false);
    }
    int usage = 0x00E9; // Vol Up / Camera Shutter padrao
    if (argc > 0 && argv[0] != JS_UNDEFINED) JS_ToInt32(ctx, &usage, argv[0]);

    uint8_t rep[2] = { (uint8_t)(usage & 0xFF), (uint8_t)((usage >> 8) & 0xFF) };
    s_blev2HidMedia->setValue(rep, sizeof(rep));
    bool ok = s_blev2HidMedia->notify();
    delay(35);
    uint8_t rel[2] = { 0, 0 };
    s_blev2HidMedia->setValue(rel, sizeof(rel));
    s_blev2HidMedia->notify();
    return JS_NewBool(ok);
}

JSValue native_bleHidStatus(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int peers = (s_blev2Srv && NimBLEDevice::isInitialized()) ? (int)s_blev2Srv->getConnectedCount() : 0;
    char json[96];
    snprintf(json, sizeof(json), "{\"on\":%d,\"conn\":%d,\"peers\":%d}",
             s_blev2HidActive ? 1 : 0, peers > 0 ? 1 : 0, peers);
    return JS_NewString(ctx, json);
}

// --- Bloco 3: Servidor GATT Customizado (Periferico / Emulador / Honeypot) ---
JSValue native_bleSrvStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    JSCStringBuf bName, bSvc, bChr, bProps;
    const char *name = "Bruce-GATT";
    const char *svcStr = "FFF0";
    const char *chrStr = "FFF1";
    const char *propsStr = "RWN";

    if (argc > 0 && argv[0] != JS_UNDEFINED) {
        const char *s = JS_ToCString(ctx, argv[0], &bName);
        if (s && s[0]) name = s;
    }
    if (argc > 1 && argv[1] != JS_UNDEFINED) {
        const char *s = JS_ToCString(ctx, argv[1], &bSvc);
        if (s && s[0]) svcStr = s;
    }
    if (argc > 2 && argv[2] != JS_UNDEFINED) {
        const char *s = JS_ToCString(ctx, argv[2], &bChr);
        if (s && s[0]) chrStr = s;
    }
    if (argc > 3 && argv[3] != JS_UNDEFINED) {
        const char *s = JS_ToCString(ctx, argv[3], &bProps);
        if (s && s[0]) propsStr = s;
    }

    uint32_t props = 0;
    for (const char *p = propsStr; *p; ++p) {
        if (*p == 'R' || *p == 'r') props |= NIMBLE_PROPERTY::READ;
        else if (*p == 'W') props |= NIMBLE_PROPERTY::WRITE;
        else if (*p == 'w') props |= NIMBLE_PROPERTY::WRITE_NR;
        else if (*p == 'N' || *p == 'n') props |= NIMBLE_PROPERTY::NOTIFY;
        else if (*p == 'I' || *p == 'i') props |= NIMBLE_PROPERTY::INDICATE;
    }
    if (props == 0) props = NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY;

    blev2_wrClear();
    blev2_resetStack(name);

    s_blev2Srv = NimBLEDevice::createServer();
    if (!s_blev2Srv) return JS_NewBool(false);
    s_blev2Srv->setCallbacks(&s_blev2SrvCb);

    NimBLEService *svc = s_blev2Srv->createService(NimBLEUUID(std::string(svcStr)));
    if (!svc) return JS_NewBool(false);

    s_blev2SrvChr = svc->createCharacteristic(NimBLEUUID(std::string(chrStr)), props);
    if (!s_blev2SrvChr) return JS_NewBool(false);
    s_blev2SrvChr->setCallbacks(&s_blev2ChrCb);
    s_blev2SrvChr->setValue("Bruce");

    svc->start();
    s_blev2Srv->start();

    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    adv->reset();
    adv->addServiceUUID(svc->getUUID());
    adv->setName(std::string(name));
    adv->enableScanResponse(true);

    s_blev2KeepAdv = true;
    bool ok = adv->start();
    s_blev2SrvActive = ok;
    return JS_NewBool(ok);
}

JSValue native_bleSrvSet(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!s_blev2SrvActive || !s_blev2SrvChr || argc < 1) return JS_NewBool(false);
    JSCStringBuf bHex;
    const char *hexStr = JS_ToCString(ctx, argv[0], &bHex);
    int doNotify = 1;
    if (argc > 1 && argv[1] != JS_UNDEFINED) JS_ToInt32(ctx, &doNotify, argv[1]);

    uint8_t buf[BLEV2_SRV_MAX];
    int n = blev2_hexDecode(hexStr, buf, sizeof(buf));
    if (n <= 0) return JS_NewBool(false);

    s_blev2SrvChr->setValue(buf, (size_t)n);
    bool ok = true;
    if (doNotify && s_blev2Srv && s_blev2Srv->getConnectedCount() > 0) {
        ok = s_blev2SrvChr->notify();
    }
    return JS_NewBool(ok);
}

JSValue native_bleSrvReadEvent(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    BleV2WriteEvt ev;
    bool has = false;
    portENTER_CRITICAL(&s_blev2Mux);
    if (s_blev2WrCount > 0) {
        ev = s_blev2WrQ[s_blev2WrHead];
        s_blev2WrHead = (s_blev2WrHead + 1) % BLEV2_SRV_SLOTS;
        s_blev2WrCount--;
        has = true;
    }
    portEXIT_CRITICAL(&s_blev2Mux);

    if (!has) return JS_NewString(ctx, "");

    int peers = (s_blev2Srv && NimBLEDevice::isInitialized()) ? (int)s_blev2Srv->getConnectedCount() : 0;
    char hexBuf[BLEV2_SRV_MAX * 2 + 2];
    char strBuf[BLEV2_SRV_MAX * 2 + 2];
    blev2_bytesToHex(ev.data, ev.len, hexBuf, sizeof(hexBuf));
    blev2_bytesToJsonSafe(ev.data, ev.len, strBuf, sizeof(strBuf));

    char json[700];
    snprintf(json, sizeof(json),
             "{\"u\":\"%s\",\"len\":%u,\"ms\":%lu,\"hex\":\"%s\",\"str\":\"%s\",\"peers\":%d}",
             ev.uuid, (unsigned)ev.len, (unsigned long)ev.ms, hexBuf, strBuf, peers);
    return JS_NewString(ctx, json);
}

JSValue native_bleSrvStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    s_blev2KeepAdv = false;
    s_blev2SrvActive = false;
    if (NimBLEDevice::isInitialized()) {
        NimBLEDevice::getAdvertising()->stop();
        if (s_blev2Srv && s_blev2PeerHandle != BLE_HS_CONN_HANDLE_NONE) {
            s_blev2Srv->disconnect(s_blev2PeerHandle);
        }
    }
    return JS_NewBool(true);
}


#endif
