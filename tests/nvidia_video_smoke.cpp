// Standalone Windows test. Only this test reads back images. No network, Bilibili account or media required.
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../wiliwili/platform/windows/nvidia/nvidia_video.hpp"
#include "../wiliwili/platform/windows/nvidia/nvidia_video_d3d11.hpp"

using Microsoft::WRL::ComPtr;
using namespace wiliwili::video;

static bool compileShaders() {
    struct Entry {
        const char* name;
        const char* profile;
    };
    const Entry entries[] = {{"fullscreen", "vs_5_0"}, {"present", "ps_5_0"},
                             {"sharpen", "ps_5_0"},
                             {"checkCut", "cs_5_0"}, {"interpolateFrame", "ps_5_0"}};
    const D3D_SHADER_MACRO cut[] = {{"CHECK_CUT", "1"}, {nullptr, nullptr}};
    for (auto entry : entries) {
        ComPtr<ID3DBlob> bytecode, error;
        HRESULT hr = D3DCompile(videoShaders, sizeof(videoShaders) - 1, "nvidia_video",
                                entry.profile[0] == 'c' ? cut : nullptr, nullptr, entry.name, entry.profile,
                                D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                                bytecode.GetAddressOf(), error.GetAddressOf());
        if (error) std::fputs(static_cast<const char*>(error->GetBufferPointer()), stderr);
        if (FAILED(hr)) return false;
        std::printf("%s: compiled (%zu bytes)\n", entry.name, size_t(bytecode->GetBufferSize()));
    }
    return true;
}

// Use known bidirectional S10.5 fields to check the actual shader passes independently of NVOFA.
// The odd dimensions deliberately exercise the last partial 4x4 block in each direction.
static bool verifyPixels(ID3D11Device* device, ID3D11DeviceContext* ctx) {
    constexpr Size size{197, 121};
    constexpr Size grid{(size.w + 3) / 4, (size.h + 3) / 4};
    d3d11::Shaders shaders;
    d3d11::Surface a, b, f, r, cut, mid, display;
    if (!shaders.init(device, true, true) || !shaders.sampler || !shaders.sharpen ||
        !a.image(device, size) || !b.image(device, size) || !mid.image(device, size) ||
        !f.create(device, grid, DXGI_FORMAT_R16G16_SINT, D3D11_BIND_SHADER_RESOURCE) ||
        !r.create(device, grid, DXGI_FORMAT_R16G16_SINT, D3D11_BIND_SHADER_RESOURCE) ||
        !cut.create(device, {1, 1}, DXGI_FORMAT_R32_UINT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS) ||
        !display.create(device, size, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET))
        return false;
    D3D11_TEXTURE2D_DESC desc{};
    display.texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf()))) return false;
    auto pattern = [](int x, int y) {
        return (((x + 21) / 7) ^ ((y + 18) / 9)) & 1 ? 0xfff0e8cbu : 0xff07152cu;
    };
    auto vector = [](int x, int y) { return uint16_t(x * 32) | (uint32_t(uint16_t(y * 32)) << 16); };
    struct Scenario {
        int dx, dy;
        bool conflict, sceneChange;
    };
    const Scenario cases[] = {{0, 0, false, false}, {6, 0, false, false}, {-4, 6, false, false},
                              {6, 0, true, false}, {6, 0, false, true}};
    std::vector<uint32_t> older(size.w * size.h), newer(older.size());
    for (auto c : cases) {
        for (int y = 0; y < int(size.h); ++y) {
            for (int x = 0; x < int(size.w); ++x) {
                older[y * size.w + x] = pattern(x, y);
                newer[y * size.w + x] = c.sceneChange ? 0xffffffffu : pattern(x - c.dx, y - c.dy);
            }
        }
        std::vector<uint32_t> forward(grid.w * grid.h, vector(c.dx, c.dy));
        std::vector<uint32_t> backward(forward.size(), c.conflict ? vector(c.dx, c.dy) : vector(-c.dx, -c.dy));
        ctx->UpdateSubresource(a.texture.Get(), 0, nullptr, older.data(), 4 * size.w, 0);
        ctx->UpdateSubresource(b.texture.Get(), 0, nullptr, newer.data(), 4 * size.w, 0);
        ctx->UpdateSubresource(f.texture.Get(), 0, nullptr, forward.data(), 4 * grid.w, 0);
        ctx->UpdateSubresource(r.texture.Get(), 0, nullptr, backward.data(), 4 * grid.w, 0);
        shaders.detectCut(ctx, a, b, f, r, cut);
        shaders.synthesize(ctx, size, a, b, f, r, cut, mid, 0.5f);
        shaders.blit(ctx, display.rtv.Get(), size, mid.srv.GetAddressOf(), 1);
        ctx->CopyResource(staging.Get(), display.texture.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
        unsigned bad = 0;
        const int mx = std::abs(c.dx / 2), my = std::abs(c.dy / 2);
        for (int y = 0; y < int(size.h); ++y) {
            auto row = static_cast<const unsigned char*>(map.pData) + y * map.RowPitch;
            for (int x = 0; x < int(size.w); ++x) {
                bool edge = x < mx || x >= int(size.w) - mx || y < my || y >= int(size.h) - my;
                auto rgb = edge || c.conflict || c.sceneChange ? pattern(x, y) : pattern(x - c.dx / 2, y - c.dy / 2);
                for (int k = 0; k < 3; ++k) {
                    if (std::abs(int(row[4 * x + k]) - int((rgb >> (16 - k * 8)) & 255)) > 1) {
                        ++bad;
                        break;
                    }
                }
            }
        }
        ctx->Unmap(staging.Get(), 0);
        std::printf("Motion (%d,%d), conflict=%d, cut=%d: %u/%u incorrect pixels\n", c.dx, c.dy, int(c.conflict),
                    int(c.sceneChange), bad, size.w * size.h);
        if (bad) return false;
    }
    // A soft edge between coloured patches and a flat area with two code values of noise.
    // The first and last pixels also catch an out-of-bounds read from the opposite edge.
    auto level = [](unsigned x) {
        if (x < 80) return 60 + int(x % 3);
        if (x < 84) return 68 + int(x - 80) * 18;
        return 130;
    };
    for (unsigned y = 0; y < size.h; ++y)
        for (unsigned x = 0; x < size.w; ++x)
            older[y * size.w + x] = 0xff241700u + level(x) * 0x010101u;
    ctx->UpdateSubresource(a.texture.Get(), 0, nullptr, older.data(), 4 * size.w, 0);
    for (int amount : {0, 25, 50, 75, 100}) {
        auto params = shaders.detailParams(device, amount, 2.f);
        if (bool(params) != (amount != 0)) return false;
        shaders.blit(ctx, display.rtv.Get(), size, a.srv.GetAddressOf(), 1, 0, 0, params.Get());
        ctx->CopyResource(staging.Get(), display.texture.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
        unsigned bad = 0, changed = 0;
        for (unsigned y = 0; y < size.h; ++y) {
            auto row = static_cast<const unsigned char*>(map.pData) + y * map.RowPitch;
            for (unsigned x = 0; x < size.w; ++x) {
                const auto* rgb = row + 4 * x;
                int delta = int(rgb[2]) - level(x);
                changed += delta != 0;
                bad += (rgb[0] - rgb[2] != 36 || rgb[1] - rgb[2] != 23 || rgb[3] != 255 ||
                        std::abs(delta) > amount * 16 / 100 || rgb[2] < 60 || rgb[2] > 130 ||
                        ((x < 78 || x >= 86) && delta) || (x == 80 && amount && delta >= 0));
            }
        }
        ctx->Unmap(staging.Get(), 0);
        std::printf("Sharpness %d%%: %u changed, %u bad pixels\n", amount, changed, bad);
        if (bad || ((changed > 0) != (amount > 0))) return false;
    }
    return true;
}

// Wide grey margins provide stable samples even if the driver sharpens or alters moving details.
static bool renderPattern(ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, unsigned frame) {
    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) return false;
    std::vector<uint32_t> pixels(desc.Width * desc.Height);
    for (unsigned y = 0; y < desc.Height; ++y) {
        for (unsigned x = 0; x < desc.Width; ++x) {
            unsigned grey = (x < desc.Width / 2) ? 32 : 224;
            if (x >= desc.Width / 4 && x < 3 * desc.Width / 4)
                grey = (((x + 4 * frame) / 19) ^ (y / 13)) & 1 ? 184 : 52;
            pixels[y * desc.Width + x] = 0xff000000u | (grey * 0x010101u);
        }
    }
    ctx->UpdateSubresource(tex, 0, nullptr, pixels.data(), desc.Width * 4, 0);
    return true;
}

static bool checkImage(ID3D11DeviceContext* ctx, ID3D11Texture2D* image, ID3D11Texture2D* staging, Size size) {
    ctx->CopyResource(staging, image);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) return false;
    auto row = static_cast<const unsigned char*>(map.pData) + (size.h / 2) * map.RowPitch;
    unsigned dark = row[4 * (size.w / 8)], light = row[4 * (7 * size.w / 8)];
    ctx->Unmap(staging, 0);
    if (dark <= 80 && light >= 174) return true;
    std::fprintf(stderr, "Unexpected output levels: %u and %u\n", dark, light);
    return false;
}

// Without an OSD draw, the last blit's rasterizer state survives into libmpv's next frame.
static bool acceptsBothWindings(ID3D11DeviceContext* ctx) {
    ComPtr<ID3D11RasterizerState> state;
    ctx->RSGetState(state.GetAddressOf());
    D3D11_RASTERIZER_DESC desc{};
    if (state) state->GetDesc(&desc);
    return desc.CullMode == D3D11_CULL_NONE;
}

// Check that cropping moves with the player, even at 1:1 and with an odd-sized RGB viewport.
// Bright margins would be visible if the VP or final blit still used the full window.
static int checkPlayerArea(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* image,
                           ID3D11Texture2D* staging, Playback video) {
    NvidiaVideo backend(device, true, false);
    Size window = video.viewport;
    for (Region area : {Region{{960, 540}, 80, 90}, Region{window}, Region{{640, 360}, 160, 180},
                        Region{{641, 361}, 400, 33}, Region{{641, 361}, 18, 23}}) {
        video.viewport = area.size;
        video.left = area.x;
        video.top = area.y;
        ctx->RSSetState(nullptr); // D3D11 defaults to back-face culling.
        bool sourceVisible = false;
        auto render = [&](ID3D11Texture2D* tex) {
            sourceVisible = acceptsBothWindings(ctx);
            D3D11_TEXTURE2D_DESC d{};
            tex->GetDesc(&d);
            Region src = playerOnCanvas(area, window, {d.Width, d.Height});
            std::vector<uint32_t> pixels(d.Width * d.Height, 0xffffffff);
            for (unsigned y = 0; y < src.size.h; ++y) {
                auto line = pixels.data() + (y + src.y) * d.Width + src.x;
                for (unsigned x = 0; x < src.size.w; ++x)
                    line[x] = x < src.size.w / 2 ? 0xff303030 : 0xffb0b0b0;
            }
            ctx->UpdateSubresource(tex, 0, nullptr, pixels.data(), d.Width * 4, 0);
            return true;
        };
        if (!backend.draw(image, video, FrameType::New, render) || !backend.vsrRequested()) return 2;
        if (!sourceVisible || !acceptsBothWindings(ctx)) {
            std::fprintf(stderr, "Video triangle can be culled when the OSD is hidden\n");
            return 1;
        }
        // The UI is flushed after the video, using the viewport left by the final blit.
        D3D11_VIEWPORT ui{};
        UINT count = 1;
        ctx->RSGetViewports(&count, &ui);
        if (count != 1 || ui.TopLeftX != 0 || ui.TopLeftY != 0 || ui.Width != window.w || ui.Height != window.h) {
            std::fprintf(stderr, "UI viewport %.0fx%.0f at (%.0f,%.0f), expected %ux%u at origin\n",
                         ui.Width, ui.Height, ui.TopLeftX, ui.TopLeftY, window.w, window.h);
            return 1;
        }
        ctx->CopyResource(staging, image);
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) return 1;
        unsigned bad = 0;
        for (unsigned y = 0; y < window.h; ++y) {
            auto row = static_cast<const unsigned char*>(map.pData) + y * map.RowPitch;
            for (unsigned x = 0; x < window.w; ++x) {
                unsigned col = x - area.x, line = y - area.y;
                int level = row[4 * x];
                if (col >= area.size.w || line >= area.size.h) bad += level != 0;
                else if (line == area.size.h / 2 && (col == 8 || col == area.size.w - 9))
                    bad += std::abs(level - (col == 8 ? 48 : 176)) > 16;
            }
        }
        ctx->Unmap(staging, 0);
        std::printf("Player %ux%u at (%u,%u): %u bad samples\n", area.size.w, area.size.h, area.x, area.y, bad);
        if (bad) return 1;
    }
    return 0;
}

// Test the hardware motion vectors as well as the shaders. Pan a non-repeating texture eight
// pixels per input frame. One pair must yield distinct two-, four- and six-pixel shifts.
static int checkFlowMotion(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* image,
                           ID3D11Texture2D* staging, Playback video) {
    NvidiaVideo backend(device, false, true);
    video.targetFps = 120;
    video.uiFps = 120;
    auto size = video.viewport;
    auto grey = [](unsigned x, unsigned y) {
        unsigned tile = (x / 7) * 73856093u ^ (y / 9) * 19349663u;
        return 32 + int((tile * (tile + 31u) >> 24) * 3 / 4);
    };
    std::vector<uint32_t> pixels(size.w * size.h);
    for (unsigned frame = 0; frame < 6; ++frame) {
        unsigned shift = 8 * frame;
        for (unsigned y = 0; y < size.h; ++y)
            for (unsigned x = 0; x < size.w; ++x)
                pixels[y * size.w + x] = 0xff000000u | (grey(x + shift, y) * 0x010101u);
        if (!backend.draw(image, video, FrameType::New, [&](ID3D11Texture2D* tex) {
                ctx->UpdateSubresource(tex, 0, nullptr, pixels.data(), size.w * 4, 0);
                return true;
            })) return 2;
        if (!frame) {
            Sleep(31);
            continue;
        }
        for (unsigned sample = 1; sample <= 3; ++sample) {
            if (!backend.draw(image, video, FrameType::Idle, [](ID3D11Texture2D*) { return false; })) return 1;
            if (backend.generatedFrames() != sample) return backend.flowReady() ? 1 : 2;
            ctx->CopyResource(staging, image);
            D3D11_MAPPED_SUBRESOURCE map{};
            if (FAILED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &map))) return 1;
            double generated = 0, repeated = 0;
            for (unsigned y = 32; y < size.h - 32; ++y) {
                auto row = static_cast<const unsigned char*>(map.pData) + y * map.RowPitch;
                for (unsigned x = 32; x < size.w - 32; ++x) {
                    int expected = grey(x + shift - 8 + sample * 2, y);
                    generated += std::abs(row[x * 4] - expected);
                    repeated += std::abs(grey(x + shift - 8, y) - expected);
                }
            }
            ctx->Unmap(staging, 0);
            double count = (size.w - 64) * (size.h - 64);
            std::printf("NVOF 8px pan, %upx: MAE %.3f, repeated frame MAE %.3f\n", sample * 2,
                        generated / count, repeated / count);
            if (generated >= 0.7 * repeated) return 1;
        }
        return 0;
    }
    return 2;
}

// 0 = exercised, 2 = unavailable or insufficient frame budget, 1 = incorrect output.
static int checkPass(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11Texture2D* image,
                     ID3D11Texture2D* staging, Playback video, bool vsr, bool flow) {
    NvidiaVideo backend(device, vsr, flow, 50);
    std::printf("Testing VSR=%d NVOF=%d\n", int(vsr), int(flow));
    for (unsigned i = 0; i < 8; ++i) {
        auto render = [&](ID3D11Texture2D* tex) { return renderPattern(ctx, tex, i); };
        if (!backend.draw(image, video, FrameType::New, render)) {
            std::printf("Bypassed: %s\n", backend.status().c_str());
            return 2;
        }
        if (!checkImage(ctx, image, staging, video.viewport)) return 1;
        Sleep(15);
        bool skipped = false;
        auto repeat = [&]() { skipped = true; return true; };
        FrameType type = (i % 2 == 0) ? FrameType::Repeat : FrameType::Idle;
        if (!backend.draw(image, video, type, render, repeat) ||
            !checkImage(ctx, image, staging, video.viewport))
            return 1;
        if (skipped != (backend.flowReady() && type == FrameType::Repeat)) return 1;
        Sleep(15);
    }
    std::string status = backend.status();
    std::printf("Output levels OK. %s\n", status.c_str());
    if (flow && (!backend.flowReady() || !backend.generatedFrames())) return 2;
    if (vsr && !backend.vsrRequested()) return 2;
    backend.discardHistory();
    video.playing = false;
    auto total = backend.generatedFrames();
    if (!backend.draw(image, video, FrameType::Redraw, [&](ID3D11Texture2D* tex) {
            return renderPattern(ctx, tex, 0);
        }) || backend.generatedFrames() != total)
        return 1;
    for (int value : {0, 75, 0, 50}) {
        backend.setSharpness(value);
        // No new picture or flow computation is needed to adjust a paused stream.
        if (!backend.draw(image, video, FrameType::Idle, [](ID3D11Texture2D*) { return false; }) ||
            backend.generatedFrames() != total || backend.vsrRequested() != vsr ||
            (backend.status().find("Sharp ") != std::string::npos) != (vsr && value > 0))
            return 1;
    }
    video.hdr = true;
    if (backend.draw(image, video, FrameType::New, [](ID3D11Texture2D*) { return true; })) return 1;
    backend.reset();
    return backend.generatedFrames() == 0 && SUCCEEDED(device->GetDeviceRemovedReason()) ? 0 : 1;
}

int main() {
    if (!compileShaders()) return 1;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    auto createDevice = [&](D3D_DRIVER_TYPE driver) {
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        return SUCCEEDED(D3D11CreateDevice(nullptr, driver, nullptr, 0, &level, 1, D3D11_SDK_VERSION,
                                           device.ReleaseAndGetAddressOf(), nullptr, ctx.ReleaseAndGetAddressOf()));
    };
    bool hardware = createDevice(D3D_DRIVER_TYPE_HARDWARE);
    if (!hardware && !createDevice(D3D_DRIVER_TYPE_WARP)) {
        std::puts("No D3D11 feature level 11 device on this desktop.");
        return 2;
    }
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC adapterDesc{};
    if (SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(adapter.GetAddressOf())) &&
        SUCCEEDED(adapter->GetDesc(&adapterDesc))) {
        char name[512]{};
        if (WideCharToMultiByte(CP_UTF8, 0, adapterDesc.Description, -1, name, sizeof(name), nullptr, nullptr))
            std::printf("D3D11 adapter: %s (vendor %04x)\n", name, adapterDesc.VendorId);
    }
    if (!verifyPixels(device.Get(), ctx.Get())) return 1;
    if (!hardware) {
        std::puts("Pixel checks completed on WARP. No hardware D3D11 device.");
        return 2;
    }
    Playback video{{640, 360}, {1280, 720}, 30, 1, 60, true, false};
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = video.viewport.w;
    desc.Height = video.viewport.h;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> image, staging;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, image.GetAddressOf()))) return 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf()))) return 1;
    int result = checkPlayerArea(device.Get(), ctx.Get(), image.Get(), staging.Get(), video);
    if (result == 1) return 1;
    int motion = checkFlowMotion(device.Get(), ctx.Get(), image.Get(), staging.Get(), video);
    if (motion == 1) return 1;
    if (motion == 2) result = 2;
    for (unsigned mask = 1; mask <= 3; ++mask) {
        int check = checkPass(device.Get(), ctx.Get(), image.Get(), staging.Get(), video, mask & 1, mask & 2);
        if (check == 1) return 1;
        if (check == 2) result = 2;
    }
    return result;
}
