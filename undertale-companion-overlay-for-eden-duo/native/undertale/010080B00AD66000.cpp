// SPDX-License-Identifier: GPL-3.0-or-later
// Undertale (Nintendo Switch, title 010080B00AD66000, build 4FCC0B0A5B4C63F5): dual-screen companion.
//
// Modelled on the VAllhalla module (VA-11 Hall-A, also GameMaker). Read-only: it never writes to the game.
//   * finds the game's `global.*` array in the heap (ut_scan.h) and publishes the player's stats;
//   * serves the game's own sprites and font atlas, decoded at runtime from romfs:/game.win (ut_gm.h),
//     so the package carries none of the game's art.
//
// Outputs (published every sample):
//   ut_found      1 once the stats were found in memory
//   ut_name       the player's name (global.charname)
//   ut_lv ut_hp ut_maxhp ut_xp ut_gold ut_kills ut_at ut_df
//   ut_interact ut_menuno ut_inbattle   raw globals (-1 when not readable)
//   ut_menu_open  1 while the pause menu is up (HYPOTHESIS: global.interact == 5; verify with ut_status)
//   ut_menu_cursor the main menu's highlighted row (best effort, global.menucoord[0]; 0 if unreadable)
//   ut_cur0..ut_cur4 1 on the row the heart is on while the menu is open (ITEM STAT CELL MAP SETTINGS)
//   ut_area ut_sub the location boxes (empty until room detection is added)
//   ut_status     one line of diagnostics to show on screen while testing
// Images:  module:ut:spr:<sprite>[:<frame>[:<scale>]]    module:ut:atlas:<font>[:<scale>]
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <vector>

#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "core/mods/modules/dsmod_module_sdk.h"

// stb_image's implementation, once (ut_gm.h only needs its declarations)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#include "ut_gm.h"
#include "ut_scan.h"

using namespace dsmod_sdk::int_types;

namespace {

constexpr u64 kTitleId = 0x010080B00AD66000ULL;
constexpr u64 kStrikesMax = 90;  // ~1.5 s of mismatches before the stats are considered lost
constexpr u64 kRescanWait = 120; // ~2 s between full heap passes while nothing is found
constexpr int kMenuInteract = 5; // hypothesis, see header

struct Module {
    EdenDsmodHostApi host{};
    ut::Finder finder;
    ut::GameWin gm;
    std::mutex gm_mutex;

    u64 ticks = 0, wait = 0, strikes = 0;
    bool has = false;
    ut::Stats stats;
    std::string name;
    double interact = -1, menuno = -1, inbattle = -1, cursor = 0;
    std::string arr_raw;
    int last_menu_open = -1;
    std::string status = "starting";

    const u8* Peek(u64 a, size_t n) const {
        return host.get_read_pointer ? host.get_read_pointer(host.userdata, a, n) : nullptr;
    }
    void Log(const std::string& s) const {
        if (!host.log) return;
        char b[32];
        std::snprintf(b, sizeof b, "UT t%llu ", (unsigned long long)ticks);
        host.log(host.userdata, EDEN_DSMOD_LOG_INFO, (b + s).c_str());
    }
    ut::PeekFn Reader() const {
        return [this](u64 a, size_t n) { return Peek(a, n); };
    }

    void Tick() {
        ++ticks;
        const ut::PeekFn peek = Reader();
        if (!finder.Found()) {
            has = false;
            if (!finder.Scanning()) {
                if (wait > 0) {
                    --wait;
                } else {
                    const u64 hb = host.get_heap_begin ? host.get_heap_begin(host.userdata) : 0;
                    const u64 he = host.get_heap_end ? host.get_heap_end(host.userdata) : 0;
                    finder.Start(hb, he);
                    if (!finder.Scanning()) wait = kRescanWait;
                }
            } else if (finder.Step(peek)) {
                strikes = 0;
                Log("stats found at " + Hex(finder.Base()));
            }
            if (!finder.Found() && !finder.Scanning() && wait == 0) wait = kRescanWait;
            char b[96];
            std::snprintf(b, sizeof b, "searching pass %d cand %llu", finder.Passes(), (unsigned long long)finder.Candidates());
            status = b;
            return;
        }
        ut::Stats s;
        if (!ut::Validate(peek, finder.Base(), &s)) {
            if (++strikes >= kStrikesMax) {
                Log("stats lost");
                finder.Drop();
                has = false;
                wait = 0;
                status = "lost, searching";
            }
            return; // keep the last good values for a moment
        }
        strikes = 0;
        has = true;
        stats = s;
        name = ut::ReadText(peek, finder.Base(), ut::var::kCharname);
        auto real = [&](int id, double& out) {
            double d;
            out = ut::ReadReal(peek, finder.Base(), id, d) ? d : -1;
        };
        real(ut::var::kInteract, interact);
        real(ut::var::kMenuno, menuno);
        real(ut::var::kInbattle, inbattle);
        double c = 0;
        std::string raw;
        cursor = ut::ReadArrayReal(peek, finder.Base(), ut::var::kMenucoord, 0, c, &raw) ? c : 0;
        arr_raw = raw;
        const int open = int(interact) == kMenuInteract ? 1 : 0;
        if (open != last_menu_open) {
            last_menu_open = open;
            Log("menu_open=" + std::to_string(open) + " interact=" + std::to_string(int(interact)) +
                " menuno=" + std::to_string(int(menuno)) + " cursor=" + std::to_string(int(cursor)) +
                " menucoord_hdr=" + arr_raw);
        }
        char b[120];
        std::snprintf(b, sizeof b, "ok int%d menu%d bat%d cur%d", int(interact), int(menuno), int(inbattle), int(cursor));
        status = b;
    }

    static std::string Hex(u64 v) {
        char b[24];
        std::snprintf(b, sizeof b, "0x%llx", (unsigned long long)v);
        return b;
    }

    void Sample(const EdenDsmodHostApi* h) const {
        const auto i = [&](const char* k, s64 v) { h->publish_i64(h->userdata, k, v); };
        i("ut_found", has ? 1 : 0);
        i("ut_lv", has ? s64(stats.lv) : 0);
        i("ut_hp", has ? s64(stats.hp) : 0);
        i("ut_maxhp", has ? s64(stats.maxhp) : 0);
        i("ut_xp", has ? s64(stats.xp) : 0);
        i("ut_gold", has ? s64(stats.gold) : 0);
        i("ut_kills", has ? s64(stats.kills) : 0);
        i("ut_at", has ? s64(stats.at) : 0);
        i("ut_df", has ? s64(stats.df) : 0);
        i("ut_interact", s64(interact));
        i("ut_menuno", s64(menuno));
        i("ut_inbattle", s64(inbattle));
        i("ut_menu_open", has && int(interact) == kMenuInteract ? 1 : 0);
        i("ut_menu_cursor", has ? s64(cursor) : 0);
        for (int r = 0; r < 5; ++r) { // one heart per row, shown by need_bind: layout stays in the manifest
            char k[16];
            std::snprintf(k, sizeof k, "ut_cur%d", r);
            i(k, has && int(interact) == kMenuInteract && int(cursor) == r ? 1 : 0);
        }
        h->publish_text(h->userdata, "ut_name", has ? name.c_str() : "");
        h->publish_text(h->userdata, "ut_area", "");
        h->publish_text(h->userdata, "ut_sub", "");
        h->publish_text(h->userdata, "ut_status", status.c_str());
    }

    bool OpenGame(const EdenDsmodHostApi* h) {
        if (gm.Ready()) return true;
        const EdenDsmodHostApi& hh = h ? *h : host;
        if (!hh.read_romfs) return false;
        const size_t total = hh.read_romfs(hh.userdata, "game.win", 0, nullptr, 0);
        if (total < 64) return false;
        const EdenDsmodHostApi copy = hh;
        return gm.Open(
            [copy](u64 off, void* dst, size_t n) { return copy.read_romfs(copy.userdata, "game.win", off, dst, n); }, total);
    }

    // module:ut:spr:<sprite>[:<frame>[:<scale>]]   module:ut:atlas:<font>[:<scale>]
    bool LoadImage(const EdenDsmodHostApi* h, const char* key, void* receiver, EdenDsmodImageSink sink) {
        std::string k = key ? key : "";
        if (k.rfind("module:", 0) == 0) k = k.substr(7);
        if (k.rfind("ut:", 0) != 0) return false;
        k = k.substr(3);
        std::vector<std::string> parts;
        for (size_t at = 0;;) {
            const size_t c = k.find(':', at);
            parts.push_back(k.substr(at, c == std::string::npos ? std::string::npos : c - at));
            if (c == std::string::npos) break;
            at = c + 1;
        }
        if (parts.size() < 2) return false;
        const auto num = [&](size_t i, long dflt) { return parts.size() > i ? std::strtol(parts[i].c_str(), nullptr, 10) : dflt; };
        std::scoped_lock lock{gm_mutex};
        if (!OpenGame(h)) return false;
        int w = 0, ht = 0;
        std::vector<u8> px;
        if (parts[0] == "spr") {
            if (!gm.SpriteFrame(parts[1], size_t(std::max(0L, num(2, 0))), int(std::max(1L, num(3, 1))), w, ht, px)) return false;
        } else if (parts[0] == "atlas") {
            if (!gm.FontAtlas(parts[1], int(std::max(1L, num(2, 1))), w, ht, px)) return false;
        } else {
            return false;
        }
        sink(receiver, u32(w), u32(ht), px.data(), px.size());
        return true;
    }
};

EdenDsmodBool SupportsBuild(const char*) {
    return EDEN_DSMOD_TRUE; // reads only and finds its data by signature; the package pins the build
}

void* Create(const EdenDsmodHostApi* host, const char*) {
    try {
        if (!dsmod_sdk::HostAbiMatches(host) || host->title_id != kTitleId) return nullptr;
        auto* m = new Module();
        m->host = *host;
        return m;
    } catch (...) {
        return nullptr;
    }
}

void Destroy(void* inst) {
    delete static_cast<Module*>(inst);
}

void Sample(void* inst, const EdenDsmodHostApi* host) {
    try {
        static_cast<Module*>(inst)->Sample(host);
    } catch (...) {
    }
}

void TickFn(void* inst, const EdenDsmodHostApi* host) {
    auto* m = static_cast<Module*>(inst);
    try {
        m->host = *host;
        m->Tick();
        m->Sample(host); // hit-testing happens right after tick(); keep the snapshot current
    } catch (...) {
        m->finder.Drop();
        m->has = false;
    }
}

void Configure(void*, const EdenDsmodHostExtensions*) {}

EdenDsmodBool OnAction(void*, const char*, int64_t) {
    return EDEN_DSMOD_FALSE; // read-only companion: no actions yet
}

EdenDsmodBool LoadImageFn(void* inst, const EdenDsmodHostApi* host, const char* key, void* receiver, EdenDsmodImageSink sink) {
    try {
        return static_cast<Module*>(inst)->LoadImage(host, key ? key : "", receiver, sink) ? EDEN_DSMOD_TRUE : EDEN_DSMOD_FALSE;
    } catch (...) {
        return EDEN_DSMOD_FALSE;
    }
}

// "VAFN" metrics (same container as VAllhalla's font): u16 line_height, u16 first_codepoint, u16 count,
// then count glyphs of u16 x, y, w, h, s16 bearing_x, bearing_y, u16 advance (little-endian).
EdenDsmodBool DecodeFont(void*, const uint8_t* bytes, size_t size, void* receiver, EdenDsmodFontSink sink) {
    if (!bytes || size < 10 || std::memcmp(bytes, "VAFN", 4) != 0) return EDEN_DSMOD_FALSE;
    u16 line, first, count;
    std::memcpy(&line, bytes + 4, 2);
    std::memcpy(&first, bytes + 6, 2);
    std::memcpy(&count, bytes + 8, 2);
    if (size < 10 + size_t(count) * 14 || line == 0) return EDEN_DSMOD_FALSE;
    std::vector<EdenDsmodFontGlyph> glyphs(count);
    for (u16 i = 0; i < count; ++i) {
        const u8* g = bytes + 10 + size_t(i) * 14;
        std::memcpy(&glyphs[i].x, g, 2);
        std::memcpy(&glyphs[i].y, g + 2, 2);
        std::memcpy(&glyphs[i].w, g + 4, 2);
        std::memcpy(&glyphs[i].h, g + 6, 2);
        std::memcpy(&glyphs[i].bearing_x, g + 8, 2);
        std::memcpy(&glyphs[i].bearing_y, g + 10, 2);
        std::memcpy(&glyphs[i].advance, g + 12, 2);
    }
    sink(receiver, line, first, glyphs.data(), count);
    return EDEN_DSMOD_TRUE;
}

const EdenDsmodFontExtensions kFontExtensions = {
    EDEN_DSMOD_FONT_EXT_VERSION, sizeof(EdenDsmodFontExtensions), EDEN_DSMOD_FONT_EXT_HASH, DecodeFont,
};

const EdenDsmodModuleApi kModule = {
    EDEN_DSMOD_MODULE_ABI_VERSION,
    sizeof(EdenDsmodModuleApi),
    0,
    EDEN_DSMOD_MODULE_ABI_HASH,
    kTitleId,
    "Undertale",
    EDEN_DSMOD_CAP_EXTENSIONS | EDEN_DSMOD_CAP_ROMFS_READ,
    SupportsBuild,
    Create,
    Destroy,
    Sample,
    TickFn,
};

const EdenDsmodModuleExtensions kExtensions = {
    EDEN_DSMOD_EXT_VERSION, sizeof(EdenDsmodModuleExtensions), EDEN_DSMOD_EXT_HASH, Configure, OnAction, LoadImageFn,
};

} // namespace

DSMOD_SDK_EXPORT_MODULE(kModule)
DSMOD_SDK_EXPORT_EXTENSIONS(kExtensions)
DSMOD_SDK_EXPORT_FONT_EXTENSIONS(kFontExtensions)
