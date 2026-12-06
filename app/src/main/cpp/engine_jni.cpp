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
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "drouin/document.h"
#include "drouin/fileio.h"
#include "drouin/view.h"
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

EngineContext* makeContext(std::unique_ptr<Document> doc) {
    auto* c = new EngineContext();
    c->view.setCanvasSize(float(doc->width()), float(doc->height()));
    c->doc = std::move(doc);
    return c;
}

void smooth(float& v, float sample) { v += (sample - v) * 0.1f; }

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

    const int uploads = c->renderer.draw(*c->doc, view);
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

// Returns [canUndo, canRedo, zoom, rotationRadians, canvasW, canvasH, mirrored, prediction]
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeState(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    float v[8];
    {
        std::lock_guard<std::mutex> lock(c->docMutex);
        c->drainLocked();
        v[0] = c->doc->canUndo() ? 1.f : 0.f;
        v[1] = c->doc->canRedo() ? 1.f : 0.f;
        v[4] = float(c->doc->width());
        v[5] = float(c->doc->height());
        std::lock_guard<std::mutex> q(c->queueMutex);
        v[2] = c->view.zoom();
        v[3] = c->view.rotation();
        v[6] = c->view.mirrored() ? 1.f : 0.f;
        v[7] = c->predictionOn ? 1.f : 0.f;
    }
    jfloatArray out = env->NewFloatArray(8);
    env->SetFloatArrayRegion(out, 0, 8, v);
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

}  // extern "C"
