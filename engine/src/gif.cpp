#include "drouin/gif.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace drouin {

GifWriter::~GifWriter() {
    if (f_) std::fclose(f_);
}

void GifWriter::addPaletteSample(const uint8_t* rgba, int w, int h) {
    const size_t n = size_t(w) * h;
    // Every pixel on small frames; a regular subsample on big ones (enough for a histogram).
    const size_t step = n > 400000 ? 3 : 1;
    for (size_t i = 0; i < n; i += step) {
        const uint8_t* p = rgba + i * 4;
        ++hist_[((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3)];
    }
}

namespace {
struct Box {
    std::vector<uint16_t> colors;  // 15-bit colours in this box
    uint64_t weight = 0;
};
inline int ch(uint16_t c, int k) { return k == 0 ? (c >> 10) & 31 : k == 1 ? (c >> 5) & 31 : c & 31; }
}  // namespace

void GifWriter::buildPalette() {
    std::vector<Box> boxes(1);
    for (int c = 0; c < 32768; ++c)
        if (hist_[c]) { boxes[0].colors.push_back(uint16_t(c)); boxes[0].weight += hist_[c]; }
    if (boxes[0].colors.empty()) { boxes[0].colors.push_back(0x7FFF); boxes[0].weight = 1; }
    // Median cut: split the box with the most (weight x range) along its widest channel.
    while (boxes.size() < 256) {
        int best = -1, bestAxis = 0;
        double bestScore = 0;
        for (int b = 0; b < int(boxes.size()); ++b) {
            if (boxes[b].colors.size() < 2) continue;
            int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
            for (uint16_t c : boxes[b].colors)
                for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], ch(c, k)); hi[k] = std::max(hi[k], ch(c, k)); }
            int axis = 0;
            for (int k = 1; k < 3; ++k) if (hi[k] - lo[k] > hi[axis] - lo[axis]) axis = k;
            const double score = double(hi[axis] - lo[axis]) * double(boxes[b].weight);
            if (score > bestScore) { bestScore = score; best = b; bestAxis = axis; }
        }
        if (best < 0) break;
        Box& bx = boxes[best];
        std::sort(bx.colors.begin(), bx.colors.end(), [&](uint16_t a, uint16_t b) { return ch(a, bestAxis) < ch(b, bestAxis); });
        uint64_t acc = 0;
        size_t cut = 0;
        for (; cut < bx.colors.size() - 1; ++cut) {
            acc += hist_[bx.colors[cut]];
            if (acc * 2 >= bx.weight) break;
        }
        Box nb;
        nb.colors.assign(bx.colors.begin() + long(cut) + 1, bx.colors.end());
        bx.colors.resize(cut + 1);
        bx.weight = 0;
        for (uint16_t c : bx.colors) bx.weight += hist_[c];
        for (uint16_t c : nb.colors) nb.weight += hist_[c];
        boxes.push_back(std::move(nb));
    }
    palette_.clear();
    for (auto& b : boxes) {
        double s[3] = {0, 0, 0}, wsum = 0;
        for (uint16_t c : b.colors) {
            const double w = double(std::max<uint32_t>(1, hist_[c]));
            for (int k = 0; k < 3; ++k) s[k] += (ch(c, k) * 8 + 4) * w;
            wsum += w;
        }
        for (int k = 0; k < 3; ++k) palette_.push_back(uint8_t(std::clamp(s[k] / wsum, 0.0, 255.0) + 0.5));
    }
    // Lookup: nearest palette entry for every 15-bit colour.
    lut_.assign(32768, 0);
    const int n = int(palette_.size() / 3);
    for (int c = 0; c < 32768; ++c) {
        const int r = ((c >> 10) & 31) * 8 + 4, g = ((c >> 5) & 31) * 8 + 4, b = (c & 31) * 8 + 4;
        int best = 0, bestD = 1 << 30;
        for (int i = 0; i < n; ++i) {
            const int dr = r - palette_[i * 3], dg = g - palette_[i * 3 + 1], db = b - palette_[i * 3 + 2];
            const int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (d < bestD) { bestD = d; best = i; }
        }
        lut_[c] = uint8_t(best);
    }
}

void GifWriter::put(const void* p, size_t n) {
    if (ok_ && std::fwrite(p, 1, n, f_) != n) ok_ = false;
}
void GifWriter::u16(int v) {
    const uint8_t b[2] = {uint8_t(v & 255), uint8_t((v >> 8) & 255)};
    put(b, 2);
}

bool GifWriter::begin(const std::string& path, int w, int h, int loops) {
    if (palette_.empty()) buildPalette();
    f_ = std::fopen(path.c_str(), "wb");
    if (!f_ || w <= 0 || h <= 0 || w > 65535 || h > 65535) return false;
    ok_ = true;
    w_ = w; h_ = h;
    put("GIF89a", 6);
    u16(w); u16(h);
    put("\xF7\x00\x00", 3);  // global table of 256 entries (size code 7), bg 0, aspect 0
    std::array<uint8_t, 768> table{};
    std::memcpy(table.data(), palette_.data(), std::min<size_t>(768, palette_.size()));
    put(table.data(), 768);
    if (loops >= 0) {
        put("\x21\xFF\x0BNETSCAPE2.0\x03\x01", 16);
        u16(loops);
        put("\x00", 1);
    }
    prev_.clear();
    return ok_;
}

uint8_t GifWriter::indexOfDithered(int x, int y, uint8_t r, uint8_t g, uint8_t b) const {
    static const int kBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    const int t = (kBayer[(y & 3) * 4 + (x & 3)] - 8) * 2;  // -16..14
    auto c = [t](int v) { return uint8_t(std::clamp(v + t, 0, 255)); };
    return indexOf(c(r), c(g), c(b));
}

bool GifWriter::addFrame(const uint8_t* rgba, int delayCs, bool dither) {
    if (!f_ || !ok_) return false;
    const size_t n = size_t(w_) * h_;
    std::vector<uint8_t> idx(n);
    if (dither) {
        for (int y = 0; y < h_; ++y)
            for (int x = 0; x < w_; ++x) {
                const size_t i = size_t(y) * w_ + x;
                idx[i] = indexOfDithered(x, y, rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]);
            }
    } else {
        for (size_t i = 0; i < n; ++i) idx[i] = indexOf(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]);
    }
    // Only the rectangle that changed since the previous frame (the rest stays).
    int x0 = 0, y0 = 0, x1 = w_ - 1, y1 = h_ - 1;
    if (prev_.size() == n) {
        x0 = w_; y0 = h_; x1 = -1; y1 = -1;
        for (int y = 0; y < h_; ++y)
            for (int x = 0; x < w_; ++x)
                if (idx[size_t(y) * w_ + x] != prev_[size_t(y) * w_ + x]) {
                    x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
        if (x1 < 0) { x0 = y0 = 0; x1 = y1 = 0; }  // identical: a 1-pixel update keeps the timing
    }
    const int rw = x1 - x0 + 1, rh = y1 - y0 + 1;
    // Graphic control: disposal 1 (leave in place), delay.
    put("\x21\xF9\x04\x04", 4);
    u16(std::clamp(delayCs, 2, 65535));
    put("\x00\x00", 2);
    put("\x2C", 1);
    u16(x0); u16(y0); u16(rw); u16(rh);
    put("\x00", 1);  // no local table, not interlaced
    std::vector<uint8_t> sub(size_t(rw) * rh);
    for (int y = 0; y < rh; ++y)
        std::memcpy(&sub[size_t(y) * rw], &idx[size_t(y0 + y) * w_ + x0], size_t(rw));
    lzw(sub, 8);
    prev_ = std::move(idx);
    return ok_;
}

// LZW with variable code width (9..12 bits), clear code when the table fills.
void GifWriter::lzw(const std::vector<uint8_t>& data, int minBits) {
    const int clear = 1 << minBits, eoi = clear + 1;
    uint8_t mb = uint8_t(minBits);
    put(&mb, 1);
    std::vector<uint8_t> block;
    block.reserve(256);
    uint32_t bitBuf = 0;
    int bitCount = 0;
    auto flushBlock = [&]() {
        if (block.empty()) return;
        const uint8_t len = uint8_t(block.size());
        put(&len, 1);
        put(block.data(), block.size());
        block.clear();
    };
    int codeBits = minBits + 1;
    auto emit = [&](int code) {
        bitBuf |= uint32_t(code) << bitCount;
        bitCount += codeBits;
        while (bitCount >= 8) {
            block.push_back(uint8_t(bitBuf & 255));
            bitBuf >>= 8;
            bitCount -= 8;
            if (block.size() == 255) flushBlock();
        }
    };
    constexpr int kHash = 5003;
    std::vector<int32_t> keys(kHash), codes(kHash);
    auto reset = [&]() { std::fill(keys.begin(), keys.end(), -1); };
    reset();
    int next = eoi + 1;
    emit(clear);
    if (!data.empty()) {
        int prefix = data[0];
        for (size_t i = 1; i < data.size(); ++i) {
            const int c = data[i];
            const int32_t key = (prefix << 8) | c;
            int hpos = int((uint32_t(c) << 4 ^ uint32_t(prefix)) % kHash);
            int found = -1;
            while (keys[hpos] != -1) {
                if (keys[hpos] == key) { found = codes[hpos]; break; }
                if (++hpos == kHash) hpos = 0;
            }
            if (found >= 0) { prefix = found; continue; }
            emit(prefix);
            if (next < 4096) {
                keys[hpos] = key;
                codes[hpos] = next++;
                // The decoder widens its codes one step later than it adds the entry.
                if (next > (1 << codeBits) && codeBits < 12) ++codeBits;
            } else {
                emit(clear);
                reset();
                next = eoi + 1;
                codeBits = minBits + 1;
            }
            prefix = c;
        }
        emit(prefix);
        // The decoder adds one more entry for this last code before reading EOI.
        if (next == (1 << codeBits) && codeBits < 12) ++codeBits;
    }
    emit(eoi);
    if (bitCount > 0) { block.push_back(uint8_t(bitBuf & 255)); if (block.size() == 255) flushBlock(); }
    flushBlock();
    put("\x00", 1);
}

bool GifWriter::end() {
    if (!f_) return false;
    put("\x3B", 1);
    const bool ok = ok_ && std::fclose(f_) == 0;
    f_ = nullptr;
    return ok;
}

}  // namespace drouin
