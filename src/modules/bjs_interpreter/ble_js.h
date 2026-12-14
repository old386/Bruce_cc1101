#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#ifndef __BLE_JS_H__
#define __BLE_JS_H__

#include "helpers_js.h"

extern "C" {
JSValue native_bleScan(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleAdvertise(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleStopAdvertise(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleScanStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleScanStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleScanRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleScanStats(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleSetTargetMac(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleHunterRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleAdvertiseRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattConnect(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattDisconnect(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattDiscover(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattWrite(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattSubscribe(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattUnsubscribe(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleGattNotifyRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleHidStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleHidStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleHidKey(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleHidMedia(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleHidStatus(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleSrvStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleSrvSet(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleSrvReadEvent(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_bleSrvStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
}

#endif
#endif
