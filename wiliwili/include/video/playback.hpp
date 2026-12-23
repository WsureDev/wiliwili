#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wiliwili::video {

struct Size {
    unsigned w = 0, h = 0;

    bool operator==(Size other) const { return w == other.w && h == other.h; }
    bool valid() const { return w > 0 && h > 0 && w <= 16384 && h <= 16384; }
};

struct Region {
    Size size;
    unsigned x = 0, y = 0;

    bool operator==(Region other) const { return size == other.size && x == other.x && y == other.y; }
    bool fits(Size canvas) const {
        return size.valid() && size.w <= canvas.w && size.h <= canvas.h &&
               x <= canvas.w - size.w && y <= canvas.h - size.h;
    }
};

enum class FrameType { Idle, New, Repeat, Redraw };

struct Playback {
    Size source;
    Size viewport;
    double sourceFps = 0;
    double speed     = 0;
    double uiFps     = 0;
    bool playing     = false;
    bool hdr         = false;
    unsigned left = 0, top = 0;
    unsigned targetFps = 60;

    Region player() const { return {viewport, left, top}; }
    double rate() const { return sourceFps * speed; }

    bool canInterpolate() const {
        return (targetFps == 60 || targetFps == 120 || targetFps == 144) &&
               rate() >= 12 && rate() < 0.99 * targetFps;
    }

    bool hasFrameBudget() const {
        return canInterpolate() && std::isfinite(uiFps) && uiFps > 1.05 * rate();
    }
};

// mpv's video margins are relative to the whole window. Keep the same proportions in its FBO.
// For a small player, let mpv downsample first. NVIDIA can reduce compression artifacts at 1:1.
inline Size vsrInput(const Playback& video, Size window) {
    if (video.hdr || !window.valid() || !video.source.valid() || !video.player().fits(window) ||
        video.viewport.w < 2 || video.viewport.h < 2)
        return {};
    const double scale = std::clamp(std::min(double(video.viewport.w) / video.source.w,
                                            double(video.viewport.h) / video.source.h), 1.0, 4.0);
    auto fit = [scale](unsigned n) { return static_cast<unsigned>(std::ceil(n / scale)); };
    return {fit(window.w), fit(window.h)};
}

// Crop the RGB canvas before NV12 conversion. The driver places its indicator relative to
// the output texture, so that texture must end at the player edge, not behind the sidebar.
inline Region playerOnCanvas(Region player, Size window, Size canvas) {
    if (!window.valid() || !canvas.valid() || !player.fits(window)) return {};
    auto project = [](unsigned n, unsigned input, unsigned output) {
        return (n * output + input / 2) / input;
    };
    unsigned x = project(player.x, window.w, canvas.w);
    unsigned y = project(player.y, window.h, canvas.h);
    unsigned right = project(player.x + player.size.w, window.w, canvas.w);
    unsigned bottom = project(player.y + player.size.h, window.h, canvas.h);
    return {{right - x, bottom - y}, x, y};
}

inline bool canEstimateFlow(Size image) {
    return image.w >= 160 && image.h >= 64 && std::max(image.w, image.h) <= 4096 &&
           uint64_t(image.w) * image.h <= 4096u * 2160u;
}

enum class Picture { Original, Previous, Generate, Hold };

// One source interval of lookahead: display A on arrival of B, then warp A and B
// to successive sample times. Keep the fractional budget across non-integral pairs
// (e.g. 30 -> 144). A render tick can submit at most one picture.
class InterpolationClock {
public:
    void reset() { *this = {}; }

    Picture tick(FrameType type, const Playback& video, double now) {
        if (!video.playing || !video.hasFrameBudget() || !std::isfinite(now) || type == FrameType::Redraw) {
            reset();
            return Picture::Original;
        }
        const double rate = video.rate();
        if (lastTarget != video.targetFps || std::abs(rate - lastRate) > 0.05 * rate) reset();
        const double delta = (now - previous) * rate;
        if (type == FrameType::New) {
            // 50 fps on a 60 Hz display legitimately spans one or two refreshes.
            bool pair = primed && delta >= 0.4 && delta <= std::max(1.65, 1.05 + rate / video.uiFps);
            primed = true;
            previous = now;
            lastRate = rate;
            lastTarget = video.targetFps;
            active = pair;
            if (!pair) {
                credit = 0;
                return Picture::Original;
            }
            // Use measured throughput if the GPU or display falls short. Never accumulate
            // a backlog to replay after a slow frame. Ignore small FPS counter fluctuations.
            double capacity = video.uiFps < 0.95 * video.targetFps ? video.uiFps : video.targetFps;
            double ratio = capacity / rate;
            credit = std::min(credit + ratio - 1.0, std::ceil(ratio));
            // For 30 -> 120 a jittery decoder can alternate three and five UI ticks.
            // A short pair leaves one unused credit for the longer pair that follows.
            steps = 1u + unsigned(credit + 1e-6);
            tickIndex = step = 0;
            // Keep each sample inside the shortest normal interval (25 fps on a 144 Hz
            // display alternates between five and six ticks). Longer intervals repay credit.
            ticksPerPair = std::floor(video.uiFps / rate + 0.02);
            return Picture::Previous;
        }
        if (!active) return Picture::Original;
        if (delta < 0 || delta > 1.25) {
            reset();
            return Picture::Original;
        }
        ++tickIndex;
        // Reuse the last displayed result when rendering the UI faster than the target.
        if (step + 1 >= steps || tickIndex + 0.5 < (step + 1) * ticksPerPair / steps)
            return Picture::Hold;
        ++step;
        credit = std::max(0.0, credit - 1.0);
        return Picture::Generate;
    }

    bool firstSample() const { return step == 1; }
    float fraction() const { return float(step) / float(steps); }

private:
    bool primed = false, active = false;
    double previous = 0, lastRate = 0, credit = 0, ticksPerPair = 0;
    unsigned lastTarget = 0, steps = 1, step = 0, tickIndex = 0;
};

}  // namespace wiliwili::video
