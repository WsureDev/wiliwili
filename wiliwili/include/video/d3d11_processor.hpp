#pragma once

#include <functional>
#include <memory>
#include <string>
#include "video/playback.hpp"

struct ID3D11Device;
struct ID3D11Texture2D;

namespace wiliwili::video {

// Called on the libmpv render thread. Textures are borrowed for a single draw.
// Return false to let the player render the original picture into the swap chain.
class D3D11Processor {
public:
    using Render = std::function<bool(ID3D11Texture2D*)>;
    using Repeat = std::function<bool()>;

    virtual ~D3D11Processor() = default;
    virtual bool draw(ID3D11Texture2D* output, const Playback& video, FrameType type,
                      const Render& render, const Repeat& repeat = {}) = 0;
    virtual void reset() = 0;
    virtual void discardHistory() = 0;
    virtual void setSharpness(int percent) = 0;
    virtual bool flowReady() const = 0;
    virtual std::string status() const = 0;
};

struct ProcessorSelection {
    std::unique_ptr<D3D11Processor> processor;
    unsigned targetFps = 0;
};

// Supplied by the selected Windows backend. An empty selection disables processing.
ProcessorSelection createD3D11Processor(ID3D11Device* device);

}  // namespace wiliwili::video
