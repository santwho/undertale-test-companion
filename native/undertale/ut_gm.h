// SPDX-License-Identifier: GPL-3.0-or-later
// Undertale (Switch, "NXTALE", GameMaker 1.4 / bytecode 16): reads sprites and font atlases from the
// player's own romfs:/game.win at runtime. Nothing of the game's art ships in the package.
//
// Layout facts used (checked against the real game.win, see ut_test.cpp):
//   FORM chunks: STRG (strings, length u32 just before the text), SPRT, FONT, TPAG, TXTR.
//   SPRT entry : name ptr, w, h, ... frame count at +76, frame TPAG pointers from +80.
//   FONT entry : name ptr, ..., TPAG ptr at +28, glyph count at +40, glyph ptrs from +44;
//                glyph = u16 char,x,y,w,h, s16 shift, s16 offset.
//   TPAG entry : u16 srcX,srcY,srcW,srcH,dstX,dstY,dstW,dstH,boundW,boundH,textureId.
//   TXTR       : u32 count, count offsets to 12-byte records whose 3rd u32 is the PNG's file offset.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "stb_image.h" // declarations; the module's .cpp compiles the implementation once

namespace ut {

// Reads `n` bytes of game.win at `off` into dst; returns bytes read.
using ReadFn = std::function<size_t(uint64_t off, void* dst, size_t n)>;

class GameWin {
public:
    struct Frame {
        uint32_t tpag = 0;
    };
    struct Sprite {
        int w = 0, h = 0;
        std::vector<uint32_t> frames; // TPAG offsets
    };
    struct Glyph {
        uint16_t ch = 0, x = 0, y = 0, w = 0, h = 0;
        int16_t shift = 0, offset = 0;
    };
    struct Font {
        uint32_t tpag = 0;
        std::vector<Glyph> glyphs;
    };
    struct SpriteRec { // by position in the SPRT chunk (tiles refer to sprites by that index)
        uint32_t tpag = 0;
        int w = 0, h = 0;
    };

    // Why the last Open() failed ("" when it did not): shown on the companion's diagnostics.
    const std::string& Error() const { return err_; }
    void NoteError(std::string why) { err_ = std::move(why); }

    bool Open(ReadFn read, uint64_t size) {
        read_ = std::move(read);
        size_ = size;
        ready_ = false;
        err_.clear();
        char head[8];
        if (size < 16) return Fail("file too small (" + std::to_string(size) + ")");
        if (read_(0, head, 8) != 8) return Fail("cannot read header");
        if (std::memcmp(head, "FORM", 4) != 0) return Fail("not a FORM file");
        chunks_.clear();
        for (uint64_t pos = 8; pos + 8 <= size;) {
            char h[8];
            if (read_(pos, h, 8) != 8) break;
            uint32_t len;
            std::memcpy(&len, h + 4, 4);
            chunks_[std::string(h, 4)] = {pos + 8, len};
            pos += 8 + uint64_t(len);
        }
        for (const char* need : {"STRG", "SPRT", "FONT", "TPAG", "TXTR"})
            if (!chunks_.count(need)) return Fail(std::string("missing chunk ") + need);
        strg_ = Load("STRG");
        sprt_ = Load("SPRT");
        font_ = Load("FONT");
        if (strg_.empty() || sprt_.empty() || font_.empty()) return Fail("cannot read chunks");
        IndexSprites();
        IndexFonts();
        if (!ReadTextureTable()) return Fail("bad texture table");
        ready_ = true;
        return true;
    }
    bool Ready() const { return ready_; }
    const std::map<std::string, Sprite>& Sprites() const { return sprites_; }
    const std::map<std::string, Font>& Fonts() const { return fonts_; }

    // One sprite frame as RGBA at an integer nearest-neighbour scale, laid out on its bounding box
    // (the game's own origin/offset), so frames line up the way the game draws them.
    bool SpriteFrame(const std::string& name, size_t frame, int scale, int& w, int& h, std::vector<uint8_t>& rgba) {
        const auto it = sprites_.find(name);
        if (it == sprites_.end() || frame >= it->second.frames.size()) return false;
        return Tpag(it->second.frames[frame], scale, true, w, h, rgba);
    }
    // The font's atlas image (the TPAG region that the glyph rectangles refer to).
    bool FontAtlas(const std::string& name, int scale, int& w, int& h, std::vector<uint8_t>& rgba) {
        const auto it = fonts_.find(name);
        if (it == fonts_.end()) return false;
        return Tpag(it->second.tpag, scale, false, w, h, rgba);
    }
    // Index of an object by name (position in the OBJT chunk), -1 if absent. Reads only the name table.
    int ObjectIndex(const std::string& name) {
        const Chunk c = chunks_.at("OBJT");
        uint32_t n = 0;
        if (read_(c.off, &n, 4) != 4 || n == 0 || n > 20000) return -1;
        std::vector<uint32_t> offs(n);
        if (read_(c.off + 4, offs.data(), 4 * size_t(n)) != 4 * size_t(n)) return -1;
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t np = 0;
            if (read_(offs[i], &np, 4) != 4) continue;
            if (Str(np) == name) return int(i);
        }
        return -1;
    }

    // A room drawn from its (legacy) tile layers and cropped to a vw x vh window centred on the room,
    // then scaled by an integer factor. The window is centred on the room's save point when it has one (so
    // the player can be drawn at the centre of the picture), otherwise on the room; anything outside the
    // room is black.
    // Only tiles are drawn (no objects/instances), which is how the game builds its map backgrounds.
    // The whole room tiles on a canvas of the room own size (W x H, RGBA, black where nothing is drawn).
    bool RenderRoom(int room, std::vector<uint8_t>& canvas_out, int& rw, int& rh, int& save_cx, int& save_cy) {
        if (room_.empty()) room_ = Load("ROOM");
        if (room_.size() < 8) return false;
        const uint64_t base = chunks_.at("ROOM").off;
        const auto at = [&](uint32_t abs) -> int64_t {
            return (abs >= base && abs - base + 4 <= room_.size()) ? int64_t(abs - base) : -1;
        };
        const uint32_t count = U32(room_, 0);
        if (room < 0 || uint32_t(room) >= count) return false;
        const int64_t e = at(U32(room_, 4 + 4 * size_t(room)));
        if (e < 0 || size_t(e) + 92 > room_.size()) return false;
        const uint32_t W = U32(room_, size_t(e) + 8), H = U32(room_, size_t(e) + 12);
        if (W == 0 || H == 0 || W > 4096 || H > 4096) return false;
        rw = int(W);
        rh = int(H);
        const int64_t lp = at(U32(room_, size_t(e) + 88));
        if (lp < 0) return false;
        const uint32_t nl = U32(room_, size_t(lp));
        if (nl > 256) return false;
        struct Layer {
            int32_t depth;
            size_t off;
        };
        std::vector<Layer> layers;
        for (uint32_t i = 0; i < nl; ++i) {
            const int64_t l = at(U32(room_, size_t(lp) + 4 + 4 * size_t(i)));
            if (l < 0 || size_t(l) + 40 > room_.size()) continue;
            if (U32(room_, size_t(l) + 8) != 3) continue; // assets layer: holds the legacy tiles
            layers.push_back({int32_t(U32(room_, size_t(l) + 12)), size_t(l)});
        }
        std::stable_sort(layers.begin(), layers.end(), [](const Layer& a, const Layer& b) { return a.depth > b.depth; });
        std::vector<uint8_t>& canvas = canvas_out;
        canvas.assign(size_t(W) * H * 4, 0);
        for (size_t i = 0; i < canvas.size(); i += 4) canvas[i] = canvas[i + 1] = canvas[i + 2] = 0, canvas[i + 3] = 255;
        for (const Layer& ly : layers) {
            const int64_t lst = at(U32(room_, ly.off + 36));
            if (lst < 0) continue;
            const uint32_t nt = U32(room_, size_t(lst));
            if (nt > 200000) continue;
            for (uint32_t t = 0; t < nt; ++t) {
                const int64_t tp = at(U32(room_, size_t(lst) + 4 + 4 * size_t(t)));
                if (tp < 0 || size_t(tp) + 48 > room_.size()) continue;
                const int32_t tx = int32_t(U32(room_, size_t(tp))), ty = int32_t(U32(room_, size_t(tp) + 4));
                const uint32_t si = U32(room_, size_t(tp) + 8);
                const int32_t sx = int32_t(U32(room_, size_t(tp) + 12)), sy = int32_t(U32(room_, size_t(tp) + 16));
                const int32_t tw = int32_t(U32(room_, size_t(tp) + 20)), th = int32_t(U32(room_, size_t(tp) + 24));
                float scx, scy;
                std::memcpy(&scx, &room_[size_t(tp) + 36], 4);
                std::memcpy(&scy, &room_[size_t(tp) + 40], 4);
                if (tw <= 0 || th <= 0 || tw > 4096 || th > 4096) continue;
                const Bound* b = BoundOf(si);
                if (!b || b->px.empty()) continue;
                const int dw = (scx == 1.0f) ? tw : std::max(1, int(float(tw) * std::abs(scx)));
                const int dh = (scy == 1.0f) ? th : std::max(1, int(float(th) * std::abs(scy)));
                for (int y = 0; y < dh; ++y) {
                    const int cy = ty + y;
                    if (cy < 0 || cy >= int(H)) continue;
                    const int srcy = sy + (dh == th ? y : y * th / dh);
                    if (srcy < 0 || srcy >= b->h) continue;
                    for (int x = 0; x < dw; ++x) {
                        const int cx = tx + x;
                        if (cx < 0 || cx >= int(W)) continue;
                        const int srcx = sx + (dw == tw ? x : x * tw / dw);
                        if (srcx < 0 || srcx >= b->w) continue;
                        const uint8_t* s = &b->px[(size_t(srcy) * size_t(b->w) + size_t(srcx)) * 4];
                        const unsigned a = s[3];
                        if (a == 0) continue;
                        uint8_t* d = &canvas[(size_t(cy) * W + size_t(cx)) * 4];
                        if (a == 255) {
                            d[0] = s[0], d[1] = s[1], d[2] = s[2];
                        } else {
                            for (int c = 0; c < 3; ++c) d[c] = uint8_t((s[c] * a + d[c] * (255 - a) + 127) / 255);
                        }
                    }
                }
            }
        }
        int cx_ = int(W) / 2, cy_ = int(H) / 2;
        if (save_obj_ == -2) save_obj_ = ObjectIndex("obj_savepoint");
        if (save_obj_ >= 0) {
            const int64_t ol = at(U32(room_, size_t(e) + 48));
            if (ol >= 0) {
                const uint32_t no = U32(room_, size_t(ol));
                for (uint32_t i = 0; i < no && i < 20000; ++i) {
                    const int64_t ip = at(U32(room_, size_t(ol) + 4 + 4 * size_t(i)));
                    if (ip < 0 || size_t(ip) + 16 > room_.size()) continue;
                    if (int(U32(room_, size_t(ip) + 8)) == save_obj_) {
                        cx_ = int(int32_t(U32(room_, size_t(ip)))) + 10; // the save point sprite is 20x20
                        cy_ = int(int32_t(U32(room_, size_t(ip) + 4))) + 10;
                        break;
                    }
                }
            }
        }
        save_cx = cx_;
        save_cy = cy_;
        return true;
    }

    // The asset name of a room ("room_ruins1").
    std::string RoomName(int room) {
        if (room_.empty()) room_ = Load("ROOM");
        if (room_.size() < 8 || room < 0 || uint32_t(room) >= U32(room_, 0)) return {};
        const uint64_t base = chunks_.at("ROOM").off;
        const uint32_t off = U32(room_, 4 + 4 * size_t(room));
        if (off < base || off - base + 4 > room_.size()) return {};
        return Str(U32(room_, size_t(off - base)));
    }

    bool RoomSize(int room, int& w, int& h) {
        if (room_.empty()) room_ = Load("ROOM");
        if (room_.size() < 8 || room < 0 || uint32_t(room) >= U32(room_, 0)) return false;
        const uint64_t base = chunks_.at("ROOM").off;
        const uint32_t off = U32(room_, 4 + 4 * size_t(room));
        if (off < base || off - base + 16 > room_.size()) return false;
        w = int(U32(room_, size_t(off - base) + 8));
        h = int(U32(room_, size_t(off - base) + 12));
        return w > 0 && h > 0;
    }

    // A room drawn, cropped to a vw x vh window centred on its save point (or its centre) and scaled by an
    // integer factor. Anything outside the room is black.
    bool RoomView(int room, int vw, int vh, int scale, int& out_w, int& out_h, std::vector<uint8_t>& out) {
        if (scale < 1 || scale > 8 || vw < 1 || vh < 1 || vw > 1024 || vh > 1024) return false;
        std::vector<uint8_t> canvas;
        int W = 0, H = 0, cx_ = 0, cy_ = 0;
        if (!RenderRoom(room, canvas, W, H, cx_, cy_)) return false;
        const int x0 = cx_ - vw / 2, y0 = cy_ - vh / 2;
        out_w = vw * scale;
        out_h = vh * scale;
        out.assign(size_t(out_w) * size_t(out_h) * 4, 0);
        for (int oy = 0; oy < out_h; ++oy)
            for (int ox = 0; ox < out_w; ++ox) {
                const int cx = x0 + ox / scale, cy = y0 + oy / scale;
                uint8_t* d = &out[(size_t(oy) * size_t(out_w) + size_t(ox)) * 4];
                if (cx >= 0 && cy >= 0 && cx < W && cy < H)
                    std::memcpy(d, &canvas[(size_t(cy) * size_t(W) + size_t(cx)) * 4], 4);
                else
                    d[3] = 255; // outside the room: black
            }
        return true;
    }

    // How a whole room is fitted into a frame of fw x fh pixels: one uniform scale (at most max_scale), centred.
    struct MapFit {
        double scale = 1;
        int pad_x = 0, pad_y = 0, room_w = 0, room_h = 0;
    };
    static MapFit FitRoom(int room_w, int room_h, int fw, int fh, double max_scale) {
        MapFit f;
        f.room_w = room_w;
        f.room_h = room_h;
        f.scale = std::min({double(fw) / room_w, double(fh) / room_h, max_scale});
        f.pad_x = int((fw - room_w * f.scale) / 2);
        f.pad_y = int((fh - room_h * f.scale) / 2);
        return f;
    }
    // The whole room fitted into the frame (nearest-neighbour, black around it): the map picture.
    bool MapImage(int room, int fw, int fh, double max_scale, MapFit& fit, std::vector<uint8_t>& out) {
        if (fw < 16 || fh < 16 || fw > 2048 || fh > 2048) return false;
        std::vector<uint8_t> canvas;
        int W = 0, H = 0, cx_ = 0, cy_ = 0;
        if (!RenderRoom(room, canvas, W, H, cx_, cy_)) return false;
        fit = FitRoom(W, H, fw, fh, max_scale);
        out.assign(size_t(fw) * size_t(fh) * 4, 0);
        for (int oy = 0; oy < fh; ++oy)
            for (int ox = 0; ox < fw; ++ox) {
                uint8_t* d = &out[(size_t(oy) * size_t(fw) + size_t(ox)) * 4];
                const double sx = (ox - fit.pad_x) / fit.scale, sy = (oy - fit.pad_y) / fit.scale;
                if (sx >= 0 && sy >= 0 && sx < W && sy < H)
                    std::memcpy(d, &canvas[(size_t(int(sy)) * size_t(W) + size_t(int(sx))) * 4], 4);
                else
                    d[3] = 255;
            }
        return true;
    }
    // "VAFN" metrics for the host's font hook: u16 line_height, u16 first, u16 count, then per glyph
    // u16 x,y,w,h, s16 bearing_x, bearing_y, u16 advance. Codepoints without a glyph are empty.
    bool Vafn(const std::string& name, uint16_t first, uint16_t last, std::vector<uint8_t>& out) const {
        const auto it = fonts_.find(name);
        if (it == fonts_.end() || last < first) return false;
        std::map<uint16_t, const Glyph*> by;
        uint16_t line = 1;
        for (const auto& g : it->second.glyphs) {
            by[g.ch] = &g;
            if (g.h < 64) line = std::max<uint16_t>(line, g.h);
        }
        const uint16_t count = uint16_t(last - first + 1);
        out.assign({'V', 'A', 'F', 'N'});
        auto put16 = [&](uint16_t v) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8)); };
        put16(line), put16(first), put16(count);
        for (uint16_t cp = first; cp <= last; ++cp) {
            const auto g = by.find(cp);
            if (g == by.end()) {
                for (int i = 0; i < 7; ++i) put16(0);
            } else {
                put16(g->second->x), put16(g->second->y), put16(g->second->w), put16(g->second->h);
                put16(uint16_t(g->second->offset)), put16(0), put16(uint16_t(g->second->shift));
            }
            if (cp == 0xFFFF) break;
        }
        return true;
    }

private:
    struct Chunk {
        uint64_t off = 0;
        uint32_t size = 0;
    };
    struct Tex {
        int w = 0, h = 0;
        std::vector<uint8_t> px;
    };
    struct Bound { // a sprite's first frame on its full bounding box (what a tile's source rectangle is cut from)
        int w = 0, h = 0;
        std::vector<uint8_t> px;
    };

    bool Fail(std::string why) {
        err_ = std::move(why);
        return false;
    }

    ReadFn read_;
    uint64_t size_ = 0;
    bool ready_ = false;
    std::string err_;
    std::map<std::string, Chunk> chunks_;
    std::vector<uint8_t> strg_, sprt_, font_;
    std::map<std::string, Sprite> sprites_;
    std::map<std::string, Font> fonts_;
    std::vector<uint64_t> png_off_;
    std::vector<uint64_t> png_end_;
    std::map<int, Tex> tex_cache_;
    std::vector<SpriteRec> sprite_list_;
    std::vector<uint8_t> room_;
    std::map<uint32_t, Bound> bound_cache_;
    int save_obj_ = -2; // -2 = not looked up yet, -1 = no such object

    // Reads in pieces: a host may refuse (return 0 for) one big request, so the piece shrinks when a read fails.
    size_t ReadAll(uint64_t off, void* dst, size_t n) const {
        size_t step = size_t(1) << 18, got = 0;
        while (got < n) {
            const size_t r = read_(off + got, static_cast<uint8_t*>(dst) + got, std::min(n - got, step));
            if (r == 0) {
                if (step <= 4096) break;
                step >>= 2;
                continue;
            }
            got += r;
        }
        return got;
    }
    std::vector<uint8_t> Load(const char* tag) const {
        const Chunk c = chunks_.at(tag);
        std::vector<uint8_t> b(c.size);
        if (ReadAll(c.off, b.data(), b.size()) != b.size()) return {};
        return b;
    }
    static uint32_t U32(const std::vector<uint8_t>& b, size_t at) {
        uint32_t v = 0;
        if (at + 4 <= b.size()) std::memcpy(&v, &b[at], 4);
        return v;
    }
    static uint16_t U16(const std::vector<uint8_t>& b, size_t at) {
        uint16_t v = 0;
        if (at + 2 <= b.size()) std::memcpy(&v, &b[at], 2);
        return v;
    }
    // A string pointer is the file offset of its text; the u32 length sits just before it.
    std::string Str(uint32_t ptr) const {
        const uint64_t base = chunks_.at("STRG").off;
        if (ptr < base + 8 || ptr - base > strg_.size()) return {};
        const size_t at = size_t(ptr - base);
        const uint32_t len = U32(strg_, at - 4);
        if (len > 256 || at + len > strg_.size()) return {};
        return std::string(reinterpret_cast<const char*>(&strg_[at]), len);
    }
    const uint8_t* In(const std::vector<uint8_t>& chunk, const char* tag, uint32_t file_off, size_t need) const {
        const uint64_t base = chunks_.at(tag).off;
        if (file_off < base || file_off - base + need > chunk.size()) return nullptr;
        return &chunk[size_t(file_off - base)];
    }
    void IndexSprites() {
        const uint32_t n = U32(sprt_, 0);
        sprite_list_.assign(n < 100000 ? n : 0, SpriteRec{});
        for (uint32_t i = 0; i < n && 4 + 4 * size_t(i) + 4 <= sprt_.size(); ++i) {
            const uint32_t eo = U32(sprt_, 4 + 4 * size_t(i));
            const uint64_t base = chunks_.at("SPRT").off;
            if (eo < base || eo - base + 84 > sprt_.size()) continue;
            const size_t e = size_t(eo - base);
            const uint32_t cnt = U32(sprt_, e + 76);
            if (cnt > 4000 || e + 80 + 4 * size_t(cnt) > sprt_.size()) continue;
            if (i < sprite_list_.size() && cnt > 0) {
                sprite_list_[i].tpag = U32(sprt_, e + 80);
                sprite_list_[i].w = int(U32(sprt_, e + 4));
                sprite_list_[i].h = int(U32(sprt_, e + 8));
            }
            Sprite s;
            s.w = int(U32(sprt_, e + 4));
            s.h = int(U32(sprt_, e + 8));
            for (uint32_t k = 0; k < cnt; ++k) s.frames.push_back(U32(sprt_, e + 80 + 4 * size_t(k)));
            const std::string name = Str(U32(sprt_, e));
            if (!name.empty()) sprites_[name] = std::move(s);
        }
    }
    void IndexFonts() {
        const uint32_t n = U32(font_, 0);
        const uint64_t base = chunks_.at("FONT").off;
        for (uint32_t i = 0; i < n && 4 + 4 * size_t(i) + 4 <= font_.size(); ++i) {
            const uint32_t eo = U32(font_, 4 + 4 * size_t(i));
            if (eo < base || eo - base + 44 > font_.size()) continue;
            const size_t e = size_t(eo - base);
            Font f;
            f.tpag = U32(font_, e + 28);
            const uint32_t cnt = U32(font_, e + 40);
            if (cnt > 70000 || e + 44 + 4 * size_t(cnt) > font_.size()) continue;
            for (uint32_t k = 0; k < cnt; ++k) {
                const uint32_t go = U32(font_, e + 44 + 4 * size_t(k));
                if (go < base || go - base + 14 > font_.size()) continue;
                const size_t g = size_t(go - base);
                Glyph gl;
                gl.ch = U16(font_, g);
                gl.x = U16(font_, g + 2);
                gl.y = U16(font_, g + 4);
                gl.w = U16(font_, g + 6);
                gl.h = U16(font_, g + 8);
                gl.shift = int16_t(U16(font_, g + 10));
                gl.offset = int16_t(U16(font_, g + 12));
                f.glyphs.push_back(gl);
            }
            const std::string name = Str(U32(font_, e));
            if (!name.empty()) fonts_[name] = std::move(f);
        }
    }
    bool ReadTextureTable() {
        const Chunk c = chunks_.at("TXTR");
        uint32_t count = 0;
        if (read_(c.off, &count, 4) != 4 || count == 0 || count > 512) return false;
        std::vector<uint32_t> recs(count);
        if (read_(c.off + 4, recs.data(), 4 * size_t(count)) != 4 * size_t(count)) return false;
        png_off_.clear();
        for (const uint32_t r : recs) {
            uint32_t rec[3] = {};
            if (read_(r, rec, 12) != 12) return false;
            png_off_.push_back(rec[2]);
        }
        // a PNG ends where the next one starts (the table is in file order); the last at chunk end
        std::vector<uint64_t> sorted = png_off_;
        sorted.push_back(c.off + c.size);
        std::sort(sorted.begin(), sorted.end());
        png_end_.clear();
        for (const uint64_t o : png_off_) {
            const auto it = std::upper_bound(sorted.begin(), sorted.end(), o);
            png_end_.push_back(it == sorted.end() ? c.off + c.size : *it);
        }
        return true;
    }
    const Tex* Texture(int id) {
        if (id < 0 || size_t(id) >= png_off_.size()) return nullptr;
        const auto hit = tex_cache_.find(id);
        if (hit != tex_cache_.end()) return &hit->second;
        std::vector<uint8_t> png(size_t(png_end_[size_t(id)] - png_off_[size_t(id)]));
        if (ReadAll(png_off_[size_t(id)], png.data(), png.size()) != png.size()) return nullptr;
        int w = 0, h = 0, comp = 0;
        unsigned char* px = stbi_load_from_memory(png.data(), int(png.size()), &w, &h, &comp, 4);
        if (!px) return nullptr;
        if (tex_cache_.size() >= 6) tex_cache_.erase(tex_cache_.begin()); // pages are up to 8 MB each
        Tex t;
        t.w = w;
        t.h = h;
        t.px.assign(px, px + size_t(w) * size_t(h) * 4);
        stbi_image_free(px);
        return &(tex_cache_[id] = std::move(t));
    }
    const Bound* BoundOf(uint32_t sprite) {
        const auto hit = bound_cache_.find(sprite);
        if (hit != bound_cache_.end()) return &hit->second;
        Bound b;
        if (sprite < sprite_list_.size() && sprite_list_[sprite].tpag) {
            const SpriteRec& r = sprite_list_[sprite];
            uint16_t t[11];
            if (read_(r.tpag, t, 22) == 22 && t[2] > 0 && t[3] > 0) {
                const Tex* tex = Texture(t[10]);
                if (tex && t[0] + t[2] <= tex->w && t[1] + t[3] <= tex->h) {
                    b.w = std::max<int>({r.w, t[8], t[4] + t[2]});
                    b.h = std::max<int>({r.h, t[9], t[5] + t[3]});
                    if (b.w > 0 && b.h > 0 && b.w <= 4096 && b.h <= 4096) {
                        b.px.assign(size_t(b.w) * size_t(b.h) * 4, 0);
                        for (int y = 0; y < t[3]; ++y)
                            std::memcpy(&b.px[(size_t(t[5] + y) * size_t(b.w) + size_t(t[4])) * 4],
                                        &tex->px[(size_t(t[1] + y) * size_t(tex->w) + size_t(t[0])) * 4], size_t(t[2]) * 4);
                    }
                }
            }
        }
        return &(bound_cache_[sprite] = std::move(b));
    }
    bool Tpag(uint32_t ptr, int scale, bool on_bounds, int& out_w, int& out_h, std::vector<uint8_t>& out) {
        uint16_t t[11];
        if (!ptr || read_(ptr, t, 22) != 22) return false;
        const int sx = t[0], sy = t[1], sw = t[2], sh = t[3], dx = t[4], dy = t[5];
        const int bw = std::max<int>(1, t[8]), bh = std::max<int>(1, t[9]);
        const Tex* tex = Texture(t[10]);
        if (!tex || scale < 1 || scale > 16 || sw <= 0 || sh <= 0) return false;
        if (sx + sw > tex->w || sy + sh > tex->h) return false;
        out_w = (on_bounds ? bw : sw) * scale;
        out_h = (on_bounds ? bh : sh) * scale;
        out.assign(size_t(out_w) * size_t(out_h) * 4, 0);
        const int ox = on_bounds ? dx : 0, oy = on_bounds ? dy : 0;
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                const uint8_t* src = &tex->px[(size_t(sy + y) * size_t(tex->w) + size_t(sx + x)) * 4];
                for (int j = 0; j < scale; ++j)
                    for (int i = 0; i < scale; ++i) {
                        const int px = (ox + x) * scale + i, py = (oy + y) * scale + j;
                        if (px < 0 || py < 0 || px >= out_w || py >= out_h) continue;
                        std::memcpy(&out[(size_t(py) * size_t(out_w) + size_t(px)) * 4], src, 4);
                    }
            }
        return true;
    }
};

} // namespace ut
