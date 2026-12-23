#ifdef ANDROID
#include "utils/android_video.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <string>
#include <SDL2/SDL.h>
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>

namespace {
std::atomic<bool> surfaceReady{false};
std::atomic<uint64_t> surfaceGeneration{0};
}

extern "C" JNIEXPORT void JNICALL
Java_cn_xfangfang_wiliwili_WiliwiliActivity_nativeOnMpvSurfaceState(JNIEnv *, jclass, jboolean ready) {
    surfaceReady.store(ready == JNI_TRUE);
    surfaceGeneration.fetch_add(1);
}

AndroidVideoSurface::AndroidVideoSurface() {
    preferPerformanceCores();
    auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) {
        return;
    }
    jclass localClass = env->GetObjectClass(activity);
    activityClass = static_cast<jclass>(env->NewGlobalRef(localClass));
    env->DeleteLocalRef(localClass);
    env->DeleteLocalRef(activity);
    auto getter = env->GetStaticMethodID(activityClass, "getMpvSurface", "()Landroid/view/Surface;");
    layoutMethod = env->GetStaticMethodID(activityClass, "setMpvSurfaceLayout", "(IIIIZ)V");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        brls::Logger::error("Android video Surface methods unavailable");
        return;
    }
    jobject localSurface = env->CallStaticObjectMethod(activityClass, getter);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (localSurface) {
        surface = env->NewGlobalRef(localSurface);
        env->DeleteLocalRef(localSurface);
    }
    generation = surfaceGeneration.load();
}

AndroidVideoSurface::~AndroidVideoSurface() {
    if (affinityChanged) {
        sched_setaffinity(0, sizeof(originalAffinity), &originalAffinity);
    }
    auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    if (!env) {
        return;
    }
    if (surface) {
        env->DeleteGlobalRef(surface);
    }
    if (activityClass) {
        env->DeleteGlobalRef(activityClass);
    }
}

void AndroidVideoSurface::preferPerformanceCores() {
    if (sched_getaffinity(0, sizeof(originalAffinity), &originalAffinity) != 0) {
        brls::Logger::error("Cannot read Android render thread CPU affinity");
        return;
    }
    cpu_set_t performanceCores;
    CPU_ZERO(&performanceCores);
    int bestCapacity = 0;
    for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (!CPU_ISSET(cpu, &originalAffinity)) {
            continue;
        }
        std::ifstream capacityFile("/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpu_capacity");
        int capacity = 0;
        if (!(capacityFile >> capacity) || capacity <= 0) {
            continue;
        }
        if (capacity > bestCapacity) {
            bestCapacity = capacity;
            CPU_ZERO(&performanceCores);
        }
        if (capacity == bestCapacity) {
            CPU_SET(cpu, &performanceCores);
        }
    }
    if (bestCapacity == 0 || CPU_EQUAL(&performanceCores, &originalAffinity)) {
        return;
    }
    if (sched_setaffinity(0, sizeof(performanceCores), &performanceCores) == 0) {
        affinityChanged = true;
        brls::Logger::info("Android render thread pinned to {} performance cores", CPU_COUNT(&performanceCores));
    } else {
        brls::Logger::error("Cannot select Android performance CPU cores");
    }
}

bool AndroidVideoSurface::isValid() const {
    return surface && layoutMethod && surfaceReady.load();
}

bool AndroidVideoSurface::needsRebind() const {
    return surfaceReady.load() && generation != surfaceGeneration.load();
}

int64_t AndroidVideoSurface::windowId() const {
    return static_cast<int64_t>(reinterpret_cast<intptr_t>(surface));
}

void AndroidVideoSurface::setVideoSize(int width, int height) {
    videoWidth = width;
    videoHeight = height;
    lastLayout.fill(-1);
}

void AndroidVideoSurface::draw(brls::Rect area, float alpha, float aspect, bool crop, bool stretch, bool mirror) {
    if (!isValid() || area.getWidth() <= 0 || area.getHeight() <= 0) {
        return;
    }
    float ratio = area.getWidth() / area.getHeight();
    if (videoWidth > 0 && videoHeight > 0) {
        ratio = static_cast<float>(videoWidth) / videoHeight;
    }
    if (aspect > 0) {
        ratio = aspect;
    }
    float width = area.getWidth();
    float height = area.getHeight();
    if (!stretch) {
        bool fitWidth = width / height < ratio;
        if (crop) {
            fitWidth = !fitWidth;
        }
        if (fitWidth) {
            height = width / ratio;
        } else {
            width = height * ratio;
        }
    }
    float x = area.getMidX() - width / 2;
    float y = area.getMidY() - height / 2;
    float scale = brls::Application::windowScale;
    int mirrored = 0;
    if (mirror) {
        mirrored = 1;
    }
    std::array<int, 5> layout{static_cast<int>(std::lround(x * scale)), static_cast<int>(std::lround(y * scale)),
                             static_cast<int>(std::lround(width * scale)), static_cast<int>(std::lround(height * scale)), mirrored};
    if (layout != lastLayout) {
        auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
        env->CallStaticVoidMethod(activityClass, layoutMethod, layout[0], layout[1], layout[2], layout[3], mirror);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            brls::Logger::error("Android video Surface layout failed");
        } else {
            lastLayout = layout;
        }
    }

    // Punch a transparent hole into the SDL UI layer, before drawing its OSD and danmaku.
    auto *vg = brls::Application::getNVGContext();
    nvgSave(vg);
    nvgIntersectScissor(vg, area.getMinX(), area.getMinY(), area.getWidth(), area.getHeight());
    nvgGlobalCompositeOperation(vg, NVG_COPY);
    nvgBeginPath(vg);
    nvgRect(vg, x, y, width, height);
    float coverAlpha = std::clamp(1.0f - alpha, 0.0f, 1.0f);
    nvgFillColor(vg, nvgRGBAf(0, 0, 0, coverAlpha));
    nvgFill(vg);
    nvgRestore(vg);
}
#endif
