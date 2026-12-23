#ifndef YUI_JS_COMPAT_H
#define YUI_JS_COMPAT_H

#include <stddef.h>
#include "mquickjs.h"

/* mquickjs provides these through mqjs_shim.c; upstream sources include the
 * declarations implicitly in non-strict builds.  Keep explicit prototypes
 * for C11/AArch64 builds. */
void JS_FreeValue(JSContext *ctx, JSValue val);
void JS_FreeCString(JSContext *ctx, JSCStringBuf *buf);
int JS_ToBool(JSContext *ctx, JSValue val);
JSValue JS_NewNumber(JSContext *ctx, double d);
int JS_IsObject(JSContext *ctx, JSValue v);

#endif
