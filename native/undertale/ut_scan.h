// SPDX-License-Identifier: GPL-3.0-or-later
// Finds Undertale's global variables in the running game's memory.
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

// Size of one value slot in bytes (16 in GameMaker 1.4: 8 value, 4 flags, 4 kind) and whether the `kind` word is
// ignored. Both are fixed by the Finder when it locks on; until then the strict defaults apply.
inline uint64_t g_slot = 16;
inline bool g_loose = false;

// Returns a pointer to `n` readable bytes at the guest address, or null.
using PeekFn = std::function<const uint8_t*(uint64_t addr, size_t n)>;

struct Stats {
    double lv = 0, hp = 0, maxhp = 0, xp = 0, gold = 0, kills = 0, at = 0, df = 0;
};

inline bool Whole(double d, double lo, double hi) { return std::isfinite(d) && d >= lo && d <= hi && d == std::floor(d); }

// A real in slot `id` of the array at `base` (kind 0 unless the Finder had to go loose).
inline bool ReadReal(const PeekFn& peek, uint64_t base, int id, double& out) {
    const uint8_t* p = peek(base + g_slot * uint64_t(id), g_loose ? 8 : 16);
    if (!p) return false;
    if (!g_loose) {
        uint32_t kind;
        std::memcpy(&kind, p + 12, 4);
        if ((kind & 0xFFFFFF) != 0) return false;
    }
    double d;
    std::memcpy(&d, p, 8);
    if (!std::isfinite(d) || std::fabs(d) > 1e12) return false;
    out = d;
    return true;
}

inline double XpFloor(int lv) { // total XP needed to be at that LV
    static const double t[21] = {0, 0, 10, 20, 40, 50, 80, 100, 200, 300, 400, 500, 800, 1000, 1500, 2000, 3000, 5000, 10000, 25000, 99999};
    return t[lv < 1 ? 1 : lv > 20 ? 20 : lv];
}

// How many of the stat checks hold at `base`, in order (0..8): lv, maxhp = 16+4*lv, hp, xp inside the LV's range, gold,
// kills, at, df. 8 means every stat reads as a real and they agree with each other.
inline int Stage(const PeekFn& peek, uint64_t base, Stats* out = nullptr) {
    Stats s;
    if (!ReadReal(peek, base, var::kLv, s.lv) || !Whole(s.lv, 1, 20)) return 0;
    const int lv = int(s.lv);
    if (!ReadReal(peek, base, var::kMaxHp, s.maxhp) || !Whole(s.maxhp, 1, 99) || s.maxhp != (lv < 20 ? 16 + 4 * lv : 99)) return 1;
    if (!ReadReal(peek, base, var::kHp, s.hp) || !Whole(s.hp, 0, s.maxhp)) return 2;
    if (!ReadReal(peek, base, var::kXp, s.xp) || !Whole(s.xp, XpFloor(lv), lv < 20 ? XpFloor(lv + 1) - 1 : 99999)) return 3;
    if (!ReadReal(peek, base, var::kGold, s.gold) || !Whole(s.gold, 0, 99999)) return 4;
    if (!ReadReal(peek, base, var::kKills, s.kills) || !Whole(s.kills, 0, 99999)) return 5;
    if (!ReadReal(peek, base, var::kAt, s.at) || !Whole(s.at, 0, 999)) return 6;
    if (!ReadReal(peek, base, var::kDf, s.df) || !Whole(s.df, 0, 999)) return 7;
    if (out) *out = s;
    return 8;
}
inline bool Validate(const PeekFn& peek, uint64_t base, Stats* out = nullptr) { return Stage(peek, base, out) == 8; }

struct Region {
    uint64_t begin = 0, end = 0;
};
// What the last (or running) scan saw: shown on the lower screen so a failure says where it failed.
struct ScanDiag {
    int pass = 0;               // scans completed
    bool loose = false;         // the running scan ignores the kind word and tries other slot sizes
    uint64_t mib = 0;           // memory covered by the regions
    uint64_t pages = 0, readable = 0, lv_hits = 0;
    int best_stage = 0, best_slot = 0; // furthest stat check any candidate passed, and at which slot size
};

// Slice-by-slice scan: call Step() every tick until Found(). Even passes are strict (16-byte slots, kind 0, cheap);
// odd passes are loose (slot sizes 16..48, kind ignored) in case the runner's value layout differs.
class Finder {
public:
    static constexpr uint64_t kPage = 0x1000;

    void Start(std::vector<Region> regions) {
        regions_.clear();
        uint64_t total = 0;
        for (const auto& r : regions)
            if (r.end > r.begin) {
                regions_.push_back({r.begin & ~(kPage - 1), r.end});
                total += r.end - r.begin;
            }
        region_i_ = 0;
        cursor_ = regions_.empty() ? 0 : regions_[0].begin;
        scanning_ = !regions_.empty();
        const bool loose = (passes_ % 2) == 1;
        diag_ = ScanDiag{};
        diag_.pass = passes_;
        diag_.loose = loose;
        diag_.mib = total >> 20;
        if (!scanning_) return;
    }
    bool Scanning() const { return scanning_; }
    int Passes() const { return passes_; }
    uint64_t Candidates() const { return diag_.lv_hits; }
    const ScanDiag& Diag() const { return diag_; }
    uint64_t Base() const { return base_; }
    bool Found() const { return base_ != 0; }
    void Drop() {
        base_ = 0;
        g_slot = 16;
        g_loose = false;
    }

    // Returns true when a base was just found.
    bool Step(const PeekFn& peek) {
        const bool loose = diag_.loose;
        uint64_t budget = loose ? 128 : 1024;
        static const uint64_t kSlots[] = {16, 24, 32, 40, 48};
        while (scanning_ && budget--) {
            if (region_i_ >= regions_.size()) {
                scanning_ = false;
                ++passes_;
                diag_.pass = passes_;
                g_slot = 16;
                g_loose = false;
                break;
            }
            if (cursor_ >= regions_[region_i_].end) {
                if (++region_i_ < regions_.size()) cursor_ = regions_[region_i_].begin;
                continue;
            }
            ++diag_.pages;
            const uint8_t* page = peek(cursor_, kPage);
            if (page) {
                ++diag_.readable;
                for (uint64_t off = 0; off + 16 <= kPage; off += 8) {
                    double d;
                    std::memcpy(&d, page + off, 8);
                    if (!(d >= 1.0 && d <= 20.0) || d != std::floor(d)) continue; // `lv`, 1..20
                    const uint64_t y = cursor_ + off;
                    if (!loose) {
                        uint32_t kind;
                        std::memcpy(&kind, page + off + 12, 4);
                        if ((kind & 0xFFFFFF) != 0) continue;
                        const uint64_t back = 16 * uint64_t(var::kLv);
                        if (y < back) continue;
                        ++diag_.lv_hits;
                        g_slot = 16;
                        g_loose = false;
                        const int st = Stage(peek, y - back);
                        Note(st, 16);
                        if (st == 8) return Lock(y - back, 16, false);
                    } else {
                        ++diag_.lv_hits;
                        for (const uint64_t slot : kSlots) {
                            const uint64_t back = slot * uint64_t(var::kLv);
                            if (y < back) continue;
                            // cheap reject first: maxhp must sit `slot*(kMaxHp-kLv)` further on and equal 16+4*lv
                            const uint8_t* m = peek(y + slot * uint64_t(var::kMaxHp - var::kLv), 8);
                            if (!m) continue;
                            double mh;
                            std::memcpy(&mh, m, 8);
                            if (mh != (d < 20 ? 16 + 4 * d : 99)) continue;
                            g_slot = slot;
                            g_loose = true;
                            const int st = Stage(peek, y - back);
                            Note(st, int(slot));
                            if (st == 8) return Lock(y - back, slot, true);
                        }
                        g_slot = 16;
                        g_loose = false;
                    }
                }
            }
            cursor_ += kPage;
        }
        return false;
    }

private:
    void Note(int st, int slot) {
        if (st > diag_.best_stage) {
            diag_.best_stage = st;
            diag_.best_slot = slot;
        }
    }
    bool Lock(uint64_t base, uint64_t slot, bool loose) {
        base_ = base;
        g_slot = slot;
        g_loose = loose;
        scanning_ = false;
        ++passes_;
        return true;
    }
    std::vector<Region> regions_;
    size_t region_i_ = 0;
    uint64_t cursor_ = 0, base_ = 0;
    bool scanning_ = false;
    int passes_ = 0;
    ScanDiag diag_;
};

// A printable ASCII C string (1..max chars) at `addr`.
inline bool ReadCStr(const PeekFn& peek, uint64_t addr, int max, std::string& out) {
    std::string t;
    for (int i = 0; i < max; ++i) {
        const uint8_t* c = peek(addr + uint64_t(i), 1);
        if (!c) return false;
        if (!*c) break;
        if (*c < 32 || *c > 126) return false;
        t += char(*c);
    }
    if (t.empty()) return false;
    out = t;
    return true;
}

// A GameMaker text value: the value points at {char* text, ...} (kind 1); if that does not read as text, the value
// itself is tried as the text pointer.
inline std::string ReadText(const PeekFn& peek, uint64_t base, int id, int max = 24) {
    const uint8_t* p = peek(base + g_slot * uint64_t(id), g_loose ? 8 : 16);
    if (!p) return {};
    uint64_t v;
    std::memcpy(&v, p, 8);
    if (!g_loose) {
        uint32_t kind;
        std::memcpy(&kind, p + 12, 4);
        if ((kind & 0xFFFFFF) != 1) return {};
    }
    if (!v) return {};
    std::string s;
    if (const uint8_t* r = peek(v, 8)) {
        uint64_t txt;
        std::memcpy(&txt, r, 8);
        if (ReadCStr(peek, txt, max, s)) return s;
    }
    return g_loose && ReadCStr(peek, v, max, s) ? s : std::string();
}

// Best-effort element read of a GameMaker array value (kind 2), e.g. global.menucoord[index].
// The array's header layout is not documented for this runner, so two layouts are tried and the
// first whose element is a small whole real wins. `raw` receives the first 32 header bytes (hex) so a
// wrong guess can be corrected from a log line.
inline bool ReadArrayReal(const PeekFn& peek, uint64_t base, int id, int index, double& out, std::string* raw = nullptr,
                          double max_value = 64) {
    const uint8_t* p = peek(base + g_slot * uint64_t(id), g_loose ? 8 : 16);
    if (!p) return false;
    uint64_t v;
    std::memcpy(&v, p, 8);
    if (!g_loose) {
        uint32_t kind;
        std::memcpy(&kind, p + 12, 4);
        if ((kind & 0xFFFFFF) != 2) return false;
    }
    if (!v) return false;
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
        const uint8_t* e = peek(arr + g_slot * uint64_t(index), g_loose ? 8 : 16);
        if (!e) continue;
        double d;
        std::memcpy(&d, e, 8);
        bool ok = Whole(d, 0, max_value);
        if (ok && !g_loose) {
            uint32_t k;
            std::memcpy(&k, e + 12, 4);
            ok = (k & 0xFFFFFF) == 0;
        }
        if (ok) {
            out = d;
            return true;
        }
    }
    return false;
}

} // namespace ut
