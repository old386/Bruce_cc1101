#if !defined(LITE_VERSION) && !defined(DISABLE_INTERPRETER)
#ifndef __IR_JS_H__
#define __IR_JS_H__

#include "helpers_js.h"

extern "C" {
JSValue native_irTransmitFile(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irTransmit(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irReadRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);

// Extensão Super Fork v3 (IR RAM / Pronto / RX não-bloqueante / IRac / Info)
JSValue native_irTransmitRaw(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irSendPronto(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irRxStart(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irRxRead(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irRxStop(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irSendAc(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
JSValue native_irInfo(JSContext *ctx, JSValue *this_val, int argc, JSValue *argv);
}

#endif
#endif
