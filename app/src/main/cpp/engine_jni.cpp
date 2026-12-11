// JNI bridge between Kotlin (com.drouin.pic.engine.NativeEngine) and the engine.
//
// Threading model (the core of stroke latency):
// - The UI thread only *records* input: stroke commands go into a small queue
//   guarded by `queueMutex` (microseconds), then the view asks for a frame.
// - The GL thread, right before drawing each frame, drains the queue and paints
//   the dabs, updates the prediction, uploads changed rectangles and draws. Input
//   that arrived just before a frame is therefore always in that frame, and the UI
//   thread never waits for painting.
// - Operations that need an up-to-date document (undo, redo, save, state) take
//   `docMutex` and drain the queue themselves first, so order is preserved.
// Lock order is always docMutex -> queueMutex.
#include <jni.h>
#include <android/log.h>

#include <cmath>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "drouin/document.h"
#include "drouin/fileio.h"
#include "drouin/preview.h"
#include "drouin/export.h"
#include "drouin/view.h"
#include "drouin/gif.h"
#include "drouin/shapefit.h"
#include "drouin/abr.h"
#include "gl_renderer.h"

#define LOG_TAG "DrouinEngine"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

using namespace drouin;

namespace {

double monotonicMs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);  // same clock as SystemClock.uptimeMillis()
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

struct Command {
    enum Type { Begin, Add, End, Cancel } type;
    BrushParams brush;   // Begin
    InputSample sample;  // Add
};

struct Stats {
    double windowStart = 0;
    double lastFrame = 0;
    int framesInWindow = 0;
    float fps = 0;
    float frameMs = 0;    // CPU time per frame (paint + upload + draw), smoothed
    float paintMs = 0;    // time spent painting dabs, smoothed
    float uploads = 0;    // texture uploads per frame, smoothed
    float latencyMs = 0;  // input event time -> frame submitted, smoothed
};

struct EngineContext {
    std::mutex docMutex;
    std::unique_ptr<Document> doc;
    GlRenderer renderer;
    Stats stats;

    std::mutex queueMutex;  // guards everything below
    std::vector<Command> queue;
    ViewTransform view;
    BrushParams brush;
    int screenW = 0, screenH = 0;
    bool viewFitted = false;
    bool predictionOn = true;
    float predictionMs = 16.0f;
    double strokeStartUptime = 0;
    double lastSampleUptime = 0;  // absolute time of the newest queued sample

    // Executes queued commands. Caller holds docMutex.
    void drainLocked(bool* paintedOut = nullptr) {
        std::vector<Command> local;
        bool predict;
        float horizon;
        {
            std::lock_guard<std::mutex> q(queueMutex);
            local.swap(queue);
            predict = predictionOn;
            horizon = predictionMs;
        }
        bool added = false;
        for (const Command& c : local) {
            switch (c.type) {
                case Command::Begin: doc->beginStroke(c.brush); break;
                case Command::Add: doc->strokeInput(c.sample); added = true; break;
                case Command::End: doc->endStroke(); break;
                case Command::Cancel: doc->cancelStroke(); break;
            }
        }
        if (added && doc->strokeActive()) doc->updatePrediction(predict ? horizon : 0.0f);
        if (paintedOut) *paintedOut = !local.empty();
    }
};

EngineContext* ctx(jlong h) { return reinterpret_cast<EngineContext*>(h); }

std::string str(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out(c);
    env->ReleaseStringUTFChars(s, c);
    return out;
}

std::string utf8(JNIEnv* env, jbyteArray b) {
    const jsize n = env->GetArrayLength(b);
    std::string out(size_t(n), '\0');
    env->GetByteArrayRegion(b, 0, n, reinterpret_cast<jbyte*>(out.data()));
    return out;
}

EngineContext* makeContext(std::unique_ptr<Document> doc) {
    auto* c = new EngineContext();
    c->view.setCanvasSize(float(doc->width()), float(doc->height()));
    c->doc = std::move(doc);
    return c;
}

void smooth(float& v, float sample) { v += (sample - v) * 0.1f; }

}  // namespace

namespace {
std::string jsonEscape(const std::string& in) {
    std::string out;
    for (char ch : in) {
        if (ch == '"' || ch == '\\') { out += '\\'; out += ch; }
        else if (uint8_t(ch) < 0x20) out += ' ';
        else out += ch;
    }
    return out;
}
}  // namespace

namespace {
Affine viewAffine(const ViewTransform& v) {  // canvas -> screen as an affine map
    Affine a;
    const Vec2 o = v.canvasToScreen({0, 0}), ex = v.canvasToScreen({1, 0}), ey = v.canvasToScreen({0, 1});
    a.a = ex.x - o.x; a.b = ex.y - o.y;
    a.c = ey.x - o.x; a.d = ey.y - o.y;
    a.tx = o.x; a.ty = o.y;
    return a;
}
}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeCreate(JNIEnv*, jobject, jint w, jint h) {
    return reinterpret_cast<jlong>(makeContext(std::make_unique<Document>(w, h)));
}

JNIEXPORT jlong JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeLoad(JNIEnv* env, jobject, jstring path) {
    std::string err;
    auto doc = loadDocument(str(env, path), &err);
    if (!doc) {
        LOGI("load failed: %s", err.c_str());
        return 0;
    }
    return reinterpret_cast<jlong>(makeContext(std::move(doc)));
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeDestroy(JNIEnv*, jobject, jlong h) {
    delete ctx(h);  // GL objects die with the GL context; nothing to release here
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSurfaceCreated(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->renderer.onContextCreated(*c->doc);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSurfaceChanged(JNIEnv*, jobject, jlong h, jint w, jint hh) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->renderer.onResize(w, hh);
    std::lock_guard<std::mutex> q(c->queueMutex);
    if (!c->viewFitted) {
        c->view.fit(float(w), float(hh));
        c->viewFitted = true;
    } else if (w != c->screenW || hh != c->screenH) {
        // Rotation / window resize: keep whatever was at the centre at the centre.
        c->view.applyGesture({c->screenW * 0.5f, c->screenH * 0.5f}, {w * 0.5f, hh * 0.5f}, 1.0f, 0.0f);
        c->view.endGesture();
    }
    c->screenW = w;
    c->screenH = hh;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeDrawFrame(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    const double t0 = monotonicMs();
    bool painted = false;
    c->drainLocked(&painted);
    const double t1 = monotonicMs();

    ViewTransform view;
    double lastSample;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        view = c->view;
        lastSample = c->lastSampleUptime;
    }
    // Pen held still: a prediction made from old motion would sit ahead of the pen.
    if (c->doc->overlayTargetLayer() != 0 && t1 - lastSample > 30.0) c->doc->clearPrediction();

    const int uploads = c->renderer.draw(*c->doc, view, t1);
    const double t2 = monotonicMs();

    Stats& s = c->stats;
    if (painted) smooth(s.paintMs, float(t1 - t0));
    smooth(s.frameMs, float(t2 - t0));
    smooth(s.uploads, float(uploads));
    if (painted && c->doc->strokeActive() && lastSample > 0) smooth(s.latencyMs, float(t2 - lastSample));
    // Idle gaps (nothing to draw) would drag the average down: restart the window.
    if (s.windowStart == 0 || t2 - s.lastFrame > 250.0) { s.windowStart = t2; s.framesInWindow = 0; }
    s.lastFrame = t2;
    ++s.framesInWindow;
    if (t2 - s.windowStart >= 1000.0) {
        s.fps = float(s.framesInWindow * 1000.0 / (t2 - s.windowStart));
        s.framesInWindow = 0;
        s.windowStart = t2;
    }
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrush(
        JNIEnv*, jobject, jlong h, jfloat size, jfloat opacity, jfloat flow, jfloat hardness,
        jfloat spacing, jfloat stabilization, jfloat pressureSize, jfloat pressureOpacity,
        jfloat angle, jfloat roundness, jfloat tiltRoundness, jfloat velocitySize,
        jfloat r, jfloat g, jfloat b, jboolean erase) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    BrushParams& p = c->brush;
    p.size = size;
    p.opacity = opacity;
    p.flow = flow;
    p.hardness = hardness;
    p.spacing = spacing;
    p.stabilization = stabilization;
    p.pressureSize = pressureSize;
    p.pressureOpacity = pressureOpacity;
    p.angle = angle;
    p.roundness = roundness;
    p.tiltRoundness = tiltRoundness;
    p.velocitySize = velocitySize;
    p.color = {r, g, b, 1};
    p.tool = erase ? BlendTool::Erase : BlendTool::Paint;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrushTexture(JNIEnv*, jobject, jlong h, jfloat grain,
                                                               jfloat grainScale, jfloat scatter, jfloat sizeJitter,
                                                               jfloat opacityJitter, jfloat angleJitter, jint dabsPerStep) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    BrushParams& p = c->brush;
    p.grain = grain;
    p.grainScale = grainScale;
    p.scatter = scatter;
    p.sizeJitter = sizeJitter;
    p.opacityJitter = opacityJitter;
    p.angleJitter = angleJitter;
    p.dabsPerStep = dabsPerStep;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeBegin(JNIEnv*, jobject, jlong h, jlong startUptimeMs) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    Command cmd{Command::Begin, c->brush, {}};
    c->queue.push_back(cmd);
    c->strokeStartUptime = double(startUptimeMs);
}

// samples: [screenX, screenY, pressure, tilt, orientation, timeMsSinceStrokeStart] * count
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeAdd(JNIEnv* env, jobject, jlong h,
                                                         jfloatArray samples, jint count) {
    auto* c = ctx(h);
    count = std::max(0, std::min<jint>(count, env->GetArrayLength(samples) / 6));  // never read past the array
    jfloat* s = env->GetFloatArrayElements(samples, nullptr);
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        for (int i = 0; i < count; ++i) {
            const float* p = s + i * 6;
            const Vec2 cp = c->view.screenToCanvas({p[0], p[1]});
            Command cmd{Command::Add, {}, {}};
            cmd.sample.x = cp.x;
            cmd.sample.y = cp.y;
            cmd.sample.pressure = p[2];
            // Android gives tilt from vertical + azimuth (orientation). Store as a
            // tilt vector in canvas space: undo the view rotation and mirroring.
            const float az = p[4] - c->view.rotation();
            float tx = std::sin(az) * p[3];
            const float ty = -std::cos(az) * p[3];
            if (c->view.mirrored()) tx = -tx;
            cmd.sample.tiltX = tx;
            cmd.sample.tiltY = ty;
            cmd.sample.timeMs = p[5];
            c->queue.push_back(cmd);
        }
        if (count > 0) c->lastSampleUptime = c->strokeStartUptime + s[(count - 1) * 6 + 5];
    }
    env->ReleaseFloatArrayElements(samples, s, JNI_ABORT);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeEnd(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->queue.push_back({Command::End, {}, {}});
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeCancel(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->queue.push_back({Command::Cancel, {}, {}});
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeUndo(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    return c->doc->undo();
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeRedo(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    return c->doc->redo();
}

// Returns [canUndo, canRedo, zoom, rotationRadians, canvasW, canvasH, mirrored, prediction,
//          hasSelection, transformActive, paintingMask, activeLayerHasMask, layerCount, activeLayerId,
//          liquifyActive, activeIsGroup]
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeState(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    float v[16];
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        Document& d = *c->doc;
        v[14] = d.liquifyActive() ? 1.f : 0.f;
        v[15] = (d.activeLayer() && d.activeLayer()->isGroup()) ? 1.f : 0.f;
        v[0] = d.canUndo() ? 1.f : 0.f;
        v[1] = d.canRedo() ? 1.f : 0.f;
        v[4] = float(d.width());
        v[5] = float(d.height());
        v[8] = d.selection().active ? 1.f : 0.f;
        v[9] = d.transformActive() ? 1.f : 0.f;
        v[10] = d.paintTarget() == Channel::Mask ? 1.f : 0.f;
        v[11] = (d.activeLayer() && d.activeLayer()->hasMask()) ? 1.f : 0.f;
        v[12] = float(d.layers().size());
        v[13] = float(d.activeLayerId());
        std::lock_guard<std::mutex> q(c->queueMutex);
        v[2] = c->view.zoom();
        v[3] = c->view.rotation();
        v[6] = c->view.mirrored() ? 1.f : 0.f;
        v[7] = c->predictionOn ? 1.f : 0.f;
    }
    jfloatArray out = env->NewFloatArray(16);
    env->SetFloatArrayRegion(out, 0, 16, v);
    return out;
}

// Returns [fps, frameMs, paintMs, uploadsPerFrame, latencyMs]
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStats(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    float v[5];
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        const Stats& s = c->stats;
        v[0] = s.fps; v[1] = s.frameMs; v[2] = s.paintMs; v[3] = s.uploads; v[4] = s.latencyMs;
    }
    jfloatArray out = env->NewFloatArray(5);
    env->SetFloatArrayRegion(out, 0, 5, v);
    return out;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGesture(JNIEnv*, jobject, jlong h, jfloat fx, jfloat fy,
                                                       jfloat tx, jfloat ty, jfloat scale, jfloat dRot) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->view.applyGesture({fx, fy}, {tx, ty}, scale, dRot);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeEndGesture(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->view.endGesture();
}

// action: 0 fit, 1 zoom 100%, 2 reset rotation, 3 mirror on, 4 mirror off
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeViewAction(JNIEnv*, jobject, jlong h, jint action) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    if (c->screenW <= 0) return;
    const Vec2 centre{c->screenW * 0.5f, c->screenH * 0.5f};
    switch (action) {
        case 0: c->view.fit(float(c->screenW), float(c->screenH)); break;
        case 1: c->view.setZoomAt(1.0f, centre); break;
        case 2: c->view.resetRotationAt(centre); break;
        case 3: c->view.setMirroredAt(true, centre); break;
        case 4: c->view.setMirroredAt(false, centre); break;
        default: break;
    }
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetPrediction(JNIEnv*, jobject, jlong h, jboolean on) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->predictionOn = on;
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSave(JNIEnv* env, jobject, jlong h, jstring path) {
    auto* c = ctx(h);
    DocumentSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        snap = c->doc->snapshot();  // safe mid-stroke, never interrupts drawing
    }
    std::string err;
    const bool ok = saveDocument(snap, str(env, path), &err);
    if (!ok) LOGI("save failed: %s", err.c_str());
    return ok;
}

// ---------------------------------------------------------------- layers


// JSON array, top layer first:
// [{"id":..,"name":"..","opacity":..,"visible":..,"blend":..,"alphaLock":..,"clipped":..,"mask":..,"active":..}]
// Returned as UTF-8 bytes (not jstring: NewStringUTF needs "modified UTF-8" and
// would choke on emoji in layer names).
JNIEXPORT jbyteArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeLayers(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    std::string json = "[";
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        const auto& layers = c->doc->layers();
        const uint32_t active = c->doc->activeLayerId();
        for (int i = int(layers.size()) - 1; i >= 0; --i) {
            const Layer& l = *layers[i];
            int depth = 0;
            for (uint32_t p = l.parent(); p != 0 && depth < 32; ++depth) {
                const Layer* g = c->doc->layerById(p);
                p = g ? g->parent() : 0;
            }
            char buf[260];
            snprintf(buf, sizeof buf, "{\"id\":%u,\"opacity\":%.4f,\"visible\":%s,\"blend\":%d,\"alphaLock\":%s,"
                     "\"clipped\":%s,\"mask\":%s,\"active\":%s,\"group\":%s,\"collapsed\":%s,\"parent\":%u,"
                     "\"depth\":%d,\"name\":\"",
                     l.id(), l.opacity(), l.visible() ? "true" : "false", int(l.blend()),
                     l.alphaLocked() ? "true" : "false", l.clipped() ? "true" : "false",
                     l.hasMask() ? "true" : "false", l.id() == active ? "true" : "false",
                     l.isGroup() ? "true" : "false", l.collapsed() ? "true" : "false", l.parent(), depth);
            json += buf;
            json += jsonEscape(l.name());
            json += "\"}";
            if (i > 0) json += ",";
        }
    }
    json += "]";
    jbyteArray out = env->NewByteArray(jsize(json.size()));
    env->SetByteArrayRegion(out, 0, jsize(json.size()), reinterpret_cast<const jbyte*>(json.data()));
    return out;
}

// action codes: 0 new, 1 delete, 2 duplicate, 3 moveTo(intArg), 4 mergeDown, 5 clear, 6 setActive,
// 7 opacity(floatArg), 8 visible(intArg), 9 blend(intArg), 10 alphaLock(intArg), 11 clipped(intArg),
// 12 addMask, 13 deleteMask, 14 applyMask. Returns a layer id where relevant, else 1/0.
JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeLayerAction(JNIEnv*, jobject, jlong h, jint action, jint id,
                                                           jint intArg, jfloat floatArg) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    Document& d = *c->doc;
    const uint32_t lid = uint32_t(id);
    switch (action) {
        case 0: return jint(d.newLayer());
        case 1: return d.deleteLayer(lid) ? 1 : 0;
        case 2: return jint(d.duplicateLayer(lid));
        case 3: return d.moveLayer(lid, intArg) ? 1 : 0;
        case 4: return d.mergeDown(lid) ? 1 : 0;
        case 5: return d.clearLayer(lid) ? 1 : 0;
        case 6: d.setActiveLayer(lid); return 1;
        case 7: d.setLayerOpacity(lid, floatArg); return 1;
        case 8: d.setLayerVisible(lid, intArg != 0); return 1;
        case 9: d.setLayerBlend(lid, BlendMode(std::clamp(intArg, 0, kBlendModeCount - 1))); return 1;
        case 10: d.setLayerAlphaLock(lid, intArg != 0); return 1;
        case 11: d.setLayerClipped(lid, intArg != 0); return 1;
        case 12: return d.addMask(lid) ? 1 : 0;
        case 13: return d.deleteMask(lid) ? 1 : 0;
        case 14: return d.applyMask(lid) ? 1 : 0;
        case 15: return d.moveLayerUp(lid) ? 1 : 0;
        case 16: return d.moveLayerDown(lid) ? 1 : 0;
        case 17: return jint(d.newGroup(lid));
        case 18: return d.ungroup(lid) ? 1 : 0;
        case 19: return d.flattenGroup(lid) ? 1 : 0;
        case 20: d.setGroupCollapsed(lid, intArg != 0); return 1;
        default: return 0;
    }
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeRenameLayer(JNIEnv* env, jobject, jlong h, jint id, jbyteArray name) {
    auto* c = ctx(h);
    const std::string n = utf8(env, name);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    c->doc->setLayerName(uint32_t(id), n);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetPaintMask(JNIEnv*, jobject, jlong h, jboolean mask) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    c->doc->setPaintTarget(mask ? Channel::Mask : Channel::Color);
}

// Returns [w, h, argb...] (straight alpha)
JNIEXPORT jintArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeThumbnail(JNIEnv* env, jobject, jlong h, jint id, jint size) {
    auto* c = ctx(h);
    std::vector<uint32_t> px;
    int w = 0, hh = 0;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        px = c->doc->thumbnail(uint32_t(id), size, &w, &hh);
    }
    jintArray out = env->NewIntArray(jsize(px.size() + 2));
    const jint dims[2] = {w, hh};
    env->SetIntArrayRegion(out, 0, 2, dims);
    env->SetIntArrayRegion(out, 2, jsize(px.size()), reinterpret_cast<const jint*>(px.data()));
    return out;
}

// pixels: Android ARGB ints (straight alpha)
JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeImportImage(JNIEnv* env, jobject, jlong h, jintArray pixels, jint w,
                                                           jint hh, jint x, jint y, jbyteArray name) {
    auto* c = ctx(h);
    const std::string n = utf8(env, name);
    if (w <= 0 || hh <= 0 || w > 16384 || hh > 16384 || env->GetArrayLength(pixels) < jlong(w) * hh) return 0;
    std::vector<uint8_t> rgba(size_t(w) * hh * 4);
    jint* p = env->GetIntArrayElements(pixels, nullptr);
    for (size_t i = 0; i < size_t(w) * hh; ++i) {
        const uint32_t v = uint32_t(p[i]);
        rgba[i * 4 + 0] = uint8_t(v >> 16);
        rgba[i * 4 + 1] = uint8_t(v >> 8);
        rgba[i * 4 + 2] = uint8_t(v);
        rgba[i * 4 + 3] = uint8_t(v >> 24);
    }
    env->ReleaseIntArrayElements(pixels, p, JNI_ABORT);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    return jint(c->doc->importImage(rgba.data(), w, hh, x, y, n));
}

// ---------------------------------------------------------------- selection

// Screen-space polygon (x0,y0,x1,y1,...) -> canvas selection. mode: 0 replace, 1 add, 2 subtract
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSelectPolygon(JNIEnv* env, jobject, jlong h, jfloatArray pts, jint mode) {
    auto* c = ctx(h);
    const jsize n = env->GetArrayLength(pts) / 2;
    std::vector<float> raw(size_t(n) * 2);
    env->GetFloatArrayRegion(pts, 0, n * 2, raw.data());
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    std::vector<Vec2> poly;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        for (jsize i = 0; i < n; ++i) poly.push_back(c->view.screenToCanvas({raw[i * 2], raw[i * 2 + 1]}));
    }
    c->doc->selectPolygon(poly, SelectMode(std::clamp(mode, 0, 2)));
}

// op: 0 select all, 1 clear, 2 invert
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSelectionOp(JNIEnv*, jobject, jlong h, jint op) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    if (op == 0) c->doc->selectAll();
    else if (op == 1) c->doc->clearSelection();
    else if (op == 2) c->doc->invertSelection();
}

// ---------------------------------------------------------------- transform

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTransformBegin(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    return c->doc->beginTransform();
}


// Screen-space gesture applied to the floating content: the point under `from`
// follows `to`, scaled by `scale` and rotated by `dRot` around it.
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTransformGesture(JNIEnv*, jobject, jlong h, jfloat fx, jfloat fy,
                                                                jfloat tx, jfloat ty, jfloat scale, jfloat dRot) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    if (!c->doc->transformActive()) return;
    ViewTransform view;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        view = c->view;
    }
    // G: screen similarity around `from`, then moved to `to`.
    const float cs = std::cos(dRot) * scale, sn = std::sin(dRot) * scale;
    Affine g;
    g.a = cs; g.b = sn; g.c = -sn; g.d = cs;
    g.tx = tx - (cs * fx - sn * fy);
    g.ty = ty - (sn * fx + cs * fy);
    const Homography V = Homography::fromAffine(viewAffine(view));
    const Homography G = Homography::fromAffine(g);
    // canvas -> (T) -> canvas -> (V) screen -> (G) screen -> (V^-1) canvas
    c->doc->setTransform(c->doc->transform().then(V).then(G).then(V.inverse()));
}

// op: 0 flip horizontal, 1 flip vertical, 2 reset, 3 commit, 4 cancel
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTransformOp(JNIEnv*, jobject, jlong h, jint op) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    Document& d = *c->doc;
    if (!d.transformActive()) return;
    if (op == 3) { d.commitTransform(); return; }
    if (op == 4) { d.cancelTransform(); return; }
    if (op == 2) { d.setTransform(Affine{}); return; }
    // Flip around the content's current centre, along the canvas axes as seen on screen.
    const CanvasRect b = d.floatingBounds();
    const Vec2 centre = d.transform().apply({(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f});
    ViewTransform view;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        view = c->view;
    }
    const Homography V = Homography::fromAffine(viewAffine(view));
    const Vec2 sc = V.apply(centre);
    Affine f;  // screen-space flip around sc
    if (op == 0) { f.a = -1; f.tx = 2 * sc.x; }
    else { f.d = -1; f.ty = 2 * sc.y; }
    d.setTransform(d.transform().then(V).then(Homography::fromAffine(f)).then(V.inverse()));
}

// Drags corner `i` (0 top-left, 1 top-right, 2 bottom-right, 3 bottom-left of the
// content box) to a screen point. mode 0 = free (stretch: the opposite corner stays,
// the box keeps its shape), mode 1 = distort (only that corner moves: perspective).
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTransformCorner(JNIEnv*, jobject, jlong h, jint i, jfloat sx, jfloat sy,
                                                               jint mode) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    Document& d = *c->doc;
    if (!d.transformActive() || i < 0 || i > 3) return;
    Vec2 target;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        target = c->view.screenToCanvas({sx, sy});
    }
    const CanvasRect b = d.floatingBounds();
    const Vec2 src[4] = {{b.x0, b.y0}, {b.x1, b.y0}, {b.x1, b.y1}, {b.x0, b.y1}};
    const Homography& T = d.transform();
    if (mode == 1) {
        Vec2 quad[4];
        for (int k = 0; k < 4; ++k) quad[k] = T.apply(src[k]);
        quad[i] = target;
        d.setTransformQuad(quad);
        return;
    }
    // Free: in the content's own space, rebuild the box from the opposite corner to
    // where the dragged corner now falls, then keep the current transform on top.
    const Vec2 o = src[(i + 2) % 4];
    const Vec2 p = T.inverse().apply(target);
    if (std::fabs(p.x - o.x) < 2 || std::fabs(p.y - o.y) < 2) return;
    // Scale (and possibly mirror) the box so that src[i] lands on p with o fixed.
    Affine sAff;
    sAff.a = (p.x - o.x) / (src[i].x - o.x);
    sAff.d = (p.y - o.y) / (src[i].y - o.y);
    sAff.tx = o.x - sAff.a * o.x;
    sAff.ty = o.y - sAff.d * o.y;
    d.setTransform(Homography::fromAffine(sAff).then(T));
}

// Returns [active, x0,y0, x1,y1, x2,y2, x3,y3] — the content box corners on screen.
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTransformBox(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    float v[9] = {0};
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        if (c->doc->transformActive()) {
            const CanvasRect b = c->doc->floatingBounds();
            const Homography& t = c->doc->transform();
            std::lock_guard<std::mutex> q(c->queueMutex);
            const Vec2 pts[4] = {{b.x0, b.y0}, {b.x1, b.y0}, {b.x1, b.y1}, {b.x0, b.y1}};
            v[0] = 1;
            for (int i = 0; i < 4; ++i) {
                const Vec2 s = c->view.canvasToScreen(t.apply(pts[i]));
                v[1 + i * 2] = s.x;
                v[2 + i * 2] = s.y;
            }
        }
    }
    jfloatArray out = env->NewFloatArray(9);
    env->SetFloatArrayRegion(out, 0, 9, v);
    return out;
}

// ---------------------------------------------------------------- colour

// Composited colour under a screen point, as ARGB (alpha always 255).
JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativePickColor(JNIEnv*, jobject, jlong h, jfloat sx, jfloat sy) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    Vec2 p;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        p = c->view.screenToCanvas({sx, sy});
    }
    const Color col = c->doc->samplePixel(int(std::floor(p.x)), int(std::floor(p.y)));
    auto to = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return jint(0xFF000000u | (to(col.r) << 16) | (to(col.g) << 8) | to(col.b));
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrushWet(JNIEnv*, jobject, jlong h, jfloat wetMix, jfloat paintLoad,
                                                           jboolean smudge, jfloat bristles, jboolean followStroke) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    BrushParams& p = c->brush;
    p.wetMix = wetMix;
    p.paintLoad = paintLoad;
    p.smudge = smudge;
    p.bristles = bristles;
    p.angleFollowsStroke = followStroke;
}

// op: 0 begin (returns 1 on success), 1 commit, 2 cancel
JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeLiquify(JNIEnv*, jobject, jlong h, jint op) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    if (op == 0) return c->doc->beginLiquify() ? 1 : 0;
    if (op == 1) c->doc->commitLiquify();
    if (op == 2) c->doc->cancelLiquify();
    return 1;
}

// A liquify dab from screen input: position, movement since last dab, radius (screen px).
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeLiquifyDab(JNIEnv*, jobject, jlong h, jint mode, jfloat sx, jfloat sy,
                                                          jfloat sdx, jfloat sdy, jfloat radius, jfloat strength) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    if (!c->doc->liquifyActive()) return;
    Vec2 p, prev;
    float zoom;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        p = c->view.screenToCanvas({sx, sy});
        prev = c->view.screenToCanvas({sx - sdx, sy - sdy});
        zoom = c->view.zoom();
    }
    c->doc->liquifyDab(LiquifyMode(std::clamp(mode, 0, 5)), p.x, p.y, p.x - prev.x, p.y - prev.y,
                       radius / std::max(zoom, 1e-3f), strength);
}

// Brush preview painted by the engine. p = [size, opacity, flow, hardness, spacing,
// stabilization, pressureSize, pressureOpacity, angle, roundness, tiltRoundness,
// velocitySize, grain, grainScale, scatter, sizeJitter, opacityJitter, angleJitter,
// dabsPerStep, wetMix, paintLoad, smudge, bristles, angleFollowsStroke, taperStart, taperEnd,
// taperMin, fingerPressure].
// Returns straight ARGB pixels (w*h). Needs no document: safe from any thread.
JNIEXPORT jintArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeBrushPreview(JNIEnv* env, jobject, jfloatArray params, jint w, jint h,
                                                            jint inkArgb, jint underArgb, jlong tip) {
    float p[28] = {0};
    p[26] = 0.1f;
    const jsize n = std::min<jsize>(28, env->GetArrayLength(params));
    env->GetFloatArrayRegion(params, 0, n, p);
    BrushParams b;
    b.size = p[0]; b.opacity = p[1]; b.flow = p[2]; b.hardness = p[3]; b.spacing = p[4];
    b.stabilization = p[5]; b.pressureSize = p[6]; b.pressureOpacity = p[7]; b.angle = p[8];
    b.roundness = p[9]; b.tiltRoundness = p[10]; b.velocitySize = p[11]; b.grain = p[12];
    b.grainScale = p[13]; b.scatter = p[14]; b.sizeJitter = p[15]; b.opacityJitter = p[16];
    b.angleJitter = p[17]; b.dabsPerStep = int(p[18]); b.wetMix = p[19]; b.paintLoad = p[20];
    b.smudge = p[21] > 0.5f; b.bristles = p[22]; b.angleFollowsStroke = p[23] > 0.5f;
    b.taperStart = p[24]; b.taperEnd = p[25]; b.taperMin = p[26]; b.fingerPressure = p[27];
    if (tip) b.tip = *reinterpret_cast<std::shared_ptr<const BrushTip>*>(tip);
    auto col = [](jint argb) {
        const uint32_t v = uint32_t(argb);
        return Color{((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f, 1};
    };
    const std::vector<uint32_t> px = renderBrushPreview(b, w, h, col(inkArgb), col(underArgb));
    jintArray out = env->NewIntArray(jsize(px.size()));
    env->SetIntArrayRegion(out, 0, jsize(px.size()), reinterpret_cast<const jint*>(px.data()));
    return out;
}

// Labels of the step undo/redo would affect next: "undo\nredo" (either may be empty).
JNIEXPORT jbyteArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeHistoryLabels(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    std::string out;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        out = c->doc->history().topLabel() + "\n" + c->doc->history().redoLabel();
    }
    jbyteArray arr = env->NewByteArray(jsize(out.size()));
    env->SetByteArrayRegion(arr, 0, jsize(out.size()), reinterpret_cast<const jbyte*>(out.data()));
    return arr;
}

// mode: 0 none, 1 vertical, 2 horizontal, 3 quadrant, 4 radial, 5 kaleidoscope (centre = canvas centre)
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetSymmetry(JNIEnv*, jobject, jlong h, jint mode, jint count) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    Symmetry s;
    s.mode = SymmetryMode(std::clamp(mode, 0, 5));
    s.cx = c->doc->width() * 0.5f;
    s.cy = c->doc->height() * 0.5f;
    s.count = count;
    c->doc->setSymmetry(s);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetGrid(JNIEnv*, jobject, jlong h, jint spacing) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->renderer.setGrid(spacing);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetDisplayFilter(JNIEnv*, jobject, jlong h, jfloat dim, jfloat warm) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->renderer.setDisplayFilter(dim, warm);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetPerspective(JNIEnv* env, jobject, jlong h, jint mode, jfloatArray pts) {
    auto* c = ctx(h);
    float p[6] = {0, 0, 0, 0, 0, 0};
    if (pts) env->GetFloatArrayRegion(pts, 0, std::min<jsize>(6, env->GetArrayLength(pts)), p);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->renderer.setPerspective(mode, p);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetPanelGuides(JNIEnv* env, jobject, jlong h, jfloatArray rects, jint selected) {
    auto* c = ctx(h);
    std::vector<float> r;
    if (rects) { r.resize(size_t(env->GetArrayLength(rects))); env->GetFloatArrayRegion(rects, 0, jsize(r.size()), r.data()); }
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->renderer.setPanelGuides(std::move(r), selected);
}

// Maps x,y pairs between screen and canvas with the current view.
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeMapPoints(JNIEnv* env, jobject, jlong h, jfloatArray pts, jboolean toScreen) {
    auto* c = ctx(h);
    const jsize n = env->GetArrayLength(pts);
    std::vector<float> v(static_cast<size_t>(n));
    env->GetFloatArrayRegion(pts, 0, n, v.data());
    ViewTransform view;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        view = c->view;
    }
    for (jsize i = 0; i + 1 < n; i += 2) {
        const Vec2 r = toScreen ? view.canvasToScreen({v[size_t(i)], v[size_t(i) + 1]}) : view.screenToCanvas({v[size_t(i)], v[size_t(i) + 1]});
        v[size_t(i)] = r.x;
        v[size_t(i) + 1] = r.y;
    }
    jfloatArray out = env->NewFloatArray(n);
    env->SetFloatArrayRegion(out, 0, n, v.data());
    return out;
}

// Returns [bordersLayerId, groupId per panel...] (bordersLayerId 0 = failure).
JNIEXPORT jintArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeApplyComicPanels(JNIEnv* env, jobject, jlong h, jfloatArray rects, jfloat border,
                                                               jint borderArgb, jboolean layerPerPanel, jint fillArgb, jint bordersId,
                                                               jintArray groupsIn) {
    auto* c = ctx(h);
    std::vector<float> r(static_cast<size_t>(env->GetArrayLength(rects)));
    env->GetFloatArrayRegion(rects, 0, jsize(r.size()), r.data());
    std::vector<PanelRect> panels;
    for (size_t i = 0; i + 3 < r.size(); i += 4) panels.push_back({r[i], r[i + 1], r[i + 2], r[i + 3]});
    std::vector<uint32_t> groups;
    if (groupsIn) {
        std::vector<jint> g(static_cast<size_t>(env->GetArrayLength(groupsIn)));
        env->GetIntArrayRegion(groupsIn, 0, jsize(g.size()), g.data());
        for (jint v : g) groups.push_back(uint32_t(v));
    }
    auto col = [](jint argb) {
        const uint32_t v = uint32_t(argb);
        return Color{((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f, ((v >> 24) & 255) / 255.0f};
    };
    uint32_t id;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        id = c->doc->applyComicPanels(panels, border, col(borderArgb), layerPerPanel, col(fillArgb), uint32_t(bordersId), &groups);
    }
    std::vector<jint> out;
    out.push_back(jint(id));
    for (uint32_t g : groups) out.push_back(jint(g));
    jintArray arr = env->NewIntArray(jsize(out.size()));
    env->SetIntArrayRegion(arr, 0, jsize(out.size()), out.data());
    return arr;
}

// Fits the whole page into the visible band [top, bottom) of the screen (panels open).
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeFitRegion(JNIEnv*, jobject, jlong h, jfloat top, jfloat bottom) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    const float bandH = std::max(80.0f, bottom - top);
    c->view.fit(float(c->screenW), bandH);
    c->view.applyGesture({0, 0}, {0, top}, 1.0f, 0.0f);
    c->view.endGesture();
}

// Bucket fill at a screen point.
JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeFill(JNIEnv*, jobject, jlong h, jfloat sx, jfloat sy, jint argb, jfloat tolerance,
                                                    jboolean allLayers, jint gapClose, jint expand) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    Vec2 p;
    {
        std::lock_guard<std::mutex> q(c->queueMutex);
        p = c->view.screenToCanvas({sx, sy});
    }
    FillParams f;
    f.x = p.x; f.y = p.y;
    const uint32_t v = uint32_t(argb);
    f.color = {((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f, 1};
    f.tolerance = tolerance;
    f.allLayers = allLayers;
    f.gapClose = gapClose;
    f.expand = expand;
    return c->doc->fill(f);
}

// Composited image as [w, h, argb...] (straight alpha). withPaper composites over the paper.
JNIEXPORT jintArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeFlatten(JNIEnv* env, jobject, jlong h, jboolean withPaper) {
    auto* c = ctx(h);
    std::vector<uint8_t> rgba;
    int w, hh;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        rgba = c->doc->flattenRGBA(withPaper);
        w = c->doc->width();
        hh = c->doc->height();
    }
    const size_t n = size_t(w) * hh;
    jintArray out = env->NewIntArray(jsize(n + 2));
    if (!out) return nullptr;  // out of memory: Kotlin reports it
    const jint dims[2] = {w, hh};
    env->SetIntArrayRegion(out, 0, 2, dims);
    std::vector<jint> row(static_cast<size_t>(w));
    for (int y = 0; y < hh; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = &rgba[(size_t(y) * w + x) * 4];
            row[x] = jint((uint32_t(p[3]) << 24) | (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2]);
        }
        env->SetIntArrayRegion(out, jsize(2 + size_t(y) * w), w, row.data());
    }
    return out;
}

// format: 0 PSD, 1 TIFF. Writes to `path` (a temp file the app then copies where the user chose).
JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeExport(JNIEnv* env, jobject, jlong h, jint format, jstring path, jfloat dpi) {
    auto* c = ctx(h);
    const std::string out = str(env, path);
    std::string err;
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    bool ok;
    if (format == 0) {
        ok = writePsd(*c->doc, out, dpi, &err);
    } else {
        const std::vector<uint8_t> rgba = c->doc->flattenRGBA(false);
        ok = writeTiff(rgba.data(), c->doc->width(), c->doc->height(), dpi, out, &err);
    }
    if (!ok) LOGI("export failed: %s", err.c_str());
    return ok;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrushColorJitter(JNIEnv*, jobject, jlong h, jfloat hue, jfloat sat,
                                                                   jfloat value, jboolean perStroke) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->brush.hueJitter = hue;
    c->brush.satJitter = sat;
    c->brush.valJitter = value;
    c->brush.colorJitterPerStroke = perStroke;
}

// Recording frame, rendered by the GPU. GL thread only (call from queueEvent).
// mode 0: the whole canvas fitted into w x h (timelapse step).
// mode 1: what the screen shows (zoom/rotation/pan), scaled and centred into w x h.
// Returns ARGB ints (opaque), or null while a stroke is in progress or on failure.
JNIEXPORT jintArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeCaptureFrame(JNIEnv* env, jobject, jlong h, jint mode, jint w, jint hh,
                                                           jint screenW, jint screenH) {
    auto* c = ctx(h);
    std::vector<uint8_t> rgba;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        if (c->doc->strokeActive()) return nullptr;
        ViewTransform v;
        {
            std::lock_guard<std::mutex> q(c->queueMutex);
            v = c->view;
        }
        v.setCanvasSize(float(c->doc->width()), float(c->doc->height()));
        if (mode == 0) {
            v = ViewTransform();
            v.setCanvasSize(float(c->doc->width()), float(c->doc->height()));
            v.fit(float(w), float(hh), 0.0f);
        } else {
            const float sw = float(std::max(1, screenW)), sh = float(std::max(1, screenH));
            const float s = std::min(float(w) / sw, float(hh) / sh);
            const Vec2 off((float(w) - sw * s) * 0.5f, (float(hh) - sh * s) * 0.5f);
            v.applyGesture({0, 0}, off, s, 0.0f);
            v.endGesture();
        }
        if (!c->renderer.capture(*c->doc, v, w, hh, rgba)) return nullptr;
    }
    const size_t n = size_t(w) * hh;
    std::vector<jint> argb(n);
    for (size_t i = 0; i < n; ++i)
        argb[i] = jint((0xFFu << 24) | (uint32_t(rgba[i * 4]) << 16) | (uint32_t(rgba[i * 4 + 1]) << 8) | rgba[i * 4 + 2]);
    jintArray out = env->NewIntArray(jsize(n));
    env->SetIntArrayRegion(out, 0, jsize(n), argb.data());
    return out;
}

// ---------------------------------------------------------------- animation

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetAnimation(JNIEnv* env, jobject, jlong h, jboolean enabled, jint playFrame,
                                                           jint onionCount, jfloat onionOpacity, jboolean tint,
                                                           jboolean background, jboolean foreground, jintArray pinned,
                                                           jfloat pinnedOpacity) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    Animation a;
    a.enabled = enabled;
    a.playFrame = playFrame;
    a.onionCount = onionCount;
    a.onionOpacity = onionOpacity;
    a.onionTint = tint;
    a.firstIsBackground = background;
    a.lastIsForeground = foreground;
    a.pinnedOpacity = pinnedOpacity;
    if (pinned) {
        std::vector<jint> ids(static_cast<size_t>(env->GetArrayLength(pinned)));
        env->GetIntArrayRegion(pinned, 0, jsize(ids.size()), ids.data());
        for (jint id : ids) a.pinned.push_back(uint32_t(id));
    }
    c->doc->setAnimation(a);
}

// action: 0 new frame, 1 select frame a, 2 move frame a -> b, 3 clear frame a. Returns 1 on success.
JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeFrameAction(JNIEnv*, jobject, jlong h, jint action, jint a, jint b) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->drainLocked();
    switch (action) {
        case 0: return c->doc->newFrame() != 0 ? 1 : 0;
        case 1: return c->doc->selectFrame(a) ? 1 : 0;
        case 2: return c->doc->moveFrame(a, b) ? 1 : 0;
        case 3: return c->doc->clearFrame(a) ? 1 : 0;
        default: return 0;
    }
}

JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeCurrentFrame(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    return c->doc->currentFrame();
}

JNIEXPORT jbyteArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGetMeta(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    std::string m;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        m = c->doc->meta();
    }
    jbyteArray out = env->NewByteArray(jsize(m.size()));
    env->SetByteArrayRegion(out, 0, jsize(m.size()), reinterpret_cast<const jbyte*>(m.data()));
    return out;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetMeta(JNIEnv* env, jobject, jlong h, jbyteArray meta) {
    auto* c = ctx(h);
    const std::string m = utf8(env, meta);
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->doc->setMeta(m);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetAudio(JNIEnv* env, jobject, jlong h, jbyteArray bytes) {
    auto* c = ctx(h);
    std::vector<uint8_t> v;
    if (bytes) {
        v.resize(size_t(env->GetArrayLength(bytes)));
        env->GetByteArrayRegion(bytes, 0, jsize(v.size()), reinterpret_cast<jbyte*>(v.data()));
    }
    std::lock_guard<std::mutex> lock(c->docMutex);
    c->doc->setAudio(std::move(v));
}

// Size of the embedded soundtrack, then its bytes on request (it can be large).
JNIEXPORT jint JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeAudioSize(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->docMutex);
    auto a = c->doc->audio();
    return a ? jint(a->size()) : 0;
}

JNIEXPORT jbyteArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGetAudio(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    std::shared_ptr<const std::vector<uint8_t>> a;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        a = c->doc->audio();
    }
    if (!a) return nullptr;
    jbyteArray out = env->NewByteArray(jsize(a->size()));
    if (!out) return nullptr;
    env->SetByteArrayRegion(out, 0, jsize(a->size()), reinterpret_cast<const jbyte*>(a->data()));
    return out;
}

// One animation frame rendered by the GPU (GL thread only), whole canvas fitted to w x h,
// without onion skins. ARGB ints or null.
JNIEXPORT jintArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeCaptureAnimFrame(JNIEnv* env, jobject, jlong h, jint frame, jint w, jint hh) {
    auto* c = ctx(h);
    std::vector<uint8_t> rgba;
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        if (c->doc->strokeActive()) return nullptr;
        const Animation saved = c->doc->animation();
        Animation a = saved;
        a.enabled = true;
        a.playFrame = frame;
        c->doc->setAnimation(a);
        ViewTransform v;
        v.setCanvasSize(float(c->doc->width()), float(c->doc->height()));
        v.fit(float(w), float(hh), 0.0f);
        const bool ok = c->renderer.capture(*c->doc, v, w, hh, rgba);
        c->doc->setAnimation(saved);
        if (!ok) return nullptr;
    }
    const size_t n = size_t(w) * hh;
    std::vector<jint> argb(n);
    for (size_t i = 0; i < n; ++i)
        argb[i] = jint((0xFFu << 24) | (uint32_t(rgba[i * 4]) << 16) | (uint32_t(rgba[i * 4 + 1]) << 8) | rgba[i * 4 + 2]);
    jintArray out = env->NewIntArray(jsize(n));
    env->SetIntArrayRegion(out, 0, jsize(n), argb.data());
    return out;
}

// Shape correction. points = x,y pairs (screen). Returns [kind, ...] or null:
// line [1, ax, ay, bx, by]; ellipse/circle [2|3, cx, cy, rx, ry, angle, startAngle, direction].
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeFitShape(JNIEnv* env, jobject, jfloatArray pts, jboolean strict) {
    const jsize n = env->GetArrayLength(pts) / 2;
    std::vector<float> f(size_t(n) * 2);
    env->GetFloatArrayRegion(pts, 0, n * 2, f.data());
    std::vector<Vec2> v;
    v.reserve(size_t(n));
    for (jsize i = 0; i < n; ++i) v.push_back({f[size_t(i) * 2], f[size_t(i) * 2 + 1]});
    const ShapeFit s = fitShape(v, strict);
    std::vector<float> out;
    if (s.kind == ShapeFit::Line) out = {1, s.a.x, s.a.y, s.b.x, s.b.y};
    else if (s.kind != ShapeFit::None)
        out = {float(s.kind), s.center.x, s.center.y, s.rx, s.ry, s.angle, s.startAngle, float(s.direction)};
    else return nullptr;
    jfloatArray arr = env->NewFloatArray(jsize(out.size()));
    env->SetFloatArrayRegion(arr, 0, jsize(out.size()), out.data());
    return arr;
}

// ---------------------------------------------------------------- GIF writer

static std::vector<uint8_t> argbToRgba(JNIEnv* env, jintArray px) {
    const jsize n = env->GetArrayLength(px);
    std::vector<uint8_t> out(size_t(n) * 4);
    jint* p = env->GetIntArrayElements(px, nullptr);
    for (jsize i = 0; i < n; ++i) {
        const uint32_t v = uint32_t(p[i]);
        out[size_t(i) * 4] = uint8_t(v >> 16); out[size_t(i) * 4 + 1] = uint8_t(v >> 8);
        out[size_t(i) * 4 + 2] = uint8_t(v); out[size_t(i) * 4 + 3] = 255;
    }
    env->ReleaseIntArrayElements(px, p, JNI_ABORT);
    return out;
}

JNIEXPORT jlong JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGifCreate(JNIEnv*, jobject) {
    return reinterpret_cast<jlong>(new GifWriter());
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGifSample(JNIEnv* env, jobject, jlong g, jintArray px, jint w, jint hh) {
    const auto rgba = argbToRgba(env, px);
    if (rgba.size() == size_t(w) * hh * 4) reinterpret_cast<GifWriter*>(g)->addPaletteSample(rgba.data(), w, hh);
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGifBegin(JNIEnv* env, jobject, jlong g, jstring path, jint w, jint hh, jint loops) {
    auto* gw = reinterpret_cast<GifWriter*>(g);
    gw->buildPalette();
    return gw->begin(str(env, path), w, hh, loops);
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGifFrame(JNIEnv* env, jobject, jlong g, jintArray px, jint delayCs, jboolean dither) {
    const auto rgba = argbToRgba(env, px);
    auto* gw = reinterpret_cast<GifWriter*>(g);
    if (rgba.size() != size_t(gw->width()) * gw->height() * 4) return false;  // wrong frame size
    return gw->addFrame(rgba.data(), delayCs, dither);
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGifEnd(JNIEnv*, jobject, jlong g) {
    auto* gw = reinterpret_cast<GifWriter*>(g);
    const bool ok = gw->end();
    delete gw;
    return ok;
}

// ---------------------------------------------------------------- stamp tips

// A tip lives in a heap-held shared_ptr; the handle is passed around until released.
JNIEXPORT jlong JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTipCreate(JNIEnv* env, jobject, jbyteArray gray, jint w, jint hh) {
    if (!gray || w <= 0 || hh <= 0 || env->GetArrayLength(gray) < w * hh) return 0;
    std::vector<uint8_t> g(size_t(w) * hh);
    env->GetByteArrayRegion(gray, 0, jsize(g.size()), reinterpret_cast<jbyte*>(g.data()));
    auto tip = BrushTip::fromGray(g.data(), w, hh);
    if (!tip) return 0;
    return reinterpret_cast<jlong>(new std::shared_ptr<const BrushTip>(std::move(tip)));
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeTipRelease(JNIEnv*, jobject, jlong tip) {
    delete reinterpret_cast<std::shared_ptr<const BrushTip>*>(tip);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrushTip(JNIEnv*, jobject, jlong h, jlong tip) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    if (tip) c->brush.tip = *reinterpret_cast<std::shared_ptr<const BrushTip>*>(tip);
    else c->brush.tip.reset();
}

// Photoshop .abr -> packed little-endian records:
// [count u32] then per brush: nameLen u32, name UTF-8, w i32, h i32,
// diameter, spacing, angle, roundness, hardness (f32), then w*h gray bytes.
JNIEXPORT jbyteArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeReadAbr(JNIEnv* env, jobject, jbyteArray data) {
    const jsize n = env->GetArrayLength(data);
    std::vector<uint8_t> in(static_cast<size_t>(n));
    env->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte*>(in.data()));
    std::vector<AbrBrush> brushes;
    std::string err;
    if (!readAbr(in.data(), in.size(), brushes, &err)) return nullptr;
    std::vector<uint8_t> out;
    auto u32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k))); };
    auto f32 = [&](float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); };
    u32(uint32_t(brushes.size()));
    for (const AbrBrush& b : brushes) {
        u32(uint32_t(b.name.size()));
        out.insert(out.end(), b.name.begin(), b.name.end());
        u32(uint32_t(b.width)); u32(uint32_t(b.height));
        f32(b.diameter); f32(b.spacing); f32(b.angle); f32(b.roundness); f32(b.hardness);
        out.insert(out.end(), b.gray.begin(), b.gray.end());
    }
    jbyteArray arr = env->NewByteArray(jsize(out.size()));
    if (!arr) return nullptr;
    env->SetByteArrayRegion(arr, 0, jsize(out.size()), reinterpret_cast<const jbyte*>(out.data()));
    return arr;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrushTaper(JNIEnv*, jobject, jlong h, jfloat start, jfloat end,
                                                            jfloat minSize, jfloat fingerPressure) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> q(c->queueMutex);
    c->brush.taperStart = start;
    c->brush.taperEnd = end;
    c->brush.taperMin = minSize;
    c->brush.fingerPressure = fingerPressure;
}

}  // extern "C"
