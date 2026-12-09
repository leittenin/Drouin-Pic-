#include "drouin/abr.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>

namespace drouin {

namespace {

// Big-endian reader that never reads past the end (ok becomes false instead).
struct R {
    const uint8_t* d;
    size_t n, p = 0;
    bool ok = true;
    bool need(size_t k) { if (p + k > n) { ok = false; p = n; return false; } return true; }
    uint8_t u8() { return need(1) ? d[p++] : 0; }
    uint16_t u16() { if (!need(2)) return 0; uint16_t v = uint16_t(d[p] << 8 | d[p + 1]); p += 2; return v; }
    uint32_t u32() { if (!need(4)) return 0; uint32_t v = uint32_t(d[p]) << 24 | uint32_t(d[p + 1]) << 16 | uint32_t(d[p + 2]) << 8 | d[p + 3]; p += 4; return v; }
    int32_t i32() { return int32_t(u32()); }
    int16_t i16() { return int16_t(u16()); }
    double f64() { uint64_t v = uint64_t(u32()) << 32; v |= u32(); double r; std::memcpy(&r, &v, 8); return r; }
    void skip(size_t k) { if (need(k)) p += k; }
    std::string bytes(size_t k) { if (!need(k)) return {}; std::string s((const char*)d + p, k); p += k; return s; }
};

// UTF-16BE -> UTF-8, without the trailing NUL Photoshop adds.
std::string utf16(R& r, uint32_t count) {
    std::string out;
    if (count > 100000) { r.ok = false; return out; }
    for (uint32_t i = 0; i < count && r.ok; ++i) {
        uint32_t c = r.u16();
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < count) {
            const uint32_t lo = r.u16();
            ++i;
            c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
        }
        if (c == 0) continue;
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 63)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
    }
    return out;
}

// Sampled image: raw or PackBits per row (row byte counts first). 16-bit -> 8-bit.
bool readImage(R& r, int w, int h, int depth, bool compressed, std::vector<uint8_t>& gray) {
    if (w <= 0 || h <= 0 || w > 10000 || h > 10000 || (depth != 8 && depth != 16)) return false;
    const size_t bpp = size_t(depth / 8), rowBytes = size_t(w) * bpp;
    std::vector<uint8_t> raw(rowBytes * size_t(h), 0);
    if (!compressed) {
        if (!r.need(raw.size())) return false;
        std::memcpy(raw.data(), r.d + r.p, raw.size());
        r.p += raw.size();
    } else {
        std::vector<uint16_t> counts(static_cast<size_t>(h));
        for (auto& c : counts) c = r.u16();
        for (int y = 0; y < h && r.ok; ++y) {
            const size_t end = r.p + counts[size_t(y)];
            size_t x = 0;
            uint8_t* row = &raw[size_t(y) * rowBytes];
            while (r.p < end && r.ok) {
                int n = int8_t(r.u8());
                if (n == -128) continue;
                if (n < 0) {
                    const uint8_t v = r.u8();
                    for (int k = 0; k < 1 - n && x < rowBytes; ++k) row[x++] = v;
                } else {
                    for (int k = 0; k <= n && r.ok; ++k) { const uint8_t v = r.u8(); if (x < rowBytes) row[x++] = v; }
                }
            }
            r.p = std::min(end, r.n);
        }
        if (!r.ok) return false;
    }
    gray.resize(size_t(w) * h);
    for (size_t i = 0; i < gray.size(); ++i) gray[i] = raw[i * bpp];  // big-endian: high byte first
    return true;
}

bool readV12(R& r, int version, std::vector<AbrBrush>& out) {
    const int count = r.u16();
    for (int b = 0; b < count && r.ok; ++b) {
        const int type = r.u16();
        const uint32_t size = r.u32();
        const size_t next = r.p + size;
        if (next > r.n) return !out.empty();
        AbrBrush br;
        if (type == 1) {  // computed: round brush parameters
            r.skip(4);
            br.spacing = r.u16() / 100.0f;
            br.diameter = r.u16();
            br.roundness = r.u16() / 100.0f;
            br.angle = r.i16();
            br.hardness = r.u16() / 100.0f;
            if (r.ok) out.push_back(std::move(br));
        } else if (type == 2) {  // sampled
            r.skip(4);
            br.spacing = r.u16() / 100.0f;
            if (version == 2) br.name = utf16(r, r.u32());
            r.skip(1);       // antialias
            r.skip(8);       // short bounds
            const int top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
            const int depth = r.u16();
            const bool comp = r.u8() != 0;
            br.width = right - left;
            br.height = bottom - top;
            br.diameter = float(std::max(br.width, br.height));
            if (r.ok && readImage(r, br.width, br.height, depth, comp, br.gray)) out.push_back(std::move(br));
        }
        r.p = next;
    }
    return !out.empty();
}

// ---- Photoshop action descriptors ("desc" section): just enough to walk them.
struct DVal {
    std::string type, str, cls;
    double num = 0;
    bool b = false;
    std::vector<std::pair<std::string, DVal>> items;  // objects
    std::vector<DVal> list;                           // lists
    const DVal* get(const char* key) const {
        for (auto& kv : items) if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

std::string readKey(R& r) {
    const uint32_t n = r.u32();
    if (n > 10000) { r.ok = false; return {}; }
    return r.bytes(n == 0 ? 4 : n);
}

bool readValue(R& r, const std::string& type, DVal& v, int depth);

bool readDescriptor(R& r, DVal& v, int depth) {
    if (depth > 32) return false;
    v.type = "Objc";
    utf16(r, r.u32());  // display name
    v.cls = readKey(r);
    const uint32_t count = r.u32();
    if (count > 10000) return false;
    for (uint32_t i = 0; i < count && r.ok; ++i) {
        std::string key = readKey(r);
        const std::string t = r.bytes(4);
        DVal item;
        if (!readValue(r, t, item, depth + 1)) return false;
        v.items.emplace_back(std::move(key), std::move(item));
    }
    return r.ok;
}

bool readValue(R& r, const std::string& t, DVal& v, int depth) {
    v.type = t;
    if (t == "Objc" || t == "GlbO") return readDescriptor(r, v, depth);
    if (t == "VlLs") {
        const uint32_t n = r.u32();
        if (n > 100000) return false;
        for (uint32_t i = 0; i < n && r.ok; ++i) {
            DVal e;
            if (!readValue(r, r.bytes(4), e, depth + 1)) return false;
            v.list.push_back(std::move(e));
        }
        return r.ok;
    }
    if (t == "doub") { v.num = r.f64(); return r.ok; }
    if (t == "UntF") { v.str = r.bytes(4); v.num = r.f64(); return r.ok; }
    if (t == "UnFl") { v.str = r.bytes(4); const uint32_t n = r.u32(); if (n > 100000) return false; for (uint32_t i = 0; i < n; ++i) v.num = r.f64(); return r.ok; }
    if (t == "TEXT") { v.str = utf16(r, r.u32()); return r.ok; }
    if (t == "enum") { readKey(r); v.str = readKey(r); return r.ok; }
    if (t == "long") { v.num = r.i32(); return r.ok; }
    if (t == "comp") { v.num = double(int64_t(uint64_t(r.u32()) << 32 | r.u32())); return r.ok; }
    if (t == "bool") { v.b = r.u8() != 0; return r.ok; }
    if (t == "type" || t == "GlbC") { utf16(r, r.u32()); v.str = readKey(r); return r.ok; }
    if (t == "alis" || t == "tdta") { const uint32_t n = r.u32(); r.skip(n); return r.ok; }
    if (t == "obj ") {
        const uint32_t n = r.u32();
        if (n > 1000) return false;
        for (uint32_t i = 0; i < n && r.ok; ++i) {
            const std::string k = r.bytes(4);
            if (k == "prop") { utf16(r, r.u32()); readKey(r); readKey(r); }
            else if (k == "Clss") { utf16(r, r.u32()); readKey(r); }
            else if (k == "Enmr") { utf16(r, r.u32()); readKey(r); readKey(r); readKey(r); }
            else if (k == "rele") { utf16(r, r.u32()); readKey(r); r.u32(); }
            else if (k == "Idnt" || k == "indx") r.u32();
            else if (k == "name") { utf16(r, r.u32()); readKey(r); utf16(r, r.u32()); }
            else return false;
        }
        return r.ok;
    }
    return false;  // unknown type: stop (the tips are still imported)
}

float pct(const DVal* v, float def) { return v ? float(v->num) / 100.0f : def; }

bool readV6(R& r, int subversion, std::vector<AbrBrush>& out) {
    struct Sample { std::string id; AbrBrush b; };
    std::vector<Sample> samples;
    std::unique_ptr<DVal> desc;
    while (r.p + 12 <= r.n && r.ok) {
        // Sections: "8BIM" + key + size; tolerate padding between them.
        size_t guard = 0;
        while (r.p + 4 <= r.n && std::memcmp(r.d + r.p, "8BIM", 4) != 0 && guard++ < 4) ++r.p;
        if (r.p + 12 > r.n || std::memcmp(r.d + r.p, "8BIM", 4) != 0) break;
        r.p += 4;
        const std::string key = r.bytes(4);
        const uint32_t size = r.u32();
        const size_t end = std::min(r.n, r.p + size);
        if (key == "samp") {
            while (r.p + 4 < end && r.ok) {
                uint32_t bsize = r.u32();
                const size_t bstart = r.p;
                size_t padded = bsize;
                while (padded % 4) ++padded;
                const size_t next = bstart + padded;
                if (next > end + 4) break;
                // ID: Pascal string (normally a 36-character UUID).
                const uint8_t idLen = r.u8();
                Sample s;
                s.id = r.bytes(idLen);
                r.p = bstart + (subversion == 1 ? 47 : 301);
                const int top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
                const int depth = r.u16();
                const bool comp = r.u8() != 0;
                s.b.width = right - left;
                s.b.height = bottom - top;
                s.b.diameter = float(std::max(s.b.width, s.b.height));
                if (r.ok && readImage(r, s.b.width, s.b.height, depth, comp, s.b.gray)) samples.push_back(std::move(s));
                r.ok = true;
                r.p = std::min(next, end);
            }
        } else if (key == "desc") {
            R dr{r.d, end, r.p};
            dr.u32();  // descriptor version (16)
            auto root = std::make_unique<DVal>();
            if (readDescriptor(dr, *root, 0)) desc = std::move(root);
        }
        r.p = end;
    }
    if (samples.empty()) return false;
    // Presets from the descriptor, in the file's order, linked to samples by ID.
    std::map<std::string, size_t> byId;
    for (size_t i = 0; i < samples.size(); ++i) byId[samples[i].id] = i;
    std::vector<bool> used(samples.size(), false);
    if (desc) {
        if (const DVal* list = desc->get("Brsh")) {
            for (const DVal& preset : list->list) {
                const DVal* tip = preset.get("Brsh");
                if (!tip) continue;
                const DVal* sd = tip->get("sampledData");
                AbrBrush b;
                if (sd && byId.count(sd->str)) {
                    const size_t i = byId[sd->str];
                    b = samples[i].b;  // copies the image (presets may share a tip)
                    used[i] = true;
                } else if (tip->cls == "computedBrush") {
                    b.hardness = pct(tip->get("Hrdn"), 1.0f);
                } else continue;
                if (const DVal* nm = preset.get("Nm  ")) b.name = nm->str;
                if (const DVal* d = tip->get("Dmtr")) b.diameter = float(d->num);
                if (const DVal* a = tip->get("Angl")) b.angle = float(a->num);
                b.roundness = std::clamp(pct(tip->get("Rndn"), 1.0f), 0.01f, 1.0f);
                const DVal* intr = tip->get("Intr");
                if (const DVal* sp = tip->get("Spcn"); sp && (!intr || intr->b)) b.spacing = float(sp->num) / 100.0f;
                out.push_back(std::move(b));
            }
        }
    }
    for (size_t i = 0; i < samples.size(); ++i)
        if (!used[i]) out.push_back(std::move(samples[i].b));
    return !out.empty();
}

}  // namespace

bool readAbr(const uint8_t* data, size_t len, std::vector<AbrBrush>& out, std::string* error) {
    out.clear();
    R r{data, len};
    if (len < 4) { if (error) *error = "arquivo vazio"; return false; }
    const int version = r.u16();
    bool ok = false;
    if (version == 1 || version == 2) ok = readV12(r, version, out);
    else if (version == 6 || version == 7 || version == 10) ok = readV6(r, r.u16(), out);
    else { if (error) *error = "versão de pincel do Photoshop não reconhecida"; return false; }
    if (!ok && error) *error = "nenhum pincel com imagem encontrado no arquivo";
    return ok;
}

}  // namespace drouin
