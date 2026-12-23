#pragma once

#include <functional>
#include <memory>
#include <string>
#include "view/nvidia_video_policy.hpp"

struct ID3D11Device;
struct ID3D11Texture2D;

namespace wiliwili::video {

// All calls run on the same render thread as libmpv. Never retain a swap chain buffer.
class NvidiaVideo {
public:
    using Render = std::function<bool(ID3D11Texture2D*)>;
    // libmpv still needs to consume display-sync repeats, even when the pixels are cached.
    using Repeat = std::function<bool()>;

    NvidiaVideo(ID3D11Device* device, bool vsr, bool flow, int sharpness = 0);
    ~NvidiaVideo();

    // Returning false tells the caller to render directly into the original framebuffer.
    bool draw(ID3D11Texture2D* output, const Playback& video, FrameType type, const Render& render,
              const Repeat& repeat = {});
    void reset();
    void setSharpness(int percent);
    void discardHistory();
    bool flowReady() const;
    bool vsrRequested() const;
    uint64_t generatedFrames() const;
    std::string status() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace wiliwili::video
