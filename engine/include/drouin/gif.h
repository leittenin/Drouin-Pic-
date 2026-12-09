// Animated GIF writer: one global palette (median cut over every frame, so colours
// don't flicker between frames), LZW, and only the changed rectangle of each frame.
//
// Use: addPaletteSample() for every frame, buildPalette(), begin(), addFrame() for
// every frame, end(). Frames are opaque RGBA (alpha ignored), w x h, top row first.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace drouin {

class GifWriter {
public:
    ~GifWriter();
    void addPaletteSample(const uint8_t* rgba, int w, int h);
    void buildPalette();
    // loops: 0 = forever, n = repeat n times, -1 = play once (no loop extension)
    bool begin(const std::string& path, int w, int h, int loops);
    // dither: ordered (Bayer 4x4) dithering, which smooths gradients and stays put from
    // frame to frame (no shimmering), unlike error diffusion.
    bool addFrame(const uint8_t* rgba, int delayCs, bool dither = false);
    bool end();

    const std::vector<uint8_t>& palette() const { return palette_; }  // rgb triplets
    int width() const { return w_; }
    int height() const { return h_; }
    uint8_t indexOf(uint8_t r, uint8_t g, uint8_t b) const { return lut_[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)]; }
    uint8_t indexOfDithered(int x, int y, uint8_t r, uint8_t g, uint8_t b) const;

private:
    std::vector<uint32_t> hist_ = std::vector<uint32_t>(32768, 0);
    std::vector<uint8_t> palette_;  // up to 256 * 3
    std::vector<uint8_t> lut_;      // 15-bit colour -> palette index
    std::vector<uint8_t> prev_;     // previous frame's indices
    FILE* f_ = nullptr;
    int w_ = 0, h_ = 0;
    bool ok_ = false;
    void put(const void* p, size_t n);
    void u16(int v);
    void lzw(const std::vector<uint8_t>& idx, int minBits);
};

}  // namespace drouin
