// Desktop test for the Undertale companion module. It drives the module exactly like the host
// does (create, save extension, tick/sample, images, data, font) against YOUR game.win and a
// synthetic file0, and writes PNGs so the result can be looked at.
//
//   UT_ROMFS=/path/to/romfs UT_OUT=/tmp/ut-test ./undertale_test
//
// Build (see native/README.md for the include paths):
//   g++ -std=c++20 -I $EDEN/src -I $EDEN/externals/stb -I native/modules \
//       native/modules/010080B00AD66000_test.cpp native/modules/010080B00AD66000.cpp -o undertale_test

// stb_image's implementation lives in the module; only the PNG writer is needed here.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"

extern "C" {
const EdenDsmodModuleApi* eden_dsmod_get_module(uint32_t, uint64_t);
const EdenDsmodModuleExtensions* eden_dsmod_get_extensions(uint32_t, uint64_t);
const EdenDsmodFontExtensions* eden_dsmod_get_font_extensions(uint32_t, uint64_t);
const EdenDsmodModuleDataExtensions* eden_dsmod_get_data_extensions(uint32_t, uint64_t);
const EdenDsmodModuleSaveExtensions* eden_dsmod_get_save_extensions(uint32_t, uint64_t);
}

static int g_fail = 0;
#define CHECK(c, ...)                                  \
    do {                                               \
        if (!(c)) {                                    \
            ++g_fail;                                  \
            std::printf("FAIL %s: ", #c);              \
            std::printf(__VA_ARGS__);                  \
            std::printf("\n");                         \
        }                                              \
    } while (0)

static FILE* g_win = nullptr;
static std::string g_save, g_ini;
static std::map<std::string, std::string> g_text;
static std::map<std::string, int64_t> g_int;

static size_t ReadRomfs(void*, const char* path, uint64_t off, void* out, size_t n) {
    if (!g_win || (std::strcmp(path, "game.win") != 0 && std::strcmp(path, "romfs:game.win") != 0)) return 0;
    if (!out) {
        std::fseek(g_win, 0, SEEK_END);
        return size_t(std::ftell(g_win));
    }
    std::fseek(g_win, long(off), SEEK_SET);
    return std::fread(out, 1, n, g_win);
}
static size_t ReadSave(void*, const char* rel, uint64_t off, void* out, size_t n) {
    const std::string& f = std::strcmp(rel, "file0") == 0 ? g_save : std::strcmp(rel, "undertale.ini") == 0 ? g_ini : std::string();
    if (off >= f.size()) return 0;
    const size_t k = std::min(n, size_t(f.size() - off));
    std::memcpy(out, f.data() + off, k);
    return k;
}
static void Log(void*, uint32_t, const char* m) { std::printf("  [log] %s\n", m); }
static void Begin(void*) { g_text.clear(); g_int.clear(); }
static void PubI(void*, const char* k, int64_t v) { g_int[k] = v; }
static void PubT(void*, const char* k, const char* v) { g_text[k] = v; }
static void End(void*) {}

struct Img {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> px;
};
static void ImgSink(void* r, uint32_t w, uint32_t h, const uint8_t* p, size_t n) {
    auto* i = static_cast<Img*>(r);
    i->w = w;
    i->h = h;
    i->px.assign(p, p + n);
}
static void DataSink(void* r, const uint8_t* b, size_t n) { static_cast<std::vector<uint8_t>*>(r)->assign(b, b + n); }
struct Font {
    uint32_t line = 0, first = 0;
    std::vector<EdenDsmodFontGlyph> g;
};
static void FontSink(void* r, uint32_t line, uint32_t first, const EdenDsmodFontGlyph* g, uint32_t n) {
    auto* f = static_cast<Font*>(r);
    f->line = line;
    f->first = first;
    f->g.assign(g, g + n);
}

static std::string MakeFile0(int room) {
    std::string s;
    auto add = [&](const std::string& v) { s += v + "\n"; };
    add("Frisk");                     // 1 name
    add("3");                         // 2 LV
    add("28");                        // 3 max HP
    add("0");                         // 4 max EN
    add("14");                        // 5 AT
    add("0");                         // 6 weapon AT
    add("11");                        // 7 DF
    add("0");                         // 8 armor DF
    add("0");                         // 9 SP
    add("47");                        // 10 EXP
    add("112");                       // 11 gold
    add("0");                         // 12 kills
    const int items[8] = {1, 3, 4, 13, 0, 0, 0, 0};
    const int phone[8] = {201, 202, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 8; ++i) {
        add(std::to_string(items[i]));
        add(std::to_string(phone[i]));
    }
    add("3");  // 29 weapon: Stick
    add("4");  // 30 armor: Bandage
    for (int i = 0; i < 512; ++i) add("0"); // 31..542 flags
    add("0");                                // 543 plot
    add("0"), add("0"), add("0");            // 544..546 menuchoice
    add("0");                                // 547 song
    add(std::to_string(room));               // 548 room
    add("54321");                            // 549 time
    return s;
}

static void WritePng(const std::string& dir, const char* name, int w, int h, const uint8_t* px) {
    const std::string p = dir + "/" + name;
    stbi_write_png(p.c_str(), w, h, 4, px, w * 4);
    std::printf("  wrote %s (%dx%d)\n", p.c_str(), w, h);
}

int main() {
    const char* romfs = std::getenv("UT_ROMFS");
    const std::string out = std::getenv("UT_OUT") ? std::getenv("UT_OUT") : "/tmp/ut-test";
    const std::string win = std::string(romfs ? romfs : ".") + "/game.win";
    g_win = std::fopen(win.c_str(), "rb");
    if (!g_win) {
        std::printf("cannot open %s (set UT_ROMFS)\n", win.c_str());
        return 2;
    }
    std::system(("mkdir -p " + out).c_str());

    EdenDsmodHostApi host{};
    host.abi_version = EDEN_DSMOD_MODULE_ABI_VERSION;
    host.struct_size = sizeof(host);
    host.abi_hash = EDEN_DSMOD_MODULE_ABI_HASH;
    host.title_id = UINT64_C(0x010080B00AD66000);
    host.read_romfs = ReadRomfs;
    host.log = Log;
    host.begin_output = Begin;
    host.publish_i64 = PubI;
    host.publish_text = PubT;
    host.end_output = End;

    const auto* mod = eden_dsmod_get_module(EDEN_DSMOD_MODULE_ABI_VERSION, EDEN_DSMOD_MODULE_ABI_HASH);
    CHECK(mod && mod->title_id == host.title_id, "module table");
    const auto* ext = eden_dsmod_get_extensions(EDEN_DSMOD_EXT_VERSION, EDEN_DSMOD_EXT_HASH);
    const auto* fext = eden_dsmod_get_font_extensions(EDEN_DSMOD_FONT_EXT_VERSION, EDEN_DSMOD_FONT_EXT_HASH);
    const auto* dext = eden_dsmod_get_data_extensions(EDEN_DSMOD_DATA_EXT_VERSION, EDEN_DSMOD_DATA_EXT_HASH);
    const auto* sext = eden_dsmod_get_save_extensions(EDEN_DSMOD_SAVE_EXT_VERSION, EDEN_DSMOD_SAVE_EXT_HASH);
    CHECK(ext && fext && dext && sext, "extension tables");
    if (!mod || !ext || !fext || !dext || !sext) return 1;

    // A wrong title must be refused.
    EdenDsmodHostApi bad = host;
    bad.title_id = 1;
    CHECK(mod->create(&bad, "{}") == nullptr, "create must refuse another title");

    void* inst = mod->create(&host, "{}");
    CHECK(inst != nullptr, "create");
    if (!inst) return 1;

    // Before any save: logo state, no crash.
    mod->tick(inst, &host);
    CHECK(g_int["ut.v_logo"] == 1 && g_int["ut.v_cont"] == 0, "no save yet: logo");
    CHECK(g_int["ut.has_save"] == 0, "no save flag");

    // Find a room index from the game's own ROOM list (room_ruins12A is "Ruins - Mouse Hole").
    int room = -1;
    {
        uint8_t hdr[8];
        uint64_t at = 8;
        while (ReadRomfs(nullptr, "game.win", at, hdr, 8) == 8) {
            uint32_t sz;
            std::memcpy(&sz, hdr + 4, 4);
            if (!std::memcmp(hdr, "ROOM", 4)) {
                std::vector<uint8_t> ch(sz);
                ReadRomfs(nullptr, "game.win", at + 8, ch.data(), sz);
                uint32_t n;
                std::memcpy(&n, ch.data(), 4);
                for (uint32_t i = 0; i < n; ++i) {
                    uint32_t p, np;
                    std::memcpy(&p, &ch[4 + 4 * i], 4);
                    std::memcpy(&np, &ch[p - (at + 8)], 4);
                    char name[64] = {};
                    ReadRomfs(nullptr, "game.win", np, name, 63);
                    if (!std::strcmp(name, "room_ruins12A")) room = int(i);
                }
            }
            at += 8 + sz;
        }
    }
    CHECK(room >= 0, "room_ruins12A index");
    std::printf("room_ruins12A = %d\n", room);

    g_save = MakeFile0(room);
    EdenDsmodHostSaveApi sapi{};
    sapi.version = EDEN_DSMOD_SAVE_EXT_VERSION;
    sapi.struct_size = sizeof(sapi);
    sapi.abi_hash = EDEN_DSMOD_SAVE_EXT_HASH;
    sapi.read_save_file = ReadSave;
    sext->configure(inst, &sapi);

    for (int i = 0; i < 130; ++i) mod->tick(inst, &host);
    CHECK(g_int["ut.has_save"] == 1, "save parsed");
    CHECK(g_int["ut.v_logo"] == 1, "still on the logo before the timer");
    CHECK(ext->on_action(inst, "go", 1), "go continue");
    mod->tick(inst, &host);
    CHECK(g_int["ut.v_cont"] == 1 && g_int["ut.v_logo"] == 0 && g_int["ut.v_nofile"] == 0, "continue panel");
    CHECK(g_text["ut.c_name"] == "Frisk" && g_text["ut.c_lv"] == "LV 3" && g_text["ut.c_hp"] == "28 / 28", "continue texts");
    CHECK(g_text["ut.dbg"] == "file0 ok | ini no encontrado", "dbg '%s'", g_text["ut.dbg"].c_str());
    CHECK(ext->on_action(inst, "go", 3), "go map");
    mod->tick(inst, &host);
    CHECK(g_int["ut.v_map"] == 1 && g_int["ut.v_game"] == 1 && g_int["ut.hl_map"] == 1 && g_int["ut.lo_opts"] == 1, "map view");
    CHECK(ext->on_action(inst, "go", 2), "go options");
    mod->tick(inst, &host);
    CHECK(g_int["ut.v_opts"] == 1 && g_int["ut.hl_opts"] == 1 && g_int["ut.lo_map"] == 1, "options view");
    CHECK(!ext->on_action(inst, "go", 7), "go out of range refused");

    std::printf("published:\n");
    for (auto& [k, v] : g_text) std::printf("  %-14s = %s\n", k.c_str(), v.c_str());
    CHECK(g_text["ut.t_name"] == "\"Frisk\"", "name '%s'", g_text["ut.t_name"].c_str());
    CHECK(g_text["ut.t_lv"] == "LV  3", "lv '%s'", g_text["ut.t_lv"].c_str());
    CHECK(g_text["ut.t_hp"] == "HP  28 / 28", "hp '%s'", g_text["ut.t_hp"].c_str());
    CHECK(g_text["ut.t_at"] == "AT  14 (0)", "at '%s'", g_text["ut.t_at"].c_str());
    CHECK(g_text["ut.t_exp"] == "EXP: 47", "exp '%s'", g_text["ut.t_exp"].c_str());
    CHECK(g_text["ut.t_next"] == "NEXT: 23", "next '%s'", g_text["ut.t_next"].c_str()); // 70 - 47
    CHECK(g_text["ut.t_weapon"] == "WEAPON: Stick", "weapon '%s'", g_text["ut.t_weapon"].c_str());
    CHECK(g_text["ut.t_armor"] == "ARMOR: Bandage", "armor '%s'", g_text["ut.t_armor"].c_str());
    CHECK(g_text["ut.t_gold"] == "GOLD: 112", "gold '%s'", g_text["ut.t_gold"].c_str());
    CHECK(g_text["ut.loc"] == "Ruins - Mouse Hole", "location '%s'", g_text["ut.loc"].c_str());
    CHECK(g_text["ut.item0"] == "Monster Candy", "item0 '%s'", g_text["ut.item0"].c_str());
    CHECK(g_text["ut.item4"].empty(), "empty slot");
    CHECK(g_text["ut.cell0"] == "Say Hello", "cell0 '%s'", g_text["ut.cell0"].c_str());
    CHECK(g_text["ut.t_time"] == "30:10", "time '%s'", g_text["ut.t_time"].c_str()); // 54321 / 30 = 1810.7 s
    CHECK(g_text["ut.room_src"] == "module:room:room_ruins12A", "room src '%s'", g_text["ut.room_src"].c_str());
    CHECK(g_text["ut.walk_src"].rfind("module:gm:spr_maincharar:", 0) == 0, "walk '%s'", g_text["ut.walk_src"].c_str());

    CHECK(ext->on_action(inst, "nav", 2), "nav action");
    mod->tick(inst, &host);
    CHECK(g_int["ut.tab"] == 2, "tab published");
    CHECK(g_int["ut.show_cell"] == 1 && g_int["ut.show_stat"] == 0 && g_int["ut.sel_cell"] == 1, "tab gates");
    CHECK(!ext->on_action(inst, "nav", 9), "nav out of range is refused");
    CHECK(!ext->on_action(inst, "nonsense", 0), "unknown action is refused");

    // Images
    auto load = [&](const char* key, const char* png) {
        Img img;
        const bool ok = ext->load_image(inst, &host, key, &img, ImgSink) != 0;
        CHECK(ok && img.w && img.h && img.px.size() == size_t(img.w) * img.h * 4, "image %s", key);
        if (ok) WritePng(out, png, int(img.w), int(img.h), img.px.data());
        return img;
    };
    const Img logo = load("module:gm:spr_undertaletitle:0:2", "logo.png");
    CHECK(logo.w == 640 && logo.h == 480, "logo size %ux%u", logo.w, logo.h);
    load("gm:spr_maincharar:2:6", "frisk_walk.png");
    load("gm:spr_charar:0:6", "chara.png");
    load("gm:spr_heart:0:2", "heart.png");
    const Img map = load("module:room:room_ruins12A", "room_ruins12A.png");
    load("room:room_ruins1", "room_ruins1.png");
    load("room:room_water1", "room_water1.png");
    const Img atlas = load("module:font", "font_atlas.png");
    Img none;
    CHECK(!ext->load_image(inst, &host, "gm:no_such_sprite_xyz:0:1", &none, ImgSink), "missing sprite is refused");
    CHECK(!ext->load_image(inst, &host, "room:no_such_room", &none, ImgSink), "missing room is refused");
    (void)map;

    // Font: data -> decode -> draw a line of text exactly like a label does (top-aligned glyphs).
    std::vector<uint8_t> blob;
    CHECK(dext->load_data(inst, &host, "module:fontdata", &blob, DataSink) && blob.size() > 10, "fontdata");
    Font font;
    CHECK(fext->decode_font(inst, blob.data(), blob.size(), &font, FontSink), "decode_font");
    CHECK(!fext->decode_font(inst, blob.data(), 4, &font, FontSink), "short font refused");
    std::printf("font: line %u first %u glyphs %zu\n", font.line, font.first, font.g.size());
    const char* lines[] = {"\"Frisk\"", "LV  3", "HP  28 / 28", "AT  14 (0)", "EXP: 47", "WEAPON: Stick", "GOLD: 112"};
    const int scale = 2, W = 700, H = int(font.line) * scale * 8 + 20;
    std::vector<uint8_t> canvas(size_t(W) * H * 4, 0);
    for (size_t i = 3; i < canvas.size(); i += 4) canvas[i] = 255;
    int y = 10;
    for (const char* ln : lines) {
        int x = 10;
        for (const char* c = ln; *c; ++c) {
            const int cp = uint8_t(*c) - int(font.first);
            if (cp < 0 || size_t(cp) >= font.g.size()) continue;
            const auto& g = font.g[size_t(cp)];
            for (int gy = 0; gy < g.h; ++gy)
                for (int gx = 0; gx < g.w; ++gx) {
                    const uint8_t* s = &atlas.px[(size_t(g.y + gy) * atlas.w + g.x + gx) * 4];
                    if (s[3] < 128) continue;
                    for (int j = 0; j < scale; ++j)
                        for (int i = 0; i < scale; ++i) {
                            const int ox = x + (gx + g.bearing_x) * scale + i;
                            const int oy = y + (gy + int(font.line) - g.bearing_y) * scale + j;
                            if (ox < 0 || ox >= W || oy < 0 || oy >= H) continue;
                            std::memcpy(&canvas[(size_t(oy) * W + ox) * 4], s, 4);
                        }
                }
            x += g.advance * scale;
        }
        y += int(font.line) * scale;
    }
    WritePng(out, "font_test.png", W, H, canvas.data());

    // A changed save is picked up.
    g_save = MakeFile0(room);
    g_save.replace(g_save.find("Frisk"), 5, "Chara");
    for (int i = 0; i < 130; ++i) mod->tick(inst, &host);
    CHECK(g_text["ut.t_name"] == "\"Chara\"", "changed save re-read: %s", g_text["ut.t_name"].c_str());

    // A garbage save must not replace a good one or crash.
    g_save = "garbage\n1\n";
    for (int i = 0; i < 130; ++i) mod->tick(inst, &host);
    CHECK(g_text["ut.t_name"] == "\"Chara\"", "garbage save ignored");

    mod->destroy(inst);

    // Scenario: only undertale.ini is readable (what the Continue screen itself uses).
    g_save.clear();
    g_ini = "[General]\nName=\"Oa\"\nLove=\"1.000000\"\nTime=\"2760.000000\"\nKills=\"0.000000\"\nRoom=\"" +
            std::to_string(room) + ".000000\"\nGameStarted=\"1.000000\"\n[Toriel]\nTK=\"0.000000\"\n";
    void* ini = mod->create(&host, "{}");
    sext->configure(ini, &sapi);
    for (int i = 0; i < 5; ++i) mod->tick(ini, &host);
    ext->on_action(ini, "go", 1);
    mod->tick(ini, &host);
    CHECK(g_int["ut.v_cont"] == 1, "ini only: continue panel");
    CHECK(g_text["ut.c_name"] == "Oa" && g_text["ut.c_lv"] == "LV 1" && g_text["ut.c_hp"] == "20 / 20", "ini texts");
    CHECK(g_text["ut.t_time"] == "1:32" && g_text["ut.loc"] == "Ruins - Mouse Hole", "ini time/loc '%s' '%s'", g_text["ut.t_time"].c_str(), g_text["ut.loc"].c_str());
    CHECK(g_text["ut.c_gold"].empty() && g_text["ut.item0"].empty(), "ini only: no gold/items");
    CHECK(g_text["ut.dbg"] == "file0 no encontrado | ini ok", "ini dbg '%s'", g_text["ut.dbg"].c_str());
    mod->destroy(ini);

    // Scenario: nothing readable: NO FILE, Options/Map refused, and the logo times out to it.
    g_ini.clear();
    void* nofile = mod->create(&host, "{}");
    sext->configure(nofile, &sapi);
    for (int i = 0; i < 100; ++i) mod->tick(nofile, &host);
    CHECK(g_int["ut.v_logo"] == 1, "no save: logo first");
    for (int i = 0; i < 900; ++i) mod->tick(nofile, &host);
    CHECK(g_int["ut.v_nofile"] == 1 && g_int["ut.v_logo"] == 0, "no save: logo times out to NO FILE");
    ext->on_action(nofile, "go", 2);
    mod->tick(nofile, &host);
    CHECK(g_int["ut.v_nofile"] == 1 && g_int["ut.v_opts"] == 0, "no save: options not reachable");
    CHECK(g_text["ut.dbg"] == "file0 no encontrado | ini no encontrado", "none dbg '%s'", g_text["ut.dbg"].c_str());
    mod->destroy(nofile);
    std::printf(g_fail ? "\n%d check(s) FAILED\n" : "\nall checks passed\n", g_fail);
    return g_fail ? 1 : 0;
}
