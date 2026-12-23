#pragma once

#include <memory>
#include <string>
#include <borealis/core/geometry.hpp>
#include <mpv/client.h>

namespace wiliwili::video {

// A system compositor owns the video plane. The UI still belongs to Borealis.
class NativeSurface {
public:
    virtual ~NativeSurface() = default;
    virtual bool needsRebind() const = 0;
    virtual void setVideoSize(int width, int height) = 0;
    virtual void draw(brls::Rect area, float alpha, float aspect, bool crop, bool stretch, bool mirror) = 0;
};

// Before mpv_initialize, configure platform decoding and optional native output.
// A null surface keeps the normal libmpv renderer, including copy-back decoders.
std::unique_ptr<NativeSurface> configureNativeOutput(mpv_handle* player, bool hardware, bool cache,
                                                     std::string& decoder);

}  // namespace wiliwili::video
