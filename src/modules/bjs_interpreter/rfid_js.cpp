// Author: Senape3000
// More info: https://github.com/Senape3000/firmware/blob/main/docs_custom/JS_RFID/RFID_API_README.md
// More info: https://github.com/Senape3000/firmware/blob/main/docs_custom/JS_RFID/RFID_SRIX_API_README.md

#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)

#include "rfid_js.h"
#include "globals.h"
#include "helpers_js.h"
#include "modules/rfid/srix_tool.h"
#include "modules/rfid/tag_o_matic.h"

// Singleton instances for RFID readers
static TagOMatic *g_tagReader = nullptr;

static TagOMatic *getTagReader() {
    if (!g_tagReader) {
        g_tagReader = new TagOMatic(true); // headless mode
    }
    return g_tagReader;
}

static void clearTagReader() {
    if (g_tagReader) {
        delete g_tagReader;
        g_tagReader = nullptr;
    }
}

// SRIX singleton
static SRIXTool *g_srixReader = nullptr;

static SRIXTool *getSRIXReader() {
    if (!g_srixReader) {
        g_srixReader = new SRIXTool(true); // headless mode
    }
    return g_srixReader;
}

static void clearSRIXReader() {
    if (g_srixReader) {
        delete g_srixReader;
        g_srixReader = nullptr;
    }
}

// ============================================================================
// RFID FUNCTIONS
// ============================================================================

JSValue native_rfidRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidRead(timeout_in_seconds : number = 10);
    // returns: object with complete data or null on timeout

    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeout, argv[0]); }

    TagOMatic *tagReader = getTagReader();

    // Use existing headless functionality
    String jsonResult = tagReader->read_tag_headless(timeout);

    if (jsonResult.isEmpty()) { return JS_NULL; }

    // Create a JS object from the fields
    JSValue obj = JS_NewObject(ctx);

    // Extract fields from the interface
    RFIDInterface *rfid = tagReader->getRFIDInterface();
    if (rfid) {
        JS_SetPropertyStr(ctx, obj, "uid", JS_NewString(ctx, rfid->printableUID.uid.c_str()));
        JS_SetPropertyStr(ctx, obj, "type", JS_NewString(ctx, rfid->printableUID.picc_type.c_str()));
        JS_SetPropertyStr(ctx, obj, "sak", JS_NewString(ctx, rfid->printableUID.sak.c_str()));
        JS_SetPropertyStr(ctx, obj, "atqa", JS_NewString(ctx, rfid->printableUID.atqa.c_str()));
        JS_SetPropertyStr(ctx, obj, "bcc", JS_NewString(ctx, rfid->printableUID.bcc.c_str()));
        JS_SetPropertyStr(ctx, obj, "pages", JS_NewString(ctx, rfid->strAllPages.c_str()));
        JS_SetPropertyStr(ctx, obj, "totalPages", JS_NewInt32(ctx, rfid->totalPages));
    }

    return obj;
}

JSValue native_rfidReadUID(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidReadUID(timeout_in_seconds : number = 5);
    // returns: string (UID) or empty string on timeout

    int timeout = 5;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeout, argv[0]); }

    TagOMatic tagReader(true);
    String uid = tagReader.read_uid_headless(timeout);

    return JS_NewString(ctx, uid.c_str());
}

JSValue native_rfidWrite(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidWrite(timeout_in_seconds : number = 10);
    // returns: { success: boolean, message: string }

    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeout, argv[0]); }

    TagOMatic *tagReader = getTagReader();

    // Use headless write function
    int result = tagReader->write_tag_headless(timeout);

    // Create return object
    JSValue obj = JS_NewObject(ctx);

    switch (result) {
        case RFIDInterface::SUCCESS:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Tag written successfully"));
            break;
        case RFIDInterface::TAG_NOT_PRESENT:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "No tag present"));
            break;
        case RFIDInterface::TAG_NOT_MATCH:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Tag types do not match"));
            break;
        default:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Error writing data to tag"));
            break;
    }

    return obj;
}

JSValue native_rfidSave(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidSave(filename : string);
    // returns: { success: boolean, message: string, filepath: string }

    if (argc < 1 || !JS_IsString(ctx, argv[0])) { return JS_NULL; }

    JSCStringBuf buf;
    const char *filename = JS_ToCString(ctx, argv[0], &buf);
    if (!filename) { return JS_NULL; }

    TagOMatic *tagReader = getTagReader();

    // Save file
    String result = tagReader->save_file_headless(String(filename));

    // Create return object
    JSValue obj = JS_NewObject(ctx);

    if (!result.isEmpty()) {
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "File saved successfully"));
        JS_SetPropertyStr(ctx, obj, "filepath", JS_NewString(ctx, result.c_str()));
    } else {
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Error saving file"));
        JS_SetPropertyStr(ctx, obj, "filepath", JS_NewString(ctx, ""));
    }

    return obj;
}

JSValue native_rfidLoad(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidLoad(filename : string);
    // returns: object with tag data or null on error

    if (argc < 1 || !JS_IsString(ctx, argv[0])) { return JS_NULL; }

    JSCStringBuf buf;
    const char *filename = JS_ToCString(ctx, argv[0], &buf);
    if (!filename) { return JS_NULL; }

    TagOMatic *tagReader = getTagReader();

    // Load file
    bool success = tagReader->load_file_headless(String(filename));

    if (!success) { return JS_NULL; }

    // Create a JS object from the loaded data
    JSValue obj = JS_NewObject(ctx);

    // Extract fields from the interface
    RFIDInterface *rfid = tagReader->getRFIDInterface();
    if (rfid) {
        JS_SetPropertyStr(ctx, obj, "uid", JS_NewString(ctx, rfid->printableUID.uid.c_str()));
        JS_SetPropertyStr(ctx, obj, "type", JS_NewString(ctx, rfid->printableUID.picc_type.c_str()));
        JS_SetPropertyStr(ctx, obj, "sak", JS_NewString(ctx, rfid->printableUID.sak.c_str()));
        JS_SetPropertyStr(ctx, obj, "atqa", JS_NewString(ctx, rfid->printableUID.atqa.c_str()));
        JS_SetPropertyStr(ctx, obj, "bcc", JS_NewString(ctx, rfid->printableUID.bcc.c_str()));
        JS_SetPropertyStr(ctx, obj, "pages", JS_NewString(ctx, rfid->strAllPages.c_str()));
        JS_SetPropertyStr(ctx, obj, "totalPages", JS_NewInt32(ctx, rfid->totalPages));
    }

    return obj;
}

JSValue native_rfidClear(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidClear();
    // returns: undefined
    clearTagReader();
    return JS_UNDEFINED;
}

JSValue native_rfid_AddMifareKey(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: rfidAddMifareKey(key : string);
    // returns: { success: boolean, message: string, key: string }

    if (argc < 1 || !JS_IsString(ctx, argv[0])) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Invalid parameter: key must be a string"));
        return obj;
    }

    JSCStringBuf buf;
    const char *key_str = JS_ToCString(ctx, argv[0], &buf);
    if (!key_str) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Failed to read key string"));
        return obj;
    }

    // Use bruceConfig instead of tagReader
    String keyStr = String(key_str);
    bruceConfig.addMifareKey(keyStr);

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
    JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Key processed"));
    JS_SetPropertyStr(ctx, obj, "key", JS_NewString(ctx, keyStr.c_str()));

    return obj;
}

// ============================================================================
// SRIX FUNCTIONS
// ============================================================================

JSValue native_srixRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: srixRead(timeout_in_seconds : number = 10);
    // returns: { uid: string, blocks: number, size: number, data: string } or null

    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeout, argv[0]); }

    SRIXTool *srixReader = getSRIXReader();

    // Use existing headless functionality
    String jsonResult = srixReader->read_tag_headless(timeout);

    if (jsonResult.isEmpty()) { return JS_NULL; }

    // Create a JS object from the fields
    JSValue obj = JS_NewObject(ctx);

    // Get UID using getUID() method
    String uid_str = "";
    uint8_t *uid = srixReader->getUID();
    for (uint8_t i = 0; i < 8; i++) {
        if (uid[i] < 0x10) uid_str += "0";
        uid_str += String(uid[i], HEX);
        if (i < 7) uid_str += " ";
    }
    uid_str.toUpperCase();
    JS_SetPropertyStr(ctx, obj, "uid", JS_NewString(ctx, uid_str.c_str()));

    // Blocks count
    JS_SetPropertyStr(ctx, obj, "blocks", JS_NewInt32(ctx, 128));

    // Size in bytes
    JS_SetPropertyStr(ctx, obj, "size", JS_NewInt32(ctx, 512));

    // Data as hex string using getDump() method
    String dump_str = "";
    uint8_t *dump = srixReader->getDump();
    for (uint16_t i = 0; i < 512; i++) {
        if (dump[i] < 0x10) dump_str += "0";
        dump_str += String(dump[i], HEX);
    }
    dump_str.toUpperCase();
    JS_SetPropertyStr(ctx, obj, "data", JS_NewString(ctx, dump_str.c_str()));

    return obj;
}

JSValue native_srixWrite(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: srixWrite(timeout_in_seconds : number = 10);
    // returns: { success: boolean, message: string }

    int timeout = 10;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeout, argv[0]); }

    SRIXTool *srixReader = getSRIXReader();

    // Use headless write function
    int result = srixReader->write_tag_headless(timeout);

    // Create return object
    JSValue obj = JS_NewObject(ctx);

    switch (result) {
        case 0:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Tag written successfully"));
            break;
        case -1:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Timeout: no tag present"));
            break;
        case -2:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Tag types do not match"));
            break;
        default:
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Error writing data to tag"));
            break;
    }

    return obj;
}

JSValue native_srixSave(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: srixSave(filename : string);
    // returns: { success: boolean, message: string, filepath: string }

    if (argc < 1 || !JS_IsString(ctx, argv[0])) { return JS_NULL; }

    JSCStringBuf buf;
    const char *filename = JS_ToCString(ctx, argv[0], &buf);
    if (!filename) { return JS_NULL; }

    SRIXTool *srixReader = getSRIXReader();

    // Save file
    String result = srixReader->save_file_headless(String(filename));

    // Create return object
    JSValue obj = JS_NewObject(ctx);

    if (!result.isEmpty()) {
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "File saved successfully"));
        JS_SetPropertyStr(ctx, obj, "filepath", JS_NewString(ctx, result.c_str()));
    } else {
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Error saving file"));
        JS_SetPropertyStr(ctx, obj, "filepath", JS_NewString(ctx, ""));
    }

    return obj;
}

JSValue native_srixLoad(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: srixLoad(filename : string);
    // returns: { uid: string, blocks: number, size: number, data: string } or null

    if (argc < 1 || !JS_IsString(ctx, argv[0])) { return JS_NULL; }

    JSCStringBuf buf;
    const char *filename = JS_ToCString(ctx, argv[0], &buf);
    if (!filename) { return JS_NULL; }

    SRIXTool *srixReader = getSRIXReader();

    // Load file
    int result = srixReader->load_file_headless(String(filename));

    if (result != 0) { return JS_NULL; }

    // Create a JS object from the loaded data
    JSValue obj = JS_NewObject(ctx);

    // UID using getUID()
    String uid_str = "";
    uint8_t *uid = srixReader->getUID();
    for (uint8_t i = 0; i < 8; i++) {
        if (uid[i] < 0x10) uid_str += "0";
        uid_str += String(uid[i], HEX);
        if (i < 7) uid_str += " ";
    }
    uid_str.toUpperCase();
    JS_SetPropertyStr(ctx, obj, "uid", JS_NewString(ctx, uid_str.c_str()));

    JS_SetPropertyStr(ctx, obj, "blocks", JS_NewInt32(ctx, 128));
    JS_SetPropertyStr(ctx, obj, "size", JS_NewInt32(ctx, 512));

    // Data as hex string using getDump()
    String dump_str = "";
    uint8_t *dump = srixReader->getDump();
    for (uint16_t i = 0; i < 512; i++) {
        if (dump[i] < 0x10) dump_str += "0";
        dump_str += String(dump[i], HEX);
    }
    dump_str.toUpperCase();
    JS_SetPropertyStr(ctx, obj, "data", JS_NewString(ctx, dump_str.c_str()));

    return obj;
}

JSValue native_srixClear(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: srixClear();
    // returns: undefined
    clearSRIXReader();
    return JS_UNDEFINED;
}

JSValue native_srixWriteBlock(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    // usage: srixWriteBlock(blockNum : number, blockData : string);
    // blockData must be 8 hex characters (4 bytes)
    // returns: { success: boolean, message: string }

    // Validate parameters
    if (argc < 2 || !JS_IsNumber(ctx, argv[0]) || !JS_IsString(ctx, argv[1])) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(
            ctx,
            obj,
            "message",
            JS_NewString(ctx, "Invalid parameters: blockNum (number) and blockData (string) required")
        );
        return obj;
    }

    int block_num;
    JS_ToInt32(ctx, &block_num, argv[0]);

    JSCStringBuf buf;
    const char *hex_data = JS_ToCString(ctx, argv[1], &buf);
    if (!hex_data) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Failed to read blockData string"));
        return obj;
    }

    // Validate block number
    if (block_num < 0 || block_num > 127) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Block number must be 0-127"));
        return obj;
    }

    // Validate hex data length (must be 8 characters = 4 bytes)
    if (strlen(hex_data) != 8) {
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
        JS_SetPropertyStr(
            ctx, obj, "message", JS_NewString(ctx, "Block data must be 8 hex characters (4 bytes)")
        );
        return obj;
    }

    // Convert hex string to bytes
    uint8_t block_data[4];
    for (int i = 0; i < 4; i++) {
        char byte_str[3] = {hex_data[i * 2], hex_data[i * 2 + 1], '\0'};
        block_data[i] = (uint8_t)strtol(byte_str, NULL, 16);
    }

    // Write block
    SRIXTool *srixReader = getSRIXReader();
    int result = srixReader->write_single_block_headless((uint8_t)block_num, block_data);

    // Create return object
    JSValue obj = JS_NewObject(ctx);

    switch (result) {
        case 0:
            // Success
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Write + Verify SUCCESS!"));
            break;
        case 1:
            // Success with verify mismatch
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "VERIFY MISMATCH (write assumed OK)"));
            break;
        case 2:
            // Success but verify skipped
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(true));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "VERIFY SKIPPED (no RST / RF dirty)"));
            break;
        case -1:
            // Timeout
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Timeout: no tag present"));
            break;
        case -3:
            // Invalid data pointer
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Invalid data pointer"));
            break;
        case -4:
            // Invalid block number
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Invalid block number"));
            break;
        case -5:
            // Write failed
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Write operation failed"));
            break;
        default:
            // Unknown error
            JS_SetPropertyStr(ctx, obj, "success", JS_NewBool(false));
            JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, "Unknown error"));
            break;
    }

    return obj;
}
// ============================================================================
// PN532 EXTENDED NFC FUNCTIONS (SUPER FORK #7)
// Direct I2C framing (0x24) - shared bus safe on LilyGO T-Embed CC1101
// ============================================================================

#include <Wire.h>
#include <cstdio>
#include <cstring>

#ifndef NFCX_I2C_ADDR
#define NFCX_I2C_ADDR 0x24
#endif

#if defined(PN532_IRQ)
#define NFCX_IRQ_PIN PN532_IRQ
#else
#define NFCX_IRQ_PIN 17
#endif

#if defined(PN532_RF_REST)
#define NFCX_RST_PIN PN532_RF_REST
#elif defined(PN532_RF_RES)
#define NFCX_RST_PIN PN532_RF_RES
#elif defined(PN532_RST)
#define NFCX_RST_PIN PN532_RST
#else
#define NFCX_RST_PIN 45
#endif

static bool g_nfcxReady = false;
static uint8_t g_nfcxLastUid[10] = {0};
static uint8_t g_nfcxLastUidLen = 0;

static int nfcxHexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static int nfcxHexToBytes(const char *hex, uint8_t *out, int maxOut) {
    if (!hex || !out || maxOut <= 0) return -1;
    int count = 0;
    int hi = -1;
    for (const char *p = hex; *p; p++) {
        char c = *p;
        if (c == ' ' || c == ':' || c == '-' || c == '\t' || c == '\r' || c == '\n') continue;
        int v = nfcxHexVal(c);
        if (v < 0) return -1;
        if (hi < 0) {
            hi = v;
        } else {
            if (count >= maxOut) return -1;
            out[count++] = (uint8_t)((hi << 4) | v);
            hi = -1;
        }
    }
    if (hi >= 0) return -1;
    return count;
}

static void nfcxBytesToHex(const uint8_t *in, int len, char *out) {
    static const char HEXC[] = "0123456789ABCDEF";
    for (int i = 0; i < len; i++) {
        out[i * 2] = HEXC[(in[i] >> 4) & 0x0F];
        out[i * 2 + 1] = HEXC[in[i] & 0x0F];
    }
    out[len * 2] = '\0';
}

static bool nfcxWaitReady(uint16_t timeoutMs) {
    uint32_t start = millis();
    while ((uint32_t)(millis() - start) <= timeoutMs) {
        if (Wire.requestFrom((uint8_t)NFCX_I2C_ADDR, (uint8_t)1) == 1) {
            uint8_t st = Wire.read();
            if (st == 0x01) return true;
        }
        delay(2);
    }
    return false;
}

static bool nfcxRawXchg(
    const uint8_t *cmd,
    uint8_t cmdLen,
    uint8_t *resp,
    uint8_t *respLen,
    uint16_t timeoutMs
) {
    if (!cmd || cmdLen == 0 || cmdLen > 108) return false;

    uint8_t frame[120];
    uint8_t len = (uint8_t)(cmdLen + 1);
    frame[0] = 0x00;
    frame[1] = 0x00;
    frame[2] = 0xFF;
    frame[3] = len;
    frame[4] = (uint8_t)(~len + 1);
    frame[5] = 0xD4;

    uint8_t sum = 0xD4;
    for (uint8_t i = 0; i < cmdLen; i++) {
        frame[6 + i] = cmd[i];
        sum = (uint8_t)(sum + cmd[i]);
    }
    frame[6 + cmdLen] = (uint8_t)(~sum + 1);
    frame[7 + cmdLen] = 0x00;

    Wire.beginTransmission((uint8_t)NFCX_I2C_ADDR);
    Wire.write(frame, (size_t)(8 + cmdLen));
    if (Wire.endTransmission() != 0) return false;

    if (!nfcxWaitReady(120)) return false;

    uint8_t ack[7];
    if (Wire.requestFrom((uint8_t)NFCX_I2C_ADDR, (uint8_t)7) != 7) return false;
    for (int i = 0; i < 7; i++) ack[i] = Wire.read();
    if (ack[1] != 0x00 || ack[2] != 0x00 || ack[3] != 0xFF || ack[4] != 0x00 || ack[5] != 0xFF ||
        ack[6] != 0x00) {
        return false;
    }

    if (!nfcxWaitReady(timeoutMs)) return false;

    uint8_t rx[120];
    int got = Wire.requestFrom((uint8_t)NFCX_I2C_ADDR, (uint8_t)sizeof(rx));
    if (got < 10) return false;
    for (int i = 0; i < got; i++) rx[i] = Wire.read();

    int off = -1;
    for (int i = 1; i <= 4 && (i + 5) < got; i++) {
        if (rx[i] == 0x00 && rx[i + 1] == 0xFF) {
            off = i;
            break;
        }
    }
    if (off < 0) return false;

    uint8_t flen = rx[off + 2];
    uint8_t flcs = rx[off + 3];
    if ((uint8_t)(flen + flcs) != 0 || flen < 2) return false;
    if (off + 4 + flen + 1 > got) return false;

    uint8_t tfi = rx[off + 4];
    uint8_t rcmd = rx[off + 5];
    if (tfi != 0xD5 || rcmd != (uint8_t)(cmd[0] + 1)) return false;

    uint8_t csum = 0;
    for (int i = 0; i < flen + 1; i++) csum = (uint8_t)(csum + rx[off + 4 + i]);
    if (csum != 0) return false;

    uint8_t payLen = (uint8_t)(flen - 2);
    if (resp && respLen) {
        uint8_t toCopy = (payLen < *respLen) ? payLen : *respLen;
        if (toCopy > 0) memcpy(resp, &rx[off + 6], toCopy);
        *respLen = toCopy;
    }
    return true;
}

static bool nfcxDoInit(uint8_t *verOut) {
    clearTagReader();
    clearSRIXReader();

#if defined(GROVE_SDA) && defined(GROVE_SCL)
    Wire.begin(GROVE_SDA, GROVE_SCL);
#elif defined(SDA) && defined(SCL)
    Wire.begin(SDA, SCL);
#else
    Wire.begin(8, 18);
#endif

    if (NFCX_IRQ_PIN >= 0) { pinMode(NFCX_IRQ_PIN, INPUT); }
    if (NFCX_RST_PIN >= 0) {
        pinMode(NFCX_RST_PIN, OUTPUT);
        digitalWrite(NFCX_RST_PIN, HIGH);
        delay(8);
        digitalWrite(NFCX_RST_PIN, LOW);
        delay(20);
        digitalWrite(NFCX_RST_PIN, HIGH);
        delay(50);
    }

    uint8_t verCmd[1] = {0x02}; // GetFirmwareVersion
    uint8_t verResp[8] = {0};
    uint8_t verLen = sizeof(verResp);
    bool gotVer = false;
    for (int attempt = 0; attempt < 3; attempt++) {
        verLen = sizeof(verResp);
        if (nfcxRawXchg(verCmd, 1, verResp, &verLen, 200) && verLen >= 4) {
            gotVer = true;
            break;
        }
        delay(30);
    }
    if (!gotVer) {
        g_nfcxReady = false;
        return false;
    }
    if (verOut) memcpy(verOut, verResp, 4);

    // SAMConfig: Normal mode, 1s timeout, IRQ enabled
    uint8_t samCmd[4] = {0x14, 0x01, 0x14, 0x01};
    uint8_t tmp[8];
    uint8_t tmpLen = sizeof(tmp);
    if (!nfcxRawXchg(samCmd, 4, tmp, &tmpLen, 200)) {
        g_nfcxReady = false;
        return false;
    }

    // Set short passive retries (0x05) so polling stays non-blocking
    uint8_t rtyCmd[5] = {0x32, 0x05, 0xFF, 0x01, 0x05};
    tmpLen = sizeof(tmp);
    nfcxRawXchg(rtyCmd, 5, tmp, &tmpLen, 200);

    g_nfcxReady = true;
    return true;
}

static bool nfcxEnsureReady() {
    if (g_nfcxReady) return true;
    return nfcxDoInit(nullptr);
}

static const char *nfcxGuessTypeA(uint8_t sak, uint16_t atqa) {
    if (sak == 0x08) return "MIFARE_1K";
    if (sak == 0x18) return "MIFARE_4K";
    if (sak == 0x09) return "MIFARE_MINI";
    if (sak == 0x00) return "ULTRALIGHT/NTAG";
    if (sak == 0x20) return (atqa == 0x0344) ? "DESFIRE" : "ISO14443-4/EMV";
    if (sak == 0x28) return "JCOP/EMV_MFC";
    if (sak == 0x38) return "MIFARE_4K_EMU";
    if (sak == 0x88) return "INFINEON_MFC1K";
    return "ISO14443-A";
}

JSValue native_nfcInit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    uint8_t ver[4] = {0};
    char json[160];
    if (!nfcxDoInit(ver)) {
        snprintf(json, sizeof(json), "{\"ok\":0,\"err\":\"pn532_not_found\"}");
        return JS_NewString(ctx, json);
    }
    snprintf(
        json,
        sizeof(json),
        "{\"ok\":1,\"ic\":%u,\"ver\":\"%u.%u\",\"sup\":%u,\"irq\":%d,\"rst\":%d}",
        (unsigned)ver[0],
        (unsigned)ver[1],
        (unsigned)ver[2],
        (unsigned)ver[3],
        (int)NFCX_IRQ_PIN,
        (int)NFCX_RST_PIN
    );
    return JS_NewString(ctx, json);
}

JSValue native_nfcDeinit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (g_nfcxReady) {
        uint8_t offCmd[3] = {0x32, 0x01, 0x00}; // RF field OFF
        uint8_t tmp[8];
        uint8_t tmpLen = sizeof(tmp);
        nfcxRawXchg(offCmd, 3, tmp, &tmpLen, 150);
    }
    g_nfcxReady = false;
    g_nfcxLastUidLen = 0;
    return JS_NewBool(true);
}

JSValue native_nfcField(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int on = 1;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &on, argv[0]); }
    if (!nfcxEnsureReady()) return JS_NewBool(false);

    uint8_t cmd[3] = {0x32, 0x01, (uint8_t)(on ? 0x01 : 0x00)};
    uint8_t tmp[8];
    uint8_t tmpLen = sizeof(tmp);
    return JS_NewBool(nfcxRawXchg(cmd, 3, tmp, &tmpLen, 150));
}

JSValue native_nfcPollA(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int timeoutMs = 120;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeoutMs, argv[0]); }
    if (timeoutMs < 40) timeoutMs = 40;
    if (timeoutMs > 5000) timeoutMs = 5000;
    if (!nfcxEnsureReady()) return JS_NewString(ctx, "");

    uint8_t cmd[3] = {0x4A, 0x01, 0x00}; // InListPassiveTarget, 1 tag, 106kbps Type A
    uint8_t resp[96];
    uint32_t start = millis();

    while (true) {
        uint8_t respLen = sizeof(resp);
        if (nfcxRawXchg(cmd, 3, resp, &respLen, 180) && respLen >= 7 && resp[0] >= 1) {
            uint8_t atqa[2] = {resp[2], resp[3]};
            uint8_t sak = resp[4];
            uint8_t uidLen = resp[5];
            if (uidLen > 10) uidLen = 10;
            if (6 + uidLen <= respLen) {
                memcpy(g_nfcxLastUid, &resp[6], uidLen);
                g_nfcxLastUidLen = uidLen;

                char uidHex[24];
                char atqaHex[8];
                char sakHex[4];
                char atsHex[130];
                atsHex[0] = '\0';

                nfcxBytesToHex(&resp[6], uidLen, uidHex);
                nfcxBytesToHex(atqa, 2, atqaHex);
                nfcxBytesToHex(&sak, 1, sakHex);

                int atsOff = 6 + uidLen;
                if (atsOff < respLen) {
                    int atsBytes = respLen - atsOff;
                    if (atsBytes > 60) atsBytes = 60;
                    nfcxBytesToHex(&resp[atsOff], atsBytes, atsHex);
                }

                uint16_t atqa16 = ((uint16_t)atqa[0] << 8) | atqa[1];
                char json[320];
                snprintf(
                    json,
                    sizeof(json),
                    "{\"uid\":\"%s\",\"uidLen\":%u,\"atqa\":\"%s\",\"sak\":\"%s\",\"ats\":\"%s\",\"type\":\"%s\"}",
                    uidHex,
                    (unsigned)uidLen,
                    atqaHex,
                    sakHex,
                    atsHex,
                    nfcxGuessTypeA(sak, atqa16)
                );
                return JS_NewString(ctx, json);
            }
        }
        if ((int)(millis() - start) >= timeoutMs) break;
        delay(10);
    }
    return JS_NewString(ctx, "");
}

JSValue native_nfcPollB(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int timeoutMs = 150;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeoutMs, argv[0]); }
    if (timeoutMs < 40) timeoutMs = 40;
    if (timeoutMs > 5000) timeoutMs = 5000;
    if (!nfcxEnsureReady()) return JS_NewString(ctx, "");

    uint8_t cmd[4] = {0x4A, 0x01, 0x03, 0x00}; // 106kbps Type B, AFI=0x00
    uint8_t resp[96];
    uint32_t start = millis();

    while (true) {
        uint8_t respLen = sizeof(resp);
        if (nfcxRawXchg(cmd, 4, resp, &respLen, 200) && respLen >= 14 && resp[0] >= 1) {
            char pupiHex[12];
            char appHex[12];
            char protoHex[10];
            char rawHex[196];
            nfcxBytesToHex(&resp[3], 4, pupiHex);
            nfcxBytesToHex(&resp[7], 4, appHex);
            nfcxBytesToHex(&resp[11], 3, protoHex);
            nfcxBytesToHex(resp, respLen, rawHex);

            char json[360];
            snprintf(
                json,
                sizeof(json),
                "{\"pupi\":\"%s\",\"appData\":\"%s\",\"protoInfo\":\"%s\",\"hex\":\"%s\"}",
                pupiHex,
                appHex,
                protoHex,
                rawHex
            );
            return JS_NewString(ctx, json);
        }
        if ((int)(millis() - start) >= timeoutMs) break;
        delay(10);
    }
    return JS_NewString(ctx, "");
}

JSValue native_nfcPollFelica(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    uint8_t sysCode[2] = {0xFF, 0xFF};
    int timeoutMs = 150;

    if (argc > 0 && JS_IsString(ctx, argv[0])) {
        JSCStringBuf buf;
        const char *s = JS_ToCString(ctx, argv[0], &buf);
        uint8_t parsed[2];
        if (s && nfcxHexToBytes(s, parsed, 2) == 2) {
            sysCode[0] = parsed[0];
            sysCode[1] = parsed[1];
        }
    }
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) { JS_ToInt32(ctx, &timeoutMs, argv[1]); }
    if (timeoutMs < 40) timeoutMs = 40;
    if (timeoutMs > 5000) timeoutMs = 5000;
    if (!nfcxEnsureReady()) return JS_NewString(ctx, "");

    // InListPassiveTarget 212kbps FeliCa + Polling cmd (0x00, sysH, sysL, reqSys=0x01, slot=0x00)
    uint8_t cmd[8] = {0x4A, 0x01, 0x01, 0x00, sysCode[0], sysCode[1], 0x01, 0x00};
    uint8_t resp[48];
    uint32_t start = millis();

    while (true) {
        uint8_t respLen = sizeof(resp);
        if (nfcxRawXchg(cmd, 8, resp, &respLen, 200) && respLen >= 20 && resp[0] >= 1) {
            char idmHex[20];
            char pmmHex[20];
            char sysHex[8];
            nfcxBytesToHex(&resp[4], 8, idmHex);
            nfcxBytesToHex(&resp[12], 8, pmmHex);
            if (respLen >= 22) {
                nfcxBytesToHex(&resp[20], 2, sysHex);
            } else {
                sysHex[0] = '\0';
            }

            char json[160];
            snprintf(
                json,
                sizeof(json),
                "{\"idm\":\"%s\",\"pmm\":\"%s\",\"sys\":\"%s\"}",
                idmHex,
                pmmHex,
                sysHex
            );
            return JS_NewString(ctx, json);
        }
        if ((int)(millis() - start) >= timeoutMs) break;
        delay(10);
    }
    return JS_NewString(ctx, "");
}

JSValue native_nfcApdu(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0])) {
        return JS_NewString(ctx, "{\"ok\":0,\"status\":-1,\"len\":0,\"hex\":\"\",\"sw\":\"\"}");
    }
    if (!nfcxEnsureReady()) {
        return JS_NewString(ctx, "{\"ok\":0,\"status\":-2,\"len\":0,\"hex\":\"\",\"sw\":\"\"}");
    }

    JSCStringBuf buf;
    const char *apduStr = JS_ToCString(ctx, argv[0], &buf);
    uint8_t cmd[104];
    cmd[0] = 0x40; // InDataExchange
    cmd[1] = 0x01; // Tg = 1
    int apduLen = nfcxHexToBytes(apduStr, &cmd[2], 100);
    if (apduLen <= 0) {
        return JS_NewString(ctx, "{\"ok\":0,\"status\":-3,\"len\":0,\"hex\":\"\",\"sw\":\"\"}");
    }

    uint8_t resp[112];
    uint8_t respLen = sizeof(resp);
    if (!nfcxRawXchg(cmd, (uint8_t)(2 + apduLen), resp, &respLen, 1000) || respLen < 1) {
        return JS_NewString(ctx, "{\"ok\":0,\"status\":-4,\"len\":0,\"hex\":\"\",\"sw\":\"\"}");
    }

    uint8_t st = resp[0] & 0x3F;
    if (st != 0) {
        char jsonErr[96];
        snprintf(jsonErr, sizeof(jsonErr), "{\"ok\":0,\"status\":%u,\"len\":0,\"hex\":\"\",\"sw\":\"\"}", (unsigned)st);
        return JS_NewString(ctx, jsonErr);
    }

    int dataLen = (int)respLen - 1;
    if (dataLen > 108) dataLen = 108;
    char dataHex[224];
    char swHex[8];
    nfcxBytesToHex(&resp[1], dataLen, dataHex);
    if (dataLen >= 2) {
        nfcxBytesToHex(&resp[1 + dataLen - 2], 2, swHex);
    } else {
        swHex[0] = '\0';
    }

    char json[320];
    snprintf(
        json,
        sizeof(json),
        "{\"ok\":1,\"status\":0,\"len\":%d,\"hex\":\"%s\",\"sw\":\"%s\"}",
        dataLen,
        dataHex,
        swHex
    );
    return JS_NewString(ctx, json);
}

JSValue native_nfcMfcAuth(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 3 || !JS_IsNumber(ctx, argv[0]) || !JS_IsNumber(ctx, argv[1]) || !JS_IsString(ctx, argv[2])) {
        return JS_NewBool(false);
    }
    if (!nfcxEnsureReady()) return JS_NewBool(false);

    int block = 0;
    int keyType = 0;
    JS_ToInt32(ctx, &block, argv[0]);
    JS_ToInt32(ctx, &keyType, argv[1]);
    if (block < 0 || block > 255) return JS_NewBool(false);

    JSCStringBuf keyBuf;
    const char *keyStr = JS_ToCString(ctx, argv[2], &keyBuf);
    uint8_t key[6];
    if (nfcxHexToBytes(keyStr, key, 6) != 6) return JS_NewBool(false);

    uint8_t uid4[4];
    if (argc >= 4 && JS_IsString(ctx, argv[3])) {
        JSCStringBuf uidBuf;
        const char *uidStr = JS_ToCString(ctx, argv[3], &uidBuf);
        uint8_t uidTmp[10];
        int ulen = nfcxHexToBytes(uidStr, uidTmp, 10);
        if (ulen >= 4) {
            memcpy(uid4, &uidTmp[ulen - 4], 4);
        } else if (g_nfcxLastUidLen >= 4) {
            memcpy(uid4, &g_nfcxLastUid[g_nfcxLastUidLen - 4], 4);
        } else {
            return JS_NewBool(false);
        }
    } else if (g_nfcxLastUidLen >= 4) {
        memcpy(uid4, &g_nfcxLastUid[g_nfcxLastUidLen - 4], 4);
    } else {
        return JS_NewBool(false);
    }

    uint8_t cmd[14];
    cmd[0] = 0x40; // InDataExchange
    cmd[1] = 0x01; // Tg = 1
    cmd[2] = keyType ? 0x61 : 0x60; // Key B / Key A
    cmd[3] = (uint8_t)block;
    memcpy(&cmd[4], key, 6);
    memcpy(&cmd[10], uid4, 4);

    uint8_t resp[16];
    uint8_t respLen = sizeof(resp);
    bool ok = nfcxRawXchg(cmd, 14, resp, &respLen, 300) && respLen >= 1 && ((resp[0] & 0x3F) == 0);
    return JS_NewBool(ok);
}

JSValue native_nfcMfcRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsNumber(ctx, argv[0])) {
        return JS_NewString(ctx, "{\"ok\":0,\"block\":-1,\"hex\":\"\"}");
    }
    int block = 0;
    JS_ToInt32(ctx, &block, argv[0]);
    if (block < 0 || block > 255 || !nfcxEnsureReady()) {
        return JS_NewString(ctx, "{\"ok\":0,\"block\":-1,\"hex\":\"\"}");
    }

    uint8_t cmd[4] = {0x40, 0x01, 0x30, (uint8_t)block};
    uint8_t resp[24];
    uint8_t respLen = sizeof(resp);
    char json[96];

    if (!nfcxRawXchg(cmd, 4, resp, &respLen, 300) || respLen < 17 || ((resp[0] & 0x3F) != 0)) {
        snprintf(json, sizeof(json), "{\"ok\":0,\"block\":%d,\"hex\":\"\"}", block);
        return JS_NewString(ctx, json);
    }

    char hex[36];
    nfcxBytesToHex(&resp[1], 16, hex);
    snprintf(json, sizeof(json), "{\"ok\":1,\"block\":%d,\"hex\":\"%s\"}", block, hex);
    return JS_NewString(ctx, json);
}

JSValue native_nfcMfcWrite(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 2 || !JS_IsNumber(ctx, argv[0]) || !JS_IsString(ctx, argv[1])) {
        return JS_NewBool(false);
    }
    int block = 0;
    JS_ToInt32(ctx, &block, argv[0]);
    if (block < 0 || block > 255 || !nfcxEnsureReady()) return JS_NewBool(false);

    JSCStringBuf buf;
    const char *hexStr = JS_ToCString(ctx, argv[1], &buf);
    uint8_t cmd[20];
    cmd[0] = 0x40;
    cmd[1] = 0x01;
    cmd[2] = 0xA0; // Mifare Write 16 bytes
    cmd[3] = (uint8_t)block;
    if (nfcxHexToBytes(hexStr, &cmd[4], 16) != 16) return JS_NewBool(false);

    uint8_t resp[16];
    uint8_t respLen = sizeof(resp);
    bool ok = nfcxRawXchg(cmd, 20, resp, &respLen, 400) && respLen >= 1 && ((resp[0] & 0x3F) == 0);
    return JS_NewBool(ok);
}

JSValue native_nfcNtagRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsNumber(ctx, argv[0])) {
        return JS_NewString(ctx, "{\"ok\":0,\"page\":-1,\"hex\":\"\",\"hex16\":\"\"}");
    }
    int page = 0;
    JS_ToInt32(ctx, &page, argv[0]);
    if (page < 0 || page > 255 || !nfcxEnsureReady()) {
        return JS_NewString(ctx, "{\"ok\":0,\"page\":-1,\"hex\":\"\",\"hex16\":\"\"}");
    }

    uint8_t cmd[4] = {0x40, 0x01, 0x30, (uint8_t)page};
    uint8_t resp[24];
    uint8_t respLen = sizeof(resp);
    char json[128];

    if (!nfcxRawXchg(cmd, 4, resp, &respLen, 300) || respLen < 5 || ((resp[0] & 0x3F) != 0)) {
        snprintf(json, sizeof(json), "{\"ok\":0,\"page\":%d,\"hex\":\"\",\"hex16\":\"\"}", page);
        return JS_NewString(ctx, json);
    }

    char hex4[12];
    char hex16[36];
    nfcxBytesToHex(&resp[1], 4, hex4);
    int n16 = (respLen >= 17) ? 16 : (respLen - 1);
    nfcxBytesToHex(&resp[1], n16, hex16);
    snprintf(json, sizeof(json), "{\"ok\":1,\"page\":%d,\"hex\":\"%s\",\"hex16\":\"%s\"}", page, hex4, hex16);
    return JS_NewString(ctx, json);
}

JSValue native_nfcNtagWrite(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 2 || !JS_IsNumber(ctx, argv[0]) || !JS_IsString(ctx, argv[1])) {
        return JS_NewBool(false);
    }
    int page = 0;
    JS_ToInt32(ctx, &page, argv[0]);
    if (page < 0 || page > 255 || !nfcxEnsureReady()) return JS_NewBool(false);

    JSCStringBuf buf;
    const char *hexStr = JS_ToCString(ctx, argv[1], &buf);
    uint8_t cmd[8];
    cmd[0] = 0x40;
    cmd[1] = 0x01;
    cmd[2] = 0xA2; // NTAG / Ultralight 4-byte Write
    cmd[3] = (uint8_t)page;
    if (nfcxHexToBytes(hexStr, &cmd[4], 4) != 4) return JS_NewBool(false);

    uint8_t resp[16];
    uint8_t respLen = sizeof(resp);
    bool ok = nfcxRawXchg(cmd, 8, resp, &respLen, 350) && respLen >= 1 && ((resp[0] & 0x3F) == 0);
    return JS_NewBool(ok);
}

JSValue native_nfcTargetInit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int timeoutMs = 2500;
    uint8_t uid3[3] = {0x12, 0x34, 0x56};

    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeoutMs, argv[0]); }
    if (timeoutMs < 100) timeoutMs = 100;
    if (timeoutMs > 15000) timeoutMs = 15000;

    if (argc > 1 && JS_IsString(ctx, argv[1])) {
        JSCStringBuf buf;
        const char *s = JS_ToCString(ctx, argv[1], &buf);
        uint8_t parsed[3];
        if (s && nfcxHexToBytes(s, parsed, 3) == 3) { memcpy(uid3, parsed, 3); }
    }
    if (!nfcxEnsureReady()) return JS_NewString(ctx, "{\"ok\":0,\"mode\":0,\"hex\":\"\"}");

    // TgInitAsTarget (0x8C): PassiveOnly + PICCOnly (ISO 14443-4 SAK=0x20, UID=08+uid3)
    uint8_t cmd[38] = {
        0x8C, 0x05,
        0x04, 0x00, uid3[0], uid3[1], uid3[2], 0x20,
        0x01, 0xFE, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7,
        0xFF, 0xFF,
        0xAA, 0x99, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
        0x00, 0x00
    };

    uint8_t resp[96];
    uint8_t respLen = sizeof(resp);
    if (!nfcxRawXchg(cmd, 38, resp, &respLen, (uint16_t)timeoutMs) || respLen < 1) {
        return JS_NewString(ctx, "{\"ok\":0,\"mode\":0,\"hex\":\"\"}");
    }

    char hex[196];
    int n = (respLen > 1) ? (respLen - 1) : 0;
    nfcxBytesToHex(&resp[1], n, hex);
    char json[260];
    snprintf(json, sizeof(json), "{\"ok\":1,\"mode\":%u,\"hex\":\"%s\"}", (unsigned)resp[0], hex);
    return JS_NewString(ctx, json);
}

JSValue native_nfcTargetGet(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    int timeoutMs = 1000;
    if (argc > 0 && JS_IsNumber(ctx, argv[0])) { JS_ToInt32(ctx, &timeoutMs, argv[0]); }
    if (timeoutMs < 50) timeoutMs = 50;
    if (timeoutMs > 10000) timeoutMs = 10000;
    if (!nfcxEnsureReady()) {
        return JS_NewString(ctx, "{\"ok\":0,\"status\":-1,\"len\":0,\"hex\":\"\"}");
    }

    uint8_t cmd[1] = {0x86}; // TgGetData
    uint8_t resp[112];
    uint8_t respLen = sizeof(resp);
    if (!nfcxRawXchg(cmd, 1, resp, &respLen, (uint16_t)timeoutMs) || respLen < 1) {
        return JS_NewString(ctx, "{\"ok\":0,\"status\":-2,\"len\":0,\"hex\":\"\"}");
    }

    uint8_t st = resp[0] & 0x3F;
    if (st != 0) {
        char jsonErr[80];
        snprintf(jsonErr, sizeof(jsonErr), "{\"ok\":0,\"status\":%u,\"len\":0,\"hex\":\"\"}", (unsigned)st);
        return JS_NewString(ctx, jsonErr);
    }

    int dataLen = (int)respLen - 1;
    char hex[224];
    nfcxBytesToHex(&resp[1], dataLen, hex);
    char json[300];
    snprintf(json, sizeof(json), "{\"ok\":1,\"status\":0,\"len\":%d,\"hex\":\"%s\"}", dataLen, hex);
    return JS_NewString(ctx, json);
}

JSValue native_nfcTargetSet(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0])) return JS_NewBool(false);
    if (!nfcxEnsureReady()) return JS_NewBool(false);

    JSCStringBuf buf;
    const char *hexStr = JS_ToCString(ctx, argv[0], &buf);
    uint8_t cmd[104];
    cmd[0] = 0x8E; // TgSetData
    int dataLen = nfcxHexToBytes(hexStr, &cmd[1], 100);
    if (dataLen <= 0) return JS_NewBool(false);

    uint8_t resp[16];
    uint8_t respLen = sizeof(resp);
    bool ok = nfcxRawXchg(cmd, (uint8_t)(1 + dataLen), resp, &respLen, 1000) && respLen >= 1 &&
              ((resp[0] & 0x3F) == 0);
    return JS_NewBool(ok);
}

JSValue native_nfcRawCmd(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv) {
    if (argc < 1 || !JS_IsString(ctx, argv[0])) {
        return JS_NewString(ctx, "{\"ok\":0,\"cmd\":0,\"len\":0,\"hex\":\"\"}");
    }
    int timeoutMs = 300;
    if (argc > 1 && JS_IsNumber(ctx, argv[1])) { JS_ToInt32(ctx, &timeoutMs, argv[1]); }
    if (timeoutMs < 40) timeoutMs = 40;
    if (timeoutMs > 10000) timeoutMs = 10000;
    if (!nfcxEnsureReady()) {
        return JS_NewString(ctx, "{\"ok\":0,\"cmd\":0,\"len\":0,\"hex\":\"\"}");
    }

    JSCStringBuf buf;
    const char *cmdStr = JS_ToCString(ctx, argv[0], &buf);
    uint8_t cmd[104];
    int cmdLen = nfcxHexToBytes(cmdStr, cmd, 100);
    if (cmdLen <= 0) {
        return JS_NewString(ctx, "{\"ok\":0,\"cmd\":0,\"len\":0,\"hex\":\"\"}");
    }

    uint8_t resp[112];
    uint8_t respLen = sizeof(resp);
    if (!nfcxRawXchg(cmd, (uint8_t)cmdLen, resp, &respLen, (uint16_t)timeoutMs)) {
        char jsonErr[80];
        snprintf(jsonErr, sizeof(jsonErr), "{\"ok\":0,\"cmd\":%u,\"len\":0,\"hex\":\"\"}", (unsigned)cmd[0]);
        return JS_NewString(ctx, jsonErr);
    }

    char hex[224];
    nfcxBytesToHex(resp, respLen, hex);
    char json[300];
    snprintf(
        json,
        sizeof(json),
        "{\"ok\":1,\"cmd\":%u,\"len\":%u,\"hex\":\"%s\"}",
        (unsigned)cmd[0],
        (unsigned)respLen,
        hex
    );
    return JS_NewString(ctx, json);
}

#endif
