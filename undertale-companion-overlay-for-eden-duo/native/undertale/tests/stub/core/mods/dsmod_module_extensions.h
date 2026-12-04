// TEST STUB. NOT the real SDK.
#pragma once
#include "core/mods/dsmod_module_abi.h"
#define EDEN_DSMOD_EXT_VERSION 1
#define EDEN_DSMOD_EXT_HASH 0
#define EDEN_DSMOD_FONT_EXT_VERSION 1
#define EDEN_DSMOD_FONT_EXT_HASH 0
struct EdenDsmodHostExtensions { void* userdata; };
typedef void (*EdenDsmodImageSink)(void*, uint32_t, uint32_t, const uint8_t*, size_t);
struct EdenDsmodFontGlyph { uint16_t x, y, w, h; int16_t bearing_x, bearing_y; uint16_t advance; };
typedef void (*EdenDsmodFontSink)(void*, uint16_t, uint16_t, const EdenDsmodFontGlyph*, size_t);
struct EdenDsmodModuleExtensions {
    uint32_t version; uint32_t size; uint32_t hash;
    void (*configure)(void*, const EdenDsmodHostExtensions*);
    EdenDsmodBool (*on_action)(void*, const char*, int64_t);
    EdenDsmodBool (*load_image)(void*, const EdenDsmodHostApi*, const char*, void*, EdenDsmodImageSink);
};
struct EdenDsmodFontExtensions {
    uint32_t version; uint32_t size; uint32_t hash;
    EdenDsmodBool (*decode_font)(void*, const uint8_t*, size_t, void*, EdenDsmodFontSink);
};
