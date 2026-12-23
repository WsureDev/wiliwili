// Optional offline playback check for the dedicated Windows build. Only --nvidia-demo-capture
// reads back the app's own swap chain. No desktop capture and no GPU readback in normal playback.
#include <borealis.hpp>
#include <borealis/platforms/driver/d3d11.hpp>
#include <wrl/client.h>
#include <fstream>
#ifdef USE_WEBP
#include <array>
#include <future>
#include <vector>
#include <webp/encode.h>
#endif
#include "utils/activity_helper.hpp"
#include "utils/config_helper.hpp"
#include "view/mpv_core.hpp"

extern std::unique_ptr<brls::D3D11Context> D3D11_CONTEXT;

namespace {
#ifdef USE_WEBP
bool captureFrame(int phase, std::future<void>& encoder) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Texture2D> buffer, staging;
    if (FAILED(D3D11_CONTEXT->getSwapChain()->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf())))) return false;
    D3D11_TEXTURE2D_DESC desc{};
    buffer->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM) return false;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    auto device = D3D11_CONTEXT->getDevice();
    if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf()))) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    device->GetImmediateContext(ctx.GetAddressOf());
    ctx->CopyResource(staging.Get(), buffer.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
    auto first = static_cast<const uint8_t*>(map.pData);
    const auto pitch = map.RowPitch;
    std::vector<uint8_t> pixels(first, first + size_t(pitch) * desc.Height);
    ctx->Unmap(staging.Get(), 0);
    // Encoding a 4K image on the render thread would itself cause frame drops in the test.
    encoder = std::async(std::launch::async, [phase, desc, pitch, pixels = std::move(pixels)] {
        uint8_t* data = nullptr;
        size_t bytes = WebPEncodeLosslessRGBA(pixels.data(), desc.Width, desc.Height, pitch, &data);
        std::ofstream file("nvidia-frame-" + std::to_string(phase) + ".webp", std::ios::binary);
        if (bytes) file.write(reinterpret_cast<char*>(data), bytes);
        WebPFree(data);
        if (!bytes || !file.good()) brls::Logger::error("Cannot save demo phase {}", phase);
    });
    return true;
}
#endif

class NvidiaDemo : public brls::Box {
    using Mode = Intent::NvidiaDemoMode;
#ifdef USE_WEBP
    // A previous 4K WebP encode can take longer than a phase. Wait only on shutdown.
    std::array<std::future<void>, 5> encoders;
#endif
    Mode mode;
    bool& completed;
    int phase = -1, lastLog = -1, lastCapture = -1;
    brls::Time start = brls::getCPUTimeUsec();

public:
    NvidiaDemo(Mode mode, bool& completed) : mode(mode), completed(completed) {}

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style, brls::FrameContext*) override {
        auto& mpv = MPVCore::instance();
        double time = mpv.getPlaybackTime();
        if (mpv.mpv_error_code || mpv.video_eof || time >= 15 || brls::getCPUTimeUsec() - start > 30000000) {
            completed = !mpv.mpv_error_code && time >= 14.8;
            brls::Logger::info("NVIDIA demo finished at {:.2f}s, mpv error={}, drops {}/{} | {}", time,
                               mpv.mpv_error_code, mpv.getInt("decoder-frame-drop-count"), mpv.getInt("frame-drop-count"),
                               mpv.videoProcessorStatus());
            brls::Application::quit();
            return;
        }
        bool benchmark = mode == Mode::Benchmark;
        int next = benchmark ? 0 : static_cast<int>(std::max(0.0, time) / 3);
        if (!benchmark && next != phase && !(next == 3 && phase == 2)) {
            auto& conf = ProgramConfig::instance();
            conf.setSettingItem(SettingItem::PLAYER_NVIDIA_VSR, next != 0, false);
            conf.setSettingItem(SettingItem::PLAYER_NVIDIA_FLOW, next == 2 || next == 3, false);
            mpv.configureVideoProcessor();
        }
        phase = next;
        // Same physical rectangle calculation as a video on the details page, with a nonzero origin.
        float scale = phase == 3 ? 0.75f : phase == 4 ? 0.5f : 1.0f;
        auto area = brls::Rect(x + (1 - scale) * width * 0.25f, y + (1 - scale) * height * 0.5f,
                               width * scale, height * scale);
        mpv.draw(area, 1);
        auto status = mpv.videoProcessorStatus();
        if (status.empty()) status = "Original";
        if (static_cast<int>(time) != lastLog) {
            lastLog = static_cast<int>(time);
            brls::Logger::info("NVIDIA demo {:.2f}s | {} | UI {} fps | {} | drops {}/{} | {} interpolation={}", time, status,
                               brls::Application::getFPS(), mpv.getString("hwdec-current"),
                               mpv.getInt("decoder-frame-drop-count"), mpv.getInt("frame-drop-count"),
                               mpv.getString("video-sync"), mpv.getString("interpolation"));
        }
#ifdef USE_WEBP
        if (mode == Mode::Capture && phase != lastCapture && time >= phase * 3 + 2.0) {
            lastCapture = phase;
            if (!captureFrame(phase, encoders[phase])) brls::Logger::error("Failed to capture demo phase {}", phase);
        }
#endif
        // Keep the driver's top-right corner unobstructed. The application never draws an RTX badge.
        nvgSave(vg);
        nvgFontFaceId(vg, brls::Application::getDefaultFont());
        nvgFontSize(vg, 18);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        std::string label = benchmark ? status : std::to_string(phase + 1) + "/5    " + status;
        float w = nvgTextBounds(vg, 0, 0, label.c_str(), nullptr, nullptr);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + 18, y + height - 52, w + 28, 36, 6);
        nvgFillColor(vg, nvgRGBA(12, 16, 20, 216));
        nvgFill(vg);
        nvgFillColor(vg, nvgRGB(255, 255, 255));
        nvgText(vg, x + 32, y + height - 34, label.c_str(), nullptr);
        nvgRestore(vg);
    }
};
}  // namespace

bool Intent::runNvidiaDemo(NvidiaDemoMode mode) {
    bool completed = false;
    brls::Application::pushActivity(new brls::Activity(new NvidiaDemo(mode, completed)), brls::TransitionAnimation::NONE);
    MPVCore::instance().setUrl("nvidia-demo.mp4");
    while (brls::Application::mainLoop()) {}
    return completed;
}
