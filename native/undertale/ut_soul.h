// SPDX-License-Identifier: GPL-3.0-or-later
// EXPERIMENTAL: finds the player's soul (the red heart in the fight box) in the running game.
//
// The soul is the instance of obj_heart. Its position is not a `global.*`: x and y are built-in members of
// the instance's own memory, whose layout is not known for this runner. So it is found by evidence, during
// the enemy's turn (when the soul is inside the box):
//   1. candidates: any adjacent (float, float) or (double, double) pair that lies inside the fight box;
//   2. signature: the instance also stores its object index (obj_heart = 752, from game.win) and its sprite
//      index (spr_heart = 46) as 32-bit integers close to x/y. A candidate with both is the soul, even when
//      the player is standing still;
//   3. fallback: if no candidate has the signature, the pair that keeps moving in small steps and never
//      leaves the box.
// All of it is a guess about memory layout and is reported through State() so it can be corrected.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "ut_scan.h"

namespace ut {

constexpr int32_t kObjHeart = 752; // obj_heart
constexpr int32_t kSprHeart = 46;  // spr_heart (obj_heart's sprite)

struct SoulBox {
    double l = 0, r = 0, u = 0, d = 0;
};

class SoulTracker {
public:
    static constexpr uint64_t kPage = 0x1000;
    static constexpr uint64_t kPagesPerStep = 1024;
    static constexpr size_t kMaxCand = 6000;
    static constexpr int kObserveTicks = 60;
    static constexpr double kMargin = 12.0;  // room px tolerated outside the box
    static constexpr double kMaxStep = 24.0; // px per tick; bigger jumps are not the soul

    enum class Phase { Idle, Scan, Observe, Locked };

    void Reset() {
        phase_ = Phase::Idle;
        cands_.clear();
        locked_ = Cand{};
        prev_addr_ = 0;
        why_ = "idle";
    }

    // Call every tick. `enemy_turn` is true while the soul is inside the box.
    void Step(const PeekFn& peek, const SoulBox& box, bool enemy_turn, uint64_t heap_begin, uint64_t heap_end) {
        if (!enemy_turn) {
            if (phase_ != Phase::Idle) {
                if (locked_.addr) prev_addr_ = locked_.addr, prev_dbl_ = locked_.dbl;
                phase_ = Phase::Idle;
                cands_.clear();
                locked_ = Cand{};
            }
            have_ = false;
            return;
        }
        if (phase_ == Phase::Idle) BeginTurn(box, heap_begin, heap_end);
        switch (phase_) {
        case Phase::Scan:
            ShowPrevious(peek, box);
            ScanStep(peek, box);
            break;
        case Phase::Observe:
            ShowPrevious(peek, box);
            Observe(peek, box);
            break;
        case Phase::Locked:
            Follow(peek, box);
            break;
        case Phase::Idle:
            break;
        }
    }

    bool Have() const { return have_; }
    double X() const { return x_; }
    double Y() const { return y_; }
    bool Locked() const { return phase_ == Phase::Locked; }
    bool BySignature() const { return locked_.sig > 0; }
    uint64_t Addr() const { return locked_.addr; }
    size_t Candidates() const { return cands_.size(); }
    std::string State() const {
        const char* p = phase_ == Phase::Idle ? "idle" : phase_ == Phase::Scan ? "scan" : phase_ == Phase::Observe ? "observe" : "locked";
        return std::string(p) + " cand " + std::to_string(cands_.size()) + (locked_.sig ? " sig" : " move") + " " + why_;
    }

private:
    struct Cand {
        uint64_t addr = 0;
        bool dbl = false;
        double x = 0, y = 0;
        int changes = 0;
        int sig = 0; // 2 = object+sprite index nearby, 1 = object index only
        bool alive = true;
    };

    Phase phase_ = Phase::Idle;
    std::vector<Cand> cands_;
    Cand locked_;
    uint64_t cursor_ = 0, end_ = 0, prev_addr_ = 0;
    bool prev_dbl_ = false, have_ = false;
    double x_ = 0, y_ = 0;
    int observed_ = 0, bad_ = 0;
    std::string why_ = "idle";

    static bool In(const SoulBox& b, double x, double y, double m) {
        return std::isfinite(x) && std::isfinite(y) && x >= b.l - m && x <= b.r + m && y >= b.u - m && y <= b.d + m;
    }
    static bool Read(const PeekFn& peek, uint64_t addr, bool dbl, double& x, double& y) {
        if (dbl) {
            const uint8_t* p = peek(addr, 16);
            if (!p) return false;
            std::memcpy(&x, p, 8);
            std::memcpy(&y, p + 8, 8);
        } else {
            const uint8_t* p = peek(addr, 8);
            if (!p) return false;
            float fx, fy;
            std::memcpy(&fx, p, 4);
            std::memcpy(&fy, p + 4, 4);
            x = fx, y = fy;
        }
        return true;
    }
    // The object/sprite index of obj_heart close to a candidate: the evidence that it is the soul instance.
    static int Signature(const PeekFn& peek, uint64_t addr) {
        for (const uint64_t span : {uint64_t(0x200), uint64_t(0x100)}) {
            if (addr < span) continue;
            const uint8_t* w = peek(addr - span, size_t(span * 2));
            if (!w) continue;
            bool obj = false, spr = false;
            for (size_t i = 0; i + 4 <= size_t(span * 2); i += 4) {
                int32_t v;
                std::memcpy(&v, w + i, 4);
                if (v == kObjHeart) obj = true;
                else if (v == kSprHeart) spr = true;
            }
            return obj ? (spr ? 2 : 1) : 0;
        }
        return 0;
    }

    void BeginTurn(const SoulBox&, uint64_t heap_begin, uint64_t heap_end) {
        phase_ = Phase::Scan;
        cands_.clear();
        locked_ = Cand{};
        cursor_ = heap_begin & ~(kPage - 1);
        end_ = heap_end;
        observed_ = 0;
        bad_ = 0;
        why_ = "scanning";
    }
    void ShowPrevious(const PeekFn& peek, const SoulBox& box) {
        // the soul usually sits at the same address as last turn: show it while the search runs
        double x, y;
        if (prev_addr_ && Read(peek, prev_addr_, prev_dbl_, x, y) && In(box, x, y, kMargin)) have_ = true, x_ = x, y_ = y;
    }
    void ScanStep(const PeekFn& peek, const SoulBox& box) {
        if (prev_addr_ && cands_.empty()) cands_.push_back(Cand{prev_addr_, prev_dbl_, 0, 0, 0, 0, true});
        for (uint64_t n = 0; n < kPagesPerStep && cursor_ < end_; ++n, cursor_ += kPage) {
            const uint8_t* page = peek(cursor_, kPage);
            if (!page) continue;
            for (uint64_t off = 0; off + 8 <= kPage && cands_.size() < kMaxCand; off += 4) {
                float fx, fy;
                std::memcpy(&fx, page + off, 4);
                std::memcpy(&fy, page + off + 4, 4);
                if (In(box, fx, fy, kMargin) && (fx != 0.0f || fy != 0.0f)) cands_.push_back(Cand{cursor_ + off, false, fx, fy, 0, 0, true});
                if ((off & 7) == 0 && off + 16 <= kPage) {
                    double dx, dy;
                    std::memcpy(&dx, page + off, 8);
                    std::memcpy(&dy, page + off + 8, 8);
                    if (In(box, dx, dy, kMargin) && (dx != 0.0 || dy != 0.0)) cands_.push_back(Cand{cursor_ + off, true, dx, dy, 0, 0, true});
                }
            }
        }
        if (cursor_ >= end_) {
            // evidence first: the object index of obj_heart near the pair
            for (Cand& c : cands_) c.sig = Signature(peek, c.addr);
            std::vector<Cand> keep;
            bool any_sig = false;
            for (const Cand& c : cands_) any_sig = any_sig || c.sig > 0;
            for (const Cand& c : cands_)
                if (!any_sig || c.sig > 0) keep.push_back(c);
            cands_.swap(keep);
            phase_ = Phase::Observe;
            observed_ = 0;
            why_ = any_sig ? "signature, watching movement" : "no signature, watching movement";
            // one single instance with the signature: no need to wait. Several (x/y and xstart/ystart sit in
            // the same object): watch which one moves.
            if (any_sig && cands_.size() == 1) TryLock(peek, box, true);
        }
    }
    void Observe(const PeekFn& peek, const SoulBox& box) {
        ++observed_;
        for (Cand& c : cands_) {
            if (!c.alive) continue;
            double x, y;
            if (!Read(peek, c.addr, c.dbl, x, y) || !In(box, x, y, kMargin)) {
                c.alive = false;
                continue;
            }
            const double dx = std::abs(x - c.x), dy = std::abs(y - c.y);
            if (dx > kMaxStep || dy > kMaxStep) c.alive = false;
            else if (dx > 0 || dy > 0) ++c.changes;
            c.x = x, c.y = y;
        }
        if (observed_ >= kObserveTicks) {
            if (!TryLock(peek, box, false)) {
                // nothing moved: start another pass (the player has to move the heart)
                const uint64_t keep = prev_addr_;
                (void)keep;
                phase_ = Phase::Idle;
                why_ = "no mover found; move the heart";
            }
        }
    }
    bool TryLock(const PeekFn& peek, const SoulBox& box, bool signature_only) {
        const Cand* best = nullptr;
        for (const Cand& c : cands_) {
            if (!c.alive) continue;
            if (signature_only && c.sig == 0) continue;
            const int score = c.sig * 1000 + std::min(c.changes, 50) + (c.addr == prev_addr_ ? 1 : 0);
            const bool ok = c.sig > 0 || c.changes >= 8;
            if (!ok) continue;
            if (!best || score > best->sig * 1000 + std::min(best->changes, 50) + (best->addr == prev_addr_ ? 1 : 0)) best = &c;
        }
        if (!best) return false;
        locked_ = *best;
        double x, y;
        if (Read(peek, locked_.addr, locked_.dbl, x, y) && In(box, x, y, kMargin)) have_ = true, x_ = x, y_ = y;
        phase_ = Phase::Locked;
        prev_addr_ = locked_.addr, prev_dbl_ = locked_.dbl;
        why_ = locked_.sig ? (locked_.sig == 2 ? "locked: object+sprite signature" : "locked: object signature") : "locked: movement";
        bad_ = 0;
        return true;
    }
    void Follow(const PeekFn& peek, const SoulBox& box) {
        double x, y;
        if (Read(peek, locked_.addr, locked_.dbl, x, y) && In(box, x, y, kMargin * 2)) {
            x_ = x, y_ = y;
            have_ = true;
            bad_ = 0;
        } else if (++bad_ >= 30) {
            have_ = false;
            phase_ = Phase::Idle; // lost: look again
            why_ = "lost";
        }
    }
};

} // namespace ut
