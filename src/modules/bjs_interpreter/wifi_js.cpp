#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#include "wifi_js.h"

#include "core/sd_functions.h"
#include "core/wifi/wifi_common.h"
#include "helpers_js.h"
#include "storage_js.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

static const char *wifi_enc_types[] = {
    "OPEN",
    "WEP",
    "WPA_PSK",
    "WPA2_PSK",
    "WPA_WPA2_PSK",
    "ENTERPRISE",
    "WPA2_ENTERPRISE",
    "WPA3_PSK",
    "WPA2_WPA3_PSK",
    "WAPI_PSK",
    "WPA3_ENT_192",
    "MAX"
};

JSValue native_wifiConnected(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    return JS_NewBool(wifiConnected);
}

JSValue native_wifiConnectDialog(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    bool connected = wifiConnectMenu();
    return JS_NewBool(connected);
}

JSValue native_wifiConnect(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "wifiConnect(ssid:string, timeout?:int, pwd?:string)");

    JSCStringBuf ssb;
    const char *ssid = JS_ToCString(ctx, argv[0], &ssb);
    int timeout_in_seconds = 10;
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) JS_ToInt32(ctx, &timeout_in_seconds, argv[1]);

    bool r = false;
    Serial.println(String("Connecting to: ") + (ssid ? ssid : ""));

    WiFi.mode(WIFI_MODE_STA);
    if (argc > 2 && JS_IsString(ctx, argv[2])) {
        JSCStringBuf psb;
        const char *pwd = JS_ToCString(ctx, argv[2], &psb);
        WiFi.begin(ssid, pwd);
    } else {
        WiFi.begin(ssid);
    }

    int i = 0;
    do {
        delay(1000);
        i++;
        if (i > timeout_in_seconds) {
            Serial.println("timeout");
            break;
        }
    } while (!WiFi.isConnected());

    if (WiFi.isConnected()) {
        r = true;
        wifiIP = WiFi.localIP().toString();
        wifiConnected = true;
    }

    return JS_NewBool(r);
}

JSValue native_wifiScan(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    WiFi.mode(WIFI_MODE_STA);
    int nets = WiFi.scanNetworks();
    JSValue arr = JS_NewArray(ctx, nets);
    uint32_t idx = 0;
    for (int i = 0; i < nets; i++) {
        JSValue obj = JS_NewObject(ctx);
        int enctypeInt = int(WiFi.encryptionType(i));
        const char *enctype = enctypeInt < 12 ? wifi_enc_types[enctypeInt] : "UNKNOWN";
        JS_SetPropertyStr(ctx, obj, "encryptionType", JS_NewString(ctx, enctype));
        JS_SetPropertyStr(ctx, obj, "SSID", JS_NewString(ctx, WiFi.SSID(i).c_str()));
        JS_SetPropertyStr(ctx, obj, "MAC", JS_NewString(ctx, WiFi.BSSIDstr(i).c_str()));
        JS_SetPropertyStr(ctx, obj, "RSSI", JS_NewInt32(ctx, WiFi.RSSI(i)));
        JS_SetPropertyStr(ctx, obj, "channel", JS_NewInt32(ctx, WiFi.channel(i)));
        JS_SetPropertyUint32(ctx, arr, idx++, obj);
    }
    return arr;
}

JSValue native_wifiDisconnect(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    wifiDisconnect();
    return JS_UNDEFINED;
}

JSValue native_httpFetch(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    HTTPClient http;
    http.setReuse(false);

    JSCStringBuf stringBuffer;

    if (!WiFi.isConnected()) wifiConnectMenu();
    if (!WiFi.isConnected()) return JS_ThrowTypeError(ctx, "WIFI Not Connected");

    if (argc < 1 || !JS_IsString(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "httpFetch(url:string, options?:object|headers?:array)");

    const char *url = JS_ToCString(ctx, argv[0], &stringBuffer);
    http.begin(url);

    // handle headers if a simple array of pairs was passed as second arg
    if (argc > 1 && JS_GetClassID(ctx, argv[1]) == JS_CLASS_ARRAY) {
        JSValue jsvArrayLength = JS_GetPropertyStr(ctx, argv[1], "length");
        if (JS_IsNumber(ctx, jsvArrayLength)) {
            uint32_t arrayLength = 0;
            JS_ToUint32(ctx, &arrayLength, jsvArrayLength);
            for (uint32_t i = 0; i + 1 < arrayLength; i += 2) {
                JSValue jsvKey = JS_GetPropertyUint32(ctx, argv[1], i);
                JSValue jsvValue = JS_GetPropertyUint32(ctx, argv[1], i + 1);
                if (JS_IsString(ctx, jsvKey) && JS_IsString(ctx, jsvValue)) {
                    const char *key = JS_ToCString(ctx, jsvKey, &stringBuffer);
                    const char *value = JS_ToCString(ctx, jsvValue, &stringBuffer);
                    http.addHeader(key ? key : "", value ? value : "");
                }
            }
        }
    }

    // options object handling (body, method, responseType, headers)
    const char *bodyRequest = NULL;
    size_t bodyRequestLength = 0U;
    const char *requestType = "GET";
    uint8_t returnResponseType = 0; // 0 = string, 1 = arraybuffer, 2 = json

    if (argc > 1 && JS_IsObject(ctx, argv[1])) {
        JSValue jsvBody = JS_GetPropertyStr(ctx, argv[1], "body");
        if (!JS_IsUndefined(jsvBody)) {
            if (JS_IsString(ctx, jsvBody) || JS_IsNumber(ctx, jsvBody) || JS_IsBool(jsvBody)) {
                bodyRequest = JS_ToCString(ctx, jsvBody, &stringBuffer);
            } else if (JS_IsObject(ctx, jsvBody)) {
                JSValue global = JS_GetGlobalObject(ctx);
                JSValue json = JS_GetPropertyStr(ctx, global, "JSON");
                JSValue stringify = JS_GetPropertyStr(ctx, json, "stringify");
                if (JS_IsFunction(ctx, stringify)) {
                    JS_PushArg(ctx, jsvBody);
                    JS_PushArg(ctx, stringify);
                    JS_PushArg(ctx, json);
                    JSValue jsvBodyRequest = JS_Call(ctx, 1);
                    if (!JS_IsException(jsvBodyRequest) &&
                        (JS_IsString(ctx, jsvBodyRequest) || JS_IsNumber(ctx, jsvBodyRequest) ||
                         JS_IsBool(jsvBodyRequest))) {
                        bodyRequest = JS_ToCString(ctx, jsvBodyRequest, &stringBuffer);
                    }
                }
            }
            bodyRequestLength = bodyRequest == NULL ? 0U : strlen(bodyRequest);
        }

        JSValue jsvMethod = JS_GetPropertyStr(ctx, argv[1], "method");
        if (!JS_IsUndefined(jsvMethod) && JS_IsString(ctx, jsvMethod)) {
            requestType = JS_ToCString(ctx, jsvMethod, &stringBuffer);
        }

        JSValue jsvResponseType = JS_GetPropertyStr(ctx, argv[1], "responseType");
        if (!JS_IsUndefined(jsvResponseType) && JS_IsString(ctx, jsvResponseType)) {
            const char *responseType = JS_ToCString(ctx, jsvResponseType, &stringBuffer);
            if (strcmp(responseType, "binary") == 0) {
                returnResponseType = 1;
            } else if (strcmp(responseType, "json") == 0) {
                returnResponseType = 2;
            }
        }

        // headers inside options
        JSValue jsvHeaders = JS_GetPropertyStr(ctx, argv[1], "headers");
        if (!JS_IsUndefined(jsvHeaders)) {
            if (JS_GetClassID(ctx, jsvHeaders) == JS_CLASS_ARRAY) {
                JSValue l = JS_GetPropertyStr(ctx, jsvHeaders, "length");
                if (JS_IsNumber(ctx, l)) {
                    uint32_t len = 0;
                    JS_ToUint32(ctx, &len, l);
                    for (uint32_t i = 0; i + 1 < len; i += 2) {
                        JSValue jsvKey = JS_GetPropertyUint32(ctx, jsvHeaders, i);
                        JSValue jsvValue = JS_GetPropertyUint32(ctx, jsvHeaders, i + 1);
                        if (JS_IsString(ctx, jsvKey) && JS_IsString(ctx, jsvValue)) {
                            const char *key = JS_ToCString(ctx, jsvKey, &stringBuffer);
                            const char *value = JS_ToCString(ctx, jsvValue, &stringBuffer);
                            http.addHeader(key ? key : "", value ? value : "");
                        }
                    }
                }
            } else if (JS_IsObject(ctx, jsvHeaders)) {
                uint32_t prop_count = 0;
                for (uint32_t index = 0;; ++index) {
                    const char *key = JS_GetOwnPropertyByIndex(ctx, index, &prop_count, jsvHeaders);
                    if (key == NULL) break;
                    JSValue hv = JS_GetPropertyStr(ctx, jsvHeaders, key);
                    if (!JS_IsUndefined(hv) &&
                        (JS_IsString(ctx, hv) || JS_IsNumber(ctx, hv) || JS_IsBool(hv))) {
                        const char *val = JS_ToCString(ctx, hv, &stringBuffer);
                        http.addHeader(key, val ? val : "");
                    }
                }
            }
        }
    }

    http.collectAllHeaders(true);

    // Send HTTP request
    // MEMO: Docs is wrong: sendRequest returns httpResponseCode not
    // Content-Length
    int httpResponseCode = http.sendRequest(requestType, (uint8_t *)bodyRequest, bodyRequestLength);
    if (httpResponseCode <= 0) {
        return JS_ThrowInternalError(ctx, http.errorToString(httpResponseCode).c_str());
    }

    WiFiClient *stream = http.getStreamPtr();

    int contentLength = http.getSize();
    bool isChunked = false;
    if (contentLength == -1) {
        String transferEncoding = http.header("transfer-encoding");
        isChunked = transferEncoding.equalsIgnoreCase("chunked");
    }

    bool psramFoundValue = psramFound();

    size_t payloadCap = 1; // MEMO: 1 for null terminated string
    char *payload = NULL;
    if (!isChunked) {
        payloadCap = contentLength < 1 ? (psramFoundValue ? 16384 : 4096) : (size_t)contentLength + 1;
        payload = (char *)(psramFoundValue ? ps_malloc(payloadCap) : malloc(payloadCap));
        if (payload == NULL) {
            http.end();
            return JS_ThrowInternalError(ctx, "httpFetch: Memory allocation failed!");
        }
    }

    unsigned long startMillis = millis();
    const unsigned long timeoutMillis = 30000;

    size_t bytesRead = 0;
    while (http.connected()) {
        if (millis() - startMillis > timeoutMillis) {
            Serial.println("Timeout while reading response!");
            break;
        }

        if (isChunked) { // if header Transfer-Encoding: chunked
            // Read chunk size
            String chunkSizeStr = stream->readStringUntil('\r');
            stream->read();                                         // Consume '\n'
            int chunkSize = strtol(chunkSizeStr.c_str(), NULL, 16); // Convert hex to int
            if (chunkSize == 0) break;                              // Last chunk
            contentLength += chunkSize;
            if (payload == NULL) {
                payloadCap = (size_t)contentLength + 1;
                payload = (char *)(psramFoundValue ? ps_malloc(payloadCap) : malloc(payloadCap));
            } else {
                payloadCap = (size_t)contentLength + 1;
                payload = (char *)(psramFoundValue ? ps_realloc(payload, payloadCap)
                                                   : realloc(payload, payloadCap));
            }
            if (payload == NULL) {
                http.end();
                return JS_ThrowInternalError(ctx, "httpFetch: Memory allocation failed!");
            }
            // Read chunk data
            int toRead = chunkSize;
            while (toRead > 0) {
                int readNow = stream->readBytes(payload + bytesRead, toRead);
                if (readNow <= 0) break;
                bytesRead += readNow;
                toRead -= readNow;
            }
            // Consume trailing "\r\n" after chunk
            stream->read();
            stream->read();
        } else {
            int streamSize = stream->available();
            if (streamSize > 0) {
                size_t toRead = (streamSize > 512) ? 512 : streamSize;
                if ((bytesRead + toRead + 1) > payloadCap) break;
                int bytesReceived = stream->readBytes(payload + bytesRead, toRead);
                bytesRead += bytesReceived;
            } else {
                delay(1);
            }
            if ((bytesRead + 1) >= payloadCap) break;
        }
        delay(1);
    }

    JSValue headersObj = JS_NewObject(ctx);
    for (size_t i = 0; i < http.headers(); i++) {
        JS_SetPropertyStr(
            ctx, headersObj, http.headerName(i).c_str(), JS_NewString(ctx, http.header(i).c_str())
        );
    }

    JSValue obj = JS_NewObject(ctx);

    // Check if save option is present
    bool hasSave = false;
    if (argc > 1 && JS_IsObject(ctx, argv[1])) {
        JSValue jsvSave = JS_GetPropertyStr(ctx, argv[1], "save");
        hasSave = !JS_IsUndefined(jsvSave);
    }

    // Only set body property if save is not specified
    if (!hasSave) {
        if (returnResponseType == 0) {
            JS_SetPropertyStr(ctx, obj, "body", JS_NewStringLen(ctx, (const char *)payload, bytesRead));
        } else if (returnResponseType == 1) {
            JS_SetPropertyStr(
                ctx, obj, "body", JS_NewUint8ArrayCopy(ctx, (const uint8_t *)payload, bytesRead)
            );
        } else {
            JsonDocument doc;
            DeserializationError error = deserializeJson(doc, payload, bytesRead);
            if (error) {
                free(payload);
                http.end();
                return JS_ThrowInternalError(ctx, "deserializeJson failed: %s", error.c_str());
            }
            JS_SetPropertyStr(ctx, obj, "body", js_value_from_json_variant(ctx, doc.as<JsonVariantConst>()));
        }
    }

    // Handle save option
    if (argc > 1 && JS_IsObject(ctx, argv[1])) {
        JSValue jsvSave = JS_GetPropertyStr(ctx, argv[1], "save");
        if (!JS_IsUndefined(jsvSave)) {
            // Prepare arguments for native_storageWrite
            JSValue storageWriteArgs[4];
            int storageArgc = 2; // path and data are required

            // Set path argument
            storageWriteArgs[0] = jsvSave; // This handles both string and object forms

            // Set data argument - create JSValue from payload
            storageWriteArgs[1] = JS_NewStringLen(ctx, (const char *)payload, bytesRead);

            // Handle optional mode and position from save object
            if (JS_IsObject(ctx, jsvSave)) {
                JSValue jsvMode = JS_GetPropertyStr(ctx, jsvSave, "mode");
                if (!JS_IsUndefined(jsvMode) && JS_IsString(ctx, jsvMode)) {
                    storageWriteArgs[2] = jsvMode;
                    storageArgc = 3;

                    JSValue jsvPosition = JS_GetPropertyStr(ctx, jsvSave, "position");
                    if (!JS_IsUndefined(jsvPosition) &&
                        (JS_IsNumber(ctx, jsvPosition) || JS_IsString(ctx, jsvPosition))) {
                        storageWriteArgs[3] = jsvPosition;
                        storageArgc = 4;
                    }
                }
            }

            // Call native_storageWrite
            JSValue writeResult = native_storageWrite(ctx, this_val, storageArgc, storageWriteArgs);
            bool saveSuccess = JS_ToBool(ctx, writeResult);

            // Get the actual saved path for response
            FileParamsJS fileParams;
            JSValue tempArgv[1] = {jsvSave};
            fileParams = js_get_path_from_params(ctx, tempArgv, true);
            if (!fileParams.path.startsWith("/")) fileParams.path = "/" + fileParams.path;

            JS_SetPropertyStr(ctx, obj, "saved", JS_NewBool(saveSuccess));
            JS_SetPropertyStr(ctx, obj, "savedPath", JS_NewString(ctx, fileParams.path.c_str()));
        }
    }

    free(payload);
    JS_SetPropertyStr(ctx, obj, "length", JS_NewInt32(ctx, contentLength));
    JS_SetPropertyStr(ctx, obj, "headers", headersObj);
    JS_SetPropertyStr(ctx, obj, "response", JS_NewInt32(ctx, httpResponseCode));
    JS_SetPropertyStr(ctx, obj, "status", JS_NewInt32(ctx, httpResponseCode));
    JS_SetPropertyStr(ctx, obj, "ok", JS_NewBool(httpResponseCode >= 200 && httpResponseCode < 300));

    http.end();
    return obj;
}

JSValue native_wifiMACAddress(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    String macAddress = WiFi.macAddress();
    return JS_NewString(ctx, macAddress.c_str());
}

JSValue native_ipAddress(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (wifiConnected) {
        String ipAddress = WiFi.localIP().toString();
        return JS_NewString(ctx, ipAddress.c_str());
    }
    return JS_NULL;
}
#include <WiFi.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <cstdio>
#include <cstring>

// ============================================================================
// EXTENSAO WI-FI PROMISCUO / HUNTER / RAW 802.11 PARA FORK BRUCE
// ============================================================================

static portMUX_TYPE g_wifi_pmux = portMUX_INITIALIZER_UNLOCKED;

static const int WIFI_PROMISC_Q_SIZE = 32;
static const int WIFI_PROMISC_RAW_MAX = 128;

struct WifiPromiscFrame {
    uint8_t ftype;
    uint8_t fsub;
    uint8_t ch;
    int8_t rssi;
    uint16_t fullLen;
    uint16_t rawLen;
    uint8_t isEapol;
    uint8_t dst[6];
    uint8_t src[6];
    uint8_t bssid[6];
    char ssid[33];
    uint8_t raw[WIFI_PROMISC_RAW_MAX];
};

struct WifiPromiscStats {
    bool active;
    uint8_t ch;
    uint32_t total;
    uint32_t mgmt;
    uint32_t data;
    uint32_t ctrl;
    uint32_t beacon;
    uint32_t probe;
    uint32_t deauth;
    uint32_t disassoc;
    uint32_t eapol;
    uint32_t dropped;
    int8_t lastRssi;
    int8_t maxRssi;
};

struct WifiHunterState {
    bool enabled;
    uint8_t mac[6];
    uint32_t pkts;
    int8_t rssi;
    int8_t maxRssi;
    uint8_t ch;
    uint32_t lastMs;
};

static WifiPromiscFrame g_wifi_q[WIFI_PROMISC_Q_SIZE];
static volatile int g_wifi_q_head = 0;
static volatile int g_wifi_q_tail = 0;
static volatile int g_wifi_q_count = 0;
static WifiPromiscStats g_wifi_stats = { false, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -100, -120 };
static WifiHunterState g_wifi_hunter = { false, {0,0,0,0,0,0}, 0, -100, -120, 1, 0 };

static int wifiHexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int wifiHexToBytes(const char *hex, uint8_t *out, int maxOut) {
    int count = 0;
    int hi = -1;
    if (!hex) return 0;
    for (int i = 0; hex[i] != '\0' && count < maxOut; i++) {
        int n = wifiHexNibble(hex[i]);
        if (n < 0) continue;
        if (hi < 0) {
            hi = n;
        } else {
            out[count++] = (uint8_t)((hi << 4) | n);
            hi = -1;
        }
    }
    return count;
}

static void wifiFmtMac(const uint8_t *m, char *out) {
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             m[0], m[1], m[2], m[3], m[4], m[5]);
}

static void wifiSanitizeSsid(const uint8_t *src, int len, char *dst) {
    if (len < 0) len = 0;
    if (len > 32) len = 32;
    for (int i = 0; i < len; i++) {
        uint8_t c = src[i];
        if (c >= 0x20 && c <= 0x7E && c != '"' && c != '\\') {
            dst[i] = (char)c;
        } else {
            dst[i] = '_';
        }
    }
    dst[len] = '\0';
}

static const char *wifiFrameTypeName(uint8_t ftype, uint8_t fsub, uint8_t isEapol) {
    if (isEapol) return "eapol";
    if (ftype == 0) {
        switch (fsub) {
            case 0x00: return "assoc_req";
            case 0x04: return "probe_req";
            case 0x05: return "probe_resp";
            case 0x08: return "beacon";
            case 0x0A: return "disassoc";
            case 0x0B: return "auth";
            case 0x0C: return "deauth";
            default:   return "mgmt";
        }
    }
    if (ftype == 2) return "data";
    return "ctrl";
}

static void wifiPromiscCallback(void *buf, wifi_promiscuous_pkt_type_t type) {
    if (!buf) return;
    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    const uint8_t *payload = pkt->payload;
    uint16_t len = (uint16_t)pkt->rx_ctrl.sig_len;
    int8_t rssi = (int8_t)pkt->rx_ctrl.rssi;
    uint8_t ch = (uint8_t)pkt->rx_ctrl.channel;

    if (len < 4) return;

    uint8_t fc0 = payload[0];
    uint8_t fc1 = payload[1];
    uint8_t ftype = (fc0 >> 2) & 0x03;
    uint8_t fsub  = (fc0 >> 4) & 0x0F;

    uint8_t isEapol = 0;
    if (ftype == 2 && len >= 32) {
        int llcOff = 24;
        if (fsub & 0x08) llcOff += 2;                // QoS Data
        if ((fc1 & 0x03) == 0x03) llcOff += 6;       // WDS 4-address
        if (len >= (uint16_t)(llcOff + 8)) {
            if (payload[llcOff] == 0xAA && payload[llcOff + 1] == 0xAA &&
                payload[llcOff + 2] == 0x03 && payload[llcOff + 6] == 0x88 &&
                payload[llcOff + 7] == 0x8E) {
                isEapol = 1;
            }
        }
    }

    char ssidTmp[33];
    ssidTmp[0] = '\0';
    if (ftype == 0) {
        if ((fsub == 0x08 || fsub == 0x05) && len >= 38) {
            if (payload[36] == 0x00) {
                int slen = payload[37];
                if (38 + slen <= len) wifiSanitizeSsid(payload + 38, slen, ssidTmp);
            }
        } else if (fsub == 0x04 && len >= 26) {
            if (payload[24] == 0x00) {
                int slen = payload[25];
                if (26 + slen <= len) wifiSanitizeSsid(payload + 26, slen, ssidTmp);
            }
        }
    }

    bool hasAddrs = (len >= 24);
    bool targetMatch = false;

    portENTER_CRITICAL(&g_wifi_pmux);

    g_wifi_stats.total++;
    g_wifi_stats.lastRssi = rssi;
    if (rssi > g_wifi_stats.maxRssi) g_wifi_stats.maxRssi = rssi;
    if (ch > 0) g_wifi_stats.ch = ch;

    if (type == WIFI_PKT_MGMT) {
        g_wifi_stats.mgmt++;
        if (fsub == 0x08) g_wifi_stats.beacon++;
        else if (fsub == 0x04) g_wifi_stats.probe++;
        else if (fsub == 0x0C) g_wifi_stats.deauth++;
        else if (fsub == 0x0A) g_wifi_stats.disassoc++;
    } else if (type == WIFI_PKT_DATA) {
        g_wifi_stats.data++;
        if (isEapol) g_wifi_stats.eapol++;
    } else if (type == WIFI_PKT_CTRL) {
        g_wifi_stats.ctrl++;
    }

    if (g_wifi_hunter.enabled && hasAddrs) {
        if (memcmp(payload + 4, g_wifi_hunter.mac, 6) == 0 ||
            memcmp(payload + 10, g_wifi_hunter.mac, 6) == 0 ||
            memcmp(payload + 16, g_wifi_hunter.mac, 6) == 0) {
            targetMatch = true;
            g_wifi_hunter.pkts++;
            g_wifi_hunter.rssi = rssi;
            if (rssi > g_wifi_hunter.maxRssi) g_wifi_hunter.maxRssi = rssi;
            if (ch > 0) g_wifi_hunter.ch = ch;
            g_wifi_hunter.lastMs = millis();
        }
    }

    bool highPrio = targetMatch || isEapol ||
                    (ftype == 0 && (fsub == 0x04 || fsub == 0x0C || fsub == 0x0A || fsub == 0x0B));
    bool lowPrio  = (ftype == 0 && (fsub == 0x08 || fsub == 0x05)) ||
                    (ftype == 2 && g_wifi_q_count < (WIFI_PROMISC_Q_SIZE / 2));

    if (hasAddrs && (highPrio || (lowPrio && g_wifi_q_count < (WIFI_PROMISC_Q_SIZE - 6)))) {
        if (g_wifi_q_count < WIFI_PROMISC_Q_SIZE) {
            WifiPromiscFrame &slot = g_wifi_q[g_wifi_q_head];
            slot.ftype = ftype;
            slot.fsub = fsub;
            slot.ch = ch ? ch : g_wifi_stats.ch;
            slot.rssi = rssi;
            slot.fullLen = len;
            slot.isEapol = isEapol;
            memcpy(slot.dst, payload + 4, 6);
            memcpy(slot.src, payload + 10, 6);
            memcpy(slot.bssid, payload + 16, 6);
            memcpy(slot.ssid, ssidTmp, sizeof(slot.ssid));
            slot.rawLen = (len > WIFI_PROMISC_RAW_MAX) ? WIFI_PROMISC_RAW_MAX : len;
            memcpy(slot.raw, payload, slot.rawLen);

            g_wifi_q_head = (g_wifi_q_head + 1) % WIFI_PROMISC_Q_SIZE;
            g_wifi_q_count++;
        } else {
            g_wifi_stats.dropped++;
        }
    }

    portEXIT_CRITICAL(&g_wifi_pmux);
}

extern "C" {

// wifi.promiscStart(ch = 1, filter = 1) -> boolean
// filter: 1=MGMT, 2=DATA, 3=MGMT+DATA, 7=ALL
JSValue native_wifiPromiscStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int32_t ch = 1;
    int32_t fmode = 1;
    if (argc >= 1) JS_ToInt32(ctx, &ch, argv[0]);
    if (argc >= 2) JS_ToInt32(ctx, &fmode, argv[1]);
    if (ch < 1 || ch > 14) ch = 1;

    WiFi.mode(WIFI_STA);
    WiFi.disconnect(false, false);
    delay(20);

    esp_wifi_set_promiscuous(false);

    portENTER_CRITICAL(&g_wifi_pmux);
    g_wifi_q_head = 0;
    g_wifi_q_tail = 0;
    g_wifi_q_count = 0;
    memset(&g_wifi_stats, 0, sizeof(g_wifi_stats));
    g_wifi_stats.active = true;
    g_wifi_stats.ch = (uint8_t)ch;
    g_wifi_stats.lastRssi = -100;
    g_wifi_stats.maxRssi = -120;
    portEXIT_CRITICAL(&g_wifi_pmux);

    wifi_promiscuous_filter_t filt;
    if (fmode == 1)      filt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
    else if (fmode == 2) filt.filter_mask = WIFI_PROMIS_FILTER_MASK_DATA;
    else if (fmode == 3) filt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
    else                 filt.filter_mask = WIFI_PROMIS_FILTER_MASK_ALL;

    esp_wifi_set_promiscuous_filter(&filt);
    esp_wifi_set_promiscuous_rx_cb(&wifiPromiscCallback);
    if (esp_wifi_set_promiscuous(true) != ESP_OK) {
        portENTER_CRITICAL(&g_wifi_pmux);
        g_wifi_stats.active = false;
        portEXIT_CRITICAL(&g_wifi_pmux);
        return JS_FALSE;
    }
    esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
    return JS_TRUE;
}

// wifi.promiscStop() -> boolean
JSValue native_wifiPromiscStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    portENTER_CRITICAL(&g_wifi_pmux);
    g_wifi_stats.active = false;
    g_wifi_q_head = 0;
    g_wifi_q_tail = 0;
    g_wifi_q_count = 0;
    portEXIT_CRITICAL(&g_wifi_pmux);
    return JS_TRUE;
}

// wifi.setChannel(ch) -> boolean
JSValue native_wifiSetChannel(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_FALSE;
    int32_t ch = 1;
    JS_ToInt32(ctx, &ch, argv[0]);
    if (ch < 1 || ch > 14) return JS_FALSE;

    if (esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
        return JS_FALSE;
    }
    portENTER_CRITICAL(&g_wifi_pmux);
    g_wifi_stats.ch = (uint8_t)ch;
    portEXIT_CRITICAL(&g_wifi_pmux);
    return JS_TRUE;
}

// wifi.promiscStats(reset = 0) -> JSON string
JSValue native_wifiPromiscStats(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int32_t doReset = 0;
    if (argc >= 1) JS_ToInt32(ctx, &doReset, argv[0]);

    WifiPromiscStats snap;
    int qCount = 0;
    portENTER_CRITICAL(&g_wifi_pmux);
    snap = g_wifi_stats;
    qCount = g_wifi_q_count;
    if (doReset) {
        bool wasActive = g_wifi_stats.active;
        uint8_t curCh = g_wifi_stats.ch;
        memset(&g_wifi_stats, 0, sizeof(g_wifi_stats));
        g_wifi_stats.active = wasActive;
        g_wifi_stats.ch = curCh;
        g_wifi_stats.lastRssi = -100;
        g_wifi_stats.maxRssi = -120;
    }
    portEXIT_CRITICAL(&g_wifi_pmux);

    char json[320];
    snprintf(
        json, sizeof(json),
        "{\"on\":%d,\"ch\":%u,\"q\":%d,\"total\":%lu,\"mgmt\":%lu,\"data\":%lu,"
        "\"ctrl\":%lu,\"beacon\":%lu,\"probe\":%lu,\"deauth\":%lu,\"disassoc\":%lu,"
        "\"eapol\":%lu,\"dropped\":%lu,\"lastRssi\":%d,\"maxRssi\":%d}",
        snap.active ? 1 : 0, (unsigned)snap.ch, qCount,
        (unsigned long)snap.total, (unsigned long)snap.mgmt, (unsigned long)snap.data,
        (unsigned long)snap.ctrl, (unsigned long)snap.beacon, (unsigned long)snap.probe,
        (unsigned long)snap.deauth, (unsigned long)snap.disassoc, (unsigned long)snap.eapol,
        (unsigned long)snap.dropped, (int)snap.lastRssi, (int)snap.maxRssi
    );
    return JS_NewString(ctx, json);
}

// wifi.promiscRead(withHex = 0) -> JSON string ou ""
JSValue native_wifiPromiscRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int32_t withHex = 0;
    if (argc >= 1) JS_ToInt32(ctx, &withHex, argv[0]);

    WifiPromiscFrame f;
    bool hasFrame = false;

    portENTER_CRITICAL(&g_wifi_pmux);
    if (g_wifi_q_count > 0) {
        f = g_wifi_q[g_wifi_q_tail];
        g_wifi_q_tail = (g_wifi_q_tail + 1) % WIFI_PROMISC_Q_SIZE;
        g_wifi_q_count--;
        hasFrame = true;
    }
    portEXIT_CRITICAL(&g_wifi_pmux);

    if (!hasFrame) return JS_NewString(ctx, "");

    char srcStr[18], dstStr[18], bssidStr[18];
    wifiFmtMac(f.src, srcStr);
    wifiFmtMac(f.dst, dstStr);
    wifiFmtMac(f.bssid, bssidStr);

    const char *tname = wifiFrameTypeName(f.ftype, f.fsub, f.isEapol);

    if (withHex) {
        char hexStr[WIFI_PROMISC_RAW_MAX * 2 + 1];
        for (int i = 0; i < f.rawLen; i++) {
            snprintf(hexStr + (i * 2), 3, "%02X", f.raw[i]);
        }
        hexStr[f.rawLen * 2] = '\0';

        char json[560];
        snprintf(
            json, sizeof(json),
            "{\"type\":\"%s\",\"sub\":%u,\"ch\":%u,\"rssi\":%d,\"len\":%u,"
            "\"src\":\"%s\",\"dst\":\"%s\",\"bssid\":\"%s\",\"ssid\":\"%s\",\"hex\":\"%s\"}",
            tname, (unsigned)f.fsub, (unsigned)f.ch, (int)f.rssi, (unsigned)f.fullLen,
            srcStr, dstStr, bssidStr, f.ssid, hexStr
        );
        return JS_NewString(ctx, json);
    }

    char json[260];
    snprintf(
        json, sizeof(json),
        "{\"type\":\"%s\",\"sub\":%u,\"ch\":%u,\"rssi\":%d,\"len\":%u,"
        "\"src\":\"%s\",\"dst\":\"%s\",\"bssid\":\"%s\",\"ssid\":\"%s\"}",
        tname, (unsigned)f.fsub, (unsigned)f.ch, (int)f.rssi, (unsigned)f.fullLen,
        srcStr, dstStr, bssidStr, f.ssid
    );
    return JS_NewString(ctx, json);
}

// wifi.setTargetMac(macStr = "") -> boolean
JSValue native_wifiSetTargetMac(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) {
        portENTER_CRITICAL(&g_wifi_pmux);
        g_wifi_hunter.enabled = false;
        portEXIT_CRITICAL(&g_wifi_pmux);
        return JS_TRUE;
    }
    JSCStringBuf sbuf;
    const char *macStr = JS_ToCString(ctx, argv[0], &sbuf);
    if (!macStr || strlen(macStr) == 0) {
        portENTER_CRITICAL(&g_wifi_pmux);
        g_wifi_hunter.enabled = false;
        portEXIT_CRITICAL(&g_wifi_pmux);
        return JS_TRUE;
    }

    uint8_t mac[6];
    if (wifiHexToBytes(macStr, mac, 6) != 6) return JS_FALSE;

    portENTER_CRITICAL(&g_wifi_pmux);
    memcpy(g_wifi_hunter.mac, mac, 6);
    g_wifi_hunter.enabled = true;
    g_wifi_hunter.pkts = 0;
    g_wifi_hunter.rssi = -100;
    g_wifi_hunter.maxRssi = -120;
    g_wifi_hunter.lastMs = 0;
    portEXIT_CRITICAL(&g_wifi_pmux);
    return JS_TRUE;
}

// wifi.hunterRead() -> JSON string
JSValue native_wifiHunterRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    WifiHunterState snap;
    portENTER_CRITICAL(&g_wifi_pmux);
    snap = g_wifi_hunter;
    portEXIT_CRITICAL(&g_wifi_pmux);

    char macStr[18] = "00:00:00:00:00:00";
    if (snap.enabled) wifiFmtMac(snap.mac, macStr);
    uint32_t ageMs = (snap.lastMs > 0) ? (millis() - snap.lastMs) : 999999;

    char json[180];
    snprintf(
        json, sizeof(json),
        "{\"on\":%d,\"mac\":\"%s\",\"pkts\":%lu,\"rssi\":%d,\"maxRssi\":%d,\"ch\":%u,\"ageMs\":%lu}",
        snap.enabled ? 1 : 0, macStr, (unsigned long)snap.pkts,
        (int)snap.rssi, (int)snap.maxRssi, (unsigned)snap.ch, (unsigned long)ageMs
    );
    return JS_NewString(ctx, json);
}

// wifi.setMac(macStr) -> boolean
JSValue native_wifiSetMac(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_FALSE;
    JSCStringBuf sbuf;
    const char *macStr = JS_ToCString(ctx, argv[0], &sbuf);
    uint8_t mac[6];
    if (wifiHexToBytes(macStr, mac, 6) != 6) return JS_FALSE;

    mac[0] &= 0xFE; // garante bit unicast exigido pelo ESP-IDF
    if (WiFi.getMode() == WIFI_MODE_NULL) {
        WiFi.mode(WIFI_STA);
        delay(20);
    }
    return (esp_wifi_set_mac(WIFI_IF_STA, mac) == ESP_OK) ? JS_TRUE : JS_FALSE;
}

// wifi.rawTx(hexStr, ch = 0) -> boolean
JSValue native_wifiRawTx(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_FALSE;
    JSCStringBuf hbuf;
    const char *hexStr = JS_ToCString(ctx, argv[0], &hbuf);

    uint8_t txBuf[256];
    int len = wifiHexToBytes(hexStr, txBuf, 256);
    if (len < 24) return JS_FALSE;

    if (WiFi.getMode() == WIFI_MODE_NULL) {
        WiFi.mode(WIFI_STA);
        delay(20);
    }
    if (argc >= 2) {
        int32_t ch = 0;
        JS_ToInt32(ctx, &ch, argv[1]);
        if (ch >= 1 && ch <= 14) {
            esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
        }
    }
    return (esp_wifi_80211_tx(WIFI_IF_STA, txBuf, len, false) == ESP_OK) ? JS_TRUE : JS_FALSE;
}

} // extern "C"

#endif
