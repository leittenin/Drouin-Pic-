// JNI bridge between Kotlin (com.drouin.pic.engine.NativeEngine) and the engine.
//
// Threading: input arrives on the UI thread, drawing happens on the GLSurfaceView
// thread, saving on a background thread. Every call takes the context mutex, so
// the document is only touched by one thread at a time. Saving holds the lock only
// to take a snapshot (cheap: it copies tile pointers); compression runs unlocked.
#include <jni.h>
#include <android/log.h>

#include <cmath>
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

struct EngineContext {
    std::mutex mutex;
    std::unique_ptr<Document> doc;
    ViewTransform view;
    GlRenderer renderer;
    BrushParams brush;
    int screenW = 0, screenH = 0;
    bool viewFitted = false;
};

EngineContext* ctx(jlong h) { return reinterpret_cast<EngineContext*>(h); }

std::string str(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out(c);
    env->ReleaseStringUTFChars(s, c);
    return out;
}

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeCreate(JNIEnv*, jobject, jint w, jint h) {
    auto* c = new EngineContext();
    c->doc = std::make_unique<Document>(w, h);
    return reinterpret_cast<jlong>(c);
}

JNIEXPORT jlong JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeLoad(JNIEnv* env, jobject, jstring path) {
    std::string err;
    auto doc = loadDocument(str(env, path), &err);
    if (!doc) {
        LOGI("load failed: %s", err.c_str());
        return 0;
    }
    auto* c = new EngineContext();
    c->doc = std::move(doc);
    return reinterpret_cast<jlong>(c);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeDestroy(JNIEnv*, jobject, jlong h) {
    delete ctx(h);  // GL objects die with the context; nothing to release here
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSurfaceCreated(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->renderer.onContextCreated(*c->doc);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSurfaceChanged(JNIEnv*, jobject, jlong h, jint w, jint hh) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->renderer.onResize(w, hh);
    if (!c->viewFitted) {
        c->view.fit(float(w), float(hh), float(c->doc->width()), float(c->doc->height()));
        c->viewFitted = true;
    } else if (w != c->screenW || hh != c->screenH) {
        // Rotation / window resize: keep whatever was at the centre at the centre.
        c->view.applyGesture({c->screenW * 0.5f, c->screenH * 0.5f}, {w * 0.5f, hh * 0.5f}, 1.0f, 0.0f);
    }
    c->screenW = w;
    c->screenH = hh;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeDrawFrame(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->renderer.draw(*c->doc, c->view);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSetBrush(
        JNIEnv*, jobject, jlong h, jfloat size, jfloat opacity, jfloat flow, jfloat hardness,
        jfloat spacing, jfloat stabilization, jfloat pressureSize, jfloat pressureOpacity,
        jfloat r, jfloat g, jfloat b, jboolean erase) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    BrushParams& p = c->brush;
    p.size = size;
    p.opacity = opacity;
    p.flow = flow;
    p.hardness = hardness;
    p.spacing = spacing;
    p.stabilization = stabilization;
    p.pressureSize = pressureSize;
    p.pressureOpacity = pressureOpacity;
    p.color = {r, g, b, 1};
    p.tool = erase ? BlendTool::Erase : BlendTool::Paint;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeBegin(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->doc->beginStroke(c->brush);
}

// samples: [screenX, screenY, pressure, tilt, orientation, timeMs] * count
JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeAdd(JNIEnv* env, jobject, jlong h,
                                                         jfloatArray samples, jint count) {
    auto* c = ctx(h);
    jfloat* s = env->GetFloatArrayElements(samples, nullptr);
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        for (int i = 0; i < count; ++i) {
            const float* p = s + i * 6;
            const Vec2 cp = c->view.screenToCanvas({p[0], p[1]});
            InputSample in;
            in.x = cp.x;
            in.y = cp.y;
            in.pressure = p[2];
            // Android reports tilt from vertical and orientation; store as x/y tilt.
            in.tiltX = std::sin(p[4]) * p[3];
            in.tiltY = -std::cos(p[4]) * p[3];
            in.timeMs = p[5];
            c->doc->strokeInput(in);
        }
    }
    env->ReleaseFloatArrayElements(samples, s, JNI_ABORT);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeEnd(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->doc->endStroke();
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeStrokeCancel(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->doc->cancelStroke();
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeUndo(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->doc->undo();
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeRedo(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->doc->redo();
}

// Returns [canUndo, canRedo, zoom, rotationRadians, canvasW, canvasH]
JNIEXPORT jfloatArray JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeState(JNIEnv* env, jobject, jlong h) {
    auto* c = ctx(h);
    float v[6];
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        v[0] = c->doc->canUndo() ? 1.f : 0.f;
        v[1] = c->doc->canRedo() ? 1.f : 0.f;
        v[2] = c->view.zoom();
        v[3] = c->view.rotation();
        v[4] = float(c->doc->width());
        v[5] = float(c->doc->height());
    }
    jfloatArray out = env->NewFloatArray(6);
    env->SetFloatArrayRegion(out, 0, 6, v);
    return out;
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeGesture(JNIEnv*, jobject, jlong h, jfloat fx, jfloat fy,
                                                       jfloat tx, jfloat ty, jfloat scale, jfloat dRot) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->view.applyGesture({fx, fy}, {tx, ty}, scale, dRot);
}

JNIEXPORT void JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeFitView(JNIEnv*, jobject, jlong h) {
    auto* c = ctx(h);
    std::lock_guard<std::mutex> lock(c->mutex);
    if (c->screenW > 0)
        c->view.fit(float(c->screenW), float(c->screenH), float(c->doc->width()), float(c->doc->height()));
}

JNIEXPORT jboolean JNICALL
Java_com_drouin_pic_engine_NativeEngine_nativeSave(JNIEnv* env, jobject, jlong h, jstring path) {
    auto* c = ctx(h);
    DocumentSnapshot snap;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        snap = c->doc->snapshot();  // safe mid-stroke, never interrupts drawing
    }
    std::string err;
    const bool ok = saveDocument(snap, str(env, path), &err);
    if (!ok) LOGI("save failed: %s", err.c_str());
    return ok;
}

}  // extern "C"
