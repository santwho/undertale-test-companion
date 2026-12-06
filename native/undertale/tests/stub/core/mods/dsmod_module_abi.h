// TEST STUB inferred from how VA-11's module uses the real header. NOT the real SDK.
#pragma once
#include <cstddef>
#include <cstdint>
typedef int EdenDsmodBool;
#define EDEN_DSMOD_TRUE 1
#define EDEN_DSMOD_FALSE 0
#define EDEN_DSMOD_LOG_INFO 1
#define EDEN_DSMOD_CAP_EXTENSIONS 1
#define EDEN_DSMOD_CAP_ROMFS_READ 2
#define EDEN_DSMOD_MODULE_ABI_VERSION 1
#define EDEN_DSMOD_MODULE_ABI_HASH 0
struct EdenDsmodHostApi {
    void* userdata;
    uint64_t title_id;
    uint64_t main_base;
    uint64_t main_size;
    const uint8_t* (*get_read_pointer)(void*, uint64_t, size_t);
    uint64_t (*get_heap_begin)(void*);
    uint64_t (*get_heap_end)(void*);
    size_t (*read_romfs)(void*, const char*, uint64_t, void*, size_t);
    void (*publish_i64)(void*, const char*, int64_t);
    void (*publish_text)(void*, const char*, const char*);
    void (*log)(void*, int, const char*);
    int64_t (*get_i64)(void*, const char*, int64_t);
};
struct EdenDsmodModuleApi {
    uint32_t version; uint32_t size; uint32_t flags; uint32_t hash; uint64_t title_id; const char* name; uint32_t caps;
    EdenDsmodBool (*supports_build)(const char*);
    void* (*create)(const EdenDsmodHostApi*, const char*);
    void (*destroy)(void*);
    void (*sample)(void*, const EdenDsmodHostApi*);
    void (*tick)(void*, const EdenDsmodHostApi*);
};
