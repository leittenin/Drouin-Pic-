#include "gl_renderer.h"

#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <vector>

#define LOG_TAG "DrouinRenderer"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace drouin {
namespace {

const char* kQuadVs = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform mat3 uMatrix;
uniform vec2 uOrigin;
uniform vec2 uSize;
uniform vec2 uUv;
out vec2 vUv;
void main() {
    vec2 canvasPos = uOrigin + aPos * uSize;
    vec3 ndc = uMatrix * vec3(canvasPos, 1.0);
    gl_Position = vec4(ndc.xy, 0.0, 1.0);
    vUv = aPos * uUv;
})";

const char* kTexFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
uniform float uOpacity;
out vec4 fragColor;
void main() {
    fragColor = texture(uTex, vUv) * uOpacity;  // premultiplied
})";

const char* kSolidFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform vec4 uColor;
out vec4 fragColor;
void main() { fragColor = uColor; })";

}  // namespace

GLuint GlRenderer::compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        LOGE("shader: %s", log);
    }
    return s;
}

GLuint GlRenderer::link(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        LOGE("program: %s", log);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

void GlRenderer::onContextCreated(Document& doc) {
    // Old GL names died with the previous context; just forget them.
    textures_.clear();
    needsMips_.clear();

    texProgram_ = link(kQuadVs, kTexFs);
    uTexMatrix_ = glGetUniformLocation(texProgram_, "uMatrix");
    uTexOrigin_ = glGetUniformLocation(texProgram_, "uOrigin");
    uTexSize_ = glGetUniformLocation(texProgram_, "uSize");
    uTexUv_ = glGetUniformLocation(texProgram_, "uUv");
    uTexOpacity_ = glGetUniformLocation(texProgram_, "uOpacity");
    uTexSampler_ = glGetUniformLocation(texProgram_, "uTex");

    solidProgram_ = link(kQuadVs, kSolidFs);
    uSolidMatrix_ = glGetUniformLocation(solidProgram_, "uMatrix");
    uSolidOrigin_ = glGetUniformLocation(solidProgram_, "uOrigin");
    uSolidSize_ = glGetUniformLocation(solidProgram_, "uSize");
    uSolidColor_ = glGetUniformLocation(solidProgram_, "uColor");

    const float quad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);

    glGenSamplers(1, &samplerSmooth_);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenSamplers(1, &samplerPixel_);
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);  // crisp pixels when zoomed in
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    doc.markAllDirty();
}

void GlRenderer::onResize(int w, int h) {
    width_ = std::max(1, w);
    height_ = std::max(1, h);
    glViewport(0, 0, width_, height_);
}

void GlRenderer::releaseTextures() {
    for (auto& kv : textures_) glDeleteTextures(1, &kv.second);
    textures_.clear();
    needsMips_.clear();
}

int GlRenderer::sync(Document& doc, bool mipsNow) {
    int uploads = 0;
    for (const DirtyTile& d : doc.takeDirtyTiles()) {
        const uint64_t key = texKey(d.layerId, d.key);
        Layer* layer = doc.layerById(d.layerId);
        TilePtr tile = layer ? layer->tile(d.key) : nullptr;
        auto it = textures_.find(key);
        if (!tile) {
            if (it != textures_.end()) {
                needsMips_.erase(it->second);
                glDeleteTextures(1, &it->second);
                textures_.erase(it);
            }
            continue;
        }
        GLuint tex;
        TileRect r = d.rect;
        if (it == textures_.end()) {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            const int levels = 1 + int(std::log2(float(kTileSize)));
            glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, kTileSize, kTileSize);
            textures_.emplace(key, tex);
            r = TileRect::full();  // new texture: everything
        } else {
            tex = it->second;
            glBindTexture(GL_TEXTURE_2D, tex);
        }
        if (r.empty()) continue;
        // Upload only the changed rectangle, reading it straight out of the tile.
        glPixelStorei(GL_UNPACK_ROW_LENGTH, kTileSize);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, r.x0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, r.y0);
        glTexSubImage2D(GL_TEXTURE_2D, 0, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0, GL_RGBA, GL_UNSIGNED_BYTE,
                        tile->px.data());
        ++uploads;
        needsMips_.insert(tex);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    if (mipsNow && !needsMips_.empty()) {
        for (GLuint tex : needsMips_) {
            glBindTexture(GL_TEXTURE_2D, tex);
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        needsMips_.clear();
    }
    return uploads;
}

void GlRenderer::drawLayerTiles(uint32_t layerId, float opacity, const Document& doc, int tx0, int ty0,
                                int tx1, int ty1) {
    glUniform1f(uTexOpacity_, opacity);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            auto it = textures_.find(texKey(layerId, {tx, ty}));
            if (it == textures_.end()) continue;
            // Tiles on the right/bottom edge are cut at the canvas border.
            const float w = float(std::min(kTileSize, doc.width() - tx * kTileSize));
            const float h = float(std::min(kTileSize, doc.height() - ty * kTileSize));
            glBindTexture(GL_TEXTURE_2D, it->second);
            glUniform2f(uTexOrigin_, float(tx * kTileSize), float(ty * kTileSize));
            glUniform2f(uTexSize_, w, h);
            glUniform2f(uTexUv_, w / kTileSize, h / kTileSize);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
}

int GlRenderer::draw(Document& doc, const ViewTransform& view) {
    // Below 100% the GPU samples mip levels, so they must be fresh; above, they can
    // wait until the stroke is over.
    const int uploads = sync(doc, view.zoom() < 0.999f || !doc.strokeActive());

    glClearColor(0.105f, 0.11f, 0.125f, 1.0f);  // workspace
    glClear(GL_COLOR_BUFFER_BIT);

    float m[9];
    view.toNdcMatrix(float(width_), float(height_), m);
    glBindVertexArray(vao_);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    // Canvas paper.
    const Color& bg = doc.background();
    glUseProgram(solidProgram_);
    glUniformMatrix3fv(uSolidMatrix_, 1, GL_FALSE, m);
    glUniform2f(uSolidOrigin_, 0, 0);
    glUniform2f(uSolidSize_, float(doc.width()), float(doc.height()));
    glUniform4f(uSolidColor_, bg.r * bg.a, bg.g * bg.a, bg.b * bg.a, bg.a);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // Visible canvas region (axis-aligned box of the 4 screen corners in canvas space).
    const Vec2 corners[4] = {view.screenToCanvas({0, 0}), view.screenToCanvas({float(width_), 0}),
                             view.screenToCanvas({0, float(height_)}),
                             view.screenToCanvas({float(width_), float(height_)})};
    float minX = corners[0].x, maxX = minX, minY = corners[0].y, maxY = minY;
    for (auto& c : corners) {
        minX = std::min(minX, c.x); maxX = std::max(maxX, c.x);
        minY = std::min(minY, c.y); maxY = std::max(maxY, c.y);
    }
    const int tx0 = std::max(0, int(std::floor(minX / kTileSize)));
    const int ty0 = std::max(0, int(std::floor(minY / kTileSize)));
    const int tx1 = std::min(doc.tilesX() - 1, int(std::floor(maxX / kTileSize)));
    const int ty1 = std::min(doc.tilesY() - 1, int(std::floor(maxY / kTileSize)));

    glUseProgram(texProgram_);
    glUniformMatrix3fv(uTexMatrix_, 1, GL_FALSE, m);
    glUniform1i(uTexSampler_, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, view.zoom() >= 2.0f ? samplerPixel_ : samplerSmooth_);

    const uint32_t overlayAbove = doc.overlayTargetLayer();
    for (auto& layerPtr : doc.layers()) {
        const Layer& layer = *layerPtr;
        if (!layer.visible() || layer.opacity() <= 0) continue;
        drawLayerTiles(layer.id(), layer.opacity(), doc, tx0, ty0, tx1, ty1);
        if (layer.id() == overlayAbove) drawLayerTiles(kOverlayLayerId, layer.opacity(), doc, tx0, ty0, tx1, ty1);
    }
    glBindSampler(0, 0);
    glBindVertexArray(0);
    return uploads;
}

}  // namespace drouin
