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
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <vector>

#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "core/mods/modules/dsmod_module_sdk.h"

// stb_image implementation is enabled here; ut_gm.h includes stb_image.h.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO

#include "ut_gm.h"
#include "ut_scan.h"

using namespace dsmod_sdk::int_types;

namespace {

constexpr u64 kTitleId = 0x010080B00AD66000ULL;
constexpr u64 kStrikesMax = 90;  // ~1.5 s of mismatches before the stats are considered lost
constexpr u64 kRescanWait = 120; // ~2 s between full heap passes while nothing is found
constexpr int kMenuInteract = 5; // hypothesis, see header
constexpr int kMenunoStat = 2;   // hypothesis: menuno 0 main, 1 ITEM, 2 STAT, 3 CELL

// ---- what the bottom screen shows (pure functions, checked by tests/ut_test.cpp) ----------------------------
// Text is drawn by the module into fixed-size images (see ut_gm.h TextImage), so the manifest rect of each text
// field is its canvas and nothing is ever stretched or left to the host's font.
std::string HexOf(const std::string& t) {
    static const char* d = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : t) o += d[c >> 4], o += d[c & 15];
    return o;
}
std::string TextKey(int scale, int w, int h, const std::string& text) {
    return "module:ut:text:fnt_main:" + std::to_string(scale) + ":" + std::to_string(w) + "x" + std::to_string(h) + ":" + HexOf(text);
}
// Who walks on the lower screen: LV 1-9 Frisk walking, LV 10-18 Frisk standing, LV 19-20 Chara.
// (The request names LV 10 twice; LV 10 is taken as the start of "standing".) The canvas is 180x270 = 20x30 at x9.
constexpr int kCharW = 180, kCharH = 270, kCharScale = 9, kWalkTicks = 10;
std::string CharKey(int lv, u64 ticks) {
    const char* spr = lv >= 19 ? "spr_charad" : "spr_maincharad";
    const u64 frame = lv >= 1 && lv <= 9 ? (ticks / kWalkTicks) % 4 : 0;
    return std::string("module:ut:spr:") + spr + ":" + std::to_string(frame) + ":" + std::to_string(kCharScale) + ":" +
           std::to_string(kCharW) + "x" + std::to_string(kCharH);
}
// Experience still missing for the next LV (0 at LV 20).
long NextXp(int lv, long xp) {
    return lv >= 20 ? 0 : std::max(0L, long(ut::XpFloor(lv + 1)) - xp);
}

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
        {   // module-drawn text (name 4x, the rest 3x) and the character; empty while there is no game state
            const auto t = [&](const char* k, int scale, int w, const std::string& text) {
                h->publish_text(h->userdata, k, has ? TextKey(scale, w, scale * 32, text).c_str() : "");
            };
            const int lv = int(stats.lv);
            t("ut_t_name", 4, 440, name);
            t("ut_t_lv", 3, 240, std::to_string(lv));
            t("ut_t_hp", 3, 280, std::to_string(int(stats.hp)) + "/" + std::to_string(int(stats.maxhp)));
            t("ut_t_gold", 3, 240, std::to_string(int(stats.gold)));
            t("ut_t_s0", 3, 460, "AT " + std::to_string(int(stats.at)));
            t("ut_t_s1", 3, 460, "DF " + std::to_string(int(stats.df)));
            t("ut_t_s2", 3, 460, "EXP " + std::to_string(int(stats.xp)));
            t("ut_t_s3", 3, 460, "NEXT " + std::to_string(NextXp(lv, long(stats.xp))));
            t("ut_t_s4", 3, 460, "KILLS " + std::to_string(int(stats.kills)));
            h->publish_text(h->userdata, "ut_char_img", has ? CharKey(lv, ticks).c_str() : "");
            // main menu open on STAT (HYPOTHESIS: global.menuno == 2; ut_status prints menuno to confirm)
            const bool stat_page = has && int(interact) == kMenuInteract && int(menuno) == kMenunoStat;
            i("ut_panel_stat", stat_page ? 1 : 0);
            i("ut_panel_char", has && !stat_page ? 1 : 0);
            std::string st = status;
            for (char& c : st) c = char(std::toupper(static_cast<unsigned char>(c)));
            h->publish_text(h->userdata, "ut_t_status", TextKey(1, 560, 32, st).c_str());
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
            int cw = 0, ch = 0;
            if (parts.size() > 4 && std::sscanf(parts[4].c_str(), "%dx%d", &cw, &ch) == 2) { // fixed canvas, bottom-centre
                if (!gm.SpriteOnCanvas(parts[1], size_t(std::max(0L, num(2, 0))), int(std::max(1L, num(3, 1))), cw, ch, px)) return false;
                w = cw, ht = ch;
            } else if (!gm.SpriteFrame(parts[1], size_t(std::max(0L, num(2, 0))), int(std::max(1L, num(3, 1))), w, ht, px)) {
                return false;
            }
        } else if (parts[0] == "text") { // text:<font>:<scale>:<W>x<H>:<hex of the ASCII text>
            int cw = 0, ch = 0;
            if (parts.size() != 5 || std::sscanf(parts[3].c_str(), "%dx%d", &cw, &ch) != 2) return false;
            std::string text;
            for (size_t i = 0; i + 1 < parts[4].size(); i += 2) {
                char b[3] = {parts[4][i], parts[4][i + 1], 0};
                text += char(std::strtol(b, nullptr, 16));
            }
            if (!gm.TextImage(parts[1], int(std::max(1L, num(2, 1))), cw, ch, text, px)) return false;
            w = cw, ht = ch;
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
