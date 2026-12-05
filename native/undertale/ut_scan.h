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
              kAt = 194, kDf = 195, kHp = 198, kKills = 199, kMenuno = 230, kInbattle = 274, kMenucoord = 20,
              kItem = 17, kPhone = 210, kWeapon = 211, kArmor = 48, kWStrength = 207, kADef = 208, kCurrentRoom = 96;
constexpr int kCount = 4037;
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
                }
            }
            cursor_ += kPage;
        }
        return false;
    }

private:
    uint64_t cursor_ = 0, end_ = 0, base_ = 0, candidates_ = 0;
    bool scanning_ = false;
    int passes_ = 0;
};

// A GameMaker text value (kind 1): the value points at {char* text, ...}.
inline std::string ReadText(const PeekFn& peek, uint64_t base, int id, int max = 24) {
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

// Best-effort element read of a GameMaker array value (kind 2), e.g. global.menucoord[index].
// The array's header layout is not documented for this runner, so two layouts are tried and the
// first whose element is a small whole real wins. `raw` receives the first 32 header bytes (hex) so a
// wrong guess can be corrected from a log line.
inline bool ReadArrayReal(const PeekFn& peek, uint64_t base, int id, int index, double& out, std::string* raw = nullptr,
                          double max_value = 64) {
    const uint8_t* p = peek(base + kSlot * uint64_t(id), 16);
    if (!p) return false;
    uint64_t v;
    uint32_t kind;
    std::memcpy(&v, p, 8);
    std::memcpy(&kind, p + 12, 4);
    if ((kind & 0xFFFFFF) != 2 || !v) return false;
    const uint8_t* h = peek(v, 32);
    if (!h) return false;
    if (raw) {
        static const char* hx = "0123456789abcdef";
        raw->clear();
        for (int i = 0; i < 32; ++i) {
            raw->push_back(hx[h[i] >> 4]);
            raw->push_back(hx[h[i] & 15]);
        }
    }
    for (const int at : {8, 0}) { // {int refcount; RValue* pArray; ...} then {RValue* pArray; ...}
        uint64_t arr;
        std::memcpy(&arr, h + at, 8);
        if (!arr) continue;
        const uint8_t* e = peek(arr + kSlot * uint64_t(index), 16);
        if (!e) continue;
        uint32_t k;
        double d;
        std::memcpy(&k, e + 12, 4);
        std::memcpy(&d, e, 8);
        if ((k & 0xFFFFFF) == 0 && Whole(d, 0, max_value)) {
            out = d;
            return true;
        }
    }
    return false;
}

} // namespace ut
