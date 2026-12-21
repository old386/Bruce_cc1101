#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#include "subghz_js.h"

#include "modules/rf/rf_scan.h"
#include "modules/rf/rf_utils.h"
#include <ELECHOUSE_CC1101_SRC_DRV.h>
#include <cstdio>
#include <cstring>

#include "helpers_js.h"

// Tracks whether txSetup() has been called (raw pulse TX session is active)
static bool _txSessionActive = false;
static int _txPin = -1;

JSValue native_subghzTransmitFile(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghzTransmitFile(filename : string, hideDefaultUI : boolean);
    // returns: bool==true on success, false on any error

    const char *filename = NULL;
    JSCStringBuf filename_buf;
    if (argc > 0 && JS_IsString(ctx, argv[0])) filename = JS_ToCString(ctx, argv[0], &filename_buf);

    bool hideDefaultUI = false;
    if (argc > 1 && JS_IsBool(argv[1])) hideDefaultUI = JS_ToBool(ctx, argv[1]);

    bool r = false;
    if (filename != NULL) {
        r = serialCli.parse("subghz tx_from_file " + String(filename) + " " + String(hideDefaultUI));
    }

    return JS_NewBool(r);
}

JSValue native_subghzTransmit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghzTransmit(data : string, frequency : int, te : int, count : int);
    // returns: bool==true on success, false on any error
    const char *data = NULL;
    JSCStringBuf data_buf;
    if (argc > 0 && JS_IsString(ctx, argv[0])) data = JS_ToCString(ctx, argv[0], &data_buf);

    uint32_t freq = 433920000;
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) {
        double fv;
        JS_ToNumber(ctx, &fv, argv[1]);
        freq = (uint32_t)fv;
    }

    uint32_t te = 174;
    if (argc > 2 && JS_IsNumber(ctx, argv[2])) {
        int tmp;
        JS_ToInt32(ctx, &tmp, argv[2]);
        te = tmp;
    }

    uint32_t count = 10;
    if (argc > 3 && JS_IsNumber(ctx, argv[3])) {
        int tmp;
        JS_ToInt32(ctx, &tmp, argv[3]);
        count = tmp;
    }

    bool r = false;
    if (data != NULL) {
        r = serialCli.parse(
            "subghz tx " + String(data) + " " + String(freq) + " " + String(te) + " " + String(count)
        );
    }

    return JS_NewBool(r);
}

JSValue native_subghzRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghzRead();
    // usage: subghzRead(timeout_in_seconds : number);
    // returns a string of the generated sub file, empty string on timeout or other errors
    String r = "";
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) {
        int t;
        JS_ToInt32(ctx, &t, argv[0]);
        r = rfReceiveSignal(bruceConfigPins.rfFreq, t, false, true); // headless mode for JS
    } else {
        r = rfReceiveSignal(bruceConfigPins.rfFreq, 10, false, true);
    }
    return JS_NewString(ctx, r.c_str());
}

JSValue native_subghzReadRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // readRaw(timeoutSeconds = 10, rxPreset = ""). Empty preserves the default profile.
    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) JS_ToInt32(ctx, &timeout, argv[0]);
    timeout = constrain(timeout, 1, 60);
    String preset;
    JSCStringBuf presetBuf;
    if (argc > 1 && JS_IsString(ctx, argv[1])) {
        const char *name = JS_ToCString(ctx, argv[1], &presetBuf);
        if (name) preset = name;
    }
    String r = rfReceiveSignal(bruceConfigPins.rfFreq, timeout, true, true, preset);
    return JS_NewString(ctx, r.c_str());
}

JSValue native_subghzSetFrequency(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghzSetFrequency(freq_as_float);
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) {
        double v;
        JS_ToNumber(ctx, &v, argv[0]);
        bruceConfigPins.rfFreq = v; // float global var
    }
    return JS_UNDEFINED;
}

// ============================================================================
// Raw pulse TX API — allows JS brute-force apps to send arbitrary pulse
// sequences without per-code init/deinit overhead.
//
//   subghz.txSetup(freq_mhz)  — init CC1101 for TX at given frequency
//   subghz.txPulses(array)    — send array of signed µs durations (+HIGH/−LOW)
//   subghz.txEnd()            — deinit the RF module
// ============================================================================

JSValue native_subghzTxSetup(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghz.txSetup(freq_mhz : number)
    // returns: true on success, false on error
    float freq = 433.92f;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) {
        double fv;
        JS_ToNumber(ctx, &fv, argv[0]);
        freq = (float)fv;
    }

    if (!initRfModule("tx", freq)) { return JS_NewBool(false); }

    // Determine TX pin based on module configuration
    if (bruceConfigPins.rfModule == CC1101_SPI_MODULE) {
        _txPin = bruceConfigPins.CC1101_bus.io0;
    } else {
        _txPin = bruceConfigPins.rfTx;
    }
    pinMode(_txPin, OUTPUT);
    _txSessionActive = true;
    return JS_NewBool(true);
}

JSValue native_subghzTxPulses(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghz.txPulses(pulses : int[])
    // pulses: array of signed integers in microseconds
    //   positive value → set pin HIGH for that many µs
    //   negative value → set pin LOW  for |value| µs
    // returns: true on success, false on error
    if (!_txSessionActive || _txPin < 0) { return JS_NewBool(false); }
    if (argc < 1) return JS_NewBool(false);

    // Get array length
    JSValue lenVal = JS_GetPropertyStr(ctx, argv[0], "length");
    int len = 0;
    JS_ToInt32(ctx, &len, lenVal);

    if (len <= 0 || len > 2048) { return JS_NewBool(false); }

    // Read pulses from JS array and transmit directly (no heap allocation
    // needed — process one element at a time to save RAM)
    for (int i = 0; i < len; i++) {
        JSValue v = JS_GetPropertyUint32(ctx, argv[0], i);
        int duration = 0;
        JS_ToInt32(ctx, &duration, v);

        if (duration > 0) {
            digitalWrite(_txPin, HIGH);
            delayMicroseconds(duration);
        } else if (duration < 0) {
            digitalWrite(_txPin, LOW);
            delayMicroseconds(-duration);
        }
    }
    // Ensure pin is LOW after transmission
    digitalWrite(_txPin, LOW);
    return JS_NewBool(true);
}

JSValue native_subghzTxEnd(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: subghz.txEnd()
    // Deinitializes the RF module after a txSetup() session
    if (_txSessionActive && _txPin >= 0) { digitalWrite(_txPin, LOW); }
    deinitRfModule();
    _txSessionActive = false;
    _txPin = -1;
    return JS_UNDEFINED;
}
// ============================================================================
// EXTENSAO CC1101 RAW/FIFO/RSSI PARA FORK BRUCE (T-EMBED CC1101)
// ============================================================================

static bool g_cc_fifo_ready = false;
static float g_cc_last_freq = 433.92f;

static void cc1101SelectBandSwitch(float freqMHz) {
#if defined(CC1101_SW1_PIN) && defined(CC1101_SW0_PIN)
    pinMode(CC1101_SW1_PIN, OUTPUT);
    pinMode(CC1101_SW0_PIN, OUTPUT);
    if (freqMHz < 360.0f) {
        digitalWrite(CC1101_SW1_PIN, HIGH);
        digitalWrite(CC1101_SW0_PIN, LOW);
    } else if (freqMHz < 600.0f) {
        digitalWrite(CC1101_SW1_PIN, HIGH);
        digitalWrite(CC1101_SW0_PIN, HIGH);
    } else {
        digitalWrite(CC1101_SW1_PIN, LOW);
        digitalWrite(CC1101_SW0_PIN, HIGH);
    }
#elif defined(CC1101_SW1) && defined(CC1101_SW0)
    pinMode(CC1101_SW1, OUTPUT);
    pinMode(CC1101_SW0, OUTPUT);
    if (freqMHz < 360.0f) {
        digitalWrite(CC1101_SW1, HIGH);
        digitalWrite(CC1101_SW0, LOW);
    } else if (freqMHz < 600.0f) {
        digitalWrite(CC1101_SW1, HIGH);
        digitalWrite(CC1101_SW0, HIGH);
    } else {
        digitalWrite(CC1101_SW1, LOW);
        digitalWrite(CC1101_SW0, HIGH);
    }
#endif
}

static bool cc1101EnsureInit(float freqMHz) {
#if defined(CC1101_SCK_PIN) && defined(CC1101_MISO_PIN) && defined(CC1101_MOSI_PIN) && defined(CC1101_SS_PIN)
    ELECHOUSE_cc1101.setSpiPin(CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_SS_PIN);
#elif defined(CC1101_SCK_PIN) && defined(CC1101_MISO_PIN) && defined(CC1101_MOSI_PIN) && defined(CC1101_CS_PIN)
    ELECHOUSE_cc1101.setSpiPin(CC1101_SCK_PIN, CC1101_MISO_PIN, CC1101_MOSI_PIN, CC1101_CS_PIN);
#endif
    if (!ELECHOUSE_cc1101.getCC1101()) {
        return false;
    }
    if (!g_cc_fifo_ready) {
        ELECHOUSE_cc1101.Init();
        g_cc_fifo_ready = true;
    }
    if (freqMHz >= 300.0f && freqMHz <= 928.0f) {
        g_cc_last_freq = freqMHz;
        cc1101SelectBandSwitch(freqMHz);
        ELECHOUSE_cc1101.setMHZ(freqMHz);
    }
    return true;
}

static int ccHexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int ccHexToBytes(const char *hex, uint8_t *out, int maxOut) {
    int count = 0;
    int hi = -1;
    for (int i = 0; hex[i] != '\0' && count < maxOut; i++) {
        int n = ccHexNibble(hex[i]);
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

JSValue native_subghzCcInit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    double freq = 433.92;
    if (argc >= 1) {
        JS_ToNumber(ctx, &freq, argv[0]);
    }
    g_cc_fifo_ready = false;
    if (!cc1101EnsureInit((float)freq)) {
        return JS_NewBool(false);
    }
    ELECHOUSE_cc1101.SetRx();
    return JS_NewBool(true);
}

JSValue native_subghzGetRssi(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!g_cc_fifo_ready) {
        if (!cc1101EnsureInit(g_cc_last_freq)) return JS_NewInt32(ctx, -130);
    }
    ELECHOUSE_cc1101.SetRx();
    delayMicroseconds(800);
    int rssi = ELECHOUSE_cc1101.getRssi();
    return JS_NewInt32(ctx, rssi);
}

JSValue native_subghzWriteReg(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 2) return JS_NewBool(false);
    int addr = 0, val = 0;
    JS_ToInt32(ctx, &addr, argv[0]);
    JS_ToInt32(ctx, &val, argv[1]);
    if (addr < 0 || addr > 0x2E) return JS_NewBool(false);
    if (!g_cc_fifo_ready && !cc1101EnsureInit(g_cc_last_freq)) return JS_NewBool(false);

    ELECHOUSE_cc1101.SpiWriteReg((uint8_t)addr, (uint8_t)(val & 0xFF));
    return JS_NewBool(true);
}

JSValue native_subghzReadReg(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_NewInt32(ctx, -1);
    int addr = 0;
    JS_ToInt32(ctx, &addr, argv[0]);
    if (addr < 0 || addr > 0x3D) return JS_NewInt32(ctx, -1);
    if (!g_cc_fifo_ready && !cc1101EnsureInit(g_cc_last_freq)) return JS_NewInt32(ctx, -1);

    uint8_t val = (addr >= 0x30)
        ? ELECHOUSE_cc1101.SpiReadStatus((uint8_t)addr)
        : ELECHOUSE_cc1101.SpiReadReg((uint8_t)addr);
    return JS_NewInt32(ctx, val);
}

JSValue native_subghzStrobe(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_NewBool(false);
    int cmd = 0;
    JS_ToInt32(ctx, &cmd, argv[0]);
    if (cmd < 0x30 || cmd > 0x3D) return JS_NewBool(false);
    if (!g_cc_fifo_ready && !cc1101EnsureInit(g_cc_last_freq)) return JS_NewBool(false);

    ELECHOUSE_cc1101.SpiStrobe((uint8_t)cmd);
    return JS_NewBool(true);
}

JSValue native_subghzSetModem(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 4) return JS_NewBool(false);
    int mod = 1, fixedLen = 0;
    double drate = 38.4, dev = 20.0, rxbw = 135.0;
    uint8_t syncBytes[2] = { 0xD3, 0x91 };
    bool useSync = true;

    JS_ToInt32(ctx, &mod, argv[0]);
    JS_ToNumber(ctx, &drate, argv[1]);
    JS_ToNumber(ctx, &dev, argv[2]);
    JS_ToNumber(ctx, &rxbw, argv[3]);

    if (argc >= 5 && JS_IsString(ctx, argv[4])) {
        JSCStringBuf sbuf;
        const char *syncStr = JS_ToCString(ctx, argv[4], &sbuf);
        if (syncStr && strlen(syncStr) == 0) {
            useSync = false;
        } else if (syncStr) {
            uint8_t tmp[4];
            if (ccHexToBytes(syncStr, tmp, 4) >= 2) {
                syncBytes[0] = tmp[0];
                syncBytes[1] = tmp[1];
            }
        }
    }
    if (argc >= 6) {
        JS_ToInt32(ctx, &fixedLen, argv[5]);
        if (fixedLen < 0) fixedLen = 0;
        if (fixedLen > 60) fixedLen = 60;
    }

    if (!cc1101EnsureInit(g_cc_last_freq)) return JS_NewBool(false);

    ELECHOUSE_cc1101.SpiStrobe(0x36); // SIDLE
    ELECHOUSE_cc1101.setCCMode(1);    // Modo pacote FIFO
    ELECHOUSE_cc1101.setPktFormat(0); // Normal FIFO
    ELECHOUSE_cc1101.setModulation((uint8_t)(mod & 0x07));
    ELECHOUSE_cc1101.setDRate((float)drate);
    if (mod != 2) {
        ELECHOUSE_cc1101.setDeviation((float)dev);
    }
    ELECHOUSE_cc1101.setRxBW((float)rxbw);
    ELECHOUSE_cc1101.setCrc(0);
    ELECHOUSE_cc1101.setWhiteData(0);
    ELECHOUSE_cc1101.setAdrChk(0);

    if (useSync) {
        ELECHOUSE_cc1101.setSyncMode(2);
        ELECHOUSE_cc1101.setSyncWord(syncBytes[0], syncBytes[1]);
    } else {
        ELECHOUSE_cc1101.setSyncMode(0);
    }

    if (fixedLen > 0) {
        ELECHOUSE_cc1101.setLengthConfig(0);
        ELECHOUSE_cc1101.setPacketLength((uint8_t)fixedLen);
    } else {
        ELECHOUSE_cc1101.setLengthConfig(1);
        ELECHOUSE_cc1101.setPacketLength(60);
    }

    ELECHOUSE_cc1101.SpiStrobe(0x3A); // SFRX
    ELECHOUSE_cc1101.SetRx();
    return JS_NewBool(true);
}

// Le um pacote do FIFO sem passar de maxOut bytes.
// Nao usa ELECHOUSE ReceiveData(): ela trata o 1o byte como tamanho mesmo em pacote
// fixo e copia ate 255 bytes sem limite, estourando o buffer de quem chama.
// Retorna: >0 bytes lidos, 0 nada recebido, -1 tamanho invalido (descartar o FIFO).
static int ccReadPacket(uint8_t *out, int maxOut) {
    if ((ELECHOUSE_cc1101.SpiReadStatus(0x3B) & 0x7F) == 0) return 0; // RXBYTES

    // PKTCTRL0[1:0]: 0 = tamanho fixo, 1 = variavel, 2 = infinito
    const uint8_t lenMode = ELECHOUSE_cc1101.SpiReadReg(0x08) & 0x03;
    int need = maxOut;
    if (lenMode == 1) {
        need = ELECHOUSE_cc1101.SpiReadReg(0x3F); // 1o byte do pacote = tamanho
        if (need == 0 || need > maxOut) return -1;
    } else if (lenMode == 0) {
        need = ELECHOUSE_cc1101.SpiReadReg(0x06); // PKTLEN
        if (need == 0 || need > maxOut) need = maxOut;
    }

    // Espera o pacote terminar de chegar; desiste se o FIFO parar de crescer por 50 ms
    int avail = 0;
    int last = -1;
    uint32_t grewAt = millis();
    while (true) {
        const uint8_t rb = ELECHOUSE_cc1101.SpiReadStatus(0x3B);
        avail = rb & 0x7F;
        if (avail >= need || (rb & 0x80)) break; // completo ou FIFO cheio
        if (avail != last) {
            last = avail;
            grewAt = millis();
        } else if (millis() - grewAt > 50) {
            break;
        }
        delay(1);
    }

    const int n = (avail < need) ? avail : need;
    if (n <= 0) return -1;
    if (!ELECHOUSE_cc1101.SpiReadBurstReg(0x3F, out, (uint8_t)n)) return -1;
    return n;
}

JSValue native_subghzRxPacket(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int timeoutMs = 1500;
    if (argc >= 1) {
        JS_ToInt32(ctx, &timeoutMs, argv[0]);
    }
    if (timeoutMs < 50) timeoutMs = 50;
    if (timeoutMs > 10000) timeoutMs = 10000;

    if (!g_cc_fifo_ready && !cc1101EnsureInit(g_cc_last_freq)) {
        return JS_NewString(ctx, "");
    }

    ELECHOUSE_cc1101.SetRx();
    uint32_t start = millis();
    uint8_t rxBuf[60];

    while ((int32_t)(millis() - start) < timeoutMs) {
        int len = ccReadPacket(rxBuf, sizeof(rxBuf));
        if (len != 0) {
            if (len > 0) {
                int rssi = ELECHOUSE_cc1101.getRssi();
                int lqi  = ELECHOUSE_cc1101.getLqi();

                char hexStr[128];
                for (int i = 0; i < len; i++) {
                    snprintf(hexStr + (i * 2), 3, "%02X", rxBuf[i]);
                }
                hexStr[len * 2] = '\0';

                char json[220];
                snprintf(
                    json, sizeof(json),
                    "{\"hex\":\"%s\",\"len\":%d,\"rssi\":%d,\"lqi\":%d}",
                    hexStr, len, rssi, lqi
                );

                ELECHOUSE_cc1101.SpiStrobe(0x36); // SIDLE (SFRX so vale em IDLE)
                ELECHOUSE_cc1101.SpiStrobe(0x3A); // SFRX
                ELECHOUSE_cc1101.SetRx();
                return JS_NewString(ctx, json);
            }
            // Tamanho invalido (ruido): limpa o FIFO e continua escutando
            ELECHOUSE_cc1101.SpiStrobe(0x36);
            ELECHOUSE_cc1101.SpiStrobe(0x3A);
            ELECHOUSE_cc1101.SetRx();
        }
        delay(5);
    }

    return JS_NewString(ctx, "");
}

JSValue native_subghzTxPacket(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0])) return JS_NewBool(false);

    JSCStringBuf hbuf;
    const char *hexStr = JS_ToCString(ctx, argv[0], &hbuf);
    if (!hexStr) return JS_NewBool(false);

    uint8_t txBuf[60];
    int len = ccHexToBytes(hexStr, txBuf, 60);
    if (len <= 0) return JS_NewBool(false);

    double freq = g_cc_last_freq;
    if (argc >= 2) {
        JS_ToNumber(ctx, &freq, argv[1]);
    }

    if (!cc1101EnsureInit((float)freq)) return JS_NewBool(false);

    ELECHOUSE_cc1101.SpiStrobe(0x36); // SIDLE
    ELECHOUSE_cc1101.SpiStrobe(0x3B); // SFTX
    ELECHOUSE_cc1101.setPA(10);
    ELECHOUSE_cc1101.SendData(txBuf, (uint8_t)len);
    ELECHOUSE_cc1101.SetRx();
    return JS_NewBool(true);
}

#endif
