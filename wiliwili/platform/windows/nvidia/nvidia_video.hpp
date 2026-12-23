#pragma once

#include "video/d3d11_processor.hpp"

namespace wiliwili::video {

class NvidiaVideo final : public D3D11Processor {
public:
    NvidiaVideo(ID3D11Device* device, bool vsr, bool flow, int sharpness = 0);
    ~NvidiaVideo() override;

    // Returning false tells the caller to render directly into the original framebuffer.
    bool draw(ID3D11Texture2D* output, const Playback& video, FrameType type, const Render& render,
              const Repeat& repeat = {}) override;
    void reset() override;
    void setSharpness(int percent) override;
    void discardHistory() override;
    bool flowReady() const override;
    bool vsrRequested() const;
    uint64_t generatedFrames() const;
    std::string status() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace wiliwili::video
