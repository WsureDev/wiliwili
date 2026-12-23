#include "view/nvidia_video_policy.hpp"

#include <cassert>
#include <cstdio>
#include <limits>

using namespace wiliwili::video;

static Playback playback(double fps, double display, double speed = 1.0) {
    return {{1280, 720}, {1920, 1080}, fps, speed, display, true, false};
}

static void simulate(double fps, unsigned display, unsigned target, double speed = 1.0, bool jitter = false) {
    auto v = playback(fps, display, speed);
    v.targetFps = target;
    InterpolationClock clock;
    int last = -1;
    unsigned generated = 0;
    double visible = -1;
    constexpr unsigned seconds = 20;
    for (unsigned tick = 0; tick <= seconds * display; ++tick) {
        double now = double(tick) / display;
        int source = int(std::floor(now * v.rate() + 1e-7));
        // Delay every other 30 fps frame by a single display tick.
        if (jitter && source % 2 && tick % 4 == 0) --source;
        FrameType type = source != last ? FrameType::New : tick % 2 ? FrameType::Idle : FrameType::Repeat;
        auto picture = clock.tick(type, v, now);
        double next = visible;
        if (picture == Picture::Original) next = source;
        if (picture == Picture::Previous) {
            assert(type == FrameType::New && source > 0);
            next = source - 1;
        }
        if (picture == Picture::Generate) {
            assert(type != FrameType::New && source > 0);
            assert(clock.fraction() > 0 && clock.fraction() < 1);
            next = source - 1 + clock.fraction();
            assert(next > visible);
            ++generated;
        }
        assert(next >= visible && next <= source);
        visible = next;
        last = source;
    }
    const double budget = v.hasFrameBudget() ? (std::min(display, target) / v.rate() - 1.0) * (last - 1) : 0.0;
    std::printf("%.3f fps x %.2f at %u Hz -> %u%s: %u generated (budget %.1f)\n",
                fps, speed, display, target, jitter ? " jitter" : "", generated, budget);
    std::fflush(stdout);
    if (!v.hasFrameBudget()) assert(generated == 0);
    else assert(std::abs(double(generated) - budget) <= 3);
}
int main() {
    auto v = playback(30, 60);
    assert((vsrInput(v, {1920, 1080}) == Size{1280, 720}));
    v.viewport = {960, 540};
    assert((vsrInput(v, {1920, 1080}) == Size{1920, 1080}));  // downsample in mpv, then 1:1
    v.source = {640, 360};
    assert((vsrInput(v, {1920, 1080}) == Size{1280, 720}));
    v.left = 120;
    v.top = 60;
    assert((playerOnCanvas(v.player(), {1920, 1080}, {1280, 720}) == Region{{640, 360}, 80, 40}));
    v.left = 961;
    assert(!vsrInput(v, {1920, 1080}).valid());
    v.left = v.top = 0;
    v.source = {1920, 1080};
    v.viewport = {1920, 1080};
    assert(vsrInput(v, v.viewport) == v.viewport);
    v.viewport = {3840, 2160};
    assert((vsrInput(v, v.viewport) == Size{1920, 1080}));
    v.hdr = true;
    assert(!vsrInput(v, v.viewport).valid());
    v.hdr = false;
    v.source = {};
    assert(!vsrInput(v, v.viewport).valid());
    v.source = {320, 180};
    assert((vsrInput(v, v.viewport) == Size{960, 540}));  // at most 4x
    v.source = {720, 1280};
    v.viewport = {1081, 1921};
    Size odd = vsrInput(v, v.viewport);
    assert(odd.valid() && playerOnCanvas(v.player(), v.viewport, odd).size == odd);
    for (unsigned i = 0; i < 500; ++i) {
        Region screen{{957 + i, 539 + i}, 37, 11};
        auto projected = playerOnCanvas(screen, {1921, 1081}, {1281, 721});
        assert(projected.fits({1281, 721}));
        assert(projected.x == 25 && projected.y == 7);
    }
    assert(!canEstimateFlow({32, 32}));
    assert(!canEstimateFlow({7680, 4320}));
    assert(canEstimateFlow({3840, 2160}));
    assert(canEstimateFlow({1080, 1920}));

    for (unsigned target : {60u, 120u, 144u}) {
        for (double fps : {23.976, 24., 25., 29.97, 30., 50., 59.94, 60.}) {
            simulate(fps, target, target);
            simulate(fps, 144, target);
        }
    }
    simulate(30, 60, 144);
    simulate(30, 120, 120, 1, true);
    simulate(30, 120, 144);
    simulate(30, 144, 120, 2);
    simulate(30, 120, 60, 0.5);
    simulate(30, 30, 60);
    simulate(0, 60, 60);
    InterpolationClock clock;
    v = playback(30, 120);
    v.targetFps = 120;
    assert(clock.tick(FrameType::New, v, 0) == Picture::Original);
    assert(clock.tick(FrameType::New, v, .033) == Picture::Previous);
    for (int i = 1; i <= 3; ++i) {
        assert(clock.tick(FrameType::Repeat, v, .033 + i / 120.) == Picture::Generate);
        assert(clock.firstSample() == (i == 1) && clock.fraction() == i * 0.25f);
    }
    assert(clock.tick(FrameType::New, v, .066) == Picture::Previous);
    v.playing = false;
    assert(clock.tick(FrameType::Idle, v, .069) == Picture::Original);
    v.playing = true;
    assert(clock.tick(FrameType::New, v, .099) == Picture::Original);
    assert(clock.tick(FrameType::Redraw, v, .100) == Picture::Original);
    assert(clock.tick(FrameType::New, v, .132) == Picture::Original);
    assert(clock.tick(FrameType::New, v, 2.0) == Picture::Original);
    assert(clock.tick(FrameType::New, v, 2.001) == Picture::Original);
    assert(clock.tick(FrameType::New, v, 2.034) == Picture::Previous);
    v.targetFps = 60;
    assert(clock.tick(FrameType::Idle, v, 2.040) == Picture::Original);
    v.speed = 2;
    assert(!v.hasFrameBudget());
    v.speed = std::numeric_limits<double>::quiet_NaN();
    assert(!v.hasFrameBudget());
    assert(clock.tick(FrameType::New, v, 3.0) == Picture::Original);
}
