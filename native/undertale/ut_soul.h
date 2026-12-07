// SPDX-License-Identifier: GPL-3.0-or-later
// EXPERIMENTAL: finds an object's position (x, y) in the running game: the soul (obj_heart) in the fight box,
// and the player (obj_mainchara) on the map.
//
// x and y are built-in members of the instance's own memory, whose layout is not known for this runner, so
// the instance is found by evidence:
//   1. object index: the instance stores its object index (obj_heart = 752, obj_mainchara = ?, both read from
//      game.win) as a 32-bit integer. Every place in the heap holding it is a lead;
//   2. next to it (within 512 bytes) the instance holds x and y as an adjacent (float, float) or
//      (double, double) pair that lies inside the area the object can be in. Those pairs are the candidates
//      (the instance also keeps xstart/ystart and others, so there are several);
//   3. the candidate that keeps changing, in small steps and without leaving the area, is the position;
//   4. fallback (the soul only): if no memory holds the object index, any pair that moves in small steps
//      and never leaves the box.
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

struct TrackerConfig {
    int32_t obj = 0;               // object index to look for
    int32_t spr = 0;               // sprite index that sits next to it (0: do not use)
    bool motion_fallback = false;  // allow the pair-only search when nothing holds the object index
    double margin = 12.0;          // px tolerated outside the area
    double max_step = 24.0;        // px per tick; bigger jumps are not this object
};

class InstanceTracker {
public:
    static constexpr uint64_t kPage = 0x1000;
    static constexpr uint64_t kPagesPerStep = 1024;
    static constexpr size_t kMaxCand = 6000;
    static constexpr size_t kMaxHits = 4096;
    static constexpr int kObserveTicks = 45;

    enum class Phase { Idle, Scan, Observe, Locked };

    explicit InstanceTracker(TrackerConfig c = {}) : cfg_(c) {}
    void Configure(const TrackerConfig& c) { cfg_ = c; }

    void Reset() {
        phase_ = Phase::Idle;
        cands_.clear();
        locked_ = Cand{};
        prev_addr_ = 0;
        have_ = false;
        why_ = "idle";
    }

    // Call every tick. `active` is true while the object exists and is inside `box`.
    void Step(const PeekFn& peek, const SoulBox& box, bool active, uint64_t heap_begin, uint64_t heap_end) {
        if (!active) {
            if (phase_ != Phase::Idle) {
                if (locked_.addr) prev_addr_ = locked_.addr, prev_dbl_ = locked_.dbl;
                phase_ = Phase::Idle;
                cands_.clear();
                locked_ = Cand{};
            }
            have_ = false;
            return;
        }
        if (phase_ == Phase::Idle) Begin(heap_begin, heap_end);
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
        int sig = 0; // 2 = object+sprite index nearby, 1 = object index nearby (or no sprite wanted)
        bool alive = true;
    };
    enum class Stage { Objects, Pairs };

    TrackerConfig cfg_;
    Phase phase_ = Phase::Idle;
    Stage stage_ = Stage::Objects;
    std::vector<Cand> cands_;
    std::vector<uint64_t> hits_;
    Cand locked_;
    uint64_t cursor_ = 0, end_ = 0, begin_ = 0, prev_addr_ = 0;
    bool prev_dbl_ = false, have_ = false;
    double x_ = 0, y_ = 0;
    int observed_ = 0, bad_ = 0, since_pick_ = 0;
    std::string why_ = "idle";

    bool In(const SoulBox& b, double x, double y, double m) const {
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

    void Begin(uint64_t heap_begin, uint64_t heap_end) {
        phase_ = Phase::Scan;
        stage_ = Stage::Objects;
        cands_.clear();
        hits_.clear();
        locked_ = Cand{};
        begin_ = heap_begin & ~(kPage - 1);
        cursor_ = begin_;
        end_ = heap_end;
        observed_ = 0;
        bad_ = 0;
        since_pick_ = 0;
        why_ = "scanning";
    }
    void ShowPrevious(const PeekFn& peek, const SoulBox& box) {
        // the object usually sits at the same address as last time: show it while the search runs
        double x, y;
        if (prev_addr_ && Read(peek, prev_addr_, prev_dbl_, x, y) && In(box, x, y, cfg_.margin)) have_ = true, x_ = x, y_ = y;
    }

    // stage 1: every place that holds the object index
    void ScanObjects(const PeekFn& peek) {
        for (uint64_t n = 0; n < kPagesPerStep && cursor_ < end_; ++n, cursor_ += kPage) {
            const uint8_t* page = peek(cursor_, kPage);
            if (!page) continue;
            for (uint64_t off = 0; off + 4 <= kPage && hits_.size() < kMaxHits; off += 4) {
                int32_t v;
                std::memcpy(&v, page + off, 4);
                if (v == cfg_.obj) hits_.push_back(cursor_ + off);
            }
        }
    }
    // the coordinate pairs around the hits
    void CandidatesFromHits(const PeekFn& peek, const SoulBox& box) {
        for (const uint64_t hit : hits_) {
            if (hit < 0x200) continue;
            const uint64_t lo = hit - 0x200;
            const uint8_t* w = peek(lo, 0x400);
            if (!w) continue;
            bool spr = cfg_.spr == 0;
            for (size_t i = 0; i + 4 <= 0x400 && !spr; i += 4) {
                int32_t v;
                std::memcpy(&v, w + i, 4);
                spr = v == cfg_.spr;
            }
            for (size_t i = 0; i + 8 <= 0x400 && cands_.size() < kMaxCand; i += 4) {
                float fx, fy;
                std::memcpy(&fx, w + i, 4);
                std::memcpy(&fy, w + i + 4, 4);
                if (In(box, fx, fy, cfg_.margin) && (fx != 0.0f || fy != 0.0f) && (std::abs(fx) >= 0.5f || std::abs(fy) >= 0.5f))
                    Add(Cand{lo + i, false, fx, fy, 0, spr ? 2 : 1, true});
                if ((i & 7) == 0 && i + 16 <= 0x400) {
                    double dx, dy;
                    std::memcpy(&dx, w + i, 8);
                    std::memcpy(&dy, w + i + 8, 8);
                    if (In(box, dx, dy, cfg_.margin) && (dx != 0.0 || dy != 0.0) && (std::abs(dx) >= 0.5 || std::abs(dy) >= 0.5))
                        Add(Cand{lo + i, true, dx, dy, 0, spr ? 2 : 1, true});
                }
            }
        }
    }
    void Add(const Cand& c) {
        for (const Cand& o : cands_)
            if (o.addr == c.addr && o.dbl == c.dbl) return;
        cands_.push_back(c);
    }

    void ScanStep(const PeekFn& peek, const SoulBox& box) {
        if (stage_ == Stage::Objects) {
            ScanObjects(peek);
            if (cursor_ < end_) return;
            CandidatesFromHits(peek, box);
            if (!cands_.empty()) {
                if (prev_addr_ && std::none_of(cands_.begin(), cands_.end(), [&](const Cand& c) { return c.addr == prev_addr_; }))
                    cands_.push_back(Cand{prev_addr_, prev_dbl_, 0, 0, 0, 1, true});
                phase_ = Phase::Observe;
                observed_ = 0;
                why_ = "object index in " + std::to_string(hits_.size()) + " places, watching movement";
                if (cands_.size() == 1) TryLock(peek, box);
            } else if (cfg_.motion_fallback) {
                stage_ = Stage::Pairs;
                cursor_ = begin_;
                why_ = "no object index; watching pairs";
            } else {
                phase_ = Phase::Idle; // nothing yet: look again
                why_ = hits_.empty() ? "object index not found in memory" : "no coordinates near the object index";
            }
            return;
        }
        // stage 2 (fallback): any pair inside the box
        if (prev_addr_ && cands_.empty()) cands_.push_back(Cand{prev_addr_, prev_dbl_, 0, 0, 0, 0, true});
        for (uint64_t n = 0; n < kPagesPerStep && cursor_ < end_; ++n, cursor_ += kPage) {
            const uint8_t* page = peek(cursor_, kPage);
            if (!page) continue;
            for (uint64_t off = 0; off + 8 <= kPage && cands_.size() < kMaxCand; off += 4) {
                float fx, fy;
                std::memcpy(&fx, page + off, 4);
                std::memcpy(&fy, page + off + 4, 4);
                if (In(box, fx, fy, cfg_.margin) && (fx != 0.0f || fy != 0.0f)) cands_.push_back(Cand{cursor_ + off, false, fx, fy, 0, 0, true});
                if ((off & 7) == 0 && off + 16 <= kPage) {
                    double dx, dy;
                    std::memcpy(&dx, page + off, 8);
                    std::memcpy(&dy, page + off + 8, 8);
                    if (In(box, dx, dy, cfg_.margin) && (dx != 0.0 || dy != 0.0)) cands_.push_back(Cand{cursor_ + off, true, dx, dy, 0, 0, true});
                }
            }
        }
        if (cursor_ >= end_) {
            phase_ = Phase::Observe;
            observed_ = 0;
        }
    }

    // update every candidate's movement
    void Track(const PeekFn& peek, const SoulBox& box) {
        for (Cand& c : cands_) {
            if (!c.alive) continue;
            double x, y;
            if (!Read(peek, c.addr, c.dbl, x, y) || !In(box, x, y, cfg_.margin)) {
                c.alive = false;
                continue;
            }
            const double dx = std::abs(x - c.x), dy = std::abs(y - c.y);
            if (dx > cfg_.max_step || dy > cfg_.max_step) c.alive = false;
            else if (dx > 0 || dy > 0) ++c.changes;
            c.x = x, c.y = y;
        }
    }
    void Observe(const PeekFn& peek, const SoulBox& box) {
        ++observed_;
        Track(peek, box);
        if (observed_ >= kObserveTicks) {
            if (!TryLock(peek, box)) {
                phase_ = Phase::Idle; // nothing moved: search again (the player has to move)
                why_ = "no mover found; move";
            }
        }
    }
    static int Score(const Cand& c, uint64_t prev) { return c.sig * 1000 + std::min(c.changes, 50) + (c.addr == prev ? 1 : 0); }
    bool TryLock(const PeekFn& peek, const SoulBox& box) {
        const Cand* best = nullptr;
        for (const Cand& c : cands_) {
            if (!c.alive) continue;
            if (!(c.sig > 0 || c.changes >= 8)) continue;
            if (!best || Score(c, prev_addr_) > Score(*best, prev_addr_)) best = &c;
        }
        if (!best) return false;
        locked_ = *best;
        double x, y;
        if (Read(peek, locked_.addr, locked_.dbl, x, y) && In(box, x, y, cfg_.margin)) have_ = true, x_ = x, y_ = y;
        phase_ = Phase::Locked;
        prev_addr_ = locked_.addr, prev_dbl_ = locked_.dbl;
        why_ = locked_.sig ? (locked_.sig == 2 ? "locked: object+sprite signature" : "locked: object signature") : "locked: movement";
        bad_ = 0;
        since_pick_ = 0;
        // keep only the instance's own pairs; the best of them is re-picked while following
        if (locked_.sig) {
            std::vector<Cand> keep;
            for (const Cand& c : cands_)
                if (c.alive && c.sig > 0) keep.push_back(c);
            cands_.swap(keep);
        }
        return true;
    }
    void Follow(const PeekFn& peek, const SoulBox& box) {
        // the instance holds several pairs (x/y, xstart/ystart...): follow the one that is actually moving
        if (locked_.sig && cands_.size() > 1) {
            Track(peek, box);
            if (++since_pick_ >= 30) {
                since_pick_ = 0;
                const Cand* best = nullptr;
                for (const Cand& c : cands_)
                    if (c.alive && (!best || c.changes > best->changes)) best = &c;
                const Cand* cur = nullptr;
                for (const Cand& c : cands_)
                    if (c.addr == locked_.addr && c.dbl == locked_.dbl) cur = &c;
                if (best && cur && best->changes > cur->changes + 3) locked_ = *best;
                for (Cand& c : cands_) c.changes /= 2; // recent movement counts most
            }
        }
        double x, y;
        if (Read(peek, locked_.addr, locked_.dbl, x, y) && In(box, x, y, cfg_.margin * 2)) {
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

using SoulTracker = InstanceTracker;

} // namespace ut
