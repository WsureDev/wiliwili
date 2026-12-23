#pragma once

#ifdef ANDROID
#include <array>
#include <cstdint>
#include <jni.h>
#include <sched.h>
#include "video/native_surface.hpp"

class AndroidVideoSurface final : public wiliwili::video::NativeSurface {
public:
    AndroidVideoSurface();
    ~AndroidVideoSurface() override;
    bool isValid() const;
    bool needsRebind() const override;
    int64_t windowId() const;
    void setVideoSize(int width, int height) override;
    void draw(brls::Rect area, float alpha, float aspect, bool crop, bool stretch, bool mirror) override;

private:
    void preferPerformanceCores();
    cpu_set_t originalAffinity{};
    bool affinityChanged = false;
    jobject surface = nullptr;
    jclass activityClass = nullptr;
    jmethodID layoutMethod = nullptr;
    uint64_t generation = 0;
    int videoWidth = 0;
    int videoHeight = 0;
    std::array<int, 5> lastLayout{-1, -1, -1, -1, -1};
};
#endif
