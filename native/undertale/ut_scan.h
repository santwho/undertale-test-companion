// SPDX-License-Identifier: GPL-3.0-or-later
// Finds Undertale's global variables in the running game's heap.
//
// GameMaker 1.4 keeps `global.*` in one array of 16-byte values (8 value, 4 flags, 4 kind) indexed by
// the variable id of game.win's VARI chunk. The VARI header declares 4037 ids and the ids of globals
// and instance variables never overlap, so the array is 4037 * 16 bytes and slot(i) = base + 16*i.
// The heap address of `base` changes between boots, so it is found by scanning for a base at which the
// player's stats form a state that only Undertale can be in:
//   maxhp = 16 + 4*lv (99 at LV 20), hp <= maxhp, xp inside the range of that LV, whole numbers.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace ut {

// Variable ids (VARI chunk of the Switch game.win, build 4FCC0B0A5B4C63F5).
namespace var {
constexpr int kGold = 30, kInteract = 37, kPlot = 40, kLv = 54, kCharname = 125, kXp = 191, kMaxHp = 193,
              kAt = 194, kDf = 195, kHp = 198, kKills = 199, kMenuno = 230, kInbattle = 274, kMenucoord = 20;
constexpr int kCount = 4037;
// battle
constexpr int kMonsterName = 13, kIdealBorder = 113, kBattlegroup = 243, kTurntimer = 244, kMyfight = 249,
              kMnfight = 250, kMytarget = 257, kBmenuno = 231, kBmenucoord = 232, kMonsterHp = 234, kMonsterMaxHp = 235;
} // namespace var

constexpr uint64_t kSlot = 16;

// Returns a pointer to `n` readable bytes at the guest address, or null.
using PeekFn = std::function<const uint8_t*(uint64_t addr, size_t n)>;

struct Stats {
    double lv = 0, hp = 0, maxhp = 0, xp = 0, gold = 0, kills = 0, at = 0, df = 0;
};

inline bool Whole(double d, double lo, double hi) { return std::isfinite(d) && d >= lo && d <= hi && d == std::floor(d); }

// A real (kind 0) in slot `id` of the array at `base`.
inline bool ReadReal(const PeekFn& peek, uint64_t base, int id, double& out) {
    const uint8_t* p = peek(base + kSlot * uint64_t(id), 16);
    if (!p) return false;
    uint32_t kind;
    std::memcpy(&kind, p + 12, 4);
    if ((kind & 0xFFFFFF) != 0) return false;
    std::memcpy(&out, p, 8);
    return true;
}

inline double XpFloor(int lv) { // total XP needed to be at that LV
    static const double t[21] = {0, 0, 10, 20, 40, 50, 80, 100, 200, 300, 400, 500, 800, 1000, 1500, 2000, 3000, 5000, 10000, 25000, 99999};
    return t[lv < 1 ? 1 : lv > 20 ? 20 : lv];
}

// The whole check. True only when every stat reads as a real and the stats agree with each other.
inline bool Validate(const PeekFn& peek, uint64_t base, Stats* out = nullptr) {
    Stats s;
    if (!ReadReal(peek, base, var::kLv, s.lv) || !Whole(s.lv, 1, 20)) return false;
    const int lv = int(s.lv);
    if (!ReadReal(peek, base, var::kMaxHp, s.maxhp) || !Whole(s.maxhp, 1, 99)) return false;
    if (s.maxhp != (lv < 20 ? 16 + 4 * lv : 99)) return false;
    if (!ReadReal(peek, base, var::kHp, s.hp) || !Whole(s.hp, 0, s.maxhp)) return false;
    if (!ReadReal(peek, base, var::kXp, s.xp) || !Whole(s.xp, XpFloor(lv), lv < 20 ? XpFloor(lv + 1) - 1 : 99999)) return false;
    if (!ReadReal(peek, base, var::kGold, s.gold) || !Whole(s.gold, 0, 99999)) return false;
    if (!ReadReal(peek, base, var::kKills, s.kills) || !Whole(s.kills, 0, 99999)) return false;
    if (!ReadReal(peek, base, var::kAt, s.at) || !Whole(s.at, 0, 999)) return false;
    if (!ReadReal(peek, base, var::kDf, s.df) || !Whole(s.df, 0, 999)) return false;
    if (out) *out = s;
    return true;
}

// The CONTINUE screen (obj_intromenu) keeps what it shows in five consecutive variables of its own
// instance: minutes, seconds, roome (room index), love, name. They share the 4037-id space, so
// slot(i) = title_base + 16*i, and the five sit in one 80-byte run.
namespace tvar {
constexpr int kMinutes = 173, kSeconds = 174, kRoome = 175, kLove = 176, kName = 177;
} // namespace tvar

struct Title {
    double minutes = 0, seconds = 0, roome = 0, love = 0;
    std::string name;
};

// A GameMaker text value (kind 1): the value points at {char* text, ...}.
inline std::string ReadText(const PeekFn& peek, uint64_t base, int id, int max = 24);

inline bool ValidateTitle(const PeekFn& peek, uint64_t base, Title* out = nullptr) {
    Title t;
    if (!ReadReal(peek, base, tvar::kLove, t.love) || !Whole(t.love, 1, 20)) return false;
    if (!ReadReal(peek, base, tvar::kMinutes, t.minutes) || !Whole(t.minutes, 0, 99999)) return false;
    if (!ReadReal(peek, base, tvar::kSeconds, t.seconds) || !Whole(t.seconds, 0, 59)) return false;
    if (!ReadReal(peek, base, tvar::kRoome, t.roome) || !Whole(t.roome, 0, 999)) return false;
    t.name = ReadText(peek, base, tvar::kName);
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
    uint64_t Base() const { return base_; }
    bool Found() const { return base_ != 0; }
    void Drop() { base_ = 0; }
    // The continue-screen block is looked for in the same pass; finding it does not stop the scan.
    uint64_t TitleBase() const { return tbase_; }
    bool TitleFound() const { return tbase_ != 0; }
    void DropTitle() { tbase_ = 0; }

    // Returns true when a base was just found.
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
                    if (!(d >= 1.0 && d <= 20.0) || d != std::floor(d)) continue; // `lv`, 1..20
                    uint32_t kind;
                    std::memcpy(&kind, page + off + 12, 4);
                    if ((kind & 0xFFFFFF) != 0) continue;
                    const uint64_t y = cursor_ + off;
                    const uint64_t back = kSlot * uint64_t(var::kLv);
                    if (y < back) continue;
                    ++candidates_;
                    if (Validate(peek, y - back)) {
                        base_ = y - back;
                        scanning_ = false;
                        ++passes_;
                        return true;
                    }
                    const uint64_t tback = kSlot * uint64_t(tvar::kLove);
                    if (!tbase_ && y >= tback && ValidateTitle(peek, y - tback)) tbase_ = y - tback;
                }
            }
            cursor_ += kPage;
        }
        return false;
    }

private:
    uint64_t cursor_ = 0, end_ = 0, base_ = 0, tbase_ = 0, candidates_ = 0;
    bool scanning_ = false;
    int passes_ = 0;
};

inline std::string ReadText(const PeekFn& peek, uint64_t base, int id, int max) {
    const uint8_t* p = peek(base + kSlot * uint64_t(id), 16);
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
inline const uint8_t* ArrayElem(const PeekFn& peek, uint64_t base, int id, int index, std::string* raw = nullptr) {
    const uint8_t* p = peek(base + kSlot * uint64_t(id), 16);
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
inline bool ArrayRealAny(const PeekFn& peek, uint64_t base, int id, int index, double& out, std::string* raw = nullptr) {
    return RealAt(ArrayElem(peek, base, id, index, raw), out);
}
inline std::string ArrayText(const PeekFn& peek, uint64_t base, int id, int index) {
    return TextAt(peek, ArrayElem(peek, base, id, index));
}

// Old name, kept for the menu cursor: a small whole real.
inline bool ReadArrayReal(const PeekFn& peek, uint64_t base, int id, int index, double& out, std::string* raw = nullptr) {
    double d;
    if (!ArrayRealAny(peek, base, id, index, d, raw) || !Whole(d, 0, 64)) return false;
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

inline void ReadBattle(const PeekFn& peek, uint64_t base, Battle& b) {
    double v[4] = {0, 0, 0, 0};
    bool ok = true;
    for (int i = 0; i < 4; ++i) ok = ArrayRealAny(peek, base, var::kIdealBorder, i, v[i], i == 0 ? &b.raw : nullptr) && ok;
    b.box_ok = ok && BoxPlausible(v[0], v[1], v[2], v[3]);
    if (b.box_ok) b.left = v[0], b.right = v[1], b.up = v[2], b.down = v[3];
    double d;
    b.mnfight = ReadReal(peek, base, var::kMnfight, d) ? d : -1;
    b.bmenuno = ReadReal(peek, base, var::kBmenuno, d) ? d : -1;
    b.turntimer = ReadReal(peek, base, var::kTurntimer, d) ? d : 0;
    b.mytarget = ReadReal(peek, base, var::kMytarget, d) ? d : 0;
    b.bcursor = ArrayRealAny(peek, base, var::kBmenucoord, 0, d) ? d : 0;
    const int t = int(b.mytarget) >= 0 && int(b.mytarget) < 3 ? int(b.mytarget) : 0;
    b.enemy = ArrayText(peek, base, var::kMonsterName, t);
    b.ehp = ArrayRealAny(peek, base, var::kMonsterHp, t, d) ? d : 0;
    b.emaxhp = ArrayRealAny(peek, base, var::kMonsterMaxHp, t, d) ? d : 0;
}

} // namespace ut
