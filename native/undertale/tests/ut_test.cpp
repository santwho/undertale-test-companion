// Local tests (not part of the package): real game.win + synthetic heap, through the module's real exports.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <random>
#include <string>
#include <vector>
#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "ut_gm.h"
#include "ut_scan.h"
extern "C" const EdenDsmodModuleApi* eden_dsmod_get_module();
extern "C" const EdenDsmodModuleExtensions* eden_dsmod_get_extensions();
extern "C" const EdenDsmodFontExtensions* eden_dsmod_get_font_extensions();

static std::string g_win;
static std::vector<uint8_t> g_heap;
static const uint64_t kHeapBase = 0x2000000000ULL;
static std::map<std::string, int64_t> g_i;
static std::map<std::string, std::string> g_t;
static std::vector<std::string> g_log;

static const uint8_t* PeekHeap(void*, uint64_t a, size_t n) {
    if (a < kHeapBase || a + n > kHeapBase + g_heap.size()) return nullptr;
    return &g_heap[size_t(a - kHeapBase)];
}
static uint64_t HeapBegin(void*) { return kHeapBase; }
static uint64_t HeapEnd(void*) { return kHeapBase + g_heap.size(); }
static size_t Romfs(void*, const char* path, uint64_t off, void* dst, size_t n) {
    if (std::string(path) != "game.win") return 0;
    std::ifstream f(g_win, std::ios::binary | std::ios::ate);
    if (!f) return 0;
    const uint64_t size = uint64_t(f.tellg());
    if (!dst || n == 0) return size_t(size);
    if (off >= size) return 0;
    f.seekg(std::streamoff(off));
    f.read(static_cast<char*>(dst), std::streamsize(std::min<uint64_t>(n, size - off)));
    return size_t(f.gcount());
}
static void PubI(void*, const char* k, int64_t v) { g_i[k] = v; }
static void PubT(void*, const char* k, const char* v) { g_t[k] = v; }
static void Log(void*, int, const char* m) { g_log.push_back(m); std::printf("   [log] %s\n", m); }

static EdenDsmodHostApi Host() {
    EdenDsmodHostApi h{};
    h.title_id = 0x010080B00AD66000ULL;
    h.get_read_pointer = PeekHeap;
    h.get_heap_begin = HeapBegin;
    h.get_heap_end = HeapEnd;
    h.read_romfs = Romfs;
    h.publish_i64 = PubI;
    h.publish_text = PubT;
    h.log = Log;
    return h;
}
static uint64_t g_ts = 16; // slot size planted (UT_TEST_STRIDE); anything but 16 also scribbles the kind word
static void PutReal(uint64_t base, int id, double v) {
    uint8_t* p = &g_heap[size_t(base - kHeapBase) + g_ts * size_t(id)];
    std::memset(p, 0, g_ts);
    std::memcpy(p, &v, 8);
    if (g_ts != 16) { const uint32_t junk = 0x7; std::memcpy(p + 12, &junk, 4); }
}
static void PutRaw(uint64_t at, const void* d, size_t n) { std::memcpy(&g_heap[size_t(at - kHeapBase)], d, n); }
static void PutArray(uint64_t base, int id, uint64_t hdr, uint64_t arr, const std::vector<double>& v) {
    const uint64_t pa = arr; // kind 2 -> {int refcount; pad; RValue* pArray} -> elements of 16 bytes
    PutRaw(hdr + 8, &pa, 8);
    for (size_t i = 0; i < v.size(); ++i) { uint8_t e[16] = {}; std::memcpy(e, &v[i], 8); PutRaw(arr + g_ts * i, e, 16); }
    uint8_t a[16] = {};
    std::memcpy(a, &hdr, 8);
    const uint32_t k2 = 2;
    std::memcpy(a + 12, &k2, 4);
    PutRaw(base + g_ts * uint64_t(id), a, 16);
}
static void PlantGlobals(uint64_t base, bool menu_open, int cursor) {
    PutReal(base, ut::var::kLv, 3);
    PutReal(base, ut::var::kMaxHp, 28);
    PutReal(base, ut::var::kHp, 17);
    PutReal(base, ut::var::kXp, 22);
    PutReal(base, ut::var::kGold, 45);
    PutReal(base, ut::var::kKills, 2);
    PutReal(base, ut::var::kAt, 4);
    PutReal(base, ut::var::kDf, 0);
    PutReal(base, ut::var::kInteract, menu_open ? 5 : 0);
    PutReal(base, ut::var::kMenuno, 0);
    PutReal(base, ut::var::kInbattle, 0);
    // charname: kind 1 -> {char* text} -> "Pork"
    const uint64_t refstr = kHeapBase + 0x100000, text = kHeapBase + 0x100100;
    PutRaw(text, "Pork\0", 5);
    PutRaw(refstr, &text, 8);
    uint8_t v[16] = {};
    std::memcpy(v, &refstr, 8);
    const uint32_t k1 = 1;
    std::memcpy(v + 12, &k1, 4);
    PutRaw(base + g_ts * ut::var::kCharname, v, 16);
    // menucoord: kind 2 -> {int refcount; pad; RValue* pArray} -> [cursor, ...]
    const uint64_t hdr = kHeapBase + 0x100200, arr = kHeapBase + 0x100300;
    const uint64_t pa = arr;
    PutRaw(hdr + 8, &pa, 8);
    double c = cursor;
    uint8_t e[16] = {};
    std::memcpy(e, &c, 8);
    PutRaw(arr, e, 16);
    uint8_t a[16] = {};
    std::memcpy(a, &hdr, 8);
    const uint32_t k2 = 2;
    std::memcpy(a + 12, &k2, 4);
    PutRaw(base + g_ts * ut::var::kMenucoord, a, 16);
}
static void Randomize(uint32_t seed) {
    std::mt19937_64 rng(seed);
    for (size_t i = 0; i + 8 <= g_heap.size(); i += 8) {
        const uint64_t r = rng();
        std::memcpy(&g_heap[i], &r, 8);
    }
}
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

int main(int argc, char** argv) {
    if (const char* e = std::getenv("UT_TEST_STRIDE")) g_ts = std::strtoull(e, nullptr, 10);
    std::printf("planted slot size: %llu\n", (unsigned long long)g_ts);
    g_win = argc > 1 ? argv[1] : "game.win";
    const EdenDsmodModuleApi* mod = eden_dsmod_get_module();
    const EdenDsmodModuleExtensions* ext = eden_dsmod_get_extensions();
    const EdenDsmodFontExtensions* fnt = eden_dsmod_get_font_extensions();
    CHECK(mod && ext && fnt && mod->title_id == 0x010080B00AD66000ULL);

    // ---- A. assets from the real game.win ----
    EdenDsmodHostApi h = Host();
    void* inst = mod->create(&h, "");
    CHECK(inst);
    struct Img { uint32_t w = 0, h = 0; std::vector<uint8_t> px; } img;
    auto sink = [](void* r, uint32_t w, uint32_t hh, const uint8_t* px, size_t n) {
        auto* i = static_cast<Img*>(r); i->w = w; i->h = hh; i->px.assign(px, px + n);
    };
    auto fnv = [](const std::vector<uint8_t>& v) { uint64_t x = 1469598103934665603ULL; for (uint8_t b : v) { x ^= b; x *= 1099511628211ULL; } return x; };
    CHECK(ext->load_image(inst, &h, "module:ut:spr:spr_heart:0:5", &img, sink));
    std::printf("HEART %u %u %016llx\n", img.w, img.h, (unsigned long long)fnv(img.px));
    img = {};
    CHECK(ext->load_image(inst, &h, "module:ut:atlas:fnt_main:1", &img, sink));
    std::printf("ATLAS %u %u %016llx\n", img.w, img.h, (unsigned long long)fnv(img.px));
    img = {};
    CHECK(!ext->load_image(inst, &h, "module:ut:spr:no_such_sprite", &img, sink));
    CHECK(!ext->load_image(inst, &h, "module:gm:spr_heart", &img, sink));

    // VAFN made from game.win, decoded by the module's real font hook, compared with the reference file
    {
        ut::GameWin gm;
        const size_t total = Romfs(nullptr, "game.win", 0, nullptr, 0);
        CHECK(gm.Open([](uint64_t o, void* d, size_t n) { return Romfs(nullptr, "game.win", o, d, n); }, total));
        std::printf("SPRITES %zu FONTS %zu\n", gm.Sprites().size(), gm.Fonts().size());
        std::vector<uint8_t> vafn;
        CHECK(gm.Vafn("fnt_main", 32, 126, vafn));
        std::ofstream("/tmp/fnt_main_cpp.vafn", std::ios::binary).write((const char*)vafn.data(), std::streamsize(vafn.size()));
        struct Out { uint16_t line = 0, first = 0; size_t n = 0; std::vector<EdenDsmodFontGlyph> g; } out;
        auto fs = [](void* r, uint16_t line, uint16_t first, const EdenDsmodFontGlyph* g, size_t n) {
            auto* o = static_cast<Out*>(r); o->line = line; o->first = first; o->n = n; o->g.assign(g, g + n);
        };
        CHECK(fnt->decode_font(nullptr, vafn.data(), vafn.size(), &out, fs));
        CHECK(out.n == 95 && out.first == 32 && out.line > 0);
        CHECK(!fnt->decode_font(nullptr, (const uint8_t*)"junkjunkjunk", 12, &out, fs));
    }
    mod->destroy(inst);

    // ---- B. stats found in a random 24 MB heap, tracked, lost and found again ----
    g_heap.assign(24u << 20, 0);
    Randomize(1);
    const uint64_t base1 = kHeapBase + 0x600040; // inside the heap, 16-aligned
    PlantGlobals(base1, false, 0);
    h = Host();
    inst = mod->create(&h, "");
    int ticks = 0;
    while (ticks < 3000 && g_i["ut_found"] != 1) { mod->tick(inst, &h); ++ticks; }
    std::printf("found after %d ticks, status='%s'\n", ticks, g_t["ut_status"].c_str());
    CHECK(g_i["ut_found"] == 1);
    mod->tick(inst, &h);
    CHECK(g_i["ut_lv"] == 3 && g_i["ut_hp"] == 17 && g_i["ut_maxhp"] == 28 && g_i["ut_gold"] == 45);
    CHECK(g_i["ut_xp"] == 22 && g_i["ut_kills"] == 2 && g_i["ut_at"] == 4 && g_i["ut_df"] == 0);
    CHECK(g_t["ut_name"] == "Pork");
    CHECK(g_i["ut_menu_open"] == 0 && g_i["ut_interact"] == 0);
    // the game changes: menu opens, cursor moves to MAP (row 3), HP drops
    PlantGlobals(base1, true, 3);
    PutReal(base1, ut::var::kHp, 9);
    mod->tick(inst, &h);
    CHECK(g_i["ut_menu_open"] == 1 && g_i["ut_menu_cursor"] == 3 && g_i["ut_hp"] == 9);
    CHECK(g_i["ut_cur0"] == 0 && g_i["ut_cur3"] == 1 && g_i["ut_cur4"] == 0);
    std::printf("menu ok: %s\n", g_t["ut_status"].c_str());

    // ---- C. what the lower screen shows: module-drawn text, character by LV, STAT page ----
    auto unhex = [](const std::string& key) { // the text inside a module:ut:text key
        std::string hex = key.substr(key.rfind(':') + 1), out;
        for (size_t i = 0; i + 1 < hex.size(); i += 2) out += char(std::strtol(hex.substr(i, 2).c_str(), nullptr, 16));
        return out;
    };
    auto ink = [](const Img& im) { size_t n = 0; for (size_t i = 3; i < im.px.size(); i += 4) n += im.px[i] > 0; return n; };
    CHECK(g_t["ut_t_name"].rfind("module:ut:text:fnt_main:4:440x128:", 0) == 0 && unhex(g_t["ut_t_name"]) == "Pork");
    CHECK(unhex(g_t["ut_t_lv"]) == "3" && unhex(g_t["ut_t_hp"]) == "9/28" && unhex(g_t["ut_t_gold"]) == "45");
    CHECK(ext->load_image(inst, &h, g_t["ut_t_name"].c_str(), &img, sink));
    CHECK(img.w == 440 && img.h == 128 && ink(img) > 200);
    CHECK(ext->load_image(inst, &h, g_t["ut_t_hp"].c_str(), &img, sink) && img.w == 280 && img.h == 96 && ink(img) > 100);
    {   // 'A' at scale 1 is exactly the atlas rectangle of 'A' (same pixels, placed by the glyph's bearing)
        Img atlas, a1;
        CHECK(ext->load_image(inst, &h, "module:ut:atlas:fnt_main:1", &atlas, sink));
        CHECK(ext->load_image(inst, &h, "module:ut:text:fnt_main:1:40x32:41", &a1, sink));
        ut::GameWin gm2;
        CHECK(gm2.Open([](uint64_t o, void* d, size_t n) { return Romfs(nullptr, "game.win", o, d, n); }, 80ull << 20));
        std::vector<uint8_t> vafn2;
        CHECK(gm2.Vafn("fnt_main", 32, 126, vafn2));
        const uint8_t* g = &vafn2[10 + 14 * ('A' - 32)];
        const int gx = g[0] | g[1] << 8, gy = g[2] | g[3] << 8, gw = g[4] | g[5] << 8, gh = g[6] | g[7] << 8;
        const int bx = int(int16_t(g[8] | g[9] << 8));
        size_t same = 0, total = 0;
        for (int y = 0; y < gh; ++y)
            for (int x = 0; x < gw; ++x) {
                const uint8_t* want = &atlas.px[(size_t(gy + y) * atlas.w + gx + x) * 4];
                const int dx = bx + x;
                if (dx < 0 || dx >= 40) continue;
                ++total;
                const uint8_t* got = &a1.px[(size_t(y) * 40 + dx) * 4];
                same += want[3] == 0 ? got[3] == 0 : std::memcmp(want, got, 4) == 0; // clear texels may differ in RGB
            }
        std::printf("glyph 'A': %zu/%zu pixels identical to the atlas\n", same, total);
        CHECK(total > 0 && same == total);
        CHECK(!ext->load_image(inst, &h, "module:ut:text:no_font:1:40x32:41", &a1, sink));
        CHECK(!ext->load_image(inst, &h, "module:ut:text:fnt_main:1:40x32", &a1, sink));
    }
    // LV 3: Frisk walks (4 frames over time); the image is always the 180x270 canvas
    {
        std::set<std::string> keys;
        for (int i = 0; i < 80; ++i) { mod->tick(inst, &h); keys.insert(g_t["ut_char_img"]); }
        std::printf("walk keys: %zu distinct\n", keys.size());
        CHECK(keys.size() == 4);
        for (const auto& k : keys) { CHECK(k.rfind("module:ut:spr:spr_maincharad:", 0) == 0); CHECK(ext->load_image(inst, &h, k.c_str(), &img, sink) && img.w == 180 && img.h == 270 && ink(img) > 1000); }
    }
    // LV 12: Frisk standing (one frame); LV 19: Chara. (the stats must stay consistent or the module rejects them)
    auto set_lv = [&](int lv, double xp) {
        PutReal(base1, ut::var::kLv, lv); PutReal(base1, ut::var::kMaxHp, lv < 20 ? 16 + 4 * lv : 99);
        PutReal(base1, ut::var::kHp, 10); PutReal(base1, ut::var::kXp, xp);
    };
    set_lv(12, 800);
    std::set<std::string> still;
    for (int i = 0; i < 80; ++i) { mod->tick(inst, &h); still.insert(g_t["ut_char_img"]); }
    CHECK(still.size() == 1 && still.begin()->rfind("module:ut:spr:spr_maincharad:0:", 0) == 0);
    set_lv(19, 25000);
    for (int i = 0; i < 3; ++i) mod->tick(inst, &h);
    CHECK(g_i["ut_lv"] == 19 && g_t["ut_char_img"].rfind("module:ut:spr:spr_charad:0:", 0) == 0);
    CHECK(ext->load_image(inst, &h, g_t["ut_char_img"].c_str(), &img, sink) && img.w == 180 && img.h == 270 && ink(img) > 1000);
    set_lv(9, 300); mod->tick(inst, &h);
    CHECK(g_t["ut_char_img"].rfind("module:ut:spr:spr_maincharad:", 0) == 0 && g_i["ut_lv"] == 9);
    set_lv(10, 400); mod->tick(inst, &h);
    CHECK(g_t["ut_char_img"].rfind("module:ut:spr:spr_maincharad:0:", 0) == 0);
    set_lv(3, 22); PutReal(base1, ut::var::kHp, 9); mod->tick(inst, &h);
    // Planted like the game: weapon 3 (Stick), armor 4 (Bandage), standing in room 18 (room_ruins12A)
    PutReal(base1, ut::var::kWeapon, 3); PutReal(base1, ut::var::kArmor, 4);
    PutReal(base1, ut::var::kWStrength, 0); PutReal(base1, ut::var::kADef, 0); PutReal(base1, ut::var::kCurrentRoom, 18);
    PutArray(base1, ut::var::kItem, kHeapBase + 0x100400, kHeapBase + 0x100500, {1, 3, 4, 0, 0, 0, 0, 0});
    PutArray(base1, ut::var::kPhone, kHeapBase + 0x100600, kHeapBase + 0x100700, {201, 204, 0, 0, 0, 0, 0, 0});
    for (int i = 0; i < 4; ++i) mod->tick(inst, &h);
    CHECK(g_i["ut_panel_char"] == 1 && g_i["ut_panel_stat"] == 0 && g_i["ut_panel_item"] == 0 && g_i["ut_panel_cell"] == 0);
    // STAT open (menuno 2, menu open): the numbers, laid out and worded by the game's own text table
    PutReal(base1, ut::var::kMenuno, 2);
    mod->tick(inst, &h);
    CHECK(g_i["ut_panel_stat"] == 1 && g_i["ut_panel_char"] == 0);
    const char* want[][2] = {{"ut_t_p0", "\"Pork\""}, {"ut_t_p1", "LV  3"}, {"ut_t_p2", "HP  9 / 28"}, {"ut_t_p3", "AT  4 (0)"},
                             {"ut_t_p3r", "EXP: 22"}, {"ut_t_p4", "DF  0 (0)"}, {"ut_t_p4r", "NEXT: 18"},
                             {"ut_t_p5", "WEAPON: Stick"}, {"ut_t_p6", "ARMOR: Bandage"}, {"ut_t_p7", "GOLD: 45"}};
    for (const auto& w : want) {
        std::printf("   %s = %s\n", w[0], unhex(g_t[w[0]]).c_str());
        CHECK(unhex(g_t[w[0]]) == w[1]);
    }
    CHECK(ext->load_image(inst, &h, g_t["ut_t_p5"].c_str(), &img, sink) && img.w == 500 && img.h == 64 && ink(img) > 300);
    // ITEM (menuno 1) and CELL (menuno 3)
    PutReal(base1, ut::var::kMenuno, 1);
    mod->tick(inst, &h);
    CHECK(g_i["ut_panel_item"] == 1 && g_i["ut_panel_stat"] == 0 && g_i["ut_panel_char"] == 0);
    CHECK(unhex(g_t["ut_t_i0"]) == "* Monster Candy" && unhex(g_t["ut_t_i1"]) == "* Stick" && unhex(g_t["ut_t_i2"]) == "* Bandage");
    CHECK(g_t["ut_t_i3"].empty() && g_t["ut_t_i7"].empty());
    PutReal(base1, ut::var::kMenuno, 3);
    mod->tick(inst, &h);
    CHECK(g_i["ut_panel_cell"] == 1 && g_i["ut_panel_item"] == 0);
    CHECK(unhex(g_t["ut_t_c0"]) == "* Say Hello" && unhex(g_t["ut_t_c1"]) == "* Call Her \"Mom\"" && g_t["ut_t_c2"].empty());
    PutReal(base1, ut::var::kMenuno, 0);
    mod->tick(inst, &h);
    CHECK(g_i["ut_panel_stat"] == 0 && g_i["ut_panel_char"] == 1);
    // where you are, from the room index: 18 = room_ruins12A = "Ruins - Mouse Hole"
    CHECK(g_i["ut_has_loc"] == 1 && unhex(g_t["ut_t_area"]) == "* Ruins" && unhex(g_t["ut_t_sub"]) == "- Mouse Hole");
    CHECK(g_t["ut_area"] == "Ruins" && g_t["ut_sub"] == "Mouse Hole");
    CHECK(ext->load_image(inst, &h, g_t["ut_t_sub"].c_str(), &img, sink) && img.w == 500 && img.h == 96 && ink(img) > 200);
    PutReal(base1, ut::var::kCurrentRoom, 6); mod->tick(inst, &h);
    CHECK(unhex(g_t["ut_t_area"]) == "* Ruins" && unhex(g_t["ut_t_sub"]) == "- Entrance");
    PutReal(base1, ut::var::kCurrentRoom, 5); mod->tick(inst, &h); // no entry in the game's table for this room
    CHECK(g_i["ut_has_loc"] == 0 && g_t["ut_t_area"].empty());
    PutReal(base1, ut::var::kCurrentRoom, 18); mod->tick(inst, &h);
    CHECK(g_i["ut_has_loc"] == 1);
    std::printf("lower screen ok\n");
    // the array moves (new run of the game): old one is wiped, module must lose then re-find it
    std::memset(&g_heap[size_t(base1 - kHeapBase)], 0, g_ts * ut::var::kCount);
    Randomize(2);
    const uint64_t base2 = kHeapBase + 0x1200090;
    PlantGlobals(base2, false, 0);
    g_log.clear();
    for (ticks = 0; ticks < 3000; ++ticks) {
        mod->tick(inst, &h);
        bool lost = false, refound = false;
        for (const auto& l : g_log) {
            if (l.find("stats lost") != std::string::npos) lost = true;
            if (l.find("stats found at 0x1200090") != std::string::npos || l.find("stats found at 0x2001200090") != std::string::npos) refound = true;
        }
        if (lost && refound) break;
    }
    bool lost = false, refound = false;
    for (const auto& l : g_log) {
        if (l.find("stats lost") != std::string::npos) lost = true;
        if (l.find("stats found at 0x2001200090") != std::string::npos) refound = true;
    }
    std::printf("lost=%d refound=%d after %d ticks\n", lost, refound, ticks);
    CHECK(lost && refound);
    mod->tick(inst, &h);
    CHECK(g_i["ut_found"] == 1 && g_i["ut_lv"] == 3 && g_t["ut_name"] == "Pork");
    mod->destroy(inst);

    // ---- C. no false positives: a heap with only random data and near-miss stats never matches ----
    g_heap.assign(24u << 20, 0);
    Randomize(3);
    PlantGlobals(kHeapBase + 0x300000, false, 0);
    PutReal(kHeapBase + 0x300000, ut::var::kMaxHp, 30); // wrong for LV3: must be rejected
    h = Host();
    inst = mod->create(&h, "");
    g_i.clear();
    for (int t = 0; t < 400; ++t) mod->tick(inst, &h);
    CHECK(g_i["ut_found"] == 0);
    std::printf("near-miss rejected: %s\n", g_t["ut_status"].c_str());
    mod->destroy(inst);
    // The game has no variables yet when the module starts (title screen): the first passes find nothing, and the
    // module must keep scanning and lock on once the game creates them. (v0.2/v0.3 never scanned again after pass 1.)
    g_heap.assign(24u << 20, 0);
    Randomize(5);
    h = Host();
    inst = mod->create(&h, "");
    g_i.clear();
    for (int t = 0; t < 700; ++t) mod->tick(inst, &h); // several full passes with nothing to find
    CHECK(g_i["ut_found"] == 0);
    std::printf("title screen: %s\n", g_t["ut_status"].c_str());
    PlantGlobals(kHeapBase + 0x500040, false, 0);      // the player loads a game
    int late = 0;
    while (late < 3000 && g_i["ut_found"] != 1) { mod->tick(inst, &h); ++late; }
    std::printf("found %d ticks after the game created its variables\n", late);
    CHECK(g_i["ut_found"] == 1);
    mod->destroy(inst);
    std::puts("ALL TESTS PASSED");
    return 0;
}
