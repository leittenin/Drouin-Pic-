#include "drouin/fileio.h"

#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace drouin {
namespace {

const uint8_t kSignature[8] = {'D', 'P', 'I', 'C', '\r', '\n', 0x1a, '\n'};

struct Writer {
    std::vector<uint8_t> buf;
    void u8(uint8_t v) { buf.push_back(v); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) buf.push_back(uint8_t(v >> (8 * i))); }
    void i32(int32_t v) { u32(uint32_t(v)); }
    void f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); }
    void bytes(const void* p, size_t n) { auto* b = (const uint8_t*)p; buf.insert(buf.end(), b, b + n); }
};

struct Reader {
    const uint8_t* p; size_t n; size_t pos = 0; bool ok = true;
    bool need(size_t k) { if (pos + k > n) ok = false; return ok; }
    uint8_t u8() { if (!need(1)) return 0; return p[pos++]; }
    uint32_t u32() { if (!need(4)) return 0; uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(p[pos + i]) << (8 * i); pos += 4; return v; }
    int32_t i32() { return int32_t(u32()); }
    float f32() { uint32_t v = u32(); float f; std::memcpy(&f, &v, 4); return f; }
};

bool writeChunk(FILE* f, const char type[4], const std::vector<uint8_t>& payload) {
    Writer h;
    h.bytes(type, 4);
    h.u32(uint32_t(payload.size()));
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef*)type, 4);
    if (!payload.empty()) crc = crc32(crc, payload.data(), uInt(payload.size()));
    Writer t;
    t.u32(uint32_t(crc));
    // header is type(4)+len(4); write type, len, payload, crc
    return fwrite(h.buf.data(), 1, h.buf.size(), f) == h.buf.size() &&
           (payload.empty() || fwrite(payload.data(), 1, payload.size(), f) == payload.size()) &&
           fwrite(t.buf.data(), 1, 4, f) == 4;
}

void setErr(std::string* e, const std::string& m) { if (e) *e = m; }

}  // namespace

bool saveDocument(const DocumentSnapshot& s, const std::string& path, std::string* error) {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) { setErr(error, "não foi possível criar " + tmp); return false; }
    bool ok = fwrite(kSignature, 1, 8, f) == 8;

    Writer head;
    head.i32(s.width); head.i32(s.height);
    head.f32(s.background.r); head.f32(s.background.g); head.f32(s.background.b); head.f32(s.background.a);
    head.u32(s.activeLayerId); head.u32(kFormatVersion);
    ok = ok && writeChunk(f, "HEAD", head.buf);

    std::vector<uint8_t> comp(compressBound(kTileBytes));
    for (auto& l : s.layers) {
        Writer lw;
        lw.u32(l.id); lw.f32(l.opacity); lw.u8(l.visible ? 1 : 0);
        lw.u32(uint32_t(l.name.size())); lw.bytes(l.name.data(), l.name.size());
        lw.u8(uint8_t(l.blend)); lw.u8(l.alphaLock ? 1 : 0); lw.u8(l.clipped ? 1 : 0); lw.u8(l.hasMask ? 1 : 0);
        lw.u8(l.isGroup ? 1 : 0); lw.u8(l.collapsed ? 1 : 0); lw.u32(l.parent);
        ok = ok && writeChunk(f, "LAYR", lw.buf);
        for (int pass = 0; pass < 2 && ok; ++pass) {
            const auto& tiles = pass == 0 ? l.tiles : l.mask;
            if (pass == 1 && !l.hasMask) break;
            for (auto& kv : tiles) {
                if (!ok) break;
                if (!kv.second) continue;
                uLongf clen = uLongf(comp.size());
                if (compress2(comp.data(), &clen, kv.second->px.data(), kTileBytes, 3) != Z_OK) {
                    ok = false; break;
                }
                Writer tw;
                tw.u32(l.id); tw.i32(kv.first.tx); tw.i32(kv.first.ty);
                tw.bytes(comp.data(), clen);
                ok = writeChunk(f, pass == 0 ? "TILE" : "MASK", tw.buf);
            }
        }
    }
    if (s.audio && !s.audio->empty()) ok = ok && writeChunk(f, "AUDI", *s.audio);
    if (!s.meta.empty())
        ok = ok && writeChunk(f, "META", std::vector<uint8_t>(s.meta.begin(), s.meta.end()));
    ok = ok && writeChunk(f, "IEND", {});
    ok = (std::fflush(f) == 0) && ok;
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) { std::remove(tmp.c_str()); setErr(error, "falha ao gravar o arquivo"); return false; }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        setErr(error, "falha ao substituir o arquivo");
        return false;
    }
    return true;
}

std::unique_ptr<Document> loadDocument(const std::string& path, std::string* error) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { setErr(error, "arquivo não encontrado"); return nullptr; }
    std::vector<uint8_t> data;
    uint8_t chunk[65536];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) data.insert(data.end(), chunk, chunk + n);
    std::fclose(f);

    if (data.size() < 8 || std::memcmp(data.data(), kSignature, 8) != 0) {
        setErr(error, "não é um arquivo Drouin Pic");
        return nullptr;
    }
    DocumentSnapshot snap;
    bool haveHead = false, haveEnd = false;
    size_t pos = 8;
    while (pos + 12 <= data.size()) {
        const char* type = (const char*)&data[pos];
        Reader lr{&data[pos + 4], 4};
        const uint32_t len = lr.u32();
        if (pos + 8 + size_t(len) + 4 > data.size()) { setErr(error, "arquivo truncado"); return nullptr; }
        const uint8_t* payload = &data[pos + 8];
        Reader cr{payload + len, 4};
        uLong crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, (const Bytef*)type, 4);
        if (len) crc = crc32(crc, payload, len);
        if (uint32_t(crc) != cr.u32()) { setErr(error, "arquivo corrompido (CRC)"); return nullptr; }
        Reader r{payload, len};

        if (!std::memcmp(type, "HEAD", 4)) {
            snap.width = r.i32(); snap.height = r.i32();
            snap.background = {r.f32(), r.f32(), r.f32(), r.f32()};
            snap.activeLayerId = r.u32();
            const uint32_t ver = r.u32();
            if (!r.ok || snap.width <= 0 || snap.height <= 0 || snap.width > 32768 || snap.height > 32768) {
                setErr(error, "cabeçalho inválido"); return nullptr;
            }
            if (ver > kFormatVersion) { setErr(error, "arquivo criado por versão mais nova do app"); return nullptr; }
            haveHead = true;
        } else if (!std::memcmp(type, "LAYR", 4)) {
            DocumentSnapshot::LayerData ld;
            ld.id = r.u32(); ld.opacity = r.f32(); ld.visible = r.u8() != 0;
            const uint32_t nl = r.u32();
            if (!r.need(nl)) { setErr(error, "camada inválida"); return nullptr; }
            ld.name.assign((const char*)payload + r.pos, nl);
            r.pos += nl;
            if (r.pos + 4 <= len) {  // version 2 properties
                const uint8_t bm = r.u8();
                ld.blend = bm < kBlendModeCount ? BlendMode(bm) : BlendMode::Normal;
                ld.alphaLock = r.u8() != 0;
                ld.clipped = r.u8() != 0;
                ld.hasMask = r.u8() != 0;
            }
            if (r.pos + 6 <= len) {  // version 3: groups
                ld.isGroup = r.u8() != 0;
                ld.collapsed = r.u8() != 0;
                ld.parent = r.u32();
            }
            snap.layers.push_back(std::move(ld));
        } else if (!std::memcmp(type, "TILE", 4) || !std::memcmp(type, "MASK", 4)) {
            const bool isMask = type[0] == 'M';
            const uint32_t lid = r.u32();
            TileKey k{r.i32(), r.i32()};
            if (!r.ok) { setErr(error, "bloco inválido"); return nullptr; }
            auto tile = std::make_shared<Tile>();
            uLongf outLen = kTileBytes;
            if (uncompress(tile->px.data(), &outLen, payload + r.pos, uLong(len - r.pos)) != Z_OK ||
                outLen != uLongf(kTileBytes)) {
                setErr(error, "bloco corrompido"); return nullptr;
            }
            for (auto& ld : snap.layers)
                if (ld.id == lid) { (isMask ? ld.mask : ld.tiles).emplace_back(k, std::move(tile)); break; }
        } else if (!std::memcmp(type, "AUDI", 4)) {
            snap.audio = std::make_shared<const std::vector<uint8_t>>(payload, payload + len);
        } else if (!std::memcmp(type, "META", 4)) {
            snap.meta.assign((const char*)payload, len);
        } else if (!std::memcmp(type, "IEND", 4)) {
            haveEnd = true;
            break;
        }
        // unknown chunk types are skipped
        pos += 8 + size_t(len) + 4;
    }
    if (!haveHead || !haveEnd) { setErr(error, "arquivo incompleto"); return nullptr; }
    return Document::fromSnapshot(snap);
}

}  // namespace drouin
