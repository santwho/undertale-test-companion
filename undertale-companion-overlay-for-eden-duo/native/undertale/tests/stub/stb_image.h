// TEST SHIM with the two stb_image functions the module uses, on top of libpng.
#pragma once
#include <png.h>
#include <cstdlib>
#include <cstring>
#ifdef STB_IMAGE_IMPLEMENTATION
extern "C" unsigned char* stbi_load_from_memory(const unsigned char* b, int len, int* x, int* y, int* comp, int req) {
    png_image im; std::memset(&im, 0, sizeof im); im.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&im, b, size_t(len))) return nullptr;
    im.format = PNG_FORMAT_RGBA;
    unsigned char* out = (unsigned char*)std::malloc(PNG_IMAGE_SIZE(im));
    if (!png_image_finish_read(&im, nullptr, out, 0, nullptr)) { std::free(out); return nullptr; }
    *x = int(im.width); *y = int(im.height); *comp = 4; (void)req; return out;
}
extern "C" void stbi_image_free(void* p) { std::free(p); }
#else
extern "C" unsigned char* stbi_load_from_memory(const unsigned char*, int, int*, int*, int*, int);
extern "C" void stbi_image_free(void*);
#endif
