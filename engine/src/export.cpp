#include "drouin/export.h"

#include "document_internal.h"

#include <cstdio>
#include <cstring>
#include <map>

namespace drouin {

// ---------------------------------------------------------------- flatten

std::vector<uint8_t> Document::flattenRGBA(bool withPaper) const {
    std::vector<uint8_t> out(size_t(width_) * height_ * 4, 0);
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            float d[4] = {0, 0, 0, 0};
            if (withPaper) {
                d[0] = background_.r * background_.a; d[1] = background_.g * background_.a;
                d[2] = background_.b * background_.a; d[3] = background_.a;
            }
            const TileKey k{x / kTileSize, y / kTileSize};
            compositeRange(0, int(layers_.size()) - 1, 0, k, (y % kTileSize) * kTileSize + (x % kTileSize), d);
            uint8_t* p = &out[(size_t(y) * width_ + x) * 4];
            const float a = std::min(1.0f, d[3]);
            p[3] = uint8_t(a * 255.0f + 0.5f);
            if (a > 0)
                for (int c = 0; c < 3; ++c) p[c] = uint8_t(std::clamp(d[c] / a, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
    return out;
}

bool Document::layerPixels(uint32_t id, Channel ch, int* ox, int* oy, int* ow, int* oh, std::vector<uint8_t>* rgba) const {
    const Layer* l = layerById(id);
    if (!l) return false;
    const TileMap& tiles = l->tiles(ch);
    if (tiles.empty()) return false;
    // Bounding box: exact content for colour, whole tiles for masks.
    int x0 = width_, y0 = height_, x1 = 0, y1 = 0;
    for (auto& [k, t] : tiles) {
        const int bx = k.tx * kTileSize, by = k.ty * kTileSize;
        if (ch == Channel::Mask) {
            x0 = std::min(x0, bx); y0 = std::min(y0, by);
            x1 = std::max(x1, std::min(width_, bx + kTileSize)); y1 = std::max(y1, std::min(height_, by + kTileSize));
            continue;
        }
        for (int y = 0; y < kTileSize && by + y < height_; ++y)
            for (int x = 0; x < kTileSize && bx + x < width_; ++x)
                if (t->px[(y * kTileSize + x) * 4 + 3]) {
                    x0 = std::min(x0, bx + x); x1 = std::max(x1, bx + x + 1);
                    y0 = std::min(y0, by + y); y1 = std::max(y1, by + y + 1);
                }
    }
    if (x0 >= x1 || y0 >= y1) return false;
    *ox = x0; *oy = y0; *ow = x1 - x0; *oh = y1 - y0;
    rgba->assign(size_t(*ow) * *oh * 4, ch == Channel::Mask ? 255 : 0);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            auto it = tiles.find({x / kTileSize, y / kTileSize});
            if (it == tiles.end()) continue;
            const uint8_t* p = &it->second->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4];
            uint8_t* o = &(*rgba)[(size_t(y - y0) * *ow + (x - x0)) * 4];
            if (ch == Channel::Mask) { o[0] = o[1] = o[2] = o[3] = p[3]; continue; }
            const int a = p[3];
            o[3] = uint8_t(a);
            if (a) for (int c = 0; c < 3; ++c) o[c] = uint8_t(std::min(255, (p[c] * 255 + a / 2) / a));
        }
    return true;
}

// ---------------------------------------------------------------- PackBits

void packBits(const uint8_t* s, int n, std::vector<uint8_t>& out) {
    int i = 0;
    while (i < n) {
        // run of identical bytes?
        int run = 1;
        while (i + run < n && run < 128 && s[i + run] == s[i]) ++run;
        if (run >= 3) {
            out.push_back(uint8_t(257 - run));  // -(run-1)
            out.push_back(s[i]);
            i += run;
            continue;
        }
        // literal stretch until the next run of 3+
        int lit = 0;
        while (i + lit < n && lit < 128) {
            if (i + lit + 2 < n && s[i + lit] == s[i + lit + 1] && s[i + lit] == s[i + lit + 2]) break;
            ++lit;
        }
        out.push_back(uint8_t(lit - 1));
        out.insert(out.end(), s + i, s + i + lit);
        i += lit;
    }
}

namespace {

struct BE {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { b.push_back(uint8_t(v >> 8)); b.push_back(uint8_t(v)); }
    void u32(uint32_t v) { for (int i = 3; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i))); }
    void i32(int32_t v) { u32(uint32_t(v)); }
    void str(const char* s) { b.insert(b.end(), s, s + std::strlen(s)); }
    void bytes(const std::vector<uint8_t>& v) { b.insert(b.end(), v.begin(), v.end()); }
    void patch32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * (3 - i))); }
};

const char* blendKey(BlendMode m) {
    switch (m) {
        case BlendMode::Multiply: return "mul ";
        case BlendMode::Screen: return "scrn";
        case BlendMode::Add: return "lddg";
        case BlendMode::Lighten: return "lite";
        case BlendMode::Darken: return "dark";
        case BlendMode::Overlay: return "over";
        case BlendMode::SoftLight: return "sLit";
        case BlendMode::HardLight: return "hLit";
        case BlendMode::ColorDodge: return "div ";
        case BlendMode::ColorBurn: return "idiv";
        case BlendMode::LinearBurn: return "lbrn";
        case BlendMode::Difference: return "diff";
        case BlendMode::Exclusion: return "smud";
        case BlendMode::Subtract: return "fsub";
        case BlendMode::Divide: return "fdiv";
        case BlendMode::Hue: return "hue ";
        case BlendMode::Saturation: return "sat ";
        case BlendMode::Color: return "colr";
        case BlendMode::Luminosity: return "lum ";
        default: return "norm";
    }
}

// One channel of an image, RLE-compressed with per-row byte counts (PSD layout).
std::vector<uint8_t> rleChannel(const std::vector<uint8_t>& rgba, int w, int h, int c) {
    std::vector<uint8_t> counts, data, row(size_t(std::max(w, 1)));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) row[x] = rgba[(size_t(y) * w + x) * 4 + c];
        const size_t before = data.size();
        packBits(row.data(), w, data);
        const size_t n = data.size() - before;
        counts.push_back(uint8_t(n >> 8));
        counts.push_back(uint8_t(n));
    }
    std::vector<uint8_t> out;
    out.reserve(2 + counts.size() + data.size());
    out.push_back(0); out.push_back(1);  // compression: RLE
    out.insert(out.end(), counts.begin(), counts.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

// UTF-8 -> UTF-16 code units (BMP + surrogate pairs).
std::vector<uint16_t> utf16(const std::string& s) {
    std::vector<uint16_t> out;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = uint8_t(s[i]);
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        c &= extra == 3 ? 0x07 : extra == 2 ? 0x0F : extra == 1 ? 0x1F : 0x7F;
        ++i;
        for (int k = 0; k < extra && i < s.size(); ++k, ++i) c = (c << 6) | (uint8_t(s[i]) & 0x3F);
        if (c >= 0x10000) {
            c -= 0x10000;
            out.push_back(uint16_t(0xD800 + (c >> 10)));
            out.push_back(uint16_t(0xDC00 + (c & 0x3FF)));
        } else {
            out.push_back(uint16_t(c));
        }
    }
    return out;
}

struct PsdLayer {
    BE record;
    std::vector<std::vector<uint8_t>> channels;  // channel data in record order
};

PsdLayer makeRecord(int top, int left, int bottom, int right, const std::vector<std::pair<int16_t, std::vector<uint8_t>>>& ch,
                    const char* key, uint8_t opacity, bool clipped, bool hidden, const std::string& name,
                    int sectionType, const char* sectionKey, const int* maskRect) {
    PsdLayer L;
    BE& r = L.record;
    r.i32(top); r.i32(left); r.i32(bottom); r.i32(right);
    r.u16(uint16_t(ch.size()));
    for (auto& c : ch) { r.u16(uint16_t(c.first)); r.u32(uint32_t(c.second.size())); L.channels.push_back(c.second); }
    r.str("8BIM"); r.str(key);
    r.u8(opacity);
    r.u8(clipped ? 1 : 0);
    r.u8(uint8_t((hidden ? 0x02 : 0) | (sectionType ? 0x18 : 0x08)));
    r.u8(0);
    BE extra;
    if (maskRect) {
        extra.u32(20);
        extra.i32(maskRect[0]); extra.i32(maskRect[1]); extra.i32(maskRect[2]); extra.i32(maskRect[3]);
        extra.u8(255);  // outside the mask rectangle: visible
        extra.u8(0);
        extra.u16(0);
    } else {
        extra.u32(0);
    }
    extra.u32(0);  // blending ranges
    // Pascal name (ASCII fallback), padded to 4 bytes
    std::string ascii;
    for (char c : name) ascii += (uint8_t(c) < 0x80 ? c : '_');
    if (ascii.size() > 255) ascii.resize(255);
    extra.u8(uint8_t(ascii.size()));
    extra.b.insert(extra.b.end(), ascii.begin(), ascii.end());
    while ((ascii.size() + 1) % 4) { extra.u8(0); ascii += ' '; }
    // Unicode name
    const auto u = utf16(name);
    BE luni;
    luni.u32(uint32_t(u.size()));
    for (uint16_t c : u) luni.u16(c);
    while (luni.b.size() % 4) luni.u8(0);
    extra.str("8BIM"); extra.str("luni"); extra.u32(uint32_t(luni.b.size())); extra.bytes(luni.b);
    if (sectionType) {
        extra.str("8BIM"); extra.str("lsct"); extra.u32(12);
        extra.u32(uint32_t(sectionType)); extra.str("8BIM"); extra.str(sectionKey);
    }
    r.u32(uint32_t(extra.b.size()));
    r.bytes(extra.b);
    return L;
}

std::vector<std::pair<int16_t, std::vector<uint8_t>>> emptyChannels() {
    std::vector<std::pair<int16_t, std::vector<uint8_t>>> ch;
    for (int16_t id : {int16_t(-1), int16_t(0), int16_t(1), int16_t(2)}) ch.push_back({id, {0, 0}});
    return ch;
}

bool writeFile(const std::string& path, const std::vector<uint8_t>& data, std::string* error) {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) { if (error) *error = "não foi possível criar o arquivo"; return false; }
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        if (error) *error = "falha ao gravar o arquivo";
        return false;
    }
    return true;
}

}  // namespace

bool writePsd(const Document& doc, const std::string& path, float dpi, std::string* error) {
    const int W = doc.width(), H = doc.height();
    if (W > 30000 || H > 30000) { if (error) *error = "PSD aceita no máximo 30000 px"; return false; }
    BE f;
    f.str("8BPS"); f.u16(1); for (int i = 0; i < 6; ++i) f.u8(0);
    f.u16(4); f.u32(uint32_t(H)); f.u32(uint32_t(W)); f.u16(8); f.u16(3);
    f.u32(0);  // colour mode data
    // Image resources: resolution (1005)
    BE res;
    res.str("8BIM"); res.u16(1005); res.u16(0); res.u32(16);
    const uint32_t fixed = uint32_t(dpi * 65536.0f + 0.5f);
    res.u32(fixed); res.u16(1); res.u16(1); res.u32(fixed); res.u16(1); res.u16(1);
    f.u32(uint32_t(res.b.size())); f.bytes(res.b);

    // Layer records, bottom to top, with group dividers.
    const auto& layers = doc.layers();
    const int n = int(layers.size());
    std::map<int, std::vector<int>> opensAt;  // first child index -> groups starting there (outer first)
    for (int g = 0; g < n; ++g)
        if (layers[g]->isGroup()) opensAt[doc.subtreeStart(g)].push_back(g);
    for (auto& [k, v] : opensAt) std::sort(v.begin(), v.end(), std::greater<int>());

    std::vector<PsdLayer> recs;
    auto divider = [&]() {
        recs.push_back(makeRecord(0, 0, 0, 0, emptyChannels(), "norm", 255, false, true, "</Layer group>", 3, "norm", nullptr));
    };
    for (int i = 0; i < n; ++i) {
        auto it = opensAt.find(i);
        if (it != opensAt.end())
            for (int g : it->second) if (g != i) divider();
        const Layer& l = *layers[i];
        const uint8_t op = uint8_t(l.opacity() * 255.0f + 0.5f);
        if (l.isGroup()) {
            if (doc.subtreeStart(i) == i) divider();  // empty group
            recs.push_back(makeRecord(0, 0, 0, 0, emptyChannels(), blendKey(l.blend()), op, false, !l.visible(), l.name(),
                                      l.collapsed() ? 2 : 1, blendKey(l.blend()), nullptr));
            continue;
        }
        int x0 = 0, y0 = 0, w = 0, h = 0;
        std::vector<uint8_t> px;
        std::vector<std::pair<int16_t, std::vector<uint8_t>>> ch;
        if (doc.layerPixels(l.id(), Channel::Color, &x0, &y0, &w, &h, &px)) {
            ch.push_back({-1, rleChannel(px, w, h, 3)});
            for (int c = 0; c < 3; ++c) ch.push_back({int16_t(c), rleChannel(px, w, h, c)});
        } else {
            ch = emptyChannels();
        }
        int maskRect[4];
        const int* mr = nullptr;
        int mx = 0, my = 0, mw = 0, mh = 0;
        std::vector<uint8_t> mpx;
        if (l.hasMask() && doc.layerPixels(l.id(), Channel::Mask, &mx, &my, &mw, &mh, &mpx)) {
            ch.push_back({-2, rleChannel(mpx, mw, mh, 0)});
            maskRect[0] = my; maskRect[1] = mx; maskRect[2] = my + mh; maskRect[3] = mx + mw;
            mr = maskRect;
        }
        recs.push_back(makeRecord(y0, x0, y0 + h, x0 + w, ch, blendKey(l.blend()), op, l.clipped(), !l.visible(), l.name(),
                                  0, nullptr, mr));
    }

    BE info;
    info.u16(uint16_t(recs.size()));
    for (auto& r : recs) info.bytes(r.record.b);
    for (auto& r : recs) for (auto& c : r.channels) info.bytes(c);
    if (info.b.size() % 2) info.u8(0);
    BE lm;
    lm.u32(uint32_t(info.b.size()));
    lm.bytes(info.b);
    lm.u32(0);  // global layer mask info
    f.u32(uint32_t(lm.b.size()));
    f.bytes(lm.b);

    // Merged image: RLE, planar R, G, B, A (all row counts first).
    const std::vector<uint8_t> flat = doc.flattenRGBA(false);
    f.u16(1);
    std::vector<uint8_t> counts, data, row(static_cast<size_t>(W));
    for (int c = 0; c < 4; ++c) {
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) row[x] = flat[(size_t(y) * W + x) * 4 + c];
            const size_t before = data.size();
            packBits(row.data(), W, data);
            const size_t len = data.size() - before;
            counts.push_back(uint8_t(len >> 8));
            counts.push_back(uint8_t(len));
        }
    }
    f.bytes(counts);
    f.bytes(data);
    return writeFile(path, f.b, error);
}

bool writeTiff(const uint8_t* rgba, int w, int h, float dpi, const std::string& path, std::string* error) {
    // Little-endian TIFF, PackBits, 16 rows per strip, unassociated alpha.
    std::vector<uint8_t> out;
    auto u16 = [&](uint16_t v) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8)); };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i))); };
    out = {'I', 'I', 42, 0};
    u32(0);  // IFD offset, patched later
    const int rowsPerStrip = 16;
    const int strips = (h + rowsPerStrip - 1) / rowsPerStrip;
    std::vector<uint32_t> offsets, counts;
    for (int s = 0; s < strips; ++s) {
        const size_t start = out.size();
        for (int y = s * rowsPerStrip; y < std::min(h, (s + 1) * rowsPerStrip); ++y)
            packBits(rgba + size_t(y) * w * 4, w * 4, out);
        offsets.push_back(uint32_t(start));
        counts.push_back(uint32_t(out.size() - start));
    }
    auto align = [&]() { if (out.size() % 2) out.push_back(0); };
    align();
    const uint32_t bpsAt = uint32_t(out.size());
    for (int i = 0; i < 4; ++i) u16(8);
    const uint32_t offAt = uint32_t(out.size());
    for (uint32_t v : offsets) u32(v);
    const uint32_t cntAt = uint32_t(out.size());
    for (uint32_t v : counts) u32(v);
    const uint32_t resAt = uint32_t(out.size());
    u32(uint32_t(dpi * 100 + 0.5f)); u32(100);
    align();
    const uint32_t ifd = uint32_t(out.size());
    for (int i = 0; i < 4; ++i) out[4 + i] = uint8_t(ifd >> (8 * i));
    struct E { uint16_t tag, type; uint32_t count, value; };
    const E entries[] = {
        {256, 4, 1, uint32_t(w)}, {257, 4, 1, uint32_t(h)}, {258, 3, 4, bpsAt}, {259, 3, 1, 32773},
        {262, 3, 1, 2}, {273, 4, uint32_t(strips), strips == 1 ? offsets[0] : offAt}, {277, 3, 1, 4},
        {278, 4, 1, uint32_t(rowsPerStrip)}, {279, 4, uint32_t(strips), strips == 1 ? counts[0] : cntAt},
        {282, 5, 1, resAt}, {283, 5, 1, resAt}, {284, 3, 1, 1}, {296, 3, 1, 2}, {338, 3, 1, 2},
    };
    u16(uint16_t(sizeof entries / sizeof entries[0]));
    for (const E& e : entries) {
        u16(e.tag); u16(e.type); u32(e.count);
        if (e.type == 3 && e.count == 1) { u16(uint16_t(e.value)); u16(0); }
        else u32(e.value);
    }
    u32(0);
    return writeFile(path, out, error);
}

}  // namespace drouin
