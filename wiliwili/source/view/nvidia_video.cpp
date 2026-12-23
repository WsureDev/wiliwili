#ifdef WILI_NVIDIA_VIDEO

#include "nvidia_video_d3d11.hpp"
#include <nvOpticalFlowD3D11.h>

#include <array>
#include <chrono>
#include <utility>

#include "view/nvidia_video.hpp"

namespace wiliwili::video {
namespace {
using Microsoft::WRL::ComPtr;
using d3d11::Shaders;
using d3d11::Surface;
using d3d11::SystemDll;

bool onNvidia(ID3D11Device* device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    return device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(dxgi.GetAddressOf()))) &&
           SUCCEEDED(dxgi->GetAdapter(adapter.GetAddressOf())) && SUCCEEDED(adapter->GetDesc(&desc)) &&
           desc.VendorId == 0x10de && device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
}

// D3D11 resources stay on the render device. No mapped staging buffers or CPU pixel transfers.
struct OpticalFlow {
    SystemDll dll{L"nvofapi64.dll"};
    NV_OF_D3D11_API_FUNCTION_LIST api{};
    NvOFHandle session = nullptr;
    std::array<NvOFGPUBufferHandle, 4> registered{};
    Surface forward, backward, cut;
    bool bidirectional = false;

    ~OpticalFlow() {
        for (auto handle : registered)
            if (handle) api.nvOFUnregisterResourceD3D11(handle);
        if (session) api.nvOFDestroy(session);
    }

    bool init(ID3D11Device* device, ID3D11DeviceContext* ctx, Size size, Surface* frames) {
        auto create = dll.get<decltype(&NvOFAPICreateInstanceD3D11)>("NvOFAPICreateInstanceD3D11");
        if (!create || create(NV_OF_API_VERSION, &api) != NV_OF_SUCCESS || !api.nvCreateOpticalFlowD3D11 ||
            !api.nvOFInit || !api.nvOFRegisterResourceD3D11 || !api.nvOFUnregisterResourceD3D11 ||
            !api.nvOFExecute || !api.nvOFDestroy)
            return false;

        NV_OF_INIT_PARAMS config{};
        config.width             = size.w;
        config.height            = size.h;
        config.mode              = NV_OF_MODE_OPTICALFLOW;
        config.outGridSize       = NV_OF_OUTPUT_VECTOR_GRID_SIZE_4;
        config.perfLevel         = NV_OF_PERF_LEVEL_MEDIUM;
        config.inputBufferFormat = NV_OF_BUFFER_FORMAT_ABGR8;
        config.predDirection     = NV_OF_PRED_DIRECTION_BOTH;
        if (api.nvCreateOpticalFlowD3D11(device, ctx, &session) != NV_OF_SUCCESS) return false;
        bidirectional = api.nvOFInit(session, &config) == NV_OF_SUCCESS;
        if (!bidirectional) {
            // A driver may only support one direction per execution.
            api.nvOFDestroy(session);
            session = nullptr;
            config.predDirection = NV_OF_PRED_DIRECTION_FORWARD;
            if (api.nvCreateOpticalFlowD3D11(device, ctx, &session) != NV_OF_SUCCESS ||
                api.nvOFInit(session, &config) != NV_OF_SUCCESS)
                return false;
        }
        Size grid{(size.w + 3) / 4, (size.h + 3) / 4};
        constexpr UINT flags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (!forward.create(device, grid, DXGI_FORMAT_R16G16_SINT, flags) ||
            !backward.create(device, grid, DXGI_FORMAT_R16G16_SINT, flags) ||
            !cut.create(device, {1, 1}, DXGI_FORMAT_R32_UINT, flags))
            return false;
        Surface* surfaces[] = {frames, frames + 1, &forward, &backward};
        for (unsigned i = 0; i < registered.size(); ++i)
            if (api.nvOFRegisterResourceD3D11(session, surfaces[i]->texture.Get(), &registered[i]) != NV_OF_SUCCESS)
                return false;
        return true;
    }

    bool estimate(ID3D11DeviceContext* ctx, const Shaders& shaders, Surface* frames, unsigned current) {
        NV_OF_EXECUTE_INPUT_PARAMS input{};
        NV_OF_EXECUTE_OUTPUT_PARAMS output{};
        input.inputFrame = registered[1 - current];
        input.referenceFrame = registered[current];
        // Pairs may straddle a seek, decode drop, or change of direction. Keep them independent.
        input.disableTemporalHints = NV_OF_TRUE;
        output.outputBuffer = registered[2];
        if (bidirectional) output.bwdOutputBuffer = registered[3];
        if (api.nvOFExecute(session, &input, &output) != NV_OF_SUCCESS) return false;
        if (!bidirectional) {
            std::swap(input.inputFrame, input.referenceFrame);
            output.outputBuffer = registered[3];
            if (api.nvOFExecute(session, &input, &output) != NV_OF_SUCCESS) return false;
        }

        shaders.detectCut(ctx, frames[1 - current], frames[current], forward, backward, cut);
        return true;
    }
};

// The NVIDIA video processor extension takes a progressive video stream. Feed it a native-size
// NV12 picture, not the already enlarged swap chain. Use matching BT.709 ranges on both passes.
struct VideoPass {
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11VideoProcessorOutputView> target;
    std::array<ComPtr<ID3D11VideoProcessorInputView>, 3> inputs;
    unsigned serial = 0;

    bool init(ID3D11VideoDevice* device, ID3D11VideoContext* ctx, Size src, Region crop,
              Size dst, Surface& output, bool vsr) {
        if (!crop.fits(src)) return false;
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc{};
        desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        desc.InputFrameRate = desc.OutputFrameRate = {60, 1};
        desc.InputWidth   = src.w;
        desc.InputHeight  = src.h;
        desc.OutputWidth  = dst.w;
        desc.OutputHeight = dst.h;
        desc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(device->CreateVideoProcessorEnumerator(&desc, enumerator.GetAddressOf())) ||
            FAILED(device->CreateVideoProcessor(enumerator.Get(), 0, processor.GetAddressOf())))
            return false;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC view{};
        view.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(device->CreateVideoProcessorOutputView(output.texture.Get(), enumerator.Get(), &view,
                                                          target.GetAddressOf())))
            return false;
        auto* vp = processor.Get();
        RECT source{LONG(crop.x), LONG(crop.y), LONG(crop.x + crop.size.w), LONG(crop.y + crop.size.h)};
        RECT dest{0, 0, LONG(dst.w), LONG(dst.h)};
        ctx->VideoProcessorSetStreamFrameFormat(vp, 0, desc.InputFrameFormat);
        ctx->VideoProcessorSetStreamSourceRect(vp, 0, TRUE, &source);
        ctx->VideoProcessorSetStreamDestRect(vp, 0, TRUE, &dest);
        ctx->VideoProcessorSetOutputTargetRect(vp, TRUE, &dest);
        ctx->VideoProcessorSetStreamAutoProcessingMode(vp, 0, FALSE);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{}, yuv{};
        rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        yuv.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        yuv.YCbCr_Matrix  = 1;
        ctx->VideoProcessorSetStreamColorSpace(vp, 0, vsr ? &yuv : &rgb);
        ctx->VideoProcessorSetOutputColorSpace(vp, vsr ? &rgb : &yuv);
        if (!vsr) return true;

        // NVIDIA D3D11 PPE stream extension, version 1 / method 2 (video super resolution).
        constexpr GUID ppe{0xd43ce1b3, 0x1f4b, 0x48ac, {0xba, 0xee, 0xc3, 0xc2, 0x53, 0x75, 0xe6, 0xf7}};
        struct { UINT version, method, enable; } request{1, 2, 1};
        return ctx->VideoProcessorSetStreamExtension(vp, 0, &ppe, sizeof(request), &request) == S_OK;
    }

    bool bind(ID3D11VideoDevice* device, unsigned index, const Surface& src) {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC view{};
        view.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        return SUCCEEDED(device->CreateVideoProcessorInputView(src.texture.Get(), enumerator.Get(), &view,
                                                               inputs[index].GetAddressOf()));
    }

    bool run(ID3D11VideoContext* ctx, unsigned index) {
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = inputs[index].Get();
        stream.InputFrameOrField = serial;
        return SUCCEEDED(ctx->VideoProcessorBlt(processor.Get(), target.Get(), serial++, 1, &stream));
    }
};

struct RtxScaler {
    Surface nv12, scaled;
    ComPtr<ID3D11Buffer> detail;
    Size videoSize;
    Region player;
    ComPtr<ID3D11VideoContext> context;
    VideoPass convert, enhance;

    bool init(ID3D11Device* device, ID3D11DeviceContext* ctx, Size src, Size dst, Region view,
              Surface* frames, bool flow) {
        player = view;
        Region crop = playerOnCanvas(view, dst, src);
        // Only the NV12 intermediate has to be even. Don't truncate the RGB player edges.
        videoSize = {crop.size.w & ~1u, crop.size.h & ~1u};
        if (!videoSize.valid()) return false;
        ComPtr<ID3D11VideoDevice> video;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(video.GetAddressOf()))) ||
            FAILED(ctx->QueryInterface(IID_PPV_ARGS(context.GetAddressOf()))) ||
            !nv12.create(device, videoSize, DXGI_FORMAT_NV12, D3D11_BIND_RENDER_TARGET) ||
            !scaled.image(device, view.size) ||
            !convert.init(video.Get(), context.Get(), src, crop, videoSize, nv12, false) ||
            !enhance.init(video.Get(), context.Get(), videoSize, {videoSize}, view.size, scaled, true) ||
            !enhance.bind(video.Get(), 0, nv12))
            return false;
        for (unsigned i = 0; i < (flow ? 3u : 1u); ++i)
            if (!convert.bind(video.Get(), i, frames[i])) return false;
        return true;
    }

    bool scale(unsigned index) {
        return convert.run(context.Get(), index) && enhance.run(context.Get(), 0);
    }
};

struct Pipeline {
    Size source;
    Size output;
    // Real pictures alternate in slots 0/1; a generated picture never becomes an optical-flow input.
    Surface frame[3];
    std::unique_ptr<RtxScaler> scaler;
    std::unique_ptr<OpticalFlow> flow;
    InterpolationClock clock;
    unsigned current = 0, displayed = 0;
    bool cached = false;
    bool scaled = false;

    void invalidate() {
        clock.reset();
        cached = scaled = false;
    }
};

}  // namespace

struct NvidiaVideo::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    Shaders shaders;
    std::unique_ptr<Pipeline> pipe;
    bool requestVsr, requestFlow;
    int sharpness;
    bool failedVsr = false, failedFlow = false, failedRender = false, useFlow = false;
    uint64_t generated = 0;
    unsigned targetFps = 0;
    uint64_t submitted = 0;
    const char* reason = nullptr;

    Impl(ID3D11Device* device, bool vsr, bool flow, int percent)
        : device(device), requestVsr(vsr), requestFlow(flow), sharpness(std::clamp(percent, 0, 100)) {
        if (onNvidia(device)) device->GetImmediateContext(ctx.GetAddressOf());
    }

    void updateDetail() {
        if (!pipe || !pipe->scaler) return;
        auto& scaler = *pipe->scaler;
        scaler.detail = shaders.detailParams(device.Get(), sharpness, float(scaler.player.size.h) / scaler.videoSize.h);
    }

    // Allocate fixed-size resources only on a change of stream, size or enabled feature set.
    bool configure(const Playback& video, Size output) {
        targetFps = video.targetFps;
        reason = nullptr;
        useFlow = false;
        if (!ctx || failedRender || !output.valid() || !video.source.valid() || !video.viewport.valid() || video.hdr) {
            pipe.reset();
            if (!ctx) reason = "NVIDIA D3D11 unavailable";
            else if (failedRender) reason = "D3D11 fallback";
            else reason = video.hdr ? "HDR bypass" : "waiting for video";
            return false;
        }
        Size input = requestVsr && !failedVsr ? vsrInput(video, output) : Size{};
        const bool upscale = input.valid();
        if (!upscale) input = output;
        const bool flow = requestFlow && !failedFlow && video.hasFrameBudget() && canEstimateFlow(input);
        if (!upscale && !flow) {
            pipe.reset();
            return false;
        }
        if (pipe && pipe->source == input && pipe->output == output && bool(pipe->scaler) == upscale &&
            (!upscale || pipe->scaler->player == video.player()) &&
            (!flow || pipe->flow)) {
            useFlow = flow;
            return true;
        }

        pipe.reset();
        if (!shaders.vertex && !shaders.init(device.Get(), requestFlow, requestVsr)) {
            failedRender = true;
            return false;
        }
        auto next = std::make_unique<Pipeline>();
        next->source = input;
        next->output = output;
        if (!next->frame[0].image(device.Get(), input)) {
            failedRender = true;
            return false;
        }
        if (flow) {
            auto optical = std::make_unique<OpticalFlow>();
            if (shaders.sampler && next->frame[1].image(device.Get(), input) &&
                next->frame[2].image(device.Get(), input) &&
                optical->init(device.Get(), ctx.Get(), input, next->frame)) {
                next->flow = std::move(optical);
            } else {
                // Release partially registered inputs before dropping their texture references.
                optical.reset();
                next->frame[1] = {};
                next->frame[2] = {};
                failedFlow = true;
            }
        }
        if (upscale) {
            next->scaler = std::make_unique<RtxScaler>();
            if (!next->scaler->init(device.Get(), ctx.Get(), input, output, video.player(), next->frame, bool(next->flow))) {
                failedVsr = true;
                next.reset();
                // Keep optical flow at the original output resolution if the VP rejects VSR.
                return configure(video, output);
            }
        }
        if (!next->flow && !next->scaler) return false;
        useFlow = bool(next->flow);
        pipe = std::move(next);
        updateDetail();
        return true;
    }

    bool draw(ID3D11Texture2D* output, const Playback& video, FrameType type, const Render& render,
              const Repeat& repeat) {
        D3D11_TEXTURE2D_DESC desc{};
        output->GetDesc(&desc);
        if (desc.SampleDesc.Count != 1 || (desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
                                           desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)) {
            reason = "swap format bypass";
            useFlow = false;
            pipe.reset();
            return false;
        }
        if (!configure(video, {desc.Width, desc.Height})) return false;
        Pipeline& p = *pipe;
        // A backbuffer reference in the pipeline would prevent ResizeBuffers on the next resize.
        ComPtr<ID3D11RenderTargetView> target;
        // Borealis normally binds the swap chain target in beginFrame(). Use that view when
        // available, but never keep it beyond this call or assume it is the correct texture.
        ctx->OMGetRenderTargets(1, target.GetAddressOf(), nullptr);
        if (target) {
            ComPtr<ID3D11Resource> bound;
            target->GetResource(bound.GetAddressOf());
            if (bound.Get() != output) target.Reset();
        }
        if (!target && FAILED(device->CreateRenderTargetView(output, nullptr, target.GetAddressOf()))) {
            failedRender = true;
            useFlow = false;
            return false;
        }
        // With interpolation disabled, display-synced repeats contain the same picture. Consume
        // their timing without re-running mpv's shaders or overwriting a real flow input.
        const bool reused = useFlow && p.cached && type == FrameType::Repeat && repeat && repeat();
        const bool renderSource = !p.cached || (type != FrameType::Idle && !reused);
        if (renderSource) {
            if (type == FrameType::New && p.cached && p.flow) p.current = 1 - p.current;
            // Also cover the first frame and a context changed by another renderer.
            ctx->RSSetState(shaders.noCull.Get());
            if (!render(p.frame[p.current].texture.Get())) {
                failedRender = true;
                useFlow = false;
                return false;
            }
            p.cached = true;
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
        }

        double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        Picture action = useFlow ? p.clock.tick(type, video, now) : Picture::Original;
        if (!useFlow) p.clock.reset();
        if (action == Picture::Generate) {
            if (!p.clock.firstSample() || p.flow->estimate(ctx.Get(), shaders, p.frame, p.current)) {
                shaders.synthesize(ctx.Get(), p.source, p.frame[1 - p.current], p.frame[p.current],
                                   p.flow->forward, p.flow->backward, p.flow->cut, p.frame[2], p.clock.fraction());
                ++generated;
            } else {
                // The picture has already been consumed by libmpv. Present it once and keep VSR.
                useFlow = false;
                failedFlow = true;
                p.clock.reset();
                p.flow.reset();
                action = Picture::Original;
            }
        }

        unsigned selected = p.current;
        if (action == Picture::Previous) selected = 1 - p.current;
        if (action == Picture::Hold) selected = p.displayed;
        if (action == Picture::Generate) selected = 2;
        const bool changed = selected != p.displayed || action == Picture::Generate ||
                             (renderSource && selected == p.current);
        const bool newPicture = changed && (action == Picture::Generate || type == FrameType::New);
        p.displayed = selected;
        Surface* image = &p.frame[selected];
        Region destination{p.output};
        if (p.scaler) {
            if ((changed || !p.scaled) && !p.scaler->scale(selected)) {
                failedVsr = true;
                useFlow = false;
                pipe.reset();
                return false;
            }
            p.scaled = true;
            image = &p.scaler->scaled;
            destination = p.scaler->player;
            if (!(destination.size == p.output)) {
                constexpr float black[] = {0, 0, 0, 1};
                ctx->ClearRenderTargetView(target.Get(), black);
            }
        }
        shaders.blit(ctx.Get(), target.Get(), destination.size, image->srv.GetAddressOf(), 1,
                     destination.x, destination.y, p.scaler ? p.scaler->detail.Get() : nullptr);
        // Borealis rebinds the render target for NanoVG, but only sets the viewport on resize.
        // Never let the cropped video viewport shrink the UI or its background over the player.
        if (!(destination.size == p.output)) {
            D3D11_VIEWPORT window{0, 0, float(p.output.w), float(p.output.h), 0, 1};
            ctx->RSSetViewports(1, &window);
        }
        if (newPicture) ++submitted;
        return true;
    }
};

NvidiaVideo::NvidiaVideo(ID3D11Device* device, bool vsr, bool flow, int sharpness)
    : impl(std::make_unique<Impl>(device, vsr, flow, sharpness)) {}

NvidiaVideo::~NvidiaVideo() = default;

bool NvidiaVideo::draw(ID3D11Texture2D* output, const Playback& video, FrameType type, const Render& render,
                       const Repeat& repeat) {
    return impl->draw(output, video, type, render, repeat);
}

void NvidiaVideo::reset() {
    impl->pipe.reset();
    impl->reason = nullptr;
    impl->generated = 0;
    impl->submitted = 0;
    if (impl->failedRender) impl->shaders = {};
    impl->failedRender = impl->failedFlow = impl->failedVsr = impl->useFlow = false;
}

void NvidiaVideo::setSharpness(int percent) {
    // The cached VSR surface remains intact, so changes work even on a paused picture.
    impl->sharpness = std::clamp(percent, 0, 100);
    impl->updateDetail();
}

void NvidiaVideo::discardHistory() {
    if (impl->pipe) impl->pipe->invalidate();
}

bool NvidiaVideo::flowReady() const { return impl->useFlow; }

bool NvidiaVideo::vsrRequested() const { return impl->pipe && impl->pipe->scaler && impl->pipe->scaled; }

uint64_t NvidiaVideo::generatedFrames() const { return impl->generated; }

std::string NvidiaVideo::status() const {
    if (impl->reason) return impl->reason;
    if (impl->failedRender) return "D3D11 fallback";
    std::string result;
    if (impl->requestVsr) {
        result = "VSR ";
        if (impl->failedVsr) result += "unavailable";
        else if (vsrRequested()) {
            const auto& scaler = *impl->pipe->scaler;
            result += "requested " + std::to_string(scaler.videoSize.h) + "->" +
                      std::to_string(scaler.player.size.h) + "p";
            if (scaler.detail) result += " | Sharp " + std::to_string(impl->sharpness) + "%";
        }
        else result += "standby";
    }
    if (impl->requestFlow) {
        if (!result.empty()) result += " | ";
        result += "NVOF " + std::to_string(impl->targetFps) + " ";
        if (impl->failedFlow) result += "unavailable";
        else if (!impl->useFlow) result += "standby";
        else result += "+" + std::to_string(impl->generated) + " | out " + std::to_string(impl->submitted);
    }
    return result;
}

}  // namespace wiliwili::video

#endif  // WILI_NVIDIA_VIDEO
