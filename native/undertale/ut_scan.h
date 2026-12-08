// SPDX-License-Identifier: GPL-3.0-or-later
// Finds Undertale's variables in the running game's heap.
//
// Where GameMaker keeps a variable in memory is not documented for this runner, so it is not assumed: the
// stats are found by a signature that only Undertale can produce, trying several memory layouts, and the
// layout that matches is then used to find every other variable.
//
//   signature: maxhp = 16 + 4*lv (99 at LV 20), hp <= maxhp, xp inside the range of that LV, whole numbers.
//   layouts  : (a) one array of 16-byte values indexed by the variable id of game.win's VARI chunk, or
//              (b) separate list nodes of 32..64 bytes allocated in the order the game creates its globals
//                  (SCR_GAMESTART makes hp, maxhp, ..., gold, xp, lv one after another; the VA-11 companion
//                  found its own game's variables 0x30 apart in creation order).
//   others   : in layout (b) each node stores its variable id next to the value; once the stat nodes show where
//              (and that it really is the VARI id), the remaining variables are looked for by id nearby.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ut {

// Variable ids (VARI chunk of the Switch game.win, build 4FCC0B0A5B4C63F5).
namespace var {
constexpr int kGold = 30, kInteract = 37, kPlot = 40, kLv = 54, kCharname = 125, kXp = 191, kMaxHp = 193,
              kAt = 194, kDf = 195, kHp = 198, kKills = 199, kMenuno = 230, kInbattle = 274, kMenucoord = 20,
              kCurrentRoom = 96, kItem = 17, kItemName = 21, kPhone = 210, kPhoneName = 285;
constexpr int kCount = 4037;
// battle
constexpr int kMonsterName = 13, kIdealBorder = 113, kBattlegroup = 243, kTurntimer = 244, kMyfight = 249,
              kMnfight = 250, kMytarget = 257, kBmenuno = 231, kBmenucoord = 232, kMonsterHp = 234, kMonsterMaxHp = 235;
} // namespace var

// Position of a variable in SCR_GAMESTART's list of first assignments (hp is 3 ... lv is 18). The first 16 are
// consecutive plain numbers, so their nodes are neighbours in memory; later ones have arrays and strings
// allocated between them and cannot be placed by order.
inline int StatOrder(int id) {
    switch (id) {
    case var::kHp: return 3;
    case var::kMaxHp: return 4;
    case var::kAt: return 7;
    case var::kDf: return 8;
    case var::kGold: return 16;
    case var::kXp: return 17;
    case var::kLv: return 18;
    case var::kCharname: return 20;
    }
    return -1;
}

constexpr uint64_t kSlot = 16;

// Returns a pointer to `n` readable bytes at the guest address, or null.
using PeekFn = std::function<const uint8_t*(uint64_t addr, size_t n)>;

// Where each variable's 16-byte value (8 value, 4 flags, 4 kind) lives.
struct Slots {
    std::unordered_map<int, uint64_t> at;
    uint64_t Get(int id) const {
        const auto it = at.find(id);
        return it == at.end() ? 0 : it->second;
    }
    void Set(int id, uint64_t a) { at[id] = a; }
    bool Has(int id) const { return at.count(id) != 0; }
    void Clear() { at.clear(); }
};

struct Stats {
    double lv = 0, hp = 0, maxhp = 0, xp = 0, gold = 0, kills = 0, at = 0, df = 0;
};

inline bool Whole(double d, double lo, double hi) { return std::isfinite(d) && d >= lo && d <= hi && d == std::floor(d); }

// A real (kind 0) at a 16-byte value.
inline bool RealAtAddr(const PeekFn& peek, uint64_t addr, double& out) {
    const uint8_t* p = addr ? peek(addr, 16) : nullptr;
    if (!p) return false;
    uint32_t kind;
    std::memcpy(&kind, p + 12, 4);
    if ((kind & 0xFFFFFF) != 0) return false;
    std::memcpy(&out, p, 8);
    return true;
}
inline bool ReadReal(const PeekFn& peek, const Slots& s, int id, double& out) { return RealAtAddr(peek, s.Get(id), out); }

inline double XpFloor(int lv) { // total XP needed to be at that LV
    static const double t[21] = {0, 0, 10, 20, 40, 50, 80, 100, 200, 300, 400, 500, 800, 1000, 1500, 2000, 3000, 5000, 10000, 25000, 99999};
    return t[lv < 1 ? 1 : lv > 20 ? 20 : lv];
}

// The whole check, on already-located slots. True only when every stat reads as a real and the stats agree.
// (kills is checked only when its slot is known.)
inline bool ValidateSlots(const PeekFn& peek, const Slots& sl, Stats* out = nullptr) {
    Stats s;
    if (!ReadReal(peek, sl, var::kLv, s.lv) || !Whole(s.lv, 1, 20)) return false;
    const int lv = int(s.lv);
    if (!ReadReal(peek, sl, var::kMaxHp, s.maxhp) || !Whole(s.maxhp, 1, 99)) return false;
    if (s.maxhp != (lv < 20 ? 16 + 4 * lv : 99)) return false;
    if (!ReadReal(peek, sl, var::kHp, s.hp) || !Whole(s.hp, 0, s.maxhp)) return false;
    if (!ReadReal(peek, sl, var::kXp, s.xp) || !Whole(s.xp, XpFloor(lv), lv < 20 ? XpFloor(lv + 1) - 1 : 99999)) return false;
    if (!ReadReal(peek, sl, var::kGold, s.gold) || !Whole(s.gold, 0, 99999)) return false;
    if (!ReadReal(peek, sl, var::kAt, s.at) || !Whole(s.at, 0, 999)) return false;
    if (!ReadReal(peek, sl, var::kDf, s.df) || !Whole(s.df, 0, 999)) return false;
    if (sl.Has(var::kKills)) {
        if (!ReadReal(peek, sl, var::kKills, s.kills) || !Whole(s.kills, 0, 99999)) return false;
    }
    if (out) *out = s;
    return true;
}

inline std::string ReadText(const PeekFn& peek, uint64_t addr, int max = 24);

// How strongly a stats block says "a game is in progress" and not "the game has just started and holds its
// defaults" (lv 1, hp 20/20, everything else 0 — the state at the title screen, which a few unrelated places in
// memory can also look like). Counts what a real save changes, and a valid non-empty player name.
inline int Evidence(const PeekFn& peek, const Slots& sl, const Stats& s) {
    int e = 0;
    e += s.lv > 1 ? 1 : 0;
    e += s.xp > 0 ? 1 : 0;
    e += s.gold > 0 ? 1 : 0;
    e += (s.at > 0 || s.df > 0) ? 1 : 0;
    e += s.hp != s.maxhp ? 1 : 0;
    const std::string name = ReadText(peek, sl.Get(var::kCharname));
    bool printable = !name.empty() && name.size() <= 20;
    for (const unsigned char c : name)
        if (c < 0x20 || c == 0x7F) printable = false;
    if (printable) e += 3;
    return e;
}
constexpr int kMinEvidence = 2;

// A memory layout the stats might be in.
struct Layout {
    int stride;     // bytes between neighbouring variables
    bool by_order;  // false: slot = base + stride*id (array); true: slot = anchor + stride*(creation order - lv's)
    std::string Name() const { return (by_order ? "nodes " : "array ") + std::to_string(stride); }
};
inline const std::vector<Layout>& Layouts() {
    static const std::vector<Layout> l = {{16, false}, {48, true}, {40, true}, {32, true}, {56, true}, {64, true}, {16, true}, {24, true}, {72, true}, {80, true}};
    return l;
}

// Build the slots of a layout around the address of lv's value, `anchor`.
inline bool SlotsFor(const Layout& l, uint64_t anchor, Slots& sl) {
    sl.Clear();
    static const int ids[] = {var::kHp, var::kMaxHp, var::kAt, var::kDf, var::kGold, var::kXp, var::kLv, var::kCharname};
    const int64_t s = l.stride;
    for (const int id : ids) {
        const int64_t d = l.by_order ? s * (StatOrder(id) - StatOrder(var::kLv)) : s * (id - var::kLv);
        if (d < 0 && uint64_t(-d) > anchor) return false;
        sl.Set(id, uint64_t(int64_t(anchor) + d));
    }
    if (!l.by_order) { // an array knows every id
        static const int more[] = {var::kKills, var::kInteract, var::kMenuno, var::kInbattle, var::kCharname, var::kMenucoord,
                                   var::kCurrentRoom, var::kItem, var::kItemName, var::kPhone, var::kPhoneName, var::kMonsterName,
                                   var::kIdealBorder, var::kBattlegroup, var::kTurntimer, var::kMyfight, var::kMnfight, var::kMytarget,
                                   var::kBmenuno, var::kBmenucoord, var::kMonsterHp, var::kMonsterMaxHp};
        for (const int id : more) {
            const int64_t d = s * (id - var::kLv);
            if (d < 0 && uint64_t(-d) > anchor) continue;
            sl.Set(id, uint64_t(int64_t(anchor) + d));
        }
    }
    return true;
}

inline bool ValidateLayout(const PeekFn& peek, const Layout& l, uint64_t anchor, Slots& sl, Stats* out = nullptr) {
    return SlotsFor(l, anchor, sl) && ValidateSlots(peek, sl, out);
}

// The CONTINUE screen (obj_intromenu) keeps what it shows in five variables of its own instance, created one
// after another: minutes, seconds, roome (room index), love, name (ids 173..177, consecutive).
namespace tvar {
constexpr int kMinutes = 173, kSeconds = 174, kRoome = 175, kLove = 176, kName = 177;
} // namespace tvar

struct Title {
    double minutes = 0, seconds = 0, roome = 0, love = 0;
    std::string name;
};

// slots of the five variables for a given stride (consecutive ids = consecutive creation order)
inline void TitleSlotsFor(int stride, uint64_t love_addr, Slots& sl) {
    sl.Clear();
    for (int id = tvar::kMinutes; id <= tvar::kName; ++id) {
        const int64_t d = int64_t(stride) * (id - tvar::kLove);
        if (d < 0 && uint64_t(-d) > love_addr) continue;
        sl.Set(id, uint64_t(int64_t(love_addr) + d));
    }
}

inline bool ValidateTitleSlots(const PeekFn& peek, const Slots& sl, Title* out = nullptr) {
    Title t;
    if (!ReadReal(peek, sl, tvar::kLove, t.love) || !Whole(t.love, 1, 20)) return false;
    if (!ReadReal(peek, sl, tvar::kMinutes, t.minutes) || !Whole(t.minutes, 0, 99999)) return false;
    if (!ReadReal(peek, sl, tvar::kSeconds, t.seconds) || !Whole(t.seconds, 0, 59)) return false;
    if (!ReadReal(peek, sl, tvar::kRoome, t.roome) || !Whole(t.roome, 0, 999)) return false;
    t.name = ReadText(peek, sl.Get(tvar::kName));
    if (t.name.empty() || t.name.size() > 20) return false;
    for (const unsigned char c : t.name)
        if (c < 0x20 || c == 0x7F) return false;
    if (out) *out = t;
    return true;
}

// Slice-by-slice heap scan: call Step() every tick until Found().
class Finder {
public:
    static constexpr uint64_t kPage = 0x1000;
    static constexpr uint64_t kPagesPerStep = 1024; // 4 MiB per tick

    void Start(uint64_t heap_begin, uint64_t heap_end) {
        cursor_ = heap_begin & ~(kPage - 1);
        end_ = heap_end;
        scanning_ = heap_end > heap_begin;
        candidates_ = 0;
    }
    bool Scanning() const { return scanning_; }
    int Passes() const { return passes_; }
    uint64_t Candidates() const { return candidates_; }
    bool Found() const { return found_; }
    const Slots& GetSlots() const { return slots_; }
    uint64_t Anchor() const { return anchor_; } // address of lv's value
    const std::string& LayoutName() const { return layout_name_; }
    void Drop() {
        found_ = false;
        slots_.Clear();
        anchor_ = 0;
    }
    // The continue-screen block is looked for in the same pass; finding it does not stop the scan.
    bool TitleFound() const { return tfound_; }
    const Slots& TitleSlots() const { return tslots_; }
    void DropTitle() {
        tfound_ = false;
        tslots_.Clear();
    }

    // Returns true when the stats were just found.
    bool Step(const PeekFn& peek) {
        uint64_t budget = kPagesPerStep;
        while (scanning_ && budget--) {
            if (cursor_ >= end_) {
                scanning_ = false;
                ++passes_;
                break;
            }
            const uint8_t* page = peek(cursor_, kPage);
            if (page) {
                for (uint64_t off = 0; off + 16 <= kPage; off += 8) {
                    double d;
                    std::memcpy(&d, page + off, 8);
                    if (!(d >= 1.0 && d <= 20.0) || d != std::floor(d)) continue; // `lv` / `love`, 1..20
                    uint32_t kind;
                    std::memcpy(&kind, page + off + 12, 4);
                    if ((kind & 0xFFFFFF) != 0) continue;
                    const uint64_t y = cursor_ + off;
                    ++candidates_;
                    if (!found_) {
                        for (const Layout& l : Layouts()) {
                            Slots sl;
                            Stats st;
                            if (ValidateLayout(peek, l, y, sl, &st) && Evidence(peek, sl, st) >= kMinEvidence) {
                                found_ = true;
                                // the player name was a guess in the node layouts: keep it only if it holds a name
                                if (l.by_order && ReadText(peek, sl.Get(var::kCharname)).empty()) sl.at.erase(var::kCharname);
                                slots_ = sl;
                                anchor_ = y;
                                layout_name_ = l.Name();
                                scanning_ = false;
                                ++passes_;
                                return true;
                            }
                        }
                    }
                    if (!tfound_) {
                        for (const int stride : {16, 48, 40, 32, 56, 64, 24}) {
                            Slots sl;
                            TitleSlotsFor(stride, y, sl);
                            if (ValidateTitleSlots(peek, sl)) {
                                tfound_ = true;
                                tslots_ = sl;
                                break;
                            }
                        }
                    }
                }
            }
            cursor_ += kPage;
        }
        return false;
    }

private:
    uint64_t cursor_ = 0, end_ = 0, anchor_ = 0, candidates_ = 0;
    bool scanning_ = false, found_ = false, tfound_ = false;
    int passes_ = 0;
    Slots slots_, tslots_;
    std::string layout_name_;
};

// A GameMaker text value (kind 1) at a 16-byte value: it points at {char* text, ...}.
inline std::string ReadText(const PeekFn& peek, uint64_t addr, int max) {
    const uint8_t* p = addr ? peek(addr, 16) : nullptr;
    if (!p) return {};
    uint64_t v;
    uint32_t kind;
    std::memcpy(&v, p, 8);
    std::memcpy(&kind, p + 12, 4);
    if ((kind & 0xFFFFFF) != 1 || !v) return {};
    const uint8_t* r = peek(v, 8);
    if (!r) return {};
    uint64_t txt;
    std::memcpy(&txt, r, 8);
    std::string s;
    for (int i = 0; i < max; ++i) {
        const uint8_t* c = peek(txt + uint64_t(i), 1);
        if (!c || !*c) break;
        s += char(*c);
    }
    return s;
}

// ---- GameMaker arrays (kind 2) -------------------------------------------------------------------------
// The array header layout is not documented for this runner. Two layouts are tried:
//   A (GameMaker Studio 2): {int refcount; int flags; RValue* pArray; owner*; int visited; int length}
//       -> pArray at +8 and a plausible length at +28; preferred when that length makes sense;
//   B (older): {RValue* pArray; ...} -> pArray at +0.
// Elements are 16-byte values like every other slot. `raw` receives the first 32 header bytes (hex) so a
// wrong guess can be corrected from a log line.
inline std::string HexBytes(const uint8_t* h, size_t n) {
    static const char* hx = "0123456789abcdef";
    std::string r;
    for (size_t i = 0; i < n; ++i) {
        r.push_back(hx[h[i] >> 4]);
        r.push_back(hx[h[i] & 15]);
    }
    return r;
}

// Pointer to element `index` of the array stored in slot `id` of the array at `base`, or null.
inline const uint8_t* ArrayElem(const PeekFn& peek, uint64_t addr, int index, std::string* raw = nullptr) {
    const uint8_t* p = addr ? peek(addr, 16) : nullptr;
    if (!p || index < 0) return nullptr;
    uint64_t v;
    uint32_t kind;
    std::memcpy(&v, p, 8);
    std::memcpy(&kind, p + 12, 4);
    if ((kind & 0xFFFFFF) != 2 || !v) return nullptr;
    const uint8_t* h = peek(v, 32);
    if (!h) return nullptr;
    if (raw) *raw = HexBytes(h, 32);
    uint32_t len;
    std::memcpy(&len, h + 28, 4);
    const bool len_ok = len >= 1 && len <= 4096;
    const int order[3] = {len_ok ? 8 : 0, len_ok ? 0 : 8, 8};
    for (int k = 0; k < 3; ++k) {
        const int at = order[k];
        if (k == 2 && at == order[0]) break;
        uint64_t arr;
        std::memcpy(&arr, h + at, 8);
        if (!arr) continue;
        if (at == 8 && len_ok && uint32_t(index) >= len) return nullptr;
        const uint8_t* e = peek(arr + kSlot * uint64_t(index), 16);
        if (e) return e;
    }
    return nullptr;
}

inline bool RealAt(const uint8_t* e, double& out) {
    if (!e) return false;
    uint32_t k;
    std::memcpy(&k, e + 12, 4);
    if ((k & 0xFFFFFF) != 0) return false;
    std::memcpy(&out, e, 8);
    return std::isfinite(out);
}

inline std::string TextAt(const PeekFn& peek, const uint8_t* e, int max = 24) {
    if (!e) return {};
    uint64_t v;
    uint32_t kind;
    std::memcpy(&v, e, 8);
    std::memcpy(&kind, e + 12, 4);
    if ((kind & 0xFFFFFF) != 1 || !v) return {};
    const uint8_t* r = peek(v, 8);
    if (!r) return {};
    uint64_t txt;
    std::memcpy(&txt, r, 8);
    std::string s;
    for (int i = 0; i < max; ++i) {
        const uint8_t* c = peek(txt + uint64_t(i), 1);
        if (!c || !*c) break;
        s += char(*c);
    }
    return s;
}

// global.<id>[index] as a real with no range limit (the old ReadArrayReal wanted a small whole number).
inline bool ArrayRealAny(const PeekFn& peek, const Slots& sl, int id, int index, double& out, std::string* raw = nullptr) {
    return RealAt(ArrayElem(peek, sl.Get(id), index, raw), out);
}
inline std::string ArrayText(const PeekFn& peek, const Slots& sl, int id, int index) {
    return TextAt(peek, ArrayElem(peek, sl.Get(id), index));
}

// Old name, kept for the menu cursor: a small whole real.
inline bool ReadArrayReal(const PeekFn& peek, const Slots& sl, int id, int index, double& out, std::string* raw = nullptr) {
    double d;
    if (!ArrayRealAny(peek, sl, id, index, d, raw) || !Whole(d, 0, 64)) return false;
    out = d;
    return true;
}

// ---- battle -------------------------------------------------------------------------------------------
struct Battle {
    bool box_ok = false;
    double left = 0, right = 0, up = 0, down = 0; // global.idealborder[0..3], room pixels (640x480 battle room)
    double mnfight = -1, bmenuno = -1, bcursor = 0, turntimer = 0, mytarget = 0;
    std::string enemy;
    double ehp = 0, emaxhp = 0;
    std::string raw; // idealborder header bytes, for the log
};

// The fight box as the game wants it. (idealborder: left, right, top, bottom — to be confirmed on device.)
inline bool BoxPlausible(double l, double r, double u, double d) {
    return std::isfinite(l + r + u + d) && l >= 0 && r <= 640 && u >= 0 && d <= 480 && r - l >= 16 && d - u >= 16;
}

inline void ReadBattle(const PeekFn& peek, const Slots& sl, Battle& b) {
    double v[4] = {0, 0, 0, 0};
    bool ok = true;
    for (int i = 0; i < 4; ++i) ok = ArrayRealAny(peek, sl, var::kIdealBorder, i, v[i], i == 0 ? &b.raw : nullptr) && ok;
    b.box_ok = ok && BoxPlausible(v[0], v[1], v[2], v[3]);
    if (b.box_ok) b.left = v[0], b.right = v[1], b.up = v[2], b.down = v[3];
    double d;
    b.mnfight = ReadReal(peek, sl, var::kMnfight, d) ? d : -1;
    b.bmenuno = ReadReal(peek, sl, var::kBmenuno, d) ? d : -1;
    b.turntimer = ReadReal(peek, sl, var::kTurntimer, d) ? d : 0;
    b.mytarget = ReadReal(peek, sl, var::kMytarget, d) ? d : 0;
    b.bcursor = ArrayRealAny(peek, sl, var::kBmenucoord, 0, d) ? d : 0;
    const int t = int(b.mytarget) >= 0 && int(b.mytarget) < 3 ? int(b.mytarget) : 0;
    b.enemy = ArrayText(peek, sl, var::kMonsterName, t);
    b.ehp = ArrayRealAny(peek, sl, var::kMonsterHp, t, d) ? d : 0;
    b.emaxhp = ArrayRealAny(peek, sl, var::kMonsterMaxHp, t, d) ? d : 0;
}

} // namespace ut

namespace ut {

// In the node layouts the stat nodes sit together, but the rest of the variables are only reachable by their
// id. Each node stores its variable id as a 32-bit integer at a fixed distance from its value; that distance
// is learned from the seven stat nodes (it has to be the same in at least four of them, otherwise the ids are
// not stored the way this assumes), and then the other variables are looked for by id around them.
class Resolver {
public:
    enum class Kind { Real, Text, Array };
    struct Want {
        int id;
        Kind kind;
        double lo, hi; // range for a real
    };

    static const std::vector<Want>& Wants() {
        static const std::vector<Want> w = {
            {var::kKills, Kind::Real, 0, 99999},     {var::kInteract, Kind::Real, 0, 99},   {var::kMenuno, Kind::Real, -1, 20},
            {var::kInbattle, Kind::Real, 0, 1},      {var::kCurrentRoom, Kind::Real, 0, 999}, {var::kCharname, Kind::Text, 0, 0},
            {var::kMenucoord, Kind::Array, 0, 0},    {var::kItem, Kind::Array, 0, 0},       {var::kItemName, Kind::Array, 0, 0},
            {var::kPhone, Kind::Array, 0, 0},        {var::kPhoneName, Kind::Array, 0, 0},  {var::kIdealBorder, Kind::Array, 0, 0},
            {var::kBmenuno, Kind::Real, -1, 20},     {var::kBmenucoord, Kind::Array, 0, 0}, {var::kMnfight, Kind::Real, -1, 9},
            {var::kMyfight, Kind::Real, -1, 9},      {var::kTurntimer, Kind::Real, -1e9, 1e9}, {var::kMytarget, Kind::Real, -1, 9},
            {var::kMonsterName, Kind::Array, 0, 0},  {var::kMonsterHp, Kind::Array, 0, 0},  {var::kMonsterMaxHp, Kind::Array, 0, 0}};
        return w;
    }

    void Start(const Slots& sl, uint64_t anchor, uint64_t heap_begin, uint64_t heap_end) {
        state_ = State::Learn;
        anchor_ = anchor;
        lo_ = anchor > kWindow ? (anchor - kWindow) & ~uint64_t(0xFFF) : 0;
        if (lo_ < heap_begin) lo_ = heap_begin & ~uint64_t(0xFFF);
        hi_ = anchor + kWindow < heap_end ? anchor + kWindow : heap_end;
        cursor_ = lo_;
        o_id_ = 0;
        best_.clear();
        stat_ = sl;
        found_ = 0;
        why_ = "learning";
    }
    bool Active() const { return state_ == State::Learn || state_ == State::Search; }
    bool Done() const { return state_ == State::Done || state_ == State::Failed; }
    bool Learned() const { return state_ != State::Failed && state_ != State::Idle && state_ != State::Learn; }
    int IdOffset() const { return int(o_id_); }
    int Found() const { return found_; }
    int Total() const { return int(Wants().size()); }
    const std::string& Why() const { return why_; }

    // Advance; resolved variables are added to `sl`.
    void Step(const PeekFn& peek, Slots& sl) {
        if (state_ == State::Learn) {
            Learn(peek);
            return;
        }
        if (state_ != State::Search) return;
        for (int n = 0; n < kPagesPerStep && cursor_ < hi_; ++n, cursor_ += 0x1000) ScanPage(peek);
        if (cursor_ >= hi_) {
            for (const Want& w : Wants()) {
                const auto it = best_.find(w.id);
                if (it != best_.end() && !sl.Has(w.id)) {
                    sl.Set(w.id, it->second.addr);
                    ++found_;
                }
            }
            state_ = State::Done;
            why_ = "id@" + std::string(o_id_ >= 0 ? "+" : "") + std::to_string(o_id_) + " " + std::to_string(found_) + "/" + std::to_string(Total());
        }
    }

private:
    enum class State { Idle, Learn, Search, Done, Failed };
    static constexpr uint64_t kWindow = 0x20000;  // 128 KiB either side of lv's value
    static constexpr int kPagesPerStep = 16;
    struct Cand {
        uint64_t addr = 0;
        uint64_t dist = ~uint64_t(0);
    };
    State state_ = State::Idle;
    uint64_t anchor_ = 0, lo_ = 0, hi_ = 0, cursor_ = 0;
    int64_t o_id_ = 0;
    int found_ = 0;
    Slots stat_;
    std::unordered_map<int, Cand> best_;
    std::string why_ = "idle";

    static int32_t I32(const PeekFn& peek, uint64_t a, bool& ok) {
        const uint8_t* p = peek(a, 4);
        ok = p != nullptr;
        int32_t v = 0;
        if (p) std::memcpy(&v, p, 4);
        return v;
    }

    void Learn(const PeekFn& peek) {
        std::unordered_map<int, int> votes;
        static const int ids[] = {var::kHp, var::kMaxHp, var::kAt, var::kDf, var::kGold, var::kXp, var::kLv};
        for (const int id : ids) {
            const uint64_t a = stat_.Get(id);
            if (!a) continue;
            for (int d = -96; d <= 96; d += 4) {
                if (d > -4 && d < 16) continue; // the value itself
                if (d < 0 && uint64_t(-d) > a) continue;
                bool ok;
                const int32_t v = I32(peek, uint64_t(int64_t(a) + d), ok);
                if (ok && v == id) ++votes[d];
            }
        }
        int best_d = 0, best_v = 0;
        for (const auto& [d, v] : votes)
            if (v > best_v || (v == best_v && std::abs(d) < std::abs(best_d))) best_d = d, best_v = v;
        if (best_v < 4) {
            state_ = State::Failed;
            why_ = "ids not next to values (" + std::to_string(best_v) + "/7)";
            return;
        }
        o_id_ = best_d;
        state_ = State::Search;
        why_ = "searching";
    }

    void ScanPage(const PeekFn& peek) {
        const uint8_t* page = peek(cursor_, 0x1000);
        if (!page) return;
        for (uint64_t off = 0; off + 16 <= 0x1000; off += 8) {
            const uint64_t p = cursor_ + off;
            const int64_t ia = int64_t(p) + o_id_;
            if (ia < 0) continue;
            bool ok;
            const int32_t id = I32(peek, uint64_t(ia), ok);
            if (!ok) continue;
            for (const Want& w : Wants()) {
                if (w.id != id) continue;
                uint64_t v;
                uint32_t kind;
                std::memcpy(&v, page + off, 8);
                std::memcpy(&kind, page + off + 12, 4);
                kind &= 0xFFFFFF;
                bool good = false;
                if (w.kind == Kind::Real && kind == 0) {
                    double d;
                    std::memcpy(&d, &v, 8);
                    good = std::isfinite(d) && d >= w.lo && d <= w.hi && (d == std::floor(d) || w.hi > 1e8);
                } else if (w.kind == Kind::Text) {
                    good = kind == 1 && v != 0;
                } else if (w.kind == Kind::Array) {
                    good = kind == 2 && v != 0;
                }
                if (!good) continue;
                const uint64_t dist = p > anchor_ ? p - anchor_ : anchor_ - p;
                Cand& c = best_[w.id];
                if (dist < c.dist) c = Cand{p, dist};
            }
        }
    }
};

} // namespace ut
