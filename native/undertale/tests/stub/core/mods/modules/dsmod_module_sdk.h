// TEST STUB. NOT the real SDK.
#pragma once
#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
namespace dsmod_sdk {
namespace int_types { using u8=uint8_t; using u16=uint16_t; using u32=uint32_t; using u64=uint64_t; using s8=int8_t; using s16=int16_t; using s32=int32_t; using s64=int64_t; }
inline bool HostAbiMatches(const EdenDsmodHostApi*) { return true; }
}
#define DSMOD_SDK_EXPORT_MODULE(x) extern "C" const EdenDsmodModuleApi* eden_dsmod_get_module() { return &x; }
#define DSMOD_SDK_EXPORT_EXTENSIONS(x) extern "C" const EdenDsmodModuleExtensions* eden_dsmod_get_extensions() { return &x; }
#define DSMOD_SDK_EXPORT_FONT_EXTENSIONS(x) extern "C" const EdenDsmodFontExtensions* eden_dsmod_get_font_extensions() { return &x; }
