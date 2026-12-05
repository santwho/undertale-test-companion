// Dumps module images for a list of keys (one per line on stdin) as <outdir>/<n>.rgba, printing "n w h".
// Used by compose_preview.py to draw the whole lower screen on a PC.   ut_render game.win outdir < keys.txt
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "core/mods/modules/dsmod_module_sdk.h"
extern "C" const EdenDsmodModuleApi* eden_dsmod_get_module();
extern "C" const EdenDsmodModuleExtensions* eden_dsmod_get_extensions();
static std::string g_win;
static size_t Romfs(void*, const char*, uint64_t off, void* dst, size_t n) {
    std::ifstream f(g_win, std::ios::binary);
    f.seekg(0, std::ios::end);
    const uint64_t size = uint64_t(f.tellg());
    if (!dst) return size_t(size);
    if (off >= size) return 0;
    f.seekg(std::streamoff(off));
    f.read(static_cast<char*>(dst), std::streamsize(std::min<uint64_t>(n, size - off)));
    return size_t(f.gcount());
}
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    g_win = argv[1];
    EdenDsmodHostApi h{};
    h.title_id = 0x010080B00AD66000ULL;
    h.read_romfs = Romfs;
    const auto* mod = eden_dsmod_get_module();
    const auto* ext = eden_dsmod_get_extensions();
    void* inst = mod->create(&h, "");
    struct Img { uint32_t w = 0, h = 0; std::vector<uint8_t> px; } img;
    auto sink = [](void* r, uint32_t w, uint32_t hh, const uint8_t* px, size_t n) {
        auto* i = static_cast<Img*>(r); i->w = w; i->h = hh; i->px.assign(px, px + n); };
    std::string key; int n = 0;
    while (std::getline(std::cin, key)) {
        img = Img{};
        const bool ok = ext->load_image(inst, &h, key.c_str(), &img, sink);
        if (ok) { std::ofstream(std::string(argv[2]) + "/" + std::to_string(n) + ".rgba", std::ios::binary).write((const char*)img.px.data(), std::streamsize(img.px.size())); }
        std::printf("%d %d %u %u\n", n++, ok ? 1 : 0, img.w, img.h);
    }
    mod->destroy(inst);
}
