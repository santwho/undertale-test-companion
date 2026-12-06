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
#include <map>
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
constexpr int kMenunoItem = 1, kMenunoStat = 2, kMenunoCell = 3; // hypothesis: menuno 0 main, 1 ITEM, 2 STAT, 3 CELL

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
    double weapon = 0, armor = 0, wstrength = 0, adef = 0, room_id = -1;
    int items[8] = {}, phones[8] = {};
    std::map<std::string, std::string> text; // the game's own text (item/phone/room names, menu layouts)
    std::vector<std::string> rooms;
    int text_state = 0;                      // 0 not yet, 1 loaded, 2 gave up
    u64 text_next = 0;
    int text_tries = 0;
    std::map<std::string, std::string> pub;  // image keys published every sample; rebuilt when an input changes
    std::string last_sig, loc_area, loc_sub;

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

    std::string Text(const std::string& key, const char* def) const {
        const auto it = text.find(key);
        return it == text.end() || it->second.empty() ? def : it->second;
    }
    // "\\[1]" "\\[2]" = arguments, "\\[C]" = character name, "\\[G]" = gold (the game's own placeholders)
    std::string Fmt(std::string f, const std::string& a1 = "", const std::string& a2 = "") const {
        const auto sub = [&](const char* tag, const std::string& v) {
            for (size_t at; (at = f.find(tag)) != std::string::npos;) f.replace(at, std::strlen(tag), v);
        };
        sub("\\[1]", a1);
        sub("\\[2]", a2);
        sub("\\[C]", name);
        sub("\\[G]", std::to_string(int(stats.gold)));
        return f;
    }
    std::string ItemName(int id) const { return id > 0 ? Text("item_name_" + std::to_string(id), "?") : std::string(); }

    void LoadTextOnce() {
        if (text_state != 0 || ticks < text_next) return;
        std::scoped_lock lock{gm_mutex};
        bool ok = OpenGame(nullptr);
        if (ok) ok = gm.LoadGameText({"stat_menu_", "item_name_", "phonename_", "roomname_"}, text) && gm.LoadRoomNames(rooms);
        if (ok) {
            text_state = 1;
            Log("game text: " + std::to_string(text.size()) + " entries, " + std::to_string(rooms.size()) + " rooms");
        } else if (++text_tries >= 5) {
            text_state = 2;
            Log("game text: gave up");
        } else {
            text_next = ticks + 300;
        }
    }
    // Largest glyph scale <= `want` at which `t` fits `width` px (needs game.win open; else `want`).
    int Fit(int want, int width, const std::string& t) {
        std::scoped_lock lock{gm_mutex};
        int sc = want;
        if (gm.Ready())
            while (sc > 1 && gm.TextWidth("fnt_main", sc, t) > width) --sc;
        return sc;
    }
    void Put(const char* k, int want, int w, const std::string& t) {
        pub[k] = t.empty() ? std::string() : TextKey(Fit(want, w, t), w, want * 32, t);
    }
    // Recomputes the text images when (and only when) one of their inputs changed.
    void Rebuild() {
        std::string sig = name + "|" + std::to_string(text_state);
        for (double v : {stats.lv, stats.hp, stats.maxhp, stats.xp, stats.gold, stats.at, stats.df, weapon, armor, wstrength, adef, room_id})
            sig += "," + std::to_string(long(v));
        for (int k = 0; k < 8; ++k) sig += "," + std::to_string(items[k]) + "/" + std::to_string(phones[k]);
        if (sig == last_sig) return;
        last_sig = sig;
        const std::string lv = std::to_string(int(stats.lv));
        Put("ut_t_name", 4, 440, name);
        Put("ut_t_lv", 3, 240, lv);
        Put("ut_t_hp", 3, 280, std::to_string(int(stats.hp)) + "/" + std::to_string(int(stats.maxhp)));
        Put("ut_t_gold", 3, 240, std::to_string(int(stats.gold)));
        // STAT page, as the game draws it (formats come from the game's text table)
        const auto n = [](double v) { return std::to_string(long(v)); };
        Put("ut_t_p0", 2, 500, Fmt(Text("stat_menu_name", "\"\\[C]\"")));
        Put("ut_t_p1", 2, 500, Fmt(Text("stat_menu_lv", "LV  \\[1]"), lv));
        Put("ut_t_p2", 2, 500, Fmt(Text("stat_menu_hp", "HP  \\[1] / \\[2]"), n(stats.hp), n(stats.maxhp)));
        Put("ut_t_p3", 2, 270, Fmt(Text("stat_menu_at", "AT  \\[1] (\\[2])"), n(stats.at), n(wstrength)));
        Put("ut_t_p3r", 2, 230, Fmt(Text("stat_menu_exp", "EXP: \\[1]"), n(stats.xp)));
        Put("ut_t_p4", 2, 270, Fmt(Text("stat_menu_df", "DF  \\[1] (\\[2])"), n(stats.df), n(adef)));
        Put("ut_t_p4r", 2, 230, Fmt(Text("stat_menu_next", "NEXT: \\[1]"), std::to_string(NextXp(int(stats.lv), long(stats.xp)))));
        Put("ut_t_p5", 2, 500, Fmt(Text("stat_menu_weapon", "WEAPON: \\[1]"), ItemName(int(weapon))));
        Put("ut_t_p6", 2, 500, Fmt(Text("stat_menu_armor", "ARMOR: \\[1]"), ItemName(int(armor))));
        Put("ut_t_p7", 2, 500, Fmt(Text("stat_menu_gold", "GOLD: \\[G]")));
        // ITEM and CELL lists (ids from global.item[] / global.phone[], names from the game's table)
        for (int k = 0; k < 8; ++k) {
            const std::string ik = "ut_t_i" + std::to_string(k), ck = "ut_t_c" + std::to_string(k);
            Put(ik.c_str(), 2, 500, items[k] > 0 ? "* " + ItemName(items[k]) : std::string());
            Put(ck.c_str(), 2, 500, phones[k] > 0 ? "* " + Text("phonename_" + std::to_string(phones[k]), "?") : std::string());
        }
        // where you are: "Ruins - Mouse Hole" -> area "Ruins", place "Mouse Hole" (room_<x> -> roomname_<x>)
        loc_area.clear();
        loc_sub.clear();
        const long r = long(room_id);
        if (r >= 0 && size_t(r) < rooms.size() && rooms[size_t(r)].rfind("room_", 0) == 0) {
            const std::string full = Text("roomname_" + rooms[size_t(r)].substr(5), "");
            const size_t dash = full.find(" - ");
            loc_area = dash == std::string::npos ? full : full.substr(0, dash);
            loc_sub = dash == std::string::npos ? std::string() : full.substr(dash + 3);
        }
        Put("ut_t_area", 4, 480, loc_area.empty() ? std::string() : "* " + loc_area);
        Put("ut_t_sub", 3, 500, loc_sub.empty() ? std::string() : "- " + loc_sub);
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
                    std::vector<ut::Region> regions{{hb, he}};
                    if (host.main_base && host.main_size) regions.push_back({host.main_base, host.main_base + host.main_size});
                    finder.Start(regions);
                    if (!finder.Scanning()) wait = kRescanWait;
                }
            } else if (finder.Step(peek)) {
                strikes = 0;
                Log("stats found at " + Hex(finder.Base()) + " slot " + std::to_string(ut::g_slot) + (ut::g_loose ? " loose" : ""));
            } else if (!finder.Scanning()) {
                wait = kRescanWait; // a pass just ended without a result: rest, then scan again (the game may not have its
                                    // variables yet, e.g. on the title screen). v0.2/v0.3 re-armed this every tick and never rescanned.
            }
            const ut::ScanDiag& dg = finder.Diag();   // where a failing scan fails, readable on the lower screen
            char b[120];
            std::snprintf(b, sizeof b, "scan p%d %s %lluMB rd%llu%% lv%llu best%d@%d", dg.pass, dg.loose ? "loose" : "strict",
                          (unsigned long long)dg.mib, (unsigned long long)(dg.pages ? dg.readable * 100 / dg.pages : 0),
                          (unsigned long long)dg.lv_hits, dg.best_stage, dg.best_slot);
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
        real(ut::var::kWeapon, weapon);
        real(ut::var::kArmor, armor);
        real(ut::var::kWStrength, wstrength);
        real(ut::var::kADef, adef);
        real(ut::var::kCurrentRoom, room_id);
        for (int k = 0; k < 8; ++k) {
            double d = 0;
            items[k] = ut::ReadArrayReal(peek, finder.Base(), ut::var::kItem, k, d, nullptr, 999) ? int(d) : 0;
            phones[k] = ut::ReadArrayReal(peek, finder.Base(), ut::var::kPhone, k, d, nullptr, 999) ? int(d) : 0;
        }
        LoadTextOnce();
        Rebuild();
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
        std::snprintf(b, sizeof b, "ok int%d menu%d bat%d cur%d s%d%s", int(interact), int(menuno), int(inbattle), int(cursor),
                      int(ut::g_slot), ut::g_loose ? "L" : "");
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
        {   // everything the lower screen draws as text is an image key made in Rebuild(); empty without game state
            for (const auto& kv : pub) h->publish_text(h->userdata, kv.first.c_str(), has ? kv.second.c_str() : "");
            h->publish_text(h->userdata, "ut_char_img", has ? CharKey(int(stats.lv), ticks).c_str() : "");
            const bool open = has && int(interact) == kMenuInteract;
            i("ut_panel_item", open && int(menuno) == kMenunoItem ? 1 : 0);
            i("ut_panel_stat", open && int(menuno) == kMenunoStat ? 1 : 0);
            i("ut_panel_cell", open && int(menuno) == kMenunoCell ? 1 : 0);
            i("ut_panel_char", has && !(open && int(menuno) >= kMenunoItem && int(menuno) <= kMenunoCell) ? 1 : 0);
            i("ut_has_loc", has && !loc_area.empty() ? 1 : 0);
            std::string st = status + (text_state == 1 ? " T" : text_state == 2 ? " T?" : "") + " R" + std::to_string(int(room_id));
            for (char& c : st) c = char(std::toupper(static_cast<unsigned char>(c)));
            h->publish_text(h->userdata, "ut_t_status", TextKey(1, 560, 32, st).c_str());
        }
        h->publish_text(h->userdata, "ut_name", has ? name.c_str() : "");
        h->publish_text(h->userdata, "ut_area", has ? loc_area.c_str() : "");
        h->publish_text(h->userdata, "ut_sub", has ? loc_sub.c_str() : "");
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
