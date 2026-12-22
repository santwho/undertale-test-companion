// Undertale (Nintendo Switch, title 010080B00AD66000) companion module for Eden Duo.
//
// What it does
//   * Reads the player's own save (file0 / undertale.ini in the title's save directory) through
//     the host's read-only save extension and publishes name, LV, HP, AT, DF, EXP, NEXT, weapon,
//     armor, gold, items, phone, play time and the saved location as points for the package.
//   * Serves every picture and the text font out of the player's own romfs/game.win (sprites,
//     the logo, Frisk / Chara, the heart, the font atlas and a rendering of the saved room).
//     Nothing from the game ships with the package.
//   * Drives the companion state: logo first, then the Continue / menu panel with a tab that the
//     package selects through the "nav" action.
//
// What it does NOT do: it never touches the game's memory. The save file only changes when the
// game saves, so the panel shows the state of the last save (HP is not stored in a save: the game
// refills it on load, so max HP is shown).
//
// Game-specific facts (all read from the game's own scripts, 1.11 build):
//   file0 has 549 lines: 1 name, 2 LV, 3 max HP, 4 max EN, 5 AT, 6 weapon AT, 7 DF, 8 armor DF,
//   9 SP, 10 EXP, 11 gold, 12 kills, 13..28 item[i], phone[i] pairs (i = 0..7), 29 weapon,
//   30 armor, 31..542 flags, 543 plot, 544..546 menuchoice, 547 song, 548 room, 549 time (frames,
//   30 per second).

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "core/mods/modules/dsmod_module_sdk.h"
#include "undertale_gm_reader.h"

// stb_image's implementation, once (undertale_gm_reader.h only needs its declarations)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

namespace {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;

constexpr u64 kTitleId = UINT64_C(0x010080B00AD66000);

// Ticks run at 60 Hz. The logo stays up for this long after the companion starts; a tap skips it.
// With no readable save the logo simply stays.
constexpr u32 kTitleTicks = 60 * 15;
constexpr u32 kSavePollTicks = 60; // re-read the save once a second
constexpr u32 kSaveRetryTicks = 120;

// Save file names tried in order (relative to the title's save directory). The first hit is
// remembered. undertale.ini is read as well: it holds name, LV, room and time of the last save.
const char* const kSaveNames[] = {"file0", "File0", "FILE0", "save/file0", "saves/file0", "data/file0", "file0.sav"};
const char* const kIniNames[] = {"undertale.ini", "Undertale.ini", "save/undertale.ini", "saves/undertale.ini",
                                 "data/undertale.ini"};
constexpr size_t kSaveCap = 64 * 1024;

// EXP needed to reach LV n+1 (index n-1), from scr_levelup of the 1.11 game.
constexpr int kXpForLv[20] = {0, 10, 30, 70, 120, 200, 300, 500, 800, 1200,
                              1700, 2500, 3500, 5000, 7000, 10000, 15000, 25000, 50000, 99999};

struct SaveData {
    bool valid = false;
    bool full = false; // true when file0 was read (every stat); false: only undertale.ini
    std::string name;
    int lv = 1, maxhp = 20, at = 0, wat = 0, df = 0, adef = 0, xp = 0, gold = 0, kills = 0;
    int weapon = 0, armor = 0, room = -1;
    double time_frames = 0;
    std::array<int, 8> item{}, phone{};
};

std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(std::move(l));
        at = nl + 1;
    }
    return lines;
}

double Num(const std::vector<std::string>& l, size_t i) {
    if (i >= l.size()) return 0;
    char* end = nullptr;
    const double v = std::strtod(l[i].c_str(), &end);
    return (end == l[i].c_str() || !std::isfinite(v)) ? 0 : v;
}

int Int(const std::vector<std::string>& l, size_t i) {
    return int(std::lround(std::clamp(Num(l, i), -1e9, 1e9)));
}

// Parses file0 (indices below are 0-based lines).
SaveData ParseFile0(const std::string& text) {
    SaveData s;
    const auto l = SplitLines(text);
    if (l.size() < 30 || l[0].empty()) return s;
    s.name = l[0];
    s.lv = std::clamp(Int(l, 1), 1, 20);
    s.maxhp = std::max(1, Int(l, 2));
    s.at = Int(l, 4);
    s.wat = Int(l, 5);
    s.df = Int(l, 6);
    s.adef = Int(l, 7);
    s.xp = std::max(0, Int(l, 9));
    s.gold = std::max(0, Int(l, 10));
    s.kills = std::max(0, Int(l, 11));
    for (size_t i = 0; i < 8; ++i) {
        s.item[i] = Int(l, 12 + 2 * i);
        s.phone[i] = Int(l, 13 + 2 * i);
    }
    s.weapon = Int(l, 28);
    s.armor = Int(l, 29);
    s.room = l.size() > 547 ? Int(l, 547) : -1;
    s.time_frames = l.size() > 548 ? Num(l, 548) : 0;
    s.valid = true;
    s.full = true;
    return s;
}

// A key of the language table: letters, digits and underscores (room keys carry capitals).
// undertale.ini: [General] Name="x" Love="1.000000" Time="1234.000000" Kills=".." Room="18.000000".
// It is written on every save and is enough for the Continue panel.
SaveData ParseIni(const std::string& text) {
    SaveData s;
    bool general = false, have_name = false;
    for (const std::string& raw : SplitLines(text)) {
        std::string l = raw;
        while (!l.empty() && std::isspace(static_cast<unsigned char>(l.back()))) l.pop_back();
        if (l.empty()) continue;
        if (l[0] == '[') {
            general = l == "[General]" || l == "[general]";
            continue;
        }
        if (!general) continue;
        const size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string key = l.substr(0, eq), val = l.substr(eq + 1);
        if (val.size() >= 2 && val.front() == '"' && val.back() == '"') val = val.substr(1, val.size() - 2);
        auto num = [&](const std::string& v) {
            char* end = nullptr;
            const double d = std::strtod(v.c_str(), &end);
            return (end == v.c_str() || !std::isfinite(d)) ? 0.0 : d;
        };
        if (key == "Name") { s.name = val; have_name = !val.empty(); }
        else if (key == "Love") s.lv = std::clamp(int(std::lround(num(val))), 1, 20);
        else if (key == "Time") s.time_frames = std::max(0.0, num(val));
        else if (key == "Kills") s.kills = std::max(0, int(std::lround(num(val))));
        else if (key == "Room") s.room = int(std::lround(num(val)));
    }
    if (!have_name) return s;
    s.maxhp = s.lv >= 20 ? 99 : 16 + 4 * s.lv; // the game's own rule for max HP
    s.valid = true;
    return s;
}

bool IsKeyName(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s)
        if (!(std::isalnum(c) || c == '_')) return false;
    return true;
}

// A string that is itself one of the table's keys: the table skipped the empty text before it.
bool LooksLikeKey(const std::string& s) {
    if (s.empty()) return false;
    for (const char* p : {"item_name_", "phonename_", "roomname_", "stat_menu_", "field_menu_"})
        if (s.rfind(p, 0) == 0) return true;
    for (unsigned char c : s)
        if (!(std::islower(c) || std::isdigit(c) || c == '_')) return false;
    return true;
}

bool StartsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
    return s;
}

// ---- pixel helpers ---------------------------------------------------------------------------

void BlitScaled(std::vector<u8>& dst, int dw, int dh, const std::vector<u8>& src, int sw, int sh, int sx, int sy,
                int w, int h, int dx, int dy, int scale) {
    for (int y = 0; y < h; ++y) {
        const int syy = sy + y;
        if (syy < 0 || syy >= sh) continue;
        for (int x = 0; x < w; ++x) {
            const int sxx = sx + x;
            if (sxx < 0 || sxx >= sw) continue;
            const u8* p = &src[(size_t(syy) * sw + sxx) * 4];
            if (p[3] == 0) continue;
            for (int j = 0; j < scale; ++j) {
                const int oy = (dy + y) * scale + j;
                if (oy < 0 || oy >= dh) continue;
                for (int i = 0; i < scale; ++i) {
                    const int ox = (dx + x) * scale + i;
                    if (ox < 0 || ox >= dw) continue;
                    u8* q = &dst[(size_t(oy) * dw + ox) * 4];
                    if (p[3] == 255) {
                        std::memcpy(q, p, 4);
                    } else { // source-over
                        const int a = p[3], ia = 255 - a;
                        for (int c = 0; c < 3; ++c) q[c] = u8((p[c] * a + q[c] * ia * q[3] / 255) / std::max(1, a + ia * q[3] / 255));
                        q[3] = u8(a + ia * q[3] / 255);
                    }
                }
            }
        }
    }
}

struct Module {
    EdenDsmodHostApi host{};
    EdenDsmodHostSaveApi save_api{};
    bool has_save_api = false;

    utcompanion::GmReader gm;
    bool gm_tried = false;

    u32 ticks = 0;
    u32 next_save_poll = 0;
    int tab = 1; // 0 ITEM, 1 STAT, 2 CELL
    int screen = 0; // 0 logo, 1 Continue panel, 2 Options (field menu), 3 Map

    std::string save_name_used, ini_name_used, dbg = "buscando partida...";
    std::string save_raw, ini_raw;
    SaveData save;
    bool logged_nosave = false, logged_gm = false;

    std::unordered_map<std::string, std::string> lang;
    bool lang_built = false;

    std::vector<u8> room_chunk;
    u64 room_off = 0;
    std::vector<std::string> room_names;
    bool rooms_built = false;

    std::vector<u8> font_blob, font_atlas;
    int font_aw = 0, font_ah = 0;
    bool font_built = false;

    // ---- logging -------------------------------------------------------------------------
    void Log(const std::string& s, u32 level = EDEN_DSMOD_LOG_INFO) const {
        if (host.log) host.log(host.userdata, level, ("UT " + s).c_str());
    }

    // ---- game data -------------------------------------------------------------------------
    bool EnsureGm() {
        if (gm.Ready()) return true;
        if (gm_tried) return false;
        gm_tried = true;
        if (!host.read_romfs) return false;
        const bool ok = gm.Open(host);
        if (!logged_gm) {
            logged_gm = true;
            Log(ok ? "game.win opened: " + std::to_string(gm.Entries().size()) + " sprites/backgrounds"
                   : "game.win could not be opened from romfs",
                ok ? EDEN_DSMOD_LOG_INFO : EDEN_DSMOD_LOG_WARNING);
        }
        return ok;
    }

    void BuildLang() {
        if (lang_built || !EnsureGm()) return;
        lang_built = true;
        const auto all = gm.AllStrings();
        for (size_t j = 1; j < all.size(); ++j) {
            const std::string& k = all[j];
            if (!(StartsWith(k, "item_name_") || StartsWith(k, "phonename_") || StartsWith(k, "roomname_") ||
                  StartsWith(k, "stat_menu_") || StartsWith(k, "field_menu_")))
                continue;
            if (!IsKeyName(k)) continue;
            std::string text = all[j - 1];
            if (LooksLikeKey(text)) text.clear();
            lang.emplace(k, text);
        }
        Log("language table: " + std::to_string(lang.size()) + " keys");
    }

    std::string L(const std::string& key, const std::string& fallback = {}) {
        BuildLang();
        const auto it = lang.find(key);
        return (it == lang.end() || it->second.empty()) ? fallback : it->second;
    }

    void BuildRooms() {
        if (rooms_built || !EnsureGm()) return;
        rooms_built = true;
        u64 size = 0;
        if (!gm.ChunkRange("ROOM", room_off, size) || size < 8) return;
        room_chunk = gm.ReadAbs(room_off, size);
        if (room_chunk.size() < 8) { room_chunk.clear(); return; }
        const u32 n = Rd32(0);
        for (u32 i = 0; i < n && 4 + 4 * size_t(i) + 4 <= room_chunk.size(); ++i) {
            const u32 p = Rd32(4 + 4 * size_t(i));
            room_names.push_back(p >= room_off && p - room_off + 4 <= room_chunk.size()
                                     ? gm.StrAt(Rd32(p - room_off))
                                     : std::string());
        }
        Log("rooms: " + std::to_string(room_names.size()));
    }

    u32 Rd32(size_t at) const {
        if (at + 4 > room_chunk.size()) return 0;
        u32 v;
        std::memcpy(&v, room_chunk.data() + at, 4);
        return v;
    }
    float RdF(size_t at) const {
        const u32 v = Rd32(at);
        float f;
        std::memcpy(&f, &v, 4);
        return f;
    }

    std::string RoomName(int idx) {
        BuildRooms();
        return idx >= 0 && size_t(idx) < room_names.size() ? room_names[size_t(idx)] : std::string();
    }

    int RoomIndex(const std::string& name) {
        BuildRooms();
        for (size_t i = 0; i < room_names.size(); ++i)
            if (room_names[i] == name) return int(i);
        return -1;
    }

    std::string Location(int room_idx) {
        std::string n = RoomName(room_idx);
        if (n.empty()) return {};
        if (StartsWith(n, "room_")) n = n.substr(5);
        return L("roomname_" + n);
    }

    std::string ItemName(int id) { return id > 0 ? L("item_name_" + std::to_string(id)) : std::string(); }
    std::string PhoneName(int id) { return id > 0 ? L("phonename_" + std::to_string(id)) : std::string(); }

    // Fills "\[1]" style templates of the game's language table.
    std::string Template(const std::string& key, const std::string& fallback, const std::string& a,
                         const std::string& b = {}) {
        std::string t = L(key, fallback);
        t = ReplaceAll(t, "#", " "); // the game's line break; our rows are one line
        t = ReplaceAll(t, "\\[1]", a);
        t = ReplaceAll(t, "\\[2]", b);
        t = ReplaceAll(t, "\\[G]", a);
        t = ReplaceAll(t, "\\[C]", a);
        return t;
    }

    // ---- save ------------------------------------------------------------------------------
    // First name that answers with enough bytes; `used` remembers it for the next poll.
    std::string ReadFirst(const char* const* names, size_t count, std::string& used) {
        std::vector<u8> buf(kSaveCap);
        std::vector<const char*> order;
        if (!used.empty()) order.push_back(used.c_str());
        for (size_t i = 0; i < count; ++i) order.push_back(names[i]);
        for (const char* n : order) {
            const size_t got = save_api.read_save_file(save_api.userdata, n, 0, buf.data(), buf.size());
            if (got < 16) continue;
            used = n;
            return std::string(reinterpret_cast<const char*>(buf.data()), got);
        }
        used.clear();
        return {};
    }

    // Reads file0 (every stat) and undertale.ini (name, LV, room, time). Returns true when a save
    // is available. A file that does not parse never replaces a good one.
    bool ReadSave() {
        if (!has_save_api || !save_api.read_save_file) {
            dbg = "el host no dio acceso a la partida";
            return save.valid;
        }
        const std::string raw0 = ReadFirst(kSaveNames, std::size(kSaveNames), save_name_used);
        const std::string rawi = ReadFirst(kIniNames, std::size(kIniNames), ini_name_used);
        const SaveData f = raw0.empty() ? SaveData{} : ParseFile0(raw0);
        const SaveData i = rawi.empty() ? SaveData{} : ParseIni(rawi);
        dbg = std::string("file0 ") + (f.valid ? "ok" : raw0.empty() ? "no encontrado" : "ilegible") + " | ini " +
              (i.valid ? "ok" : rawi.empty() ? "no encontrado" : "ilegible");
        if (raw0 == save_raw && rawi == ini_raw && save.valid) return true; // unchanged
        if (f.valid) {
            save = f;
        } else if (i.valid && !save.full) {
            save = i;
        } else if (i.valid && save.full && i.name != save.name) {
            save = i; // another save slot/name: the old full data no longer applies
        }
        save_raw = raw0;
        ini_raw = rawi;
        if (f.valid || i.valid)
            Log("save read: " + save.name + " LV " + std::to_string(save.lv) + " room " + std::to_string(save.room) +
                (save.full ? " (file0=" + save_name_used + ")" : " (ini only)"));
        return save.valid;
    }

    // ---- font ------------------------------------------------------------------------------
    // "UTFN" u16 line_height, u16 first_codepoint, u16 count, then count glyphs of
    // u16 x, y, w, h, s16 bearing_x, bearing_y, u16 advance, in the game's fnt_main font.
    bool BuildFont() {
        if (font_built) return !font_blob.empty();
        font_built = true;
        if (!EnsureGm()) return false;
        u64 off = 0, size = 0;
        if (!gm.ChunkRange("FONT", off, size) || size < 8) {
            Log("font: no FONT chunk", EDEN_DSMOD_LOG_WARNING);
            return false;
        }
        const auto ch = gm.ReadAbs(off, size);
        auto rd32 = [&](size_t at) -> u32 {
            u32 v = 0;
            if (at + 4 <= ch.size()) std::memcpy(&v, ch.data() + at, 4);
            return v;
        };
        auto rd16 = [&](size_t at) -> u16 {
            u16 v = 0;
            if (at + 2 <= ch.size()) std::memcpy(&v, ch.data() + at, 2);
            return v;
        };
        const u32 n = rd32(0);
        for (u32 i = 0; i < n && i < 64; ++i) {
            const u32 e = rd32(4 + 4 * size_t(i));
            if (e < off) continue;
            const size_t er = e - off;
            if (gm.StrAt(rd32(er)) != "fnt_main") continue;
            // name, display name, size, bold, italic, range start, range end, tpag, scale x/y, glyphs
            const u32 tpag = rd32(er + 28);
            const u32 gcount = rd32(er + 40);
            if (gcount == 0 || gcount > 4096) {
                Log("font: bad glyph count " + std::to_string(gcount), EDEN_DSMOD_LOG_WARNING);
                return false;
            }
            constexpr u32 kFirst = 32, kCount = 224;
            std::vector<std::array<int, 7>> g(kCount, std::array<int, 7>{0, 0, 0, 0, 0, 0, 0});
            int line = 0;
            for (u32 k = 0; k < gcount; ++k) {
                const u32 gp = rd32(er + 44 + 4 * size_t(k));
                if (gp < off || gp - off + 14 > ch.size()) continue;
                const size_t gr = gp - off;
                const u32 cp = rd16(gr);
                if (cp < kFirst || cp >= kFirst + kCount) continue;
                auto& dst = g[cp - kFirst];
                // glyph record: ch, x, y, w, h, shift (advance), offset (left bearing)
                dst = {int(rd16(gr + 2)), int(rd16(gr + 4)), int(rd16(gr + 6)), int(rd16(gr + 8)),
                       int(int16_t(rd16(gr + 12))), 0, int(int16_t(rd16(gr + 10)))};
                if (cp <= 126) line = std::max(line, dst[3]);
            }
            if (line <= 0) {
                Log("font: no ASCII glyphs found", EDEN_DSMOD_LOG_WARNING);
                return false;
            }
            int aw = 0, ah = 0;
            std::vector<u8> atlas;
            if (!gm.TpagRgba(tpag, aw, ah, atlas)) {
                Log("font: atlas page could not be decoded", EDEN_DSMOD_LOG_WARNING);
                return false;
            }
            font_blob.assign(10 + size_t(kCount) * 14, 0);
            std::memcpy(font_blob.data(), "UTFN", 4);
            const u16 l16 = u16(line), f16 = u16(kFirst), c16 = u16(kCount);
            std::memcpy(font_blob.data() + 4, &l16, 2);
            std::memcpy(font_blob.data() + 6, &f16, 2);
            std::memcpy(font_blob.data() + 8, &c16, 2);
            for (u32 c = 0; c < kCount; ++c) {
                u8* o = font_blob.data() + 10 + size_t(c) * 14;
                const u16 x = u16(g[c][0]), y = u16(g[c][1]), w = u16(g[c][2]), h = u16(g[c][3]);
                const int16_t bx = int16_t(g[c][4]), by = int16_t(line);
                const u16 adv = u16(std::max(0, g[c][6]));
                std::memcpy(o, &x, 2);
                std::memcpy(o + 2, &y, 2);
                std::memcpy(o + 4, &w, 2);
                std::memcpy(o + 6, &h, 2);
                std::memcpy(o + 8, &bx, 2);
                std::memcpy(o + 10, &by, 2);
                std::memcpy(o + 12, &adv, 2);
            }
            font_atlas = std::move(atlas);
            font_aw = aw;
            font_ah = ah;
            Log("font fnt_main: line " + std::to_string(line) + ", atlas " + std::to_string(aw) + "x" + std::to_string(ah));
            return true;
        }
        Log("font: fnt_main was not found in FONT", EDEN_DSMOD_LOG_WARNING);
        return false;
    }

    // ---- room rendering --------------------------------------------------------------------
    // The saved room as a 1280x960 picture (the game's 4:3 view, 2x..4x), black outside the room.
    bool RenderRoom(const std::string& room_name, int& out_w, int& out_h, std::vector<u8>& out) {
        if (!EnsureGm()) return false;
        BuildRooms();
        const int idx = RoomIndex(room_name);
        if (idx < 0) return false;
        const u32 p = Rd32(4 + 4 * size_t(idx));
        if (p < room_off || p - room_off + 96 > room_chunk.size()) return false;
        const size_t r = p - room_off;
        const int rw = int(Rd32(r + 8)), rh = int(Rd32(r + 12));
        if (rw <= 0 || rh <= 0 || rw > 8192 || rh > 8192) return false;
        constexpr int kW = 1280, kH = 960;
        const int scale = std::clamp(std::min(kW / rw, kH / rh), 1, 4);
        // Room origin inside the picture: centred; a room bigger than the picture is centred on
        // its middle (the player's start is rarely at an edge, and the rest is the same map).
        const int ox = (kW / scale - rw) / 2, oy = (kH / scale - rh) / 2;
        out_w = kW;
        out_h = kH;
        out.assign(size_t(kW) * kH * 4, 0);
        for (size_t i = 3; i < out.size(); i += 4) out[i] = 255; // opaque black

        const u32 layers_ptr = Rd32(r + 88);
        if (layers_ptr < room_off || layers_ptr - room_off + 4 > room_chunk.size()) return true; // no layers: black
        const size_t lp = layers_ptr - room_off;
        const u32 lcount = std::min<u32>(Rd32(lp), 256);
        struct Layer { int depth; size_t at; };
        std::vector<Layer> layers;
        for (u32 i = 0; i < lcount; ++i) {
            const u32 q = Rd32(lp + 4 + 4 * size_t(i));
            if (q < room_off || q - room_off + 40 > room_chunk.size()) continue;
            const size_t qr = q - room_off;
            if (Rd32(qr + 8) != 3) continue; // assets layer (legacy tiles)
            layers.push_back({int(Rd32(qr + 12)), qr});
        }
        std::stable_sort(layers.begin(), layers.end(), [](const Layer& a, const Layer& b) { return a.depth > b.depth; });

        struct Sprite { int w = 0, h = 0; std::vector<u8> px; bool ok = false; };
        std::unordered_map<int, Sprite> cache;
        for (const Layer& ly : layers) {
            const u32 tl = Rd32(ly.at + 36);
            if (tl < room_off || tl - room_off + 4 > room_chunk.size()) continue;
            const size_t tr = tl - room_off;
            const u32 tcount = std::min<u32>(Rd32(tr), 20000);
            for (u32 t = 0; t < tcount; ++t) {
                const u32 tp = Rd32(tr + 4 + 4 * size_t(t));
                if (tp < room_off || tp - room_off + 48 > room_chunk.size()) continue;
                const size_t e = tp - room_off;
                const int x = int(Rd32(e)), y = int(Rd32(e + 4)), spr = int(Rd32(e + 8));
                const int sx = int(Rd32(e + 12)), sy = int(Rd32(e + 16)), w = int(Rd32(e + 20)), h = int(Rd32(e + 24));
                if (w <= 0 || h <= 0 || w > 4096 || h > 4096) continue;
                auto it = cache.find(spr);
                if (it == cache.end()) {
                    Sprite s;
                    if (const auto* en = gm.SpriteAt(size_t(std::max(0, spr))); en && spr >= 0)
                        s.ok = gm.Frame(en->name, 0, 1, s.w, s.h, s.px);
                    it = cache.emplace(spr, std::move(s)).first;
                }
                const Sprite& s = it->second;
                if (!s.ok) continue;
                BlitScaled(out, kW, kH, s.px, s.w, s.h, sx, sy, w, h, x + ox, y + oy, scale);
            }
        }
        return true;
    }

    // ---- images and data ---------------------------------------------------------------------
    static std::string StripModule(std::string k) {
        if (StartsWith(k, "module:")) k = k.substr(7);
        return k;
    }

    bool LoadImage(const char* raw_key, void* receiver, EdenDsmodImageSink sink) {
        const std::string key = StripModule(raw_key ? raw_key : "");
        if (key.empty() || !sink || !EnsureGm()) return false;
        std::vector<u8> px;
        int w = 0, h = 0;
        if (key == "font") {
            if (!BuildFont()) return false;
            sink(receiver, u32(font_aw), u32(font_ah), font_atlas.data(), font_atlas.size());
            return true;
        }
        if (StartsWith(key, "room:")) {
            if (!RenderRoom(key.substr(5), w, h, px)) return false;
            sink(receiver, u32(w), u32(h), px.data(), px.size());
            return true;
        }
        if (StartsWith(key, "gm:")) { // gm:<sprite>:<frame>:<scale>
            std::vector<std::string> part;
            for (size_t at = 3;;) {
                const size_t c = key.find(':', at);
                part.push_back(key.substr(at, c == std::string::npos ? std::string::npos : c - at));
                if (c == std::string::npos) break;
                at = c + 1;
            }
            const size_t frame = part.size() > 1 ? size_t(std::max(0, std::atoi(part[1].c_str()))) : 0;
            const int scale = part.size() > 2 ? std::clamp(std::atoi(part[2].c_str()), 1, 8) : 1;
            if (part.empty() || !gm.Frame(part[0], frame, scale, w, h, px)) return false;
            sink(receiver, u32(w), u32(h), px.data(), px.size());
            return true;
        }
        return false;
    }

    bool LoadData(const char* raw_key, void* receiver, EdenDsmodDataSink sink) {
        const std::string key = StripModule(raw_key ? raw_key : "");
        if (key != "fontdata" || !sink || !BuildFont()) return false;
        sink(receiver, font_blob.data(), font_blob.size());
        return true;
    }

    // ---- state ---------------------------------------------------------------------------------
    bool OnAction(const std::string& action, int64_t arg) {
        if (action == "go") { // 0 logo, 1 Continue panel, 2 Options, 3 Map
            if (arg < 0 || arg > 3) return false;
            screen = int(arg);
            return true;
        }
        if (action == "nav") { // tab of the Options panel: 0 ITEM, 1 STAT, 2 CELL
            if (arg < 0 || arg > 2) return false;
            tab = int(arg);
            return true;
        }
        if (action == "refresh") {
            next_save_poll = 0;
            return true;
        }
        return false;
    }

    void Tick() {
        ++ticks;
        if (screen == 0 && ticks >= kTitleTicks) screen = 1;
        if (ticks >= next_save_poll) {
            const bool ok = ReadSave();
            next_save_poll = ticks + (ok ? kSavePollTicks : kSaveRetryTicks);
            if (!ok && !logged_nosave && ticks > 300) {
                logged_nosave = true;
                Log("no readable save yet (tried file0 and a few directories); the logo stays up",
                    EDEN_DSMOD_LOG_WARNING);
            }
        }
    }

    static std::string Time(double frames) {
        const long total = long(frames / 30.0);
        char b[32];
        std::snprintf(b, sizeof b, "%ld:%02ld", total / 60, total % 60);
        return b;
    }

    void Out(const char* name, int64_t v) const { host.publish_i64(host.userdata, name, v); }
    void Out(const char* name, const std::string& v) const { host.publish_text(host.userdata, name, v.c_str()); }

    void Sample(const EdenDsmodHostApi* h) {
        if (h) host = *h;
        if (!host.begin_output || !host.publish_i64 || !host.publish_text || !host.end_output) return;
        const bool have = save.valid;
        // Options and Map need a save; without one the Continue panel ("NO FILE") stays.
        const int view = (!have && screen >= 2) ? 1 : screen;
        host.begin_output(host.userdata);
        Out("ut.ready", 1);
        Out("ut.has_save", have ? 1 : 0);
        Out("ut.v_logo", view == 0 ? 1 : 0);
        Out("ut.v_cont", view == 1 && have ? 1 : 0);
        Out("ut.v_nofile", view == 1 && !have ? 1 : 0);
        Out("ut.v_opts", view == 2 ? 1 : 0);
        Out("ut.v_map", view == 3 ? 1 : 0);
        Out("ut.v_game", view >= 2 ? 1 : 0);
        Out("ut.v_back", view >= 1 ? 1 : 0);
        Out("ut.hl_opts", view == 2 ? 1 : 0);
        Out("ut.lo_opts", view == 2 ? 0 : 1);
        Out("ut.hl_map", view == 3 ? 1 : 0);
        Out("ut.lo_map", view == 3 ? 0 : 1);
        Out("ut.tab", tab);
        Out("ut.show_item", view == 2 && tab == 0 ? 1 : 0);
        Out("ut.show_stat", view == 2 && tab == 1 ? 1 : 0);
        Out("ut.show_cell", view == 2 && tab == 2 ? 1 : 0);
        Out("ut.sel_item", tab == 0 ? 1 : 0);
        Out("ut.sel_stat", tab == 1 ? 1 : 0);
        Out("ut.sel_cell", tab == 2 ? 1 : 0);
        Out("ut.dbg", dbg);
        if (have) {
            const int lv = save.lv;
            const int next = lv >= 20 ? 0 : std::max(0, kXpForLv[lv] - save.xp);
            const std::string hp = std::to_string(save.maxhp);
            Out("ut.lv", lv);
            Out("ut.t_name", "\"" + save.name + "\"");
            Out("ut.c_name", save.name);
            Out("ut.c_lv", "LV " + std::to_string(lv));
            Out("ut.c_hp", hp + " / " + hp);
            Out("ut.c_gold", save.full ? Template("stat_menu_gold", "GOLD: \\[G]", std::to_string(save.gold)) : std::string());
            Out("ut.t_lv", Template("stat_menu_lv", "LV  \\[1]", std::to_string(lv)));
            Out("ut.t_hp", Template("stat_menu_hp", "HP  \\[1] / \\[2]", hp, hp));
            if (save.full) {
                Out("ut.t_at", Template("stat_menu_at", "AT  \\[1] (\\[2])", std::to_string(save.at), std::to_string(save.wat)));
                Out("ut.t_df", Template("stat_menu_df", "DF  \\[1] (\\[2])", std::to_string(save.df), std::to_string(save.adef)));
                Out("ut.t_exp", Template("stat_menu_exp", "EXP: \\[1]", std::to_string(save.xp)));
                Out("ut.t_next", Template("stat_menu_next", "NEXT: \\[1]", std::to_string(next)));
                Out("ut.t_weapon", Template("stat_menu_weapon", "WEAPON: \\[1]", ItemName(save.weapon)));
                Out("ut.t_armor", Template("stat_menu_armor", "ARMOR: \\[1]", ItemName(save.armor)));
                Out("ut.t_gold", Template("stat_menu_gold", "GOLD: \\[G]", std::to_string(save.gold)));
            }
            // The small box of the field menu: name, LV, HP, gold.
            Out("ut.b_lv", "LV " + std::to_string(lv));
            Out("ut.b_hp", "HP " + hp + "/" + hp);
            Out("ut.b_gold", save.full ? std::to_string(save.gold) + "G" : std::string());
            Out("ut.t_time", Time(save.time_frames));
            Out("ut.loc", Location(save.room));
            Out("ut.room_src", "module:room:" + RoomName(save.room));
            for (int i = 0; i < 8; ++i) {
                char k[24];
                std::snprintf(k, sizeof k, "ut.item%d", i);
                Out(k, save.full ? ItemName(save.item[size_t(i)]) : std::string());
                std::snprintf(k, sizeof k, "ut.cell%d", i);
                Out(k, save.full ? PhoneName(save.phone[size_t(i)]) : std::string());
            }
            // Frisk walks at LV 1-9, stands still at LV 10-18, Chara from LV 19.
            const char* spr = lv >= 19 ? "spr_charar" : "spr_maincharar";
            const int frame = lv < 10 ? int((ticks / 10) % 4) : 0;
            Out("ut.walk_src", std::string("module:gm:") + spr + ":" + std::to_string(frame) + ":6");
        }
        host.end_output(host.userdata);
    }
};

// ---- exported tables -------------------------------------------------------------------------

EdenDsmodBool SupportsBuild(const char*) {
    return EDEN_DSMOD_TRUE; // reads only; the package pins the 1.11 build id
}

void* Create(const EdenDsmodHostApi* host, const char*) {
    try {
        if (!dsmod_sdk::HostAbiMatches(host) || host->title_id != kTitleId) return nullptr;
        auto* m = new Module();
        m->host = *host;
        m->Log("module started");
        return m;
    } catch (...) {
        return nullptr;
    }
}

void Destroy(void* inst) { delete static_cast<Module*>(inst); }

void SampleFn(void* inst, const EdenDsmodHostApi* host) {
    try {
        static_cast<Module*>(inst)->Sample(host);
    } catch (...) {
    }
}

void TickFn(void* inst, const EdenDsmodHostApi* host) {
    auto* m = static_cast<Module*>(inst);
    try {
        if (host) m->host = *host;
        m->Tick();
        m->Sample(host); // touches are hit-tested right after tick(): gates must be current
    } catch (...) {
    }
}

void Configure(void*, const EdenDsmodHostExtensions*) {}

EdenDsmodBool OnActionFn(void* inst, const char* action, int64_t arg) {
    try {
        return static_cast<Module*>(inst)->OnAction(action ? action : "", arg) ? EDEN_DSMOD_TRUE : EDEN_DSMOD_FALSE;
    } catch (...) {
        return EDEN_DSMOD_FALSE;
    }
}

EdenDsmodBool LoadImageFn(void* inst, const EdenDsmodHostApi* host, const char* key, void* receiver,
                          EdenDsmodImageSink sink) {
    try {
        auto* m = static_cast<Module*>(inst);
        if (host) m->host = *host;
        return m->LoadImage(key, receiver, sink) ? EDEN_DSMOD_TRUE : EDEN_DSMOD_FALSE;
    } catch (...) {
        return EDEN_DSMOD_FALSE;
    }
}

EdenDsmodBool LoadDataFn(void* inst, const EdenDsmodHostApi* host, const char* key, void* receiver,
                         EdenDsmodDataSink sink) {
    try {
        auto* m = static_cast<Module*>(inst);
        if (host) m->host = *host;
        return m->LoadData(key, receiver, sink) ? EDEN_DSMOD_TRUE : EDEN_DSMOD_FALSE;
    } catch (...) {
        return EDEN_DSMOD_FALSE;
    }
}

void SaveConfigure(void* inst, const EdenDsmodHostSaveApi* api) {
    auto* m = static_cast<Module*>(inst);
    if (!m || !api || !api->read_save_file) return;
    m->save_api = *api;
    m->has_save_api = true;
    m->Log("save access granted");
}

EdenDsmodBool DecodeFont(void*, const uint8_t* bytes, size_t size, void* receiver, EdenDsmodFontSink sink) {
    if (!bytes || size < 10 || std::memcmp(bytes, "UTFN", 4) != 0) return EDEN_DSMOD_FALSE;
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

const EdenDsmodModuleApi kModule = {
    EDEN_DSMOD_MODULE_ABI_VERSION,
    sizeof(EdenDsmodModuleApi),
    0,
    EDEN_DSMOD_MODULE_ABI_HASH,
    kTitleId,
    "UndertaleCompanion",
    EDEN_DSMOD_CAP_EXTENSIONS | EDEN_DSMOD_CAP_ROMFS_READ,
    SupportsBuild,
    Create,
    Destroy,
    SampleFn,
    TickFn,
};

const EdenDsmodModuleExtensions kExtensions = {
    EDEN_DSMOD_EXT_VERSION, sizeof(EdenDsmodModuleExtensions), EDEN_DSMOD_EXT_HASH, Configure, OnActionFn, LoadImageFn,
};

const EdenDsmodFontExtensions kFontExtensions = {
    EDEN_DSMOD_FONT_EXT_VERSION, sizeof(EdenDsmodFontExtensions), EDEN_DSMOD_FONT_EXT_HASH, DecodeFont,
};

const EdenDsmodModuleDataExtensions kDataExtensions = {
    EDEN_DSMOD_DATA_EXT_VERSION, sizeof(EdenDsmodModuleDataExtensions), EDEN_DSMOD_DATA_EXT_HASH, LoadDataFn,
};

const EdenDsmodModuleSaveExtensions kSaveExtensions = {
    EDEN_DSMOD_SAVE_EXT_VERSION, sizeof(EdenDsmodModuleSaveExtensions), EDEN_DSMOD_SAVE_EXT_HASH, SaveConfigure,
};

} // namespace

DSMOD_SDK_EXPORT_MODULE(kModule)
DSMOD_SDK_EXPORT_EXTENSIONS(kExtensions)
DSMOD_SDK_EXPORT_FONT_EXTENSIONS(kFontExtensions)
DSMOD_SDK_EXPORT_DATA_EXTENSIONS(kDataExtensions)
DSMOD_SDK_DEFINE_GETTER(eden_dsmod_get_save_extensions, EdenDsmodModuleSaveExtensions, EDEN_DSMOD_SAVE_EXT_VERSION,
                        EDEN_DSMOD_SAVE_EXT_HASH, kSaveExtensions)
