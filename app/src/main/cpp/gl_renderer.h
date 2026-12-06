// OpenGL ES 3.0 renderer: shows the document's tiles with the current view.
//
// Each painted tile is one 256x256 RGBA8 texture (premultiplied). Only tiles
// reported dirty by the document are re-uploaded, so a stroke costs a handful of
// small uploads per frame no matter how large the canvas is. Tiles outside the
// screen are culled. On EGL context loss the host calls onContextCreated() again
// and every tile is re-uploaded.
#pragma once

#include <GLES3/gl3.h>

#include <cstdint>
#include <unordered_map>

#include "drouin/document.h"
#include "drouin/view.h"

namespace drouin {

class GlRenderer {
public:
    void onContextCreated(Document& doc);  // (re)create GL objects
    void onResize(int w, int h);
    void draw(Document& doc, const ViewTransform& view);
    void releaseTextures();

private:
    static uint64_t texKey(uint32_t layerId, TileKey k) {
        return (uint64_t(layerId) << 40) ^ (uint64_t(uint32_t(k.tx) & 0xFFFFF) << 20) ^ (uint32_t(k.ty) & 0xFFFFF);
    }
    void sync(Document& doc);
    GLuint compile(GLenum type, const char* src);
    GLuint link(const char* vs, const char* fs);

    int width_ = 1, height_ = 1;
    GLuint texProgram_ = 0, solidProgram_ = 0;
    GLuint vao_ = 0, vbo_ = 0;
    GLuint samplerSmooth_ = 0, samplerPixel_ = 0;
    GLint uTexMatrix_ = -1, uTexOrigin_ = -1, uTexSize_ = -1, uTexUv_ = -1, uTexOpacity_ = -1, uTexSampler_ = -1;
    GLint uSolidMatrix_ = -1, uSolidOrigin_ = -1, uSolidSize_ = -1, uSolidColor_ = -1;
    std::unordered_map<uint64_t, GLuint> textures_;
};

}  // namespace drouin
