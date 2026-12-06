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

// colour * opacity * mask * (clip base alpha * base mask), all premultiplied
const char* kTexFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uColor;
uniform sampler2D uMask;
uniform sampler2D uBase;
uniform sampler2D uBaseMask;
uniform float uOpacity;
uniform float uUseBase;
out vec4 fragColor;
void main() {
    float k = uOpacity * texture(uMask, vUv).a;
    if (uUseBase > 0.5) k *= texture(uBase, vUv).a * texture(uBaseMask, vUv).a;
    fragColor = texture(uColor, vUv) * k;
})";

const char* kSolidFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform vec4 uColor;
out vec4 fragColor;
void main() { fragColor = uColor; })";

// Selection outline: "marching ants", black/white dashes measured in screen pixels.
const char* kLineVs = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in float aLen;
uniform mat3 uMatrix;
uniform float uZoom;
out float vLen;
void main() {
    vec3 ndc = uMatrix * vec3(aPos, 1.0);
    gl_Position = vec4(ndc.xy, 0.0, 1.0);
    vLen = aLen * uZoom;
})";

const char* kLineFs = R"(#version 300 es
precision mediump float;
in float vLen;
uniform float uTime;
out vec4 fragColor;
void main() {
    float d = mod(vLen - uTime * 0.03, 10.0);
    fragColor = d < 5.0 ? vec4(0.0, 0.0, 0.0, 1.0) : vec4(1.0, 1.0, 1.0, 1.0);
})";

void mul3(const float a[9], const float b[9], float out[9]) {  // column-major a*b
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r)
            out[c * 3 + r] = a[0 * 3 + r] * b[c * 3 + 0] + a[1 * 3 + r] * b[c * 3 + 1] + a[2 * 3 + r] * b[c * 3 + 2];
}

void affineToMat3(const Affine& t, float m[9]) {
    m[0] = t.a; m[1] = t.b; m[2] = 0;
    m[3] = t.c; m[4] = t.d; m[5] = 0;
    m[6] = t.tx; m[7] = t.ty; m[8] = 1;
}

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
    outlineVersion_ = 0;
    structureVersion_ = 0;

    texProgram_ = link(kQuadVs, kTexFs);
    uTexMatrix_ = glGetUniformLocation(texProgram_, "uMatrix");
    uTexOrigin_ = glGetUniformLocation(texProgram_, "uOrigin");
    uTexSize_ = glGetUniformLocation(texProgram_, "uSize");
    uTexUv_ = glGetUniformLocation(texProgram_, "uUv");
    uTexOpacity_ = glGetUniformLocation(texProgram_, "uOpacity");
    uTexColor_ = glGetUniformLocation(texProgram_, "uColor");
    uTexMask_ = glGetUniformLocation(texProgram_, "uMask");
    uTexBase_ = glGetUniformLocation(texProgram_, "uBase");
    uTexBaseMask_ = glGetUniformLocation(texProgram_, "uBaseMask");
    uTexUseBase_ = glGetUniformLocation(texProgram_, "uUseBase");

    solidProgram_ = link(kQuadVs, kSolidFs);
    uSolidMatrix_ = glGetUniformLocation(solidProgram_, "uMatrix");
    uSolidOrigin_ = glGetUniformLocation(solidProgram_, "uOrigin");
    uSolidSize_ = glGetUniformLocation(solidProgram_, "uSize");
    uSolidColor_ = glGetUniformLocation(solidProgram_, "uColor");

    lineProgram_ = link(kLineVs, kLineFs);
    uLineMatrix_ = glGetUniformLocation(lineProgram_, "uMatrix");
    uLineZoom_ = glGetUniformLocation(lineProgram_, "uZoom");
    uLineTime_ = glGetUniformLocation(lineProgram_, "uTime");

    const float quad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &lineVao_);
    glGenBuffers(1, &lineVbo_);
    glBindVertexArray(lineVao_);
    glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 3 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);
    lineVertexCount_ = 0;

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

    // 1x1 white: stands in for a missing mask tile (fully visible).
    const uint8_t white[4] = {255, 255, 255, 255};
    glGenTextures(1, &whiteTex_);
    glBindTexture(GL_TEXTURE_2D, whiteTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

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

// Drops textures of layers (or masks) that no longer exist.
void GlRenderer::purge(const Document& doc) {
    for (auto it = textures_.begin(); it != textures_.end();) {
        const uint32_t id = it->first.layer;
        bool keep = id == kOverlayLayerId || id == kFloatingLayerId;
        if (!keep) {
            const Layer* l = doc.layerById(id);
            keep = l && (it->first.ch == Channel::Color || l->hasMask()) &&
                   l->tile({it->first.tx, it->first.ty}, it->first.ch) != nullptr;
        }
        if (!keep) {
            needsMips_.erase(it->second);
            glDeleteTextures(1, &it->second);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

int GlRenderer::sync(Document& doc, bool mipsNow) {
    if (doc.structureVersion() != structureVersion_) {
        structureVersion_ = doc.structureVersion();
        purge(doc);
    }
    int uploads = 0;
    for (const DirtyTile& d : doc.takeDirtyTiles()) {
        const TexKey key{d.layerId, d.channel, d.key.tx, d.key.ty};
        const Layer* layer = doc.layerById(d.layerId);
        TilePtr tile = layer ? layer->tile(d.key, d.channel) : nullptr;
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

void GlRenderer::setBlend(BlendMode mode) {
    glBlendEquation(GL_FUNC_ADD);
    switch (mode) {
        case BlendMode::Normal: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        case BlendMode::Multiply: glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA); break;
        case BlendMode::Screen: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR); break;
        case BlendMode::Add: glBlendFunc(GL_ONE, GL_ONE); break;
        case BlendMode::Lighten: glBlendFunc(GL_ONE, GL_ONE); glBlendEquation(GL_MAX); break;
    }
}

static void bindUnit(int unit, GLuint tex) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, tex);
}

void GlRenderer::drawLayer(const Document& doc, int index, int tx0, int ty0, int tx1, int ty1) {
    const auto& layers = doc.layers();
    const Layer& layer = *layers[index];
    const Layer* base = nullptr;
    if (layer.clipped()) {
        for (int j = index - 1; j >= 0; --j)
            if (!layers[j]->clipped()) { base = layers[j].get(); break; }
        if (!base || !base->visible()) return;  // nothing to clip to: hidden
    }
    setBlend(layer.blend());
    glUniform1f(uTexOpacity_, layer.opacity());
    glUniform1f(uTexUseBase_, base ? 1.0f : 0.0f);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const GLuint color = texture(layer.id(), Channel::Color, tx, ty);
            if (!color) continue;
            GLuint mask = layer.hasMask() ? texture(layer.id(), Channel::Mask, tx, ty) : 0;
            GLuint baseTex = 0, baseMask = 0;
            if (base) {
                baseTex = texture(base->id(), Channel::Color, tx, ty);
                if (!baseTex) continue;  // base is empty here: clipped content invisible
                baseMask = base->hasMask() ? texture(base->id(), Channel::Mask, tx, ty) : 0;
            }
            bindUnit(0, color);
            bindUnit(1, mask ? mask : whiteTex_);
            bindUnit(2, baseTex ? baseTex : whiteTex_);
            bindUnit(3, baseMask ? baseMask : whiteTex_);
            const float w = float(std::min(kTileSize, doc.width() - tx * kTileSize));
            const float h = float(std::min(kTileSize, doc.height() - ty * kTileSize));
            glUniform2f(uTexOrigin_, float(tx * kTileSize), float(ty * kTileSize));
            glUniform2f(uTexSize_, w, h);
            glUniform2f(uTexUv_, w / kTileSize, h / kTileSize);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
}

// Pseudo layers (prediction, floating): colour only, normal blend.
void GlRenderer::drawPlain(uint32_t layerId, float opacity, const Document& doc, int tx0, int ty0, int tx1, int ty1) {
    setBlend(BlendMode::Normal);
    glUniform1f(uTexOpacity_, opacity);
    glUniform1f(uTexUseBase_, 0.0f);
    bindUnit(1, whiteTex_);
    bindUnit(2, whiteTex_);
    bindUnit(3, whiteTex_);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const GLuint color = texture(layerId, Channel::Color, tx, ty);
            if (!color) continue;
            bindUnit(0, color);
            const float w = float(std::min(kTileSize, doc.width() - tx * kTileSize));
            const float h = float(std::min(kTileSize, doc.height() - ty * kTileSize));
            glUniform2f(uTexOrigin_, float(tx * kTileSize), float(ty * kTileSize));
            glUniform2f(uTexSize_, w, h);
            glUniform2f(uTexUv_, w / kTileSize, h / kTileSize);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
}

void GlRenderer::rebuildOutline(const Document& doc) {
    outlineVersion_ = doc.selectionVersion();
    std::vector<float> v;
    const Selection& s = doc.selection();
    if (s.active) {
        for (auto& poly : s.outline) {
            float len = 0;
            for (size_t i = 0; i < poly.size(); ++i) {
                const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
                const float seg = (b - a).length();
                v.insert(v.end(), {a.x, a.y, len, b.x, b.y, len + seg});
                len += seg;
            }
        }
    }
    lineVertexCount_ = GLsizei(v.size() / 3);
    glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.empty() ? nullptr : v.data(), GL_DYNAMIC_DRAW);
}

int GlRenderer::draw(Document& doc, const ViewTransform& view, double timeMs) {
    // Below 100% the GPU samples mip levels, so they must be fresh; above, they can
    // wait until the stroke is over.
    const int uploads = sync(doc, view.zoom() < 0.999f || !doc.strokeActive());
    if (doc.selectionVersion() != outlineVersion_) rebuildOutline(doc);

    glClearColor(0.105f, 0.11f, 0.125f, 1.0f);  // workspace
    glClear(GL_COLOR_BUFFER_BIT);

    float m[9];
    view.toNdcMatrix(float(width_), float(height_), m);
    glBindVertexArray(vao_);
    glEnable(GL_BLEND);
    setBlend(BlendMode::Normal);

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
    glUniform1i(uTexColor_, 0);
    glUniform1i(uTexMask_, 1);
    glUniform1i(uTexBase_, 2);
    glUniform1i(uTexBaseMask_, 3);
    const GLuint sampler = view.zoom() >= 2.0f ? samplerPixel_ : samplerSmooth_;
    for (int u = 0; u < 4; ++u) glBindSampler(u, sampler);

    // Matrix for the floating content: view * transform.
    float fm[9];
    float tm[9];
    affineToMat3(doc.transform(), tm);
    mul3(m, tm, fm);

    const uint32_t overlayAbove = doc.overlayTargetLayer();
    const uint32_t floatingAbove = doc.floatingAboveLayer();
    for (int i = 0; i < int(doc.layers().size()); ++i) {
        const Layer& layer = *doc.layers()[i];
        if (layer.visible() && layer.opacity() > 0) drawLayer(doc, i, tx0, ty0, tx1, ty1);
        if (layer.id() == overlayAbove && layer.visible())
            drawPlain(kOverlayLayerId, layer.opacity(), doc, tx0, ty0, tx1, ty1);
        if (layer.id() == floatingAbove) {
            // Transformed content may come from anywhere on the canvas: no culling.
            glUniformMatrix3fv(uTexMatrix_, 1, GL_FALSE, fm);
            drawPlain(kFloatingLayerId, layer.visible() ? layer.opacity() : 0.4f, doc, 0, 0, doc.tilesX() - 1,
                      doc.tilesY() - 1);
            glUniformMatrix3fv(uTexMatrix_, 1, GL_FALSE, m);
        }
    }
    for (int u = 0; u < 4; ++u) glBindSampler(u, 0);
    glActiveTexture(GL_TEXTURE0);
    setBlend(BlendMode::Normal);

    // Selection outline (follows the transform while transforming).
    if (lineVertexCount_ > 0) {
        glUseProgram(lineProgram_);
        glUniformMatrix3fv(uLineMatrix_, 1, GL_FALSE, doc.transformActive() ? fm : m);
        glUniform1f(uLineZoom_, view.zoom());
        glUniform1f(uLineTime_, float(std::fmod(timeMs, 100000.0)));
        glBindVertexArray(lineVao_);
        glDrawArrays(GL_LINES, 0, lineVertexCount_);
    }
    glBindVertexArray(0);
    return uploads;
}

}  // namespace drouin
