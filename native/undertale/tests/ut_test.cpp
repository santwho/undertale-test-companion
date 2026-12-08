// Local tests (not part of the package): real game.win + synthetic heap, through the module's real exports.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "ut_gm.h"
#include "ut_scan.h"
#include "ut_soul.h"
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
static std::string g_name = "game.win";
static size_t g_cap = ~size_t(0); // a host that refuses one big read
static size_t Romfs(void*, const char* path, uint64_t off, void* dst, size_t n) {
    if (std::string(path) != g_name) return 0;
    if (dst && n > g_cap) return 0;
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
static void PutReal(uint64_t base, int id, double v) {
    uint8_t* p = &g_heap[size_t(base - kHeapBase) + 16 * size_t(id)];
    std::memset(p, 0, 16);
    std::memcpy(p, &v, 8);
}
static void PutRaw(uint64_t at, const void* d, size_t n) { std::memcpy(&g_heap[size_t(at - kHeapBase)], d, n); }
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
    PutRaw(base + 16 * ut::var::kCharname, v, 16);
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
    PutRaw(base + 16 * ut::var::kMenucoord, a, 16);
}
// the CONTINUE screen's five consecutive slots: minutes, seconds, roome, love, name
static void PlantTitle(uint64_t base, double minutes, double seconds, double roome, double love, const char* name) {
    PutReal(base, ut::tvar::kMinutes, minutes);
    PutReal(base, ut::tvar::kSeconds, seconds);
    PutReal(base, ut::tvar::kRoome, roome);
    PutReal(base, ut::tvar::kLove, love);
    const uint64_t refstr = kHeapBase + 0x110000, text = kHeapBase + 0x110100;
    PutRaw(text, name, std::strlen(name) + 1);
    PutRaw(refstr, &text, 8);
    uint8_t v[16] = {};
    std::memcpy(v, &refstr, 8);
    const uint32_t k1 = 1;
    std::memcpy(v + 12, &k1, 4);
    PutRaw(base + 16 * ut::tvar::kName, v, 16);
}
// ---- battle helpers: a GameMaker array (layout A: pArray at +8, length at +28) of reals or text ----
static void PutArrayHeader(uint64_t slot_base, int id, uint64_t hdr, uint64_t arr, uint32_t len) {
    uint8_t zero[32] = {};
    PutRaw(hdr, zero, 32);
    PutRaw(hdr + 8, &arr, 8);
    PutRaw(hdr + 28, &len, 4);
    uint8_t a[16] = {};
    std::memcpy(a, &hdr, 8);
    const uint32_t k2 = 2;
    std::memcpy(a + 12, &k2, 4);
    PutRaw(slot_base + 16 * uint64_t(id), a, 16);
}
static void PutRealArray(uint64_t slot_base, int id, uint64_t hdr, uint64_t arr, std::initializer_list<double> v) {
    PutArrayHeader(slot_base, id, hdr, arr, uint32_t(v.size()));
    size_t i = 0;
    for (double d : v) {
        uint8_t e[16] = {};
        std::memcpy(e, &d, 8);
        PutRaw(arr + 16 * i++, e, 16);
    }
}
static void PutTextArray(uint64_t slot_base, int id, uint64_t hdr, uint64_t arr, uint64_t strs, std::initializer_list<const char*> v) {
    PutArrayHeader(slot_base, id, hdr, arr, uint32_t(v.size()));
    size_t i = 0;
    for (const char* t : v) {
        const uint64_t refstr = strs + 0x100 * i, text = refstr + 0x40;
        PutRaw(text, t, std::strlen(t) + 1);
        PutRaw(refstr, &text, 8);
        uint8_t e[16] = {};
        std::memcpy(e, &refstr, 8);
        const uint32_t k1 = 1;
        std::memcpy(e + 12, &k1, 4);
        PutRaw(arr + 16 * i, e, 16);
        ++i;
    }
}
static void PlantBattle(uint64_t g, int mnfight) {
    PutReal(g, ut::var::kInbattle, 1);
    PutReal(g, ut::var::kMnfight, mnfight);
    PutReal(g, ut::var::kBmenuno, 0);
    PutReal(g, ut::var::kTurntimer, 100);
    PutReal(g, ut::var::kMytarget, 0);
    PutRealArray(g, ut::var::kIdealBorder, kHeapBase + 0x120000, kHeapBase + 0x120100, {32, 602, 250, 385});
    PutRealArray(g, ut::var::kBmenucoord, kHeapBase + 0x120200, kHeapBase + 0x120300, {1, 0, 0});
    PutTextArray(g, ut::var::kMonsterName, kHeapBase + 0x120400, kHeapBase + 0x120500, kHeapBase + 0x121000, {"Froggit"});
    PutRealArray(g, ut::var::kMonsterHp, kHeapBase + 0x120600, kHeapBase + 0x120700, {30});
    PutRealArray(g, ut::var::kMonsterMaxHp, kHeapBase + 0x120800, kHeapBase + 0x120900, {30});
}
// the soul instance: obj_heart's object index and sprite index near x,y (float pair), plus xstart,ystart
static void PutSoul(uint64_t s, float x, float y, bool signature) {
    PutRaw(s, &x, 4);
    PutRaw(s + 4, &y, 4);
    float sx = 320, sy = 320;
    PutRaw(s + 8, &sx, 4);
    PutRaw(s + 12, &sy, 4);
    int32_t o = signature ? ut::kObjHeart : 1, p = signature ? ut::kSprHeart : 2;
    PutRaw(s - 0x40, &o, 4);
    PutRaw(s - 0x3C, &p, 4);
}
// ---- node layout (what VA-11's game does): separate 48-byte nodes, created in SCR_GAMESTART's order, each with
// its variable id as an int32 16 bytes after its value (+16 from the value's address) ----
static int g_id_off = 32; // where the node keeps its id, from the start of the value
static void PutNodeReal(uint64_t value_addr, int id, double v) {
    uint8_t zero[16] = {};
    PutRaw(value_addr, zero, 16);
    PutRaw(value_addr, &v, 8);
    const int32_t i = id;
    PutRaw(value_addr + uint64_t(g_id_off), &i, 4);
}
static void PutNodeKind(uint64_t value_addr, int id, uint64_t ptr, uint32_t kind) {
    uint8_t e[16] = {};
    std::memcpy(e, &ptr, 8);
    std::memcpy(e + 12, &kind, 4);
    PutRaw(value_addr, e, 16);
    const int32_t i = id;
    PutRaw(value_addr + uint64_t(g_id_off), &i, 4);
}
static void PlantNodeGlobals(uint64_t lv_addr, int stride, int lv, int hp, int xp, int gold, int interact, int room) {
    const auto at = [&](int order) { return uint64_t(int64_t(lv_addr) + int64_t(stride) * (order - 18)); };
    PutNodeReal(at(18), ut::var::kLv, lv);
    PutNodeReal(at(4), ut::var::kMaxHp, lv < 20 ? 16 + 4 * lv : 99);
    PutNodeReal(at(3), ut::var::kHp, hp);
    PutNodeReal(at(17), ut::var::kXp, xp);
    PutNodeReal(at(16), ut::var::kGold, gold);
    PutNodeReal(at(7), ut::var::kAt, 4);
    PutNodeReal(at(8), ut::var::kDf, 0);
    // the others, spread around (arrays and strings were allocated between them in the real game)
    PutNodeReal(lv_addr + 0x3000, ut::var::kInteract, interact);
    PutNodeReal(lv_addr + 0x3100, ut::var::kMenuno, 0);
    PutNodeReal(lv_addr + 0x3200, ut::var::kInbattle, 0);
    PutNodeReal(lv_addr + 0x3300, ut::var::kCurrentRoom, room);
    PutNodeReal(lv_addr + 0x3400, ut::var::kKills, 3);
    // decoys with the same ids but values the game could never hold, farther away
    PutNodeReal(lv_addr - 0x1A000, ut::var::kInteract, 5000);
    PutNodeReal(lv_addr + 0x1B000, ut::var::kCurrentRoom, 123456);
    // text and arrays: kind 1 -> refstring -> text; kind 2 -> header
    const uint64_t refstr = kHeapBase + 0x130000, text = kHeapBase + 0x130100;
    PutRaw(text, "Pork", 5);
    PutRaw(refstr, &text, 8);
    PutNodeKind(lv_addr + 0x3500, ut::var::kCharname, refstr, 1);
    const uint64_t hdr = kHeapBase + 0x130200, arr = kHeapBase + 0x130300;
    uint8_t zero[32] = {};
    PutRaw(hdr, zero, 32);
    PutRaw(hdr + 8, &arr, 8);
    const uint32_t len = 3;
    PutRaw(hdr + 28, &len, 4);
    double cur = 1;
    uint8_t e[16] = {};
    std::memcpy(e, &cur, 8);
    PutRaw(arr, e, 16);
    PutNodeKind(lv_addr + 0x3600, ut::var::kMenucoord, hdr, 2);
}
// the player instance: obj_mainchara's index near a float (x, y) pair
static void PutPlayer(uint64_t s, float x, float y, int32_t obj) {
    PutRaw(s, &x, 4);
    PutRaw(s + 4, &y, 4);
    float sx = 100, sy = 100;
    PutRaw(s + 8, &sx, 4);
    PutRaw(s + 12, &sy, 4);
    PutRaw(s - 0x40, &obj, 4);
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

    // diagnostics: game.win readable -> ok after a few ticks; unreadable -> a FAIL line with a reason
    {
        g_heap.assign(1u << 20, 0);
        h = Host();
        inst = mod->create(&h, "");
        for (int i = 0; i < 8; ++i) mod->tick(inst, &h);
        std::printf("DIAG ok : alive=%lld gm_ok=%lld '%s'\n", (long long)g_i["ut_alive"], (long long)g_i["ut_gm_ok"], g_t["ut_diag_game"].c_str());
        CHECK(g_i["ut_alive"] == 1 && g_i["ut_gm_ok"] == 1 && g_t["ut_diag_game"].find("game.win ok") == 0);
        mod->destroy(inst);
        std::string saved = g_win;
        g_win = "/nonexistent/game.win";
        inst = mod->create(&h, "");
        for (int i = 0; i < 8; ++i) mod->tick(inst, &h);
        std::printf("DIAG bad: gm_ok=%lld '%s'\n", (long long)g_i["ut_gm_ok"], g_t["ut_diag_game"].c_str());
        CHECK(g_i["ut_gm_ok"] == 0 && g_t["ut_diag_game"].find("FAIL") != std::string::npos);
        img = {};
        CHECK(!ext->load_image(inst, &h, "module:ut:atlas:fnt_main:1", &img, sink));
        mod->tick(inst, &h);
        std::printf("DIAG img: '%s'\n", g_t["ut_diag_img"].c_str());
        CHECK(g_t["ut_diag_img"].find("FAIL") != std::string::npos);
        mod->destroy(inst);
        g_win = saved;
        g_i.clear();
        g_t.clear();
    }

    // ---- B. stats found in a random 24 MB heap, tracked, lost and found again ----
    g_heap.assign(24u << 20, 0);
    Randomize(1);
    const uint64_t base1 = kHeapBase + 0x600040; // inside the heap, 16-aligned
    PlantGlobals(base1, false, 0);
    h = Host();
    inst = mod->create(&h, "");
    int ticks = 0;
    while (ticks < 20 && g_i["ut_found"] != 1) { mod->tick(inst, &h); ++ticks; }
    std::printf("found after %d ticks, status='%s'\n", ticks, g_t["ut_status"].c_str());
    CHECK(g_i["ut_found"] == 1);
    mod->tick(inst, &h);
    CHECK(g_i["ut_lv"] == 3 && g_i["ut_hp"] == 17 && g_i["ut_maxhp"] == 28 && g_i["ut_gold"] == 45);
    CHECK(g_i["ut_xp"] == 22 && g_i["ut_kills"] == 2 && g_i["ut_at"] == 4 && g_i["ut_df"] == 0);
    CHECK(g_t["ut_name"] == "Pork");
    CHECK(g_i["ut_next"] == 18); // LV3 (xp 22) -> LV4 at 40
    CHECK(g_i["ut_menu_open"] == 0 && g_i["ut_interact"] == 0);
    // the game changes: menu opens, cursor moves to MAP (row 3), HP drops
    PlantGlobals(base1, true, 3);
    PutReal(base1, ut::var::kHp, 9);
    mod->tick(inst, &h);
    CHECK(g_i["ut_menu_open"] == 1 && g_i["ut_menu_cursor"] == 3 && g_i["ut_hp"] == 9);
    CHECK(g_i["ut_cur0"] == 0 && g_i["ut_cur3"] == 1 && g_i["ut_cur4"] == 0);
    std::printf("menu ok: %s\n", g_t["ut_status"].c_str());
    // the array moves (new run of the game): old one is wiped, module must lose then re-find it
    std::memset(&g_heap[size_t(base1 - kHeapBase)], 0, 16 * ut::var::kCount);
    Randomize(2);
    const uint64_t base2 = kHeapBase + 0x1200090;
    PlantGlobals(base2, false, 0);
    g_log.clear();
    char want[64];
    std::snprintf(want, sizeof want, "lv@0x%llx", (unsigned long long)(base2 + 16 * ut::var::kLv));
    bool lost = false, refound = false;
    for (ticks = 0; ticks < 3000 && !(lost && refound); ++ticks) {
        mod->tick(inst, &h);
        for (const auto& l : g_log) {
            if (l.find("stats lost") != std::string::npos) lost = true;
            if (lost && l.find("stats found:") != std::string::npos && l.find(want) != std::string::npos) refound = true;
        }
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
    // regression: the stats appear LATE (a game that is still on its title screen has none yet).
    // An earlier build never searched again after the first failed pass.
    CHECK(g_i["ut_found"] == 0);
    PutReal(kHeapBase + 0x300000, ut::var::kMaxHp, 28);
    int late = 0;
    for (; late < 1000 && g_i["ut_found"] != 1; ++late) mod->tick(inst, &h);
    std::printf("late stats found after %d more ticks\n", late);
    CHECK(g_i["ut_found"] == 1 && g_i["ut_lv"] == 3);
    mod->destroy(inst);
    // ---- D. CONTINUE screen, views, Frisk / Chara, room image ----
    {
        g_heap.assign(24u << 20, 0);
        Randomize(4);
        const uint64_t tb = kHeapBase + 0x400020;
        PlantTitle(tb, 5, 25, 6, 1, "USER");
        h = Host();
        inst = mod->create(&h, "");
        g_i.clear(); g_t.clear();
        for (int i = 0; i < 400 && g_i["ut_v_title"] != 1; ++i) mod->tick(inst, &h);
        std::printf("title: view_title=%lld name='%s' time='%s' room='%s' lv=%lld status='%s'\n", (long long)g_i["ut_v_title"], g_t["ut_t_name"].c_str(),
                    g_t["ut_t_time"].c_str(), g_t["ut_t_room"].c_str(), (long long)g_i["ut_t_lv"], g_t["ut_status"].c_str());
        CHECK(g_i["ut_v_title"] == 1 && g_i["ut_v_game"] == 0 && g_i["ut_v_other"] == 1);
        CHECK(g_t["ut_t_name"] == "USER" && g_t["ut_t_time"] == "5:25" && g_t["ut_t_room"] == "Ruins - Entrance");
        CHECK(g_i["ut_t_lv"] == 1 && g_i["ut_room"] == 6 && g_i["ut_is_frisk"] == 1 && g_i["ut_is_chara"] == 0);
        CHECK(g_i["ut_title_frisk"] == 1 && g_i["ut_title_chara"] == 0);
        // LOVE 1: Frisk walks (all four frames show up over time)
        std::map<int, int> frames;
        for (int i = 0; i < 80; ++i) { mod->tick(inst, &h); ++frames[int(g_i["ut_walk"])]; }
        CHECK(frames.size() == 4);
        // LOVE 12: still (frame 0 only); LOVE 19: Chara, still
        PlantTitle(tb, 5, 25, 6, 12, "USER");
        frames.clear();
        for (int i = 0; i < 80; ++i) { mod->tick(inst, &h); ++frames[int(g_i["ut_walk"])]; }
        CHECK(frames.size() == 1 && frames.count(0) == 1 && g_i["ut_is_frisk"] == 1);
        PlantTitle(tb, 5, 25, 6, 19, "USER");
        for (int i = 0; i < 5; ++i) mod->tick(inst, &h);
        CHECK(g_i["ut_is_chara"] == 1 && g_i["ut_is_frisk"] == 0 && g_i["ut_walk"] == 0);
        CHECK(g_i["ut_title_chara"] == 1 && g_i["ut_title_frisk"] == 0);
        PlantTitle(tb, 5, 25, 6, 9, "USER");
        frames.clear();
        for (int i = 0; i < 80; ++i) { mod->tick(inst, &h); ++frames[int(g_i["ut_walk"])]; }
        CHECK(frames.size() == 4); // LOVE 9 still walks
        // the room picture arrives through the host's image hook, 4x = the whole bottom screen
        img = {};
        CHECK(ext->load_image(inst, &h, "module:ut:room:6:4", &img, sink));
        std::printf("ROOM6 %u %u %016llx\n", img.w, img.h, (unsigned long long)fnv(img.px));
        CHECK(img.w == 1240 && img.h == 1080);
        img = {};
        CHECK(!ext->load_image(inst, &h, "module:ut:room:99999:4", &img, sink));
        // the game starts: globals appear, view switches to the game
        PlantGlobals(kHeapBase + 0x800040, false, 0);
        for (int i = 0; i < 3000 && g_i["ut_v_game"] != 1; ++i) mod->tick(inst, &h);
        std::printf("after game start: v_game=%lld v_title=%lld lv=%lld found=%lld status='%s'\n", (long long)g_i["ut_v_game"], (long long)g_i["ut_v_title"], (long long)g_i["ut_lv"], (long long)g_i["ut_found"], g_t["ut_status"].c_str());
        CHECK(g_i["ut_v_game"] == 1 && g_i["ut_v_title"] == 0 && g_i["ut_lv"] == 3);
        CHECK(g_i["ut_title_frisk"] == 0 && g_i["ut_title_chara"] == 0); // no Frisk drawn over the game view
        std::puts("views ok: title -> game");
        mod->destroy(inst);
        // nothing anywhere: NO FILE (both views off)
        g_heap.assign(8u << 20, 0);
        Randomize(5);
        inst = mod->create(&h, "");
        g_i.clear();
        for (int i = 0; i < 300; ++i) mod->tick(inst, &h);
        CHECK(g_i["ut_v_other"] == 0 && g_i["ut_v_title"] == 0 && g_i["ut_v_game"] == 0 && g_i["ut_alive"] == 1);
        std::puts("no file ok");
        mod->destroy(inst);
    }
    // ---- E. EXPERIMENT: fight box and soul ----
    {
        g_heap.assign(24u << 20, 0);
        Randomize(6);
        const uint64_t G = kHeapBase + 0x800040, S = kHeapBase + 0xA00040;
        PlantGlobals(G, false, 0);
        PlantBattle(G, 2);
        float t0 = 300, t1 = 330;
        PutSoul(S, t0, t1, true);
        // decoys: a fast bullet that leaves the box (other object index), a static pair, a slow double pair
        const uint64_t B1 = kHeapBase + 0xB00000, B2 = kHeapBase + 0xB10000, B3 = kHeapBase + 0xB20000;
        h = Host();
        inst = mod->create(&h, "");
        g_i.clear(); g_t.clear();
        float bx = 60;
        double dx = 200, dy = 300;
        for (int i = 0; i < 12; ++i) {
            bx += 6;
            float by = 280;
            PutRaw(B1, &bx, 4); PutRaw(B1 + 4, &by, 4);
            float sx2 = 311, sy2 = 318; PutRaw(B2, &sx2, 4); PutRaw(B2 + 4, &sy2, 4);
            dx += (i % 3 == 0) ? 1 : 0; PutRaw(B3, &dx, 8); PutRaw(B3 + 8, &dy, 8);
            mod->tick(inst, &h);
        }
        std::printf("fight: v_battle=%lld v_game=%lld enemy='%s' ehp=%lld/%lld turn='%s'\n", (long long)g_i["ut_v_battle"], (long long)g_i["ut_v_game"], g_t["ut_b_enemy"].c_str(),
                    (long long)g_i["ut_ehp"], (long long)g_i["ut_emaxhp"], g_t["ut_b_turn"].c_str());
        CHECK(g_i["ut_v_battle"] == 1 && g_i["ut_v_game"] == 0 && g_t["ut_b_enemy"] == "Froggit" && g_i["ut_ehp"] == 30 && g_i["ut_emaxhp"] == 30);
        CHECK(g_t["ut_b_turn"] == "ENEMY TURN" && g_i["ut_box_serial"] >= 1);
        // the soul moves (30 ticks): the tracker must end up on it, by signature
        for (int i = 0; i < 90; ++i) {
            t0 = 300 + 40 * std::sin(float(i) / 7.0f);
            t1 = 330 + 20 * std::cos(float(i) / 5.0f);
            PutSoul(S, t0, t1, true);
            bx += 6;
            float by = 280;
            PutRaw(B1, &bx, 4); PutRaw(B1 + 4, &by, 4);
            mod->tick(inst, &h);
        }
        std::printf("soul: on=%lld x=%lld y=%lld expected x=%ld y=%ld | %s\n", (long long)g_i["ut_soul_on"], (long long)g_i["ut_soul_x"], (long long)g_i["ut_soul_y"],
                    std::lround(-20 + 2 * t0), std::lround(-90 + 2 * t1), g_t["ut_b_diag"].c_str());
        CHECK(g_i["ut_soul_on"] == 1);
        CHECK(std::llabs(g_i["ut_soul_x"] - std::lround(-20 + 2 * t0)) <= 2 && std::llabs(g_i["ut_soul_y"] - std::lround(-90 + 2 * t1)) <= 2);
        CHECK(g_t["ut_b_diag"].find("locked: object+sprite signature") != std::string::npos);
        // the box is drawn as an overlay: black inside, white frame just outside, transparent beyond
        img = {};
        CHECK(ext->load_image(inst, &h, "module:ut:box:1", &img, sink));
        CHECK(img.w == 1240 && img.h == 1080);
        auto px = [&](int x, int y) { return &img.px[(size_t(y) * 1240 + size_t(x)) * 4]; };
        const int bx0 = -20 + 2 * 32, by0 = -90 + 2 * 250, bcx = -20 + 2 * 317, bcy = -90 + 2 * 317;
        CHECK(px(bcx, bcy)[3] == 255 && px(bcx, bcy)[0] == 0);       // inside: black
        CHECK(px(bx0 - 5, bcy)[0] == 255 && px(bx0 - 5, bcy)[3] == 255); // the frame: white
        CHECK(px(bx0 - 40, bcy)[3] == 0 && px(bcx, by0 - 40)[3] == 0);   // outside: transparent
        // enemy turn ends: the soul is hidden; the next turn finds it again (same address first)
        PutReal(G, ut::var::kMnfight, 0);
        mod->tick(inst, &h);
        CHECK(g_i["ut_soul_on"] == 0 && g_t["ut_b_turn"] == "YOUR TURN");
        PutReal(G, ut::var::kMnfight, 2);
        for (int i = 0; i < 70; ++i) { PutSoul(S, 300 + float(i % 20), 330, true); mod->tick(inst, &h); }
        CHECK(g_i["ut_soul_on"] == 1);
        // the fight ends: back to the game view
        PutReal(G, ut::var::kInbattle, 0);
        mod->tick(inst, &h);
        CHECK(g_i["ut_v_game"] == 1 && g_i["ut_v_battle"] == 0 && g_i["ut_soul_on"] == 0);
        std::puts("fight view ok (signature)");
        mod->destroy(inst);

        // fallback: no signature in memory; the pair that keeps moving inside the box wins over the decoys
        g_heap.assign(24u << 20, 0);
        Randomize(7);
        PlantGlobals(G, false, 0);
        PlantBattle(G, 2);
        PutSoul(S, 300, 330, false);
        h = Host();
        inst = mod->create(&h, "");
        g_i.clear();
        bx = 60;
        dx = 200;
        for (int i = 0; i < 200; ++i) {
            bx += 6;
            float by = 280;
            PutRaw(B1, &bx, 4); PutRaw(B1 + 4, &by, 4);
            dx += (i % 5 == 0) ? 1 : 0; PutRaw(B3, &dx, 8); PutRaw(B3 + 8, &dy, 8);
            t0 = 300 + 40 * std::sin(float(i) / 7.0f);
            t1 = 330 + 20 * std::cos(float(i) / 5.0f);
            PutSoul(S, t0, t1, false);
            mod->tick(inst, &h);
        }
        std::printf("fallback: on=%lld x=%lld (expected %ld) | %s\n", (long long)g_i["ut_soul_on"], (long long)g_i["ut_soul_x"], std::lround(-20 + 2 * t0), g_t["ut_b_diag"].c_str());
        CHECK(g_i["ut_soul_on"] == 1 && std::llabs(g_i["ut_soul_x"] - std::lround(-20 + 2 * t0)) <= 2);
        std::puts("fight view ok (movement fallback)");
        mod->destroy(inst);
    }
    // ---- F. node layout: stats found by creation order, the rest resolved by id ----
    {
        for (const int stride : {48, 32, 64}) {
            g_id_off = stride >= 48 ? 32 : 16; // the id has to fit inside the node
            g_heap.assign(24u << 20, 0);
            Randomize(10 + stride);
            const uint64_t LV = kHeapBase + 0x500000 + 0x10; // inside the heap
            PlantNodeGlobals(LV, stride, 3, 17, 22, 45, 5, 6);
            h = Host();
            inst = mod->create(&h, "");
            g_i.clear(); g_t.clear();
            for (int i = 0; i < 60 && g_i["ut_found"] != 1; ++i) mod->tick(inst, &h);
            for (int i = 0; i < 20; ++i) mod->tick(inst, &h); // let the resolver finish
            std::printf("nodes stride %d: found=%lld lv=%lld hp=%lld gold=%lld | %s | vars: %s\n", stride, (long long)g_i["ut_found"], (long long)g_i["ut_lv"], (long long)g_i["ut_hp"],
                        (long long)g_i["ut_gold"], g_t["ut_status"].c_str(), g_t["ut_diag_vars"].c_str());
            CHECK(g_i["ut_found"] == 1 && g_i["ut_lv"] == 3 && g_i["ut_hp"] == 17 && g_i["ut_maxhp"] == 28 && g_i["ut_gold"] == 45 && g_i["ut_xp"] == 22);
            CHECK(g_t["ut_status"].find("nodes " + std::to_string(stride)) != std::string::npos);
            CHECK(g_t["ut_diag_vars"].find(std::string("id@+") + std::to_string(g_id_off)) != std::string::npos);
            // resolved through ids: the menu flag, room, kills, name and the cursor array
            CHECK(g_i["ut_interact"] == 5 && g_i["ut_menu_open"] == 1 && g_i["ut_room_now"] == 6);
            CHECK(g_t["ut_name"] == "Pork" && g_i["ut_menu_cursor"] == 1 && g_i["ut_kills"] == 3);
            mod->destroy(inst);
        }
        std::puts("node layouts ok");
    }
    // ---- G. MAP / OPTIONS pages ----
    {
        g_heap.assign(24u << 20, 0);
        Randomize(20);
        const uint64_t G = kHeapBase + 0x800040, P = kHeapBase + 0xC00040;
        PlantGlobals(G, false, 0);
        PutReal(G, ut::var::kCurrentRoom, 6); // room_ruins1, 320x480
        PutRealArray(G, ut::var::kMenucoord, kHeapBase + 0x140000, kHeapBase + 0x140100, {0, 1, 0, 2, 0});
        PutTextArray(G, ut::var::kItemName, kHeapBase + 0x141000, kHeapBase + 0x141100, kHeapBase + 0x142000, {"Butterscotch Pie", "Face Steak", "", "", "", "", "", ""});
        PutTextArray(G, ut::var::kPhoneName, kHeapBase + 0x143000, kHeapBase + 0x143100, kHeapBase + 0x144000, {"Toriel", "Papyrus"});
        h = Host();
        inst = mod->create(&h, "");
        g_i.clear(); g_t.clear();
        float px_ = 100, py_ = 200;
        int ticks_ = 0;
        for (; ticks_ < 250 && g_i["ut_pl_on"] != 1; ++ticks_) {
            px_ = 100 + float(std::abs((ticks_ % 60) - 30)); // walks back and forth, 1 px a tick
            PutPlayer(P, px_, py_, 1584);
            mod->tick(inst, &h);
        }
        std::printf("map: page=%lld room=%lld loc='%s'/'%s' on=%lld serial=%lld | %s\n", (long long)g_i["page.show"], (long long)g_i["ut_map_room"], g_t["ut_loc"].c_str(),
                    g_t["ut_loc_sub"].c_str(), (long long)g_i["ut_pl_on"], (long long)g_i["ut_map_serial"], g_t["ut_map_diag"].c_str());
        CHECK(g_i["page.show"] == 3 && g_i["ut_map_room"] == 6 && g_i["ut_map_serial"] >= 1 && g_i["ut_pl_on"] == 1);
        CHECK(g_t["ut_loc"] == "Ruins" && g_t["ut_loc_sub"] == "Entrance");
        // the marker: the whole 320x480 room fitted into the 1108x662 frame, player centre -> heart top-left
        {
            const double sc = std::min({1108.0 / 320, 662.0 / 480, 4.0});
            const int padx = int((1108 - 320 * sc) / 2), pady = int((662 - 480 * sc) / 2);
            for (int i = 0; i < 20; ++i) {
                px_ = 100 + float(i * 3);
                PutPlayer(P, px_, py_, 1584);
                mod->tick(inst, &h);
            }
            const long ex = std::lround(66 + padx + (px_ + 10) * sc - 16), ey = std::lround(206 + pady + (py_ + 15) * sc - 16);
            std::printf("marker x=%lld y=%lld expected x=%ld y=%ld\n", (long long)g_i["ut_pl_x"], (long long)g_i["ut_pl_y"], ex, ey);
            CHECK(std::llabs(g_i["ut_pl_x"] - ex) <= 2 && std::llabs(g_i["ut_pl_y"] - ey) <= 2);
        }
        img = {};
        CHECK(ext->load_image(inst, &h, "module:ut:map:6", &img, sink));
        CHECK(img.w == 1108 && img.h == 662);
        std::printf("MAP6 %u %u %016llx\n", img.w, img.h, (unsigned long long)fnv(img.px));
        // the game's menu opens: OPTIONS mirrors it, with the item list and the cursors
        PutReal(G, ut::var::kInteract, 5);
        for (int i = 0; i < 20; ++i) for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 4 && g_i["ut_tab"] == 2);
        CHECK(g_t["ut_item0"] == "Butterscotch Pie" && g_t["ut_item1"] == "Face Steak" && g_t["ut_item2"].empty());
        CHECK(g_t["ut_phone0"] == "Toriel" && g_t["ut_phone1"] == "Papyrus");
        CHECK(g_i["ut_sec_item"] == 1 && g_i["ut_sec_stat"] == 0 && g_i["ut_icur1"] == 1 && g_i["ut_icur0"] == 0 && g_i["ut_pcur2"] == 1);
        // the MAP button wins while the menu stays open; opening the menu again goes back to OPTIONS
        CHECK(ext->on_action(inst, "tab.map", 0) == EDEN_DSMOD_TRUE);
        for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 3);
        PutReal(G, ut::var::kInteract, 0);
        for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 3);
        CHECK(ext->on_action(inst, "tab.options", 0) == EDEN_DSMOD_TRUE);
        for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 4);
        CHECK(ext->on_action(inst, "tab.map", 0) == EDEN_DSMOD_TRUE);
        PutReal(G, ut::var::kInteract, 5);
        for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 4); // opened again: auto, not the old MAP choice
        CHECK(ext->on_action(inst, "no.such.action", 0) == EDEN_DSMOD_FALSE);
        // a fight: page 5; a new room: a new map
        PutReal(G, ut::var::kInteract, 0);
        PutReal(G, ut::var::kInbattle, 1);
        for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 5);
        PutReal(G, ut::var::kInbattle, 0);
        PutReal(G, ut::var::kCurrentRoom, 12); // room_ruins7
        const int before = int(g_i["ut_map_serial"]);
        for (int i = 0; i < 5; ++i) mod->tick(inst, &h);
        CHECK(g_i["ut_map_room"] == 12 && g_i["ut_map_serial"] == before + 1 && g_t["ut_loc_sub"] == "Leaf Pile");
        std::puts("map and options pages ok");
        mod->destroy(inst);
        // module_error: game.win never opens
        {
            const std::string saved = g_win;
            g_win = "/nonexistent/game.win";
            inst = mod->create(&h, "");
            g_i.clear(); g_t.clear();
            for (int i = 0; i < 1300; ++i) mod->tick(inst, &h);
            std::printf("module_error=%lld '%s'\n", (long long)g_i["module_error"], g_t["module_error_message"].c_str());
            CHECK(g_i["module_error"] == 1 && g_t["module_error_message"].find("FAIL") != std::string::npos);
            mod->destroy(inst);
            g_win = saved;
        }
        // the pages of the other screens
        g_heap.assign(8u << 20, 0);
        Randomize(21);
        inst = mod->create(&h, "");
        g_i.clear();
        for (int i = 0; i < 100; ++i) for (int i_ = 0; i_ < 20; ++i_) mod->tick(inst, &h);
        CHECK(g_i["page.show"] == 1 && g_i["module_error"] == 0);
        mod->destroy(inst);
        std::puts("pages ok");
    }
    // ---- H. what your photos showed ----
    {
        // H1: at the title the game's variables already exist holding their DEFAULTS (lv 1, hp 20/20, zeros) and
        // the continue screen shows the save. That must be the CONTINUE page, not "in game"; once a save is loaded
        // (stats change, the room is past the intro) it must switch.
        g_heap.assign(24u << 20, 0);
        Randomize(30);
        const uint64_t G = kHeapBase + 0x800040, TB = kHeapBase + 0x400020;
        PutReal(G, ut::var::kLv, 1); PutReal(G, ut::var::kMaxHp, 20); PutReal(G, ut::var::kHp, 20); PutReal(G, ut::var::kXp, 0);
        PutReal(G, ut::var::kGold, 0); PutReal(G, ut::var::kAt, 0); PutReal(G, ut::var::kDf, 0); PutReal(G, ut::var::kKills, 0);
        PutReal(G, ut::var::kCurrentRoom, 0); // no room yet
        PlantTitle(TB, 5, 25, 6, 1, "USER");
        h = Host();
        inst = mod->create(&h, "");
        g_i.clear(); g_t.clear();
        for (int i = 0; i < 400; ++i) mod->tick(inst, &h);
        std::printf("title+defaults: found=%lld page=%lld view_title=%lld | %s\n", (long long)g_i["ut_found"], (long long)g_i["page.show"], (long long)g_i["ut_v_title"], g_t["ut_status"].c_str());
        CHECK(g_i["ut_found"] == 0 && g_i["page.show"] == 2 && g_i["ut_v_title"] == 1);
        // Continue: the save is loaded into the same variables
        PlantGlobals(G, false, 0);
        PutReal(G, ut::var::kCurrentRoom, 6);
        for (int i = 0; i < 400 && g_i["page.show"] != 3; ++i) mod->tick(inst, &h);
        std::printf("after Continue: found=%lld page=%lld lv=%lld\n", (long long)g_i["ut_found"], (long long)g_i["page.show"], (long long)g_i["ut_lv"]);
        CHECK(g_i["ut_found"] == 1 && g_i["page.show"] == 3 && g_i["ut_lv"] == 3);
        mod->destroy(inst);

        // H2: game.win is not readable when the module starts and appears later: the epoch changes, which is what
        // makes the host ask again for the font and the images it was refused before
        g_heap.assign(2u << 20, 0);
        h = Host();
        const std::string good = g_win;
        g_win = "/nonexistent/game.win";
        inst = mod->create(&h, "");
        g_i.clear();
        for (int i = 0; i < 200; ++i) mod->tick(inst, &h);
        CHECK(g_i["ut_gm_ok"] == 0 && g_i["__font_epoch"] == 0 && g_i["ut_ep10"] == 0);
        g_win = good;
        for (int i = 0; i < 130; ++i) mod->tick(inst, &h);
        std::printf("late game.win: gm_ok=%lld font_epoch=%lld ep10=%lld room_k=%lld\n", (long long)g_i["ut_gm_ok"], (long long)g_i["__font_epoch"], (long long)g_i["ut_ep10"], (long long)g_i["ut_room_k"]);
        CHECK(g_i["ut_gm_ok"] == 1 && g_i["__font_epoch"] == 1 && g_i["ut_ep10"] == 10 && g_i["ut_room_k"] / 1000 == 1);
        // keys that carry the epoch still resolve: frame = key % 10, room = key % 1000
        img = {};
        CHECK(ext->load_image(inst, &h, "module:ut:spr:spr_heart:10:11", &img, sink) && img.w == 176);
        CHECK(ext->load_image(inst, &h, "module:ut:spr:spr_maincharad:13:8", &img, sink) && img.w == 160 && img.h == 240);
        CHECK(ext->load_image(inst, &h, "module:ut:room:1006:4", &img, sink) && img.w == 1240);
        CHECK(ext->load_image(inst, &h, "module:ut:map:1006", &img, sink) && img.w == 1108);
        mod->destroy(inst);

        // H3: a host that refuses big reads (returns 0 above a size) still works: the reader shrinks its pieces
        g_cap = 100000;
        inst = mod->create(&h, "");
        g_i.clear();
        for (int i = 0; i < 20; ++i) mod->tick(inst, &h);
        img = {};
        CHECK(g_i["ut_gm_ok"] == 1 && ext->load_image(inst, &h, "module:ut:atlas:fnt_main:1", &img, sink) && img.w == 256 && fnv(img.px) == 0x6caaa3a4d8009ea3ULL);
        std::puts("small-read host ok");
        mod->destroy(inst);
        g_cap = ~size_t(0);

        // H4: another name for the data file
        g_name = "romfs/game.win";
        inst = mod->create(&h, "");
        g_i.clear();
        for (int i = 0; i < 20; ++i) mod->tick(inst, &h);
        CHECK(g_i["ut_gm_ok"] == 1);
        std::puts("alternative file name ok");
        mod->destroy(inst);
        g_name = "game.win";
    }
    std::puts("ALL TESTS PASSED");
    return 0;
}
