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

    bool Open(ReadFn read, uint64_t size) {
        read_ = std::move(read);
        size_ = size;
        ready_ = false;
        char head[8];
        if (size < 16 || read_(0, head, 8) != 8 || std::memcmp(head, "FORM", 4) != 0) return false;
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
            if (!chunks_.count(need)) return false;
        strg_ = Load("STRG");
        sprt_ = Load("SPRT");
        font_ = Load("FONT");
        if (strg_.empty() || sprt_.empty() || font_.empty()) return false;
        IndexSprites();
        IndexFonts();
        if (!ReadTextureTable()) return false;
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
    // Text drawn with a game font into a fixed transparent canvas (cw x ch px), left/top aligned, at an
    // integer glyph scale. The game's own glyph cells are copied from the font atlas, so the result looks
    // exactly like the game's text and does not depend on the host's text renderer. ASCII only; any other
    // byte draws '?'. Ink is whatever the atlas holds (white with alpha); tint it in the manifest.
    bool TextImage(const std::string& font, int scale, int cw, int ch, const std::string& text,
                   std::vector<uint8_t>& rgba) {
        const auto it = fonts_.find(font);
        if (it == fonts_.end() || scale < 1 || scale > 16 || cw < 1 || ch < 1 || cw > 4096 || ch > 4096) return false;
        auto cached = atlas_cache_.find(font);
        if (cached == atlas_cache_.end()) {
            AtlasCopy a;
            if (!Tpag(it->second.tpag, 1, false, a.w, a.h, a.px)) return false;
            cached = atlas_cache_.emplace(font, std::move(a)).first;
        }
        const AtlasCopy& atlas = cached->second;
        const auto& by = GlyphIndex(font);
        rgba.assign(size_t(cw) * size_t(ch) * 4, 0);
        long pen = 0;
        for (unsigned char c : text) {
            auto g = by.find((c >= 32 && c <= 126) ? c : '?');
            if (g == by.end()) continue;
            const Glyph& gl = *g->second;
            if (int(gl.x) + gl.w <= atlas.w && int(gl.y) + gl.h <= atlas.h) {
                for (int y = 0; y < gl.h; ++y)
                    for (int x = 0; x < gl.w; ++x) {
                        const uint8_t* src = &atlas.px[(size_t(gl.y + y) * size_t(atlas.w) + size_t(gl.x + x)) * 4];
                        if (src[3] == 0) continue;
                        for (int j = 0; j < scale; ++j)
                            for (int i = 0; i < scale; ++i) {
                                const long px = pen + long(gl.offset + x) * scale + i, py = long(y) * scale + j;
                                if (px < 0 || py < 0 || px >= cw || py >= ch) continue;
                                std::memcpy(&rgba[(size_t(py) * size_t(cw) + size_t(px)) * 4], src, 4);
                            }
                    }
            }
            pen += long(gl.shift) * scale;
        }
        return true;
    }

    // A sprite frame placed bottom-centre on a fixed transparent canvas, so every frame of an animation (and
    // different sprites) share one image size and a fixed manifest rect never stretches them.
    bool SpriteOnCanvas(const std::string& name, size_t frame, int scale, int cw, int ch, std::vector<uint8_t>& rgba) {
        int w = 0, h = 0;
        std::vector<uint8_t> spr;
        if (cw < 1 || ch < 1 || cw > 4096 || ch > 4096) return false;
        if (!SpriteFrame(name, frame, scale, w, h, spr)) return false;
        rgba.assign(size_t(cw) * size_t(ch) * 4, 0);
        const int ox = (cw - w) / 2, oy = ch - h;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int px = ox + x, py = oy + y;
                if (px < 0 || py < 0 || px >= cw || py >= ch) continue;
                std::memcpy(&rgba[(size_t(py) * size_t(cw) + size_t(px)) * 4], &spr[(size_t(y) * size_t(w) + size_t(x)) * 4], 4);
            }
        return true;
    }
    size_t FrameCount(const std::string& sprite) const {
        const auto it = sprites_.find(sprite);
        return it == sprites_.end() ? 0 : it->second.frames.size();
    }
    // Native bounding box of a sprite (the size SpriteFrame gives at scale 1).
    bool SpriteSize(const std::string& sprite, int& w, int& h) {
        std::vector<uint8_t> px;
        return SpriteFrame(sprite, 0, 1, w, h, px);
    }

    // Width in pixels of `text` at an integer scale (sum of the glyph advances), for fitting text to a box.
    int TextWidth(const std::string& font, int scale, const std::string& text) {
        if (!fonts_.count(font)) return 0;
        const auto& by = GlyphIndex(font);
        long w = 0;
        for (unsigned char c : text) {
            auto g = by.find((c >= 32 && c <= 126) ? c : '?');
            if (g != by.end()) w += long(g->second->shift) * scale;
        }
        return int(w);
    }

    // The game's own text. The Switch build keeps its English text as ds_map_add(map, key, value) calls in the
    // script gml_Script_textdata_en (item names, phone contacts, room names, menu layouts...). Returns the pairs
    // whose key starts with one of `prefixes`. Nothing of it is stored in the package: it is read from game.win.
    bool LoadGameText(const std::vector<std::string>& prefixes, std::map<std::string, std::string>& out) {
        out.clear();
        const auto cit = chunks_.find("CODE");
        if (cit == chunks_.end() || !read_) return false;
        std::vector<uint8_t> tab(4);
        if (!ReadRange(cit->second.off, tab)) return false;
        const uint32_t n = U32(tab, 0);
        if (n == 0 || n > 200000) return false;
        tab.assign(4 + 4 * size_t(n), 0);
        if (!ReadRange(cit->second.off, tab)) return false;
        uint32_t lo = ~0u, hi = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t q = U32(tab, 4 + 4 * size_t(i));
            lo = std::min(lo, q);
            hi = std::max(hi, q);
        }
        if (lo > hi || hi - lo > (64u << 20)) return false;
        std::vector<uint8_t> ents(size_t(hi - lo) + 20);
        if (!ReadRange(lo, ents)) return false;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t q = U32(tab, 4 + 4 * size_t(i));
            if (q < lo || q - lo + 20 > ents.size()) continue;
            const size_t e = q - lo;
            if (Str(U32(ents, e)) != "gml_Script_textdata_en") continue;
            const uint32_t len = U32(ents, e + 4);
            const int64_t start = int64_t(q) + 12 + int32_t(U32(ents, e + 12));
            if (len < 40 || len > (32u << 20) || start < 0) return false;
            std::vector<uint8_t> code(len);
            if (!ReadRange(uint64_t(start), code)) return false;
            const auto push_s = [](uint32_t w) { return (w >> 24) == 0xC0 && ((w >> 16) & 15) == 6; };
            const size_t nw = len / 4;
            const uint32_t nstr = U32(strg_, 0);
            const auto str_at = [&](uint32_t idx) { return idx < nstr ? Str(U32(strg_, 4 + 4 * size_t(idx)) + 4) : std::string(); };
            // push.s value; conv; push.s key; conv; pushglb map; call  (ds_map_add)
            for (size_t w = 0; w + 10 <= nw; ++w) {
                if (!push_s(U32(code, 4 * w)) || (U32(code, 4 * (w + 2)) >> 24) != 0x07 || !push_s(U32(code, 4 * (w + 3))) ||
                    (U32(code, 4 * (w + 5)) >> 24) != 0x07 || (U32(code, 4 * (w + 6)) >> 24) != 0xC2 ||
                    (U32(code, 4 * (w + 8)) >> 24) != 0xD9)
                    continue;
                const std::string key = str_at(U32(code, 4 * (w + 4)));
                bool want = false;
                for (const auto& pf : prefixes) want = want || key.rfind(pf, 0) == 0;
                if (want && !out.count(key)) out[key] = str_at(U32(code, 4 * (w + 1)));
            }
            return !out.empty();
        }
        return false;
    }

    // Room asset names by room index ("room_ruins12A" at 18, ...), in the order of the ROOM chunk.
    bool LoadRoomNames(std::vector<std::string>& out) {
        out.clear();
        const auto it = chunks_.find("ROOM");
        if (it == chunks_.end() || !read_) return false;
        std::vector<uint8_t> tab(4);
        if (!ReadRange(it->second.off, tab)) return false;
        const uint32_t n = U32(tab, 0);
        if (n == 0 || n > 100000) return false;
        tab.assign(4 + 4 * size_t(n), 0);
        if (!ReadRange(it->second.off, tab)) return false;
        for (uint32_t i = 0; i < n; ++i) {
            std::vector<uint8_t> head(4);
            if (!ReadRange(U32(tab, 4 + 4 * size_t(i)), head)) return false;
            out.push_back(Str(U32(head, 0)));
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

    ReadFn read_;
    uint64_t size_ = 0;
    bool ready_ = false;
    std::map<std::string, Chunk> chunks_;
    std::vector<uint8_t> strg_, sprt_, font_;
    std::map<std::string, Sprite> sprites_;
    std::map<std::string, Font> fonts_;
    std::vector<uint64_t> png_off_;
    std::vector<uint64_t> png_end_;
    std::map<int, Tex> tex_cache_;
    struct AtlasCopy {
        int w = 0, h = 0;
        std::vector<uint8_t> px;
    };
    std::map<std::string, AtlasCopy> atlas_cache_;

    bool ReadRange(uint64_t off, std::vector<uint8_t>& b) const {
        size_t got = 0;
        while (got < b.size()) {
            const size_t n = read_(off + got, b.data() + got, std::min<size_t>(b.size() - got, 16u << 20));
            if (n == 0) return false;
            got += n;
        }
        return true;
    }
    const std::map<uint16_t, const Glyph*>& GlyphIndex(const std::string& font) {
        auto& by = glyph_idx_[font];
        if (by.empty())
            for (const auto& g : fonts_.at(font).glyphs) by[g.ch] = &g;
        return by;
    }
    std::map<std::string, std::map<uint16_t, const Glyph*>> glyph_idx_;
    std::vector<uint8_t> Load(const char* tag) const {
        const Chunk c = chunks_.at(tag);
        std::vector<uint8_t> b(c.size);
        size_t got = 0;
        while (got < b.size()) {
            const size_t n = read_(c.off + got, b.data() + got, std::min<size_t>(b.size() - got, 16u << 20));
            if (n == 0) return {};
            got += n;
        }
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
        for (uint32_t i = 0; i < n && 4 + 4 * size_t(i) + 4 <= sprt_.size(); ++i) {
            const uint32_t eo = U32(sprt_, 4 + 4 * size_t(i));
            const uint64_t base = chunks_.at("SPRT").off;
            if (eo < base || eo - base + 84 > sprt_.size()) continue;
            const size_t e = size_t(eo - base);
            const uint32_t cnt = U32(sprt_, e + 76);
            if (cnt > 4000 || e + 80 + 4 * size_t(cnt) > sprt_.size()) continue;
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
        size_t got = 0;
        while (got < png.size()) {
            const size_t n = read_(png_off_[size_t(id)] + got, png.data() + got, std::min<size_t>(png.size() - got, 16u << 20));
            if (n == 0) return nullptr;
            got += n;
        }
        int w = 0, h = 0, comp = 0;
        unsigned char* px = stbi_load_from_memory(png.data(), int(png.size()), &w, &h, &comp, 4);
        if (!px) return nullptr;
        if (tex_cache_.size() >= 3) tex_cache_.erase(tex_cache_.begin()); // pages are up to 8 MB each
        Tex t;
        t.w = w;
        t.h = h;
        t.px.assign(px, px + size_t(w) * size_t(h) * 4);
        stbi_image_free(px);
        return &(tex_cache_[id] = std::move(t));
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
