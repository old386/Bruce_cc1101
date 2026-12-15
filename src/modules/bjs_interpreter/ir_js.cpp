#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#include "ir_js.h"

#include "modules/ir/custom_ir.h"
#include "modules/ir/ir_read.h"
#include "helpers_js.h"
#include <globals.h>

#include <IRremoteESP8266.h>
#include <IRsend.h>
#include <IRrecv.h>
#include <IRutils.h>
#include <IRac.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// ============================================================================
// EXTENSÃO IR AVANÇADA PARA FORK BRUCE (T-EMBED CC1101)
// ============================================================================

static IRrecv *g_ir_rx = nullptr;
static bool g_ir_rx_include_raw = true;

// Resolução segura dos pinos IR (compatível com diferentes revisões de globals.h)
template <typename T>
static auto irCfgTxPin(const T &cfg, int) -> decltype(cfg.irTx, int()) {
    return (int)cfg.irTx;
}
template <typename T>
static int irCfgTxPin(const T &, long) {
    return -1;
}

template <typename T>
static auto irCfgRxPin(const T &cfg, int) -> decltype(cfg.irRx, int()) {
    return (int)cfg.irRx;
}
template <typename T>
static int irCfgRxPin(const T &, long) {
    return -1;
}

static int irGetTxPin() {
    int pin = irCfgTxPin(bruceConfig, 0);
    if (pin >= 0) return pin;
#if defined(TXLED)
    return TXLED;
#elif defined(LED)
    return LED;
#else
    return 2; // Padrão LilyGO T-Embed CC1101 (GPIO 2)
#endif
}

static int irGetRxPin() {
    int pin = irCfgRxPin(bruceConfig, 0);
    if (pin >= 0) return pin;
#if defined(RXLED)
    return RXLED;
#else
    return 1; // Padrão LilyGO T-Embed CC1101 (GPIO 1)
#endif
}

// Proteção anti-eco: pausa o receptor de fundo durante transmissões
static bool irPauseRxIfActive() {
    if (g_ir_rx != nullptr) {
        g_ir_rx->pause();
        return true;
    }
    return false;
}

static void irResumeRxIfPaused(bool wasPaused) {
    if (wasPaused && g_ir_rx != nullptr) {
        delay(10);
        g_ir_rx->resume();
    }
}

static void irStopBackgroundRx() {
    if (g_ir_rx != nullptr) {
        g_ir_rx->disableIRIn();
        delete g_ir_rx;
        g_ir_rx = nullptr;
    }
}

// Converte string ("9000 4500 560 ...") ou array JS ([9000, -4500, ...]) em pulsos uint16_t
static bool irParseRawInput(JSContext *ctx, JSValue val, std::vector<uint16_t> &out) {
    out.clear();
    const size_t kMaxPulses = 1024;

    if (JS_IsString(ctx, val)) {
        JSCStringBuf sb;
        const char *str = JS_ToCString(ctx, val, &sb);
        if (!str) return false;
        const char *p = str;
        while (*p && out.size() < kMaxPulses) {
            while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (!*p) break;
            char *end = nullptr;
            long v = strtol(p, &end, 10);
            if (end == p) {
                p++;
                continue;
            }
            if (v < 0) v = -v;
            if (v > 0) {
                if (v > 65535) v = 65535;
                out.push_back((uint16_t)v);
            }
            p = end;
        }
        return !out.empty();
    }

    JSValue lenVal = JS_GetPropertyStr(ctx, val, "length");
    if (!JS_IsNumber(ctx, lenVal)) return false;
    int32_t len = 0;
    JS_ToInt32(ctx, &len, lenVal);
    if (len <= 0) return false;
    if ((size_t)len > kMaxPulses) len = (int32_t)kMaxPulses;

    out.reserve((size_t)len);
    for (int32_t i = 0; i < len; i++) {
        JSValue item = JS_GetPropertyUint32(ctx, val, (uint32_t)i);
        int32_t v = 0;
        if (JS_IsNumber(ctx, item)) {
            JS_ToInt32(ctx, &v, item);
            if (v < 0) v = -v;
            if (v > 0) {
                if (v > 65535) v = 65535;
                out.push_back((uint16_t)v);
            }
        }
    }
    return !out.empty();
}

// Converte string Pronto Hex ("0000 006D ...") ou array JS em palavras uint16_t
static bool irParseProntoInput(JSContext *ctx, JSValue val, std::vector<uint16_t> &out) {
    out.clear();
    const size_t kMaxWords = 512;

    if (JS_IsString(ctx, val)) {
        JSCStringBuf sb;
        const char *str = JS_ToCString(ctx, val, &sb);
        if (!str) return false;
        const char *p = str;
        while (*p && out.size() < kMaxWords) {
            while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (!*p) break;
            char *end = nullptr;
            unsigned long v = strtoul(p, &end, 16);
            if (end == p) {
                p++;
                continue;
            }
            if (v > 65535UL) v = 65535UL;
            out.push_back((uint16_t)v);
            p = end;
        }
        return out.size() >= 6;
    }

    JSValue lenVal = JS_GetPropertyStr(ctx, val, "length");
    if (!JS_IsNumber(ctx, lenVal)) return false;
    int32_t len = 0;
    JS_ToInt32(ctx, &len, lenVal);
    if (len < 6) return false;
    if ((size_t)len > kMaxWords) len = (int32_t)kMaxWords;

    out.reserve((size_t)len);
    for (int32_t i = 0; i < len; i++) {
        JSValue item = JS_GetPropertyUint32(ctx, val, (uint32_t)i);
        int32_t v = 0;
        if (JS_IsNumber(ctx, item)) {
            JS_ToInt32(ctx, &v, item);
            if (v < 0) v = 0;
            if (v > 65535) v = 65535;
            out.push_back((uint16_t)v);
        }
    }
    return out.size() >= 6;
}

// ============================================================================
// FUNÇÕES NATIVAS ORIGINAIS (COM FIX DE BUFFER E ANTI-ECO)
// ============================================================================

JSValue native_irTransmitFile(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "irTransmitFile(filename:string) required");
    FileParamsJS file = js_get_path_from_params(ctx, argv, true, true);
    bool hideDefaultUI = false;
    if (argc > 1 && JS_IsBool(argv[1])) hideDefaultUI = JS_ToBool(ctx, argv[1]);
    bool paused = irPauseRxIfActive();
    bool r = txIrFile(file.fs, file.path, hideDefaultUI);
    irResumeRxIfPaused(paused);
    return JS_NewBool(r);
}

JSValue native_irTransmit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "irTransmit(data:string,protocol?:string,bits?:int) required");
    JSCStringBuf sbData;
    JSCStringBuf sbProto;
    const char *data = JS_ToCString(ctx, argv[0], &sbData);
    const char *protocol = "NEC";
    if (argc > 1 && JS_IsString(ctx, argv[1])) {
        protocol = JS_ToCString(ctx, argv[1], &sbProto);
    }
    int bits = 32;
    if (argc > 2 && JS_IsNumber(ctx, argv[2])) JS_ToInt32(ctx, &bits, argv[2]);
    bool paused = irPauseRxIfActive();
    bool r = sendDecodedCommand(protocol, data, bits);
    irResumeRxIfPaused(paused);
    return JS_NewBool(r);
}

JSValue native_irRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    irStopBackgroundRx();
    IrRead irRead = IrRead(true, 0);
    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) JS_ToInt32(ctx, &timeout, argv[0]);
    String result = irRead.loop_headless(timeout);
    return JS_NewString(ctx, result.c_str());
}

JSValue native_irReadRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    irStopBackgroundRx();
    IrRead irRead = IrRead(true, 1);
    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) JS_ToInt32(ctx, &timeout, argv[0]);
    String result = irRead.loop_headless(timeout);
    return JS_NewString(ctx, result.c_str());
}

// ============================================================================
// NOVAS FUNÇÕES IR (SUPER FORK v3)
// ============================================================================

// ir.transmitRaw(pulses, freqKhz = 38, repeat = 0) -> boolean
JSValue native_irTransmitRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_FALSE;

    std::vector<uint16_t> rawBuf;
    if (!irParseRawInput(ctx, argv[0], rawBuf)) return JS_FALSE;

    double freq = 38.0;
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) {
        JS_ToNumber(ctx, &freq, argv[1]);
    }
    uint32_t freqHz = (freq <= 0.0) ? 38000U : (freq < 1000.0 ? (uint32_t)(freq * 1000.0 + 0.5) : (uint32_t)(freq + 0.5));
    if (freqHz < 20000U) freqHz = 20000U;
    if (freqHz > 60000U) freqHz = 60000U;

    int32_t repeat = 0;
    if (argc > 2 && JS_IsNumber(ctx, argv[2])) {
        JS_ToInt32(ctx, &repeat, argv[2]);
        if (repeat < 0) repeat = 0;
        if (repeat > 10) repeat = 10;
    }

    int txPin = irGetTxPin();
    if (txPin < 0) return JS_FALSE;

    bool paused = irPauseRxIfActive();
#if SEND_RAW
    IRsend irsend((uint16_t)txPin);
    irsend.begin();
    for (int32_t r = 0; r <= repeat; r++) {
        irsend.sendRaw(rawBuf.data(), (uint16_t)rawBuf.size(), (uint16_t)freqHz);
        if (r < repeat) delay(40);
    }
    irResumeRxIfPaused(paused);
    return JS_TRUE;
#else
    irResumeRxIfPaused(paused);
    return JS_FALSE;
#endif
}

// ir.sendPronto(prontoHexOrArray, repeat = 0) -> boolean
JSValue native_irSendPronto(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1) return JS_FALSE;

    std::vector<uint16_t> words;
    if (!irParseProntoInput(ctx, argv[0], words)) return JS_FALSE;

    int32_t repeat = 0;
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) {
        JS_ToInt32(ctx, &repeat, argv[1]);
        if (repeat < 0) repeat = 0;
        if (repeat > 10) repeat = 10;
    }

    int txPin = irGetTxPin();
    if (txPin < 0) return JS_FALSE;

    bool paused = irPauseRxIfActive();
    IRsend irsend((uint16_t)txPin);
    irsend.begin();

#if SEND_PRONTO
    irsend.sendPronto(words.data(), (uint16_t)words.size(), (uint16_t)repeat);
    irResumeRxIfPaused(paused);
    return JS_TRUE;
#elif SEND_RAW
    // Fallback nativo para códigos Pronto Hex aprendidos (formato 0000) via sendRaw()
    if (words[0] != 0x0000 || words[1] == 0) {
        irResumeRxIfPaused(paused);
        return JS_FALSE;
    }
    double periodUs = (double)words[1] * 0.241246;
    uint32_t freqHz = (uint32_t)(1000000.0 / periodUs + 0.5);
    if (freqHz < 20000U) freqHz = 20000U;
    if (freqHz > 60000U) freqHz = 60000U;

    size_t onceLen = (size_t)words[2] * 2;
    size_t repLen = (size_t)words[3] * 2;
    if (4 + onceLen + repLen > words.size()) {
        irResumeRxIfPaused(paused);
        return JS_FALSE;
    }

    auto buildSeq = [&](size_t offset, size_t count, std::vector<uint16_t> &dst) {
        dst.clear();
        dst.reserve(count);
        for (size_t i = 0; i < count; i++) {
            uint32_t us = (uint32_t)((double)words[offset + i] * periodUs + 0.5);
            if (us < 1U) us = 1U;
            if (us > 65535U) us = 65535U;
            dst.push_back((uint16_t)us);
        }
    };

    std::vector<uint16_t> seqOnce, seqRep;
    if (onceLen > 0) buildSeq(4, onceLen, seqOnce);
    if (repLen > 0) buildSeq(4 + onceLen, repLen, seqRep);

    if (!seqOnce.empty()) {
        irsend.sendRaw(seqOnce.data(), (uint16_t)seqOnce.size(), (uint16_t)freqHz);
        if (!seqRep.empty()) {
            for (int32_t r = 0; r < repeat; r++) {
                irsend.sendRaw(seqRep.data(), (uint16_t)seqRep.size(), (uint16_t)freqHz);
            }
        } else {
            for (int32_t r = 0; r < repeat; r++) {
                delay(40);
                irsend.sendRaw(seqOnce.data(), (uint16_t)seqOnce.size(), (uint16_t)freqHz);
            }
        }
    } else if (!seqRep.empty()) {
        for (int32_t r = 0; r <= repeat; r++) {
            irsend.sendRaw(seqRep.data(), (uint16_t)seqRep.size(), (uint16_t)freqHz);
        }
    } else {
        irResumeRxIfPaused(paused);
        return JS_FALSE;
    }

    irResumeRxIfPaused(paused);
    return JS_TRUE;
#else
    irResumeRxIfPaused(paused);
    return JS_FALSE;
#endif
}

// ir.rxStart(includeRaw = 1, bufSize = 1024, timeoutMs = 50) -> boolean
JSValue native_irRxStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    bool includeRaw = true;
    if (argc > 0) {
        if (JS_IsBool(argv[0])) {
            includeRaw = JS_ToBool(ctx, argv[0]);
        } else if (JS_IsNumber(ctx, argv[0])) {
            int32_t v = 1;
            JS_ToInt32(ctx, &v, argv[0]);
            includeRaw = (v != 0);
        }
    }

    int32_t bufSize = 1024;
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) {
        JS_ToInt32(ctx, &bufSize, argv[1]);
        if (bufSize < 256) bufSize = 256;
        if (bufSize > 2048) bufSize = 2048;
    }

    int32_t timeoutMs = 50;
    if (argc > 2 && JS_IsNumber(ctx, argv[2])) {
        JS_ToInt32(ctx, &timeoutMs, argv[2]);
        if (timeoutMs < 15) timeoutMs = 15;
        if (timeoutMs > 100) timeoutMs = 100;
    }

    int rxPin = irGetRxPin();
    if (rxPin < 0) return JS_FALSE;

    irStopBackgroundRx();
    g_ir_rx_include_raw = includeRaw;
    g_ir_rx = new IRrecv((uint16_t)rxPin, (uint16_t)bufSize, (uint8_t)timeoutMs, true);
    if (!g_ir_rx) return JS_FALSE;
    g_ir_rx->enableIRIn(true);
    return JS_TRUE;
}

// ir.rxRead() -> JSON string ou "" (não-bloqueante)
JSValue native_irRxRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (!g_ir_rx) return JS_NewString(ctx, "");

    decode_results res;
    if (!g_ir_rx->decode(&res)) {
        return JS_NewString(ctx, "");
    }

    String protoStr = typeToString(res.decode_type, res.repeat);
    String hexStr = resultToHexidecimal(&res);
    uint16_t rawLen = getCorrectedRawLength(&res);

    String rawStr;
    if (g_ir_rx_include_raw && rawLen > 0) {
        uint16_t *rawArr = resultToRawArray(&res);
        if (rawArr) {
            uint16_t maxEmit = rawLen > 512 ? 512 : rawLen;
            rawStr.reserve((size_t)maxEmit * 5);
            char numBuf[12];
            for (uint16_t i = 0; i < maxEmit; i++) {
                if (i > 0) rawStr += ' ';
                snprintf(numBuf, sizeof(numBuf), "%u", (unsigned int)rawArr[i]);
                rawStr += numBuf;
            }
            delete[] rawArr;
        }
    }

    g_ir_rx->resume();

    char hdr[256];
    snprintf(
        hdr, sizeof(hdr),
        "{\"proto\":\"%s\",\"bits\":%u,\"addr\":\"0x%X\",\"cmd\":\"0x%X\",\"repeat\":%d,\"overflow\":%d,\"ac\":%d,\"rawLen\":%u,\"hex\":\"",
        protoStr.c_str(),
        (unsigned int)res.bits,
        (unsigned int)res.address,
        (unsigned int)res.command,
        res.repeat ? 1 : 0,
        res.overflow ? 1 : 0,
        hasACState(res.decode_type) ? 1 : 0,
        (unsigned int)rawLen
    );

    String json;
    json.reserve(strlen(hdr) + hexStr.length() + rawStr.length() + 32);
    json += hdr;
    json += hexStr;
    json += "\",\"raw\":\"";
    json += rawStr;
    json += "\"}";

    return JS_NewString(ctx, json.c_str());
}

// ir.rxStop() -> boolean
JSValue native_irRxStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    irStopBackgroundRx();
    return JS_TRUE;
}

// ir.sendAc(proto, power, tempC, mode = "cool", fan = "auto", swingV = "off", model = -1) -> boolean
JSValue native_irSendAc(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 3 || !JS_IsString(ctx, argv[0])) return JS_FALSE;

    JSCStringBuf sbProto, sbMode, sbFan, sbSwing;
    const char *protoName = JS_ToCString(ctx, argv[0], &sbProto);
    if (!protoName) return JS_FALSE;

    decode_type_t proto = strToDecodeType(protoName);
    if (proto == decode_type_t::UNKNOWN || !IRac::isProtocolSupported(proto)) {
        return JS_FALSE;
    }

    bool power = true;
    if (JS_IsBool(argv[1])) {
        power = JS_ToBool(ctx, argv[1]);
    } else if (JS_IsNumber(ctx, argv[1])) {
        int32_t p = 1;
        JS_ToInt32(ctx, &p, argv[1]);
        power = (p != 0);
    }

    double tempC = 24.0;
    if (JS_IsNumber(ctx, argv[2])) {
        JS_ToNumber(ctx, &tempC, argv[2]);
    }
    if (tempC < 16.0) tempC = 16.0;
    if (tempC > 32.0) tempC = 32.0;

    stdAc::opmode_t mode = stdAc::opmode_t::kCool;
    if (argc > 3 && JS_IsString(ctx, argv[3])) {
        const char *mStr = JS_ToCString(ctx, argv[3], &sbMode);
        if (mStr) mode = IRac::strToOpmode(mStr, stdAc::opmode_t::kCool);
    }

    stdAc::fanspeed_t fan = stdAc::fanspeed_t::kAuto;
    if (argc > 4 && JS_IsString(ctx, argv[4])) {
        const char *fStr = JS_ToCString(ctx, argv[4], &sbFan);
        if (fStr) fan = IRac::strToFanspeed(fStr, stdAc::fanspeed_t::kAuto);
    }

    stdAc::swingv_t swingV = stdAc::swingv_t::kOff;
    if (argc > 5 && JS_IsString(ctx, argv[5])) {
        const char *sStr = JS_ToCString(ctx, argv[5], &sbSwing);
        if (sStr) swingV = IRac::strToSwingV(sStr, stdAc::swingv_t::kOff);
    }

    int32_t model = -1;
    if (argc > 6 && JS_IsNumber(ctx, argv[6])) {
        JS_ToInt32(ctx, &model, argv[6]);
    }

    int txPin = irGetTxPin();
    if (txPin < 0) return JS_FALSE;

    bool paused = irPauseRxIfActive();
    IRac ac((uint16_t)txPin);
    ac.next.protocol = proto;
    ac.next.model = (int16_t)model;
    ac.next.power = power;
    ac.next.degrees = (float)tempC;
    ac.next.celsius = true;
    ac.next.mode = mode;
    ac.next.fanspeed = fan;
    ac.next.swingv = swingV;
    ac.next.swingh = stdAc::swingh_t::kOff;
    ac.next.light = true;
    ac.next.beep = true;
    ac.next.sleep = -1;
    ac.next.clock = -1;
    bool ok = ac.sendAc();
    irResumeRxIfPaused(paused);

    return JS_NewBool(ok);
}

// ir.info() -> JSON string com pinos ativos e lista de protocolos IRac compilados
JSValue native_irInfo(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    String acList;
    int acCount = 0;
    for (int i = 1; i <= (int)kLastDecodeType; i++) {
        decode_type_t dt = (decode_type_t)i;
        if (IRac::isProtocolSupported(dt)) {
            if (acCount > 0) acList += ',';
            acList += '"';
            acList += typeToString(dt);
            acList += '"';
            acCount++;
        }
    }

    char hdr[192];
    snprintf(
        hdr, sizeof(hdr),
        "{\"txPin\":%d,\"rxPin\":%d,\"rxActive\":%d,\"sendRaw\":%d,\"sendProntoNative\":%d,\"acCount\":%d,\"acProtos\":[",
        irGetTxPin(),
        irGetRxPin(),
        g_ir_rx ? 1 : 0,
#if SEND_RAW
        1,
#else
        0,
#endif
#if SEND_PRONTO
        1,
#else
        0,
#endif
        acCount
    );

    String json;
    json.reserve(strlen(hdr) + acList.length() + 8);
    json += hdr;
    json += acList;
    json += "]}";

    return JS_NewString(ctx, json.c_str());
}

#endif
