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
//   ut_v_game / ut_v_title / ut_v_other   which screen to show: in game / CONTINUE screen / either (0 both = NO FILE)
//   ut_t_name ut_t_lv ut_t_time ut_room ut_t_room   what the CONTINUE screen shows (name, LV, m:ss, room index and name)
//   ut_love ut_is_frisk ut_is_chara ut_walk   LOVE of whichever screen is up, which character, walk frame 0..3
//   ut_title_frisk ut_title_chara   the same two flags, true only on the CONTINUE screen
//   page.show   which page to show (page_binds): 1 NO FILE, 2 CONTINUE, 3 MAP, 4 OPTIONS, 5 FIGHT
//   MAP page: ut_map_room ut_map_serial ut_pl_on ut_pl_x ut_pl_y ut_loc ut_loc_sub ut_map_diag; image module:ut:map:<room>
//   OPTIONS page (mirror of the game's menu): ut_item0..7 ut_phone0..7 ut_icur0..7 ut_pcur0..7 ut_sec_item/stat/cell
//   module_error / module_error_message: shown by the default page when game.win cannot be read
//   EXPERIMENT (fight): ut_v_battle (ut_v_game is now "in game, not in a fight"), ut_box_serial, ut_soul_on,
//   ut_soul_x/y (screen px of the soul's top-left), ut_b_turn ut_b_enemy ut_ehp ut_emaxhp ut_b_diag
// Images:  module:ut:spr:<sprite>[:<frame>[:<scale>]]    module:ut:atlas:<font>[:<scale>]
//          module:ut:room:<room index>[:<scale>]   (save-point window of a room, 310x270 x scale)
//          module:ut:box:<serial>                  (EXPERIMENT: the fight box as a 1240x1080 overlay)
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "core/mods/dsmod_module_abi.h"
#include "core/mods/dsmod_module_extensions.h"
#include "core/mods/modules/dsmod_module_sdk.h"

// stb_image's implementation is compiled here, once: ut_gm.h includes stb_image.h after these defines.
// (The explicit include that used to follow was removed in the community-tested overlay.)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_ASSERT(x) ((void)0) /* keeps build paths (/home/runner/...) out of the .so */

#include "ut_gm.h"
#include "ut_rooms.h"
#include "ut_scan.h"
#include "ut_soul.h"

using namespace dsmod_sdk::int_types;

namespace {

constexpr u64 kTitleId = 0x010080B00AD66000ULL;
constexpr u64 kStrikesMax = 90;  // ~1.5 s of mismatches before the stats are considered lost
constexpr u64 kRescanWait = 120; // ~2 s between full heap passes while nothing is found
constexpr int kMenuInteract = 5; // hypothesis, see header
// The 640x480 battle room is shown 2x, shifted so the fight box sits near the middle of the 1240x1080 screen.
constexpr int kMapScale = 2, kMapOx = -20, kMapOy = -90;
constexpr int kScreenW = 1240, kScreenH = 1080;
// The map frame of the MAP page (inside the white frame) and the picture that fills it.
constexpr int kMapX = 66, kMapY = 206, kMapW = 1108, kMapH = 662;
constexpr int kHeartPx = 32; // the marker: spr_heart at 2x

struct Module {
    EdenDsmodHostApi host{};
    ut::Finder finder;
    ut::GameWin gm;
    std::mutex gm_mutex;
    mutable std::mutex diag_mutex; // guards the two strings below (copied in microseconds)
    std::string game_diag = "game.win: not tried";
    std::string image_diag = "none requested";
    std::atomic<bool> game_ok{false};
    std::atomic<int> gm_epoch{0}; // 0 until game.win is readable, then 1: makes the host ask again for the font and images
    std::string game_path;        // the romfs name that worked
    u64 game_tries = 0;
    int shown_page = 0, pending_page = 0, pending_ticks = 0;
    double next_xp = 0;
    // EXPERIMENT: fight box + soul
    // MAP / OPTIONS pages
    int player_obj = -1;                      // obj_mainchara's index, read from game.win
    ut::InstanceTracker player{ut::TrackerConfig{}};
    int map_room = -1, map_serial = 0;
    ut::GameWin::MapFit map_fit;
    bool map_fit_ok = false;
    std::string loc_area, loc_sub;
    std::string items[8], phones[8];
    double mc[5] = {0, 0, 0, 0, 0};
    std::atomic<int> tab_pref{0};             // 0 follow the game (menu open -> OPTIONS), 1 MAP, 2 OPTIONS
    int page = 1;
    int last_open = 0;
    ut::Slots slots;          // where the game's variables live (set when the stats are found)
    ut::Resolver resolver;    // finds the rest of them by id in the node layouts
    double room_now = -1;     // global.currentroom
    ut::Battle battle;
    bool in_battle = false;
    bool enemy_turn = false;
    ut::InstanceTracker soul{ut::TrackerConfig{ut::kObjHeart, ut::kSprHeart, true, 12.0, 24.0}};
    int box_serial = 0;
    ut::SoulBox box_now;      // guarded by diag_mutex (the image hook reads it from another thread)
    bool box_valid = false;   // guarded by diag_mutex
    std::string battle_diag = "no battle";
    std::string resolver_diag = "-";
    // CONTINUE screen (title) block and the view the companion should show
    bool title_has = false;
    ut::Title title;
    u64 tstrikes = 0;
    int view = 0; // 0 no file / idle, 1 continue screen, 2 in game
    double love = 0;
    int walk = 0;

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

    void SetGameDiag(const std::string& s) {
        std::scoped_lock lock{diag_mutex};
        game_diag = s;
    }

    // Opens game.win now and then (not every tick) so the diagnostics show whether the romfs is readable,
    // before any image is requested. Runs on the tick thread; the open itself is a few MB of reads.
    // A failed picture request is only repeated for ~20 s and then dropped, and the game's romfs can become
    // readable later than that. So the keys of every picture, and the font epoch, carry this number: it changes
    // when game.win turns readable, which makes the host ask again.
    void MarkGameReady() {
        if (!game_ok.exchange(true)) ++gm_epoch;
    }

    void TryOpenGame() {
        // until it opens: every 2 s for the first minute, then every 10 s
        if (game_ok.load() || !(ticks == 5 || (ticks < 3600 ? ticks % 120 == 0 : ticks % 600 == 0))) return;
        std::scoped_lock lock{gm_mutex};
        ++game_tries;
        if (OpenGame(nullptr)) {
            MarkGameReady();
            player_obj = gm.ObjectIndex("obj_mainchara");
            player.Configure(ut::TrackerConfig{player_obj, 0, false, 12.0, 24.0});
            SetGameDiag("game.win ok " + std::to_string(gm.Sprites().size()) + " sprites");
        } else {
            SetGameDiag("game.win FAIL: " + (gm.Error().empty() ? std::string("no romfs / bad size") : gm.Error()) +
                        " (try " + std::to_string(game_tries) + ")");
        }
    }

    void Tick() {
        ++ticks;
        TryOpenGame();
        TickState(Reader());
        UpdateView();
    }

    static std::string Pretty(const std::string& asset) { // "room_ruins12A" -> area name
        static const struct { const char* prefix; const char* area; } k[] = {
            {"room_ruins", "Ruins"}, {"room_tundra", "Snowdin"}, {"room_water", "Waterfall"}, {"room_fire", "Hotland"},
            {"room_core", "Core"}, {"room_castle", "New Home"}, {"room_asgore", "New Home"}, {"room_truelab", "True Lab"},
            {"room_sans", "Snowdin"}, {"room_papy", "Snowdin"}, {"room_undyne", "Waterfall"}, {"room_alphys", "Hotland"}};
        for (const auto& e : k)
            if (asset.rfind(e.prefix, 0) == 0) return e.area;
        return asset;
    }

    void TickMenuData(const ut::PeekFn& peek) {
        for (int i = 0; i < 8; ++i) {
            items[i] = ut::ArrayText(peek, slots, ut::var::kItemName, i);
            phones[i] = ut::ArrayText(peek, slots, ut::var::kPhoneName, i);
        }
        for (int i = 0; i < 5; ++i) {
            double d;
            mc[i] = ut::ArrayRealAny(peek, slots, ut::var::kMenucoord, i, d) ? d : 0;
        }
    }

    // Where the player is on the map. The map picture only changes with the room; the player's marker moves.
    void TickMap(const ut::PeekFn& peek) {
        const u64 hb = host.get_heap_begin ? host.get_heap_begin(host.userdata) : 0;
        const u64 he = host.get_heap_end ? host.get_heap_end(host.userdata) : 0;
        const int room = int(room_now);
        if (!in_battle && game_ok.load() && room >= 0 && room != map_room) {
            std::unique_lock<std::mutex> lk(gm_mutex, std::try_to_lock); // do not stall a tick behind a slow picture
            int w = 0, h = 0;
            if (lk.owns_lock() && gm.Ready() && gm.RoomSize(room, w, h)) {
                map_fit = ut::GameWin::FitRoom(w, h, kMapW, kMapH, 4.0);
                map_fit_ok = true;
                map_room = room;
                ++map_serial;
                player.Reset();
                const char* text = ut::RoomText(room);
                std::string area, sub;
                if (*text) {
                    const std::string t = text;
                    const size_t dash = t.find(" - ");
                    area = dash == std::string::npos ? t : t.substr(0, dash);
                    sub = dash == std::string::npos ? "" : t.substr(dash + 3);
                } else {
                    area = Pretty(gm.RoomName(room));
                }
                loc_area = area;
                loc_sub = sub;
                Log("map room " + std::to_string(room) + " " + gm.RoomName(room) + " " + std::to_string(w) + "x" + std::to_string(h));
            }
        }
        const bool active = !in_battle && map_fit_ok && player_obj >= 0;
        player.Step(peek, ut::SoulBox{0, double(map_fit.room_w), 0, double(map_fit.room_h)}, active, hb, he);
    }

    void TickBattle(const ut::PeekFn& peek) {
        in_battle = int(inbattle) == 1;
        if (!in_battle) {
            if (soul.Candidates() || soul.Have() || soul.Addr()) soul.Reset();
            enemy_turn = false;
            battle_diag = "no battle";
            return;
        }
        ut::ReadBattle(peek, slots, battle);
        enemy_turn = int(battle.mnfight) == 2;
        if (battle.box_ok) {
            ut::SoulBox b{battle.left, battle.right, battle.up, battle.down};
            std::scoped_lock lock{diag_mutex};
            if (!box_valid || b.l != box_now.l || b.r != box_now.r || b.u != box_now.u || b.d != box_now.d) {
                box_now = b;
                box_valid = true;
                ++box_serial;
                Log("fight box L" + std::to_string(int(b.l)) + " R" + std::to_string(int(b.r)) + " U" + std::to_string(int(b.u)) +
                    " D" + std::to_string(int(b.d)) + " idealborder_hdr=" + battle.raw);
            }
        }
        if (battle.box_ok) {
            const u64 hb = host.get_heap_begin ? host.get_heap_begin(host.userdata) : 0;
            const u64 he = host.get_heap_end ? host.get_heap_end(host.userdata) : 0;
            soul.Step(peek, ut::SoulBox{battle.left, battle.right, battle.up, battle.down}, enemy_turn, hb, he);
        }
        char b[200];
        std::snprintf(b, sizeof b, "box %d %d %d %d | turn %d timer %d | soul %s", int(battle.left), int(battle.right), int(battle.up),
                      int(battle.down), int(battle.mnfight), int(battle.turntimer), soul.State().c_str());
        battle_diag = b;
    }

    void TrackTitle(const ut::PeekFn& peek) {
        if (!finder.TitleFound()) {
            title_has = false;
            return;
        }
        ut::Title t;
        if (ut::ValidateTitleSlots(peek, finder.TitleSlots(), &t)) {
            tstrikes = 0;
            if (!title_has) Log("continue screen found, love@" + Hex(finder.TitleSlots().Get(ut::tvar::kLove)) + " name=" + t.name + " love=" + std::to_string(int(t.love)) + " room=" + std::to_string(int(t.roome)));
            title = t;
            title_has = true;
        } else if (++tstrikes >= kStrikesMax) {
            Log("continue screen lost");
            finder.DropTitle();
            title_has = false;
        }
    }

    void UpdateView() {
        // "Playing" needs stats that look like a real save AND a room past the intro: the game's variables exist
        // from the moment it starts, holding their defaults, long before a save is loaded.
        const bool room_ok = room_now < 0 || room_now >= 4 || in_battle; // rooms 0..3 are start / intro / title
        view = (has && room_ok) ? 2 : (title_has ? 1 : 0);
        love = view == 2 ? stats.lv : view == 1 ? title.love : 0;
        const int open = has && int(interact) == kMenuInteract ? 1 : 0;
        if (open && !last_open) tab_pref = 0; // opening the game menu always shows its mirror
        last_open = open;
        const int pref = tab_pref.load();
        const bool options = pref == 2 || (pref == 0 && open);
        const int want = view == 0 ? 1 : view == 1 ? 2 : in_battle ? 5 : options ? 4 : 3;
        // a short debounce so the page does not flicker while the state settles (the first page is immediate)
        if (shown_page == 0) {
            shown_page = want;
        } else if (want == shown_page) {
            pending_page = 0;
        } else {
            if (want == pending_page) ++pending_ticks;
            else pending_page = want, pending_ticks = 1;
            if (pending_ticks >= 12) shown_page = want, pending_page = 0;
        }
        page = shown_page;
        // Frisk walks while LOVE < 10, stands still from LOVE 10, and is Chara from LOVE 19
        walk = (view == 0 || love >= 10) ? 0 : int((ticks / 10) % 4);
    }

    void TickState(const ut::PeekFn& peek) {
        if (!finder.Found()) {
            has = false;
            const bool was_scanning = finder.Scanning();
            if (!was_scanning) {
                if (wait > 0) {
                    --wait; // cooling down between passes; the next tick after 0 starts a pass
                } else {
                    const u64 hb = host.get_heap_begin ? host.get_heap_begin(host.userdata) : 0;
                    const u64 he = host.get_heap_end ? host.get_heap_end(host.userdata) : 0;
                    finder.Start(hb, he);
                    if (!finder.Scanning()) wait = kRescanWait; // no heap range yet
                }
            } else if (finder.Step(peek)) {
                strikes = 0;
                slots = finder.GetSlots();
                const u64 hb = host.get_heap_begin ? host.get_heap_begin(host.userdata) : 0;
                const u64 he = host.get_heap_end ? host.get_heap_end(host.userdata) : 0;
                if (finder.LayoutName().rfind("nodes", 0) == 0) resolver.Start(slots, finder.Anchor(), hb, he);
                Log("stats found: " + finder.LayoutName() + ", lv@" + Hex(finder.Anchor()));
            }
            // A pass that ended without finding the stats waits, then tries again (a game that is still on
            // its title screen has no stats yet, and they appear later).
            if (was_scanning && !finder.Scanning() && !finder.Found()) wait = kRescanWait;
            TrackTitle(peek);
            char b[120];
            if (title_has)
                std::snprintf(b, sizeof b, "continue screen: %s LV%d %d:%02d room %d", title.name.c_str(), int(title.love), int(title.minutes), int(title.seconds), int(title.roome));
            else
                std::snprintf(b, sizeof b, "searching pass %d cand %llu", finder.Passes(), (unsigned long long)finder.Candidates());
            status = b;
            return;
        }
        title_has = false; // in game: the continue screen is gone
        ut::Stats s;
        if (resolver.Active()) resolver.Step(peek, slots);
        if (!ut::ValidateSlots(peek, slots, &s)) {
            if (++strikes >= kStrikesMax) {
                Log("stats lost");
                finder.Drop();
                slots.Clear();
                has = false;
                wait = 0;
                status = "lost, searching";
            }
            return; // keep the last good values for a moment
        }
        strikes = 0;
        has = true;
        stats = s;
        const int lvi = int(s.lv);
        next_xp = lvi < 20 ? ut::XpFloor(lvi + 1) - s.xp : 0;
        name = ut::ReadText(peek, slots.Get(ut::var::kCharname));
        auto real = [&](int id, double& out) {
            double d;
            out = ut::ReadReal(peek, slots, id, d) ? d : -1;
        };
        real(ut::var::kInteract, interact);
        real(ut::var::kMenuno, menuno);
        real(ut::var::kInbattle, inbattle);
        real(ut::var::kCurrentRoom, room_now);
        double c = 0;
        std::string raw;
        cursor = ut::ReadArrayReal(peek, slots, ut::var::kMenucoord, 0, c, &raw) ? c : 0;
        arr_raw = raw;
        TickBattle(peek);
        TickMenuData(peek);
        TickMap(peek);
        const int open = int(interact) == kMenuInteract ? 1 : 0;
        if (open != last_menu_open) {
            last_menu_open = open;
            Log("menu_open=" + std::to_string(open) + " interact=" + std::to_string(int(interact)) +
                " menuno=" + std::to_string(int(menuno)) + " cursor=" + std::to_string(int(cursor)) +
                " menucoord_hdr=" + arr_raw);
        }
        char b[160];
        std::snprintf(b, sizeof b, "ok %s int%d menu%d bat%d cur%d room%d", finder.LayoutName().c_str(), int(interact), int(menuno), int(inbattle), int(cursor), int(room_now));
        status = b;
        resolver_diag = resolver.Active() || resolver.Done() ? resolver.Why() : "array: all ids known";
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
        i("ut_alive", 1);
        i("page.show", page);
        i("__font_epoch", gm_epoch.load());
        i("ut_ep10", gm_epoch.load() * 10);
        i("ut_walk_k", gm_epoch.load() * 10 + walk);
        i("ut_room_k", (title_has ? int(title.roome) : 0) + 1000 * gm_epoch.load());
        i("ut_map_k", (map_fit_ok ? map_room : 0) + 1000 * gm_epoch.load());
        i("ut_tab", page == 4 ? 2 : 1);
        i("ut_map_room", map_fit_ok ? map_room : -1);
        i("ut_map_serial", map_serial);
        i("ut_pl_on", map_fit_ok && player.Have() ? 1 : 0);
        i("ut_pl_x", map_fit_ok && player.Have() ? s64(std::lround(kMapX + map_fit.pad_x + (player.X() + 10) * map_fit.scale - kHeartPx / 2)) : 0);
        i("ut_pl_y", map_fit_ok && player.Have() ? s64(std::lround(kMapY + map_fit.pad_y + (player.Y() + 15) * map_fit.scale - kHeartPx / 2)) : 0);
        h->publish_text(h->userdata, "ut_loc", loc_area.c_str());
        h->publish_text(h->userdata, "ut_loc_sub", loc_sub.c_str());
        h->publish_text(h->userdata, "ut_map_diag", ("room " + std::to_string(int(room_now)) + " | player " + player.State()).c_str());
        for (int r = 0; r < 8; ++r) {
            char k[24];
            std::snprintf(k, sizeof k, "ut_item%d", r);
            h->publish_text(h->userdata, k, items[r].c_str());
            std::snprintf(k, sizeof k, "ut_phone%d", r);
            h->publish_text(h->userdata, k, phones[r].c_str());
            std::snprintf(k, sizeof k, "ut_icur%d", r);
            i(k, view == 2 && int(mc[1]) == r ? 1 : 0);
            std::snprintf(k, sizeof k, "ut_pcur%d", r);
            i(k, view == 2 && int(mc[3]) == r ? 1 : 0);
        }
        i("ut_sec_item", int(mc[0]) == 0 ? 1 : 0);
        i("ut_sec_stat", int(mc[0]) == 1 ? 1 : 0);
        i("ut_sec_cell", int(mc[0]) == 2 ? 1 : 0);
        i("module_error", game_tries >= 8 && !game_ok.load() ? 1 : 0);
        h->publish_text(h->userdata, "module_error_message", game_tries >= 8 && !game_ok.load() ? game_diag.c_str() : "");
        i("ut_v_game", view == 2 && !in_battle ? 1 : 0);
        i("ut_v_battle", view == 2 && in_battle ? 1 : 0);
        i("ut_box_serial", box_serial);
        i("ut_soul_on", view == 2 && in_battle && enemy_turn && soul.Have() ? 1 : 0);
        i("ut_soul_x", soul.Have() ? s64(std::lround(kMapOx + kMapScale * soul.X())) : 0);
        i("ut_soul_y", soul.Have() ? s64(std::lround(kMapOy + kMapScale * soul.Y())) : 0);
        i("ut_ehp", s64(battle.ehp));
        i("ut_emaxhp", s64(battle.emaxhp));
        h->publish_text(h->userdata, "ut_b_enemy", in_battle ? battle.enemy.c_str() : "");
        h->publish_text(h->userdata, "ut_b_turn", !in_battle ? "" : enemy_turn ? "ENEMY TURN" : int(battle.mnfight) == 0 ? "YOUR TURN" : "...");
        h->publish_text(h->userdata, "ut_b_diag", battle_diag.c_str());
        i("ut_v_title", view == 1 ? 1 : 0);
        i("ut_v_other", view != 0 ? 1 : 0);
        i("ut_love", s64(love));
        i("ut_is_chara", view != 0 && love >= 19 ? 1 : 0);
        i("ut_is_frisk", view != 0 && love < 19 ? 1 : 0);
        i("ut_walk", walk);
        i("ut_title_frisk", view == 1 && love < 19 ? 1 : 0);
        i("ut_title_chara", view == 1 && love >= 19 ? 1 : 0);
        i("ut_t_lv", title_has ? s64(title.love) : 0);
        i("ut_room", title_has ? s64(title.roome) : 0);
        {
            char tm[24] = "";
            if (title_has) std::snprintf(tm, sizeof tm, "%d:%02d", int(title.minutes), int(title.seconds));
            h->publish_text(h->userdata, "ut_t_time", tm);
        }
        h->publish_text(h->userdata, "ut_t_name", title_has ? title.name.c_str() : "");
        h->publish_text(h->userdata, "ut_t_room", title_has ? ut::RoomText(int(title.roome)) : "");
        i("ut_gm_ok", game_ok.load() ? 1 : 0);
        i("ut_next", has ? s64(next_xp) : 0);
        std::string gd, id;
        {
            std::scoped_lock lock{diag_mutex};
            gd = game_diag;
            id = image_diag;
        }
        h->publish_text(h->userdata, "ut_diag_game", gd.c_str());
        h->publish_text(h->userdata, "ut_diag_vars", resolver_diag.c_str());
        i("ut_room_now", s64(room_now));
        h->publish_text(h->userdata, "ut_diag_img", id.c_str());
        char m[96];
        std::snprintf(m, sizeof m, "int %d menu %d battle %d row %d", int(interact), int(menuno), int(inbattle), int(cursor));
        h->publish_text(h->userdata, "ut_diag_menu", m);
    }

    static void RenderBox(const ut::SoulBox& b, int& w, int& h, std::vector<u8>& px) {
        w = kScreenW;
        h = kScreenH;
        px.assign(size_t(w) * size_t(h) * 4, 0);
        const int x0 = kMapOx + kMapScale * int(b.l), x1 = kMapOx + kMapScale * int(b.r);
        const int y0 = kMapOy + kMapScale * int(b.u), y1 = kMapOy + kMapScale * int(b.d);
        const int fr = 10; // the white frame sits just outside the box edges
        for (int y = std::max(0, y0 - fr); y < std::min(h, y1 + fr); ++y)
            for (int x = std::max(0, x0 - fr); x < std::min(w, x1 + fr); ++x) {
                u8* d = &px[(size_t(y) * size_t(w) + size_t(x)) * 4];
                const bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
                d[0] = d[1] = d[2] = inside ? 0 : 255;
                d[3] = 255;
            }
    }

    void SetImageDiag(const std::string& s) {
        std::scoped_lock lock{diag_mutex};
        image_diag = s;
    }

    bool OpenGame(const EdenDsmodHostApi* h) {
        if (gm.Ready()) return true;
        const EdenDsmodHostApi& hh = h ? *h : host;
        if (!hh.read_romfs) {
            gm.NoteError("host has no read_romfs");
            return false;
        }
        // The name of the data file differs between exports of GameMaker games; the first one that starts
        // with the "FORM" marker is used (same list as the VA-11 companion plus the usual Undertale one).
        static const char* const kNames[] = {"game.win", "data.win", "game.unx", "game.droid", "game.ios", "game.dat",
                                             "assets/game.win", "romfs/game.win", "romfs:/game.win", "/game.win", "Game.win"};
        std::string path, sizes;
        size_t total = 0;
        for (const char* name : kNames) {
            const size_t n = hh.read_romfs(hh.userdata, name, 0, nullptr, 0);
            if (sizes.size() < 60) sizes += std::string(name) + "=" + std::to_string(n) + " ";
            if (n < 64) continue;
            char magic[4] = {};
            if (hh.read_romfs(hh.userdata, name, 0, magic, 4) == 4 && std::memcmp(magic, "FORM", 4) == 0) {
                path = name;
                total = n;
                break;
            }
        }
        if (path.empty()) {
            gm.NoteError("no data file in romfs: " + sizes);
            return false;
        }
        game_path = path;
        const EdenDsmodHostApi copy = hh;
        return gm.Open([copy, path](u64 off, void* dst, size_t n) { return copy.read_romfs(copy.userdata, path.c_str(), off, dst, n); }, total);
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
        const std::string what = parts[0] + ":" + parts[1];
        const auto num = [&](size_t i, long dflt) { return parts.size() > i ? std::strtol(parts[i].c_str(), nullptr, 10) : dflt; };
        std::scoped_lock lock{gm_mutex};
        if (!OpenGame(h)) {
            SetImageDiag("img " + what + " FAIL: game.win " + (gm.Error().empty() ? std::string("unreadable") : gm.Error()));
            return false;
        }
        MarkGameReady();
        int w = 0, ht = 0;
        std::vector<u8> px;
        if (parts[0] == "spr") {
            if (!gm.SpriteFrame(parts[1], size_t(std::max(0L, num(2, 0) % 10)), int(std::max(1L, num(3, 1))), w, ht, px)) {
                SetImageDiag("img " + what + " FAIL: sprite/frame not found or decode failed");
                return false;
            }
        } else if (parts[0] == "map") {
            // the whole room fitted into the map frame (kMapW x kMapH); the marker moves over it
            ut::GameWin::MapFit fit;
            if (!gm.MapImage(int(num(1, 0) % 1000), kMapW, kMapH, 4.0, fit, px)) {
                SetImageDiag("img " + what + " FAIL: room not drawable");
                return false;
            }
            w = kMapW;
            ht = kMapH;
        } else if (parts[0] == "box") {
            // the fight box as a full-screen overlay (transparent outside it); the serial in the key only
            // makes the host fetch a fresh picture when the box changes
            ut::SoulBox b;
            bool ok;
            {
                std::scoped_lock dl{diag_mutex};
                b = box_now;
                ok = box_valid;
            }
            if (!ok) {
                SetImageDiag("img box FAIL: no fight box yet");
                return false;
            }
            RenderBox(b, w, ht, px);
        } else if (parts[0] == "room") {
            // the save-point window of a room, 310x270 (x scale = the whole 1240x1080 screen at 4)
            if (!gm.RoomView(int(num(1, 0) % 1000), 310, 270, int(std::max(1L, num(2, 4))), w, ht, px)) {
                SetImageDiag("img " + what + " FAIL: room not drawable");
                return false;
            }
        } else if (parts[0] == "atlas") {
            if (!gm.FontAtlas(parts[1], int(std::max(1L, num(2, 1))), w, ht, px)) {
                SetImageDiag("img " + what + " FAIL: font/atlas not found or decode failed");
                return false;
            }
        } else {
            return false;
        }
        sink(receiver, u32(w), u32(ht), px.data(), px.size());
        SetImageDiag("img " + what + " ok " + std::to_string(w) + "x" + std::to_string(ht));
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

EdenDsmodBool OnAction(void* inst, const char* action, int64_t) {
    // the two tabs of the in-game page; everything else about the game is read-only
    if (!inst || !action) return EDEN_DSMOD_FALSE;
    auto* m = static_cast<Module*>(inst);
    if (std::strcmp(action, "tab.map") == 0) {
        m->tab_pref = 1;
        return EDEN_DSMOD_TRUE;
    }
    if (std::strcmp(action, "tab.options") == 0) {
        m->tab_pref = 2;
        return EDEN_DSMOD_TRUE;
    }
    return EDEN_DSMOD_FALSE;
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
