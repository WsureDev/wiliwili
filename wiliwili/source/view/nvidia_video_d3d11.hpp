#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include "view/nvidia_video_policy.hpp"
#include "nvidia_video_shaders.hpp"

namespace wiliwili::video::d3d11 {
using Microsoft::WRL::ComPtr;

struct SystemDll {
    explicit SystemDll(const wchar_t* name) : module(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
    ~SystemDll() {
        if (module) FreeLibrary(module);
    }
    SystemDll(const SystemDll&) = delete;
    SystemDll& operator=(const SystemDll&) = delete;

    template <typename Fn>
    Fn get(const char* name) const {
        if (!module) return nullptr;
        auto address = reinterpret_cast<void (*)()>(GetProcAddress(module, name));
        return reinterpret_cast<Fn>(address);
    }
    HMODULE module;
};

struct Surface {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11UnorderedAccessView> uav;

    bool create(ID3D11Device* device, Size size, DXGI_FORMAT format, UINT bind) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width            = size.w;
        desc.Height           = size.h;
        desc.MipLevels        = 1;
        desc.ArraySize        = 1;
        desc.Format           = format;
        desc.SampleDesc.Count = 1;
        desc.Usage            = D3D11_USAGE_DEFAULT;
        desc.BindFlags        = bind;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf()))) return false;
        if ((bind & D3D11_BIND_SHADER_RESOURCE) &&
            FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, srv.GetAddressOf())))
            return false;
        if ((bind & D3D11_BIND_UNORDERED_ACCESS) &&
            FAILED(device->CreateUnorderedAccessView(texture.Get(), nullptr, uav.GetAddressOf())))
            return false;
        if ((bind & D3D11_BIND_RENDER_TARGET) && format != DXGI_FORMAT_NV12 &&
            FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, rtv.GetAddressOf())))
            return false;
        return true;
    }

    bool image(ID3D11Device* device, Size size) {
        return create(device, size, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
    }
};

struct Shaders {
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> copy, interpolate, sharpen;
    ComPtr<ID3D11ComputeShader> checkCut;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> noCull;
    ComPtr<ID3D11Buffer> motionTime;

    bool init(ID3D11Device* device, bool wantFlow, bool wantSharpen = false) {
        SystemDll compiler(L"d3dcompiler_47.dll");
        auto compile = compiler.get<decltype(&D3DCompile)>("D3DCompile");
        if (!compile) return false;
        auto build = [&](const char* entry, const char* profile, auto create, auto& shader) {
            ComPtr<ID3DBlob> code, error;
            const D3D_SHADER_MACRO cutMacro[] = {{"CHECK_CUT", "1"}, {nullptr, nullptr}};
            HRESULT hr = compile(videoShaders, sizeof(videoShaders) - 1, "nvidia_video", profile[0] == 'c' ? cutMacro : nullptr,
                                 nullptr, entry, profile, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                                 0, code.GetAddressOf(), error.GetAddressOf());
            if (FAILED(hr)) {
                if (error) OutputDebugStringA(static_cast<const char*>(error->GetBufferPointer()));
                return false;
            }
            return SUCCEEDED((device->*create)(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                               shader.GetAddressOf()));
        };
        if (!build("fullscreen", "vs_5_0", &ID3D11Device::CreateVertexShader, vertex) ||
            !build("present", "ps_5_0", &ID3D11Device::CreatePixelShader, copy))
            return false;
        // The blit and libmpv use opposite triangle winding on the shared D3D11 context.
        // With the OSD hidden, NanoVG may submit no draws between successive video frames.
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&raster, noCull.GetAddressOf()))) return false;
        // Optional. Fall back to a plain copy if this shader cannot be created.
        if (wantSharpen) build("sharpen", "ps_5_0", &ID3D11Device::CreatePixelShader, sharpen);
        if (wantFlow && build("checkCut", "cs_5_0", &ID3D11Device::CreateComputeShader, checkCut) &&
            build("interpolateFrame", "ps_5_0", &ID3D11Device::CreatePixelShader, interpolate)) {
            D3D11_BUFFER_DESC cb{};
            cb.ByteWidth = 16;
            cb.Usage = D3D11_USAGE_DEFAULT;
            cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(device->CreateBuffer(&cb, nullptr, motionTime.GetAddressOf()))) return true;
            D3D11_SAMPLER_DESC desc{};
            desc.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            desc.MaxAnisotropy = 1;
            desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
            desc.MaxLOD = D3D11_FLOAT32_MAX;
            device->CreateSamplerState(&desc, sampler.GetAddressOf());
        }
        return true;
    }

    // Replace only on resize or a setting change. Wider edges need a wider filter at 2x–4x.
    ComPtr<ID3D11Buffer> detailParams(ID3D11Device* device, int percent, float scale) const {
        ComPtr<ID3D11Buffer> buffer;
        if (!sharpen || percent <= 0) return buffer;
        const float zoom = std::clamp((scale - 1.f) * 0.5f, 0.f, 1.f);
        const float values[4] = {std::min(percent, 100) * 0.01f, 0.15f + 0.55f * zoom, 0, 0};
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = sizeof(values);
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA data{values, 0, 0};
        device->CreateBuffer(&desc, &data, buffer.GetAddressOf());
        return buffer;
    }

    void blit(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, Size size,
              ID3D11ShaderResourceView* const* inputs, UINT count, unsigned x = 0, unsigned y = 0,
              ID3D11Buffer* detail = nullptr) const {
        D3D11_VIEWPORT viewport{float(x), float(y), float(size.w), float(size.h), 0, 1};
        ctx->RSSetViewports(1, &viewport);
        ctx->RSSetState(noCull.Get());
        ctx->OMSetBlendState(nullptr, nullptr, ~0u);
        ctx->OMSetDepthStencilState(nullptr, 0);
        ctx->OMSetRenderTargets(1, &target, nullptr);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vertex.Get(), nullptr, 0);
        ctx->GSSetShader(nullptr, nullptr, 0);
        if (detail) ctx->PSSetConstantBuffers(4, 1, &detail);
        ctx->PSSetShader(count != 1 ? interpolate.Get() : (detail ? sharpen.Get() : copy.Get()), nullptr, 0);
        ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
        ctx->PSSetShaderResources(0, count, inputs);
        ctx->Draw(3, 0);
        if (detail) {
            ID3D11Buffer* emptyBuffer = nullptr;
            ctx->PSSetConstantBuffers(4, 1, &emptyBuffer);
        }
        ID3D11ShaderResourceView* empty[5]{};
        ctx->PSSetShaderResources(0, count, empty);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
    }

    // Scene detection and hardware motion estimation run once per pair, regardless of the target rate.
    void detectCut(ID3D11DeviceContext* ctx, const Surface& older, const Surface& newer,
                   const Surface& forward, const Surface& backward, const Surface& cut) const {
        ID3D11ShaderResourceView* inputs[] = {older.srv.Get(), newer.srv.Get(), forward.srv.Get(), backward.srv.Get()};
        ctx->CSSetShader(checkCut.Get(), nullptr, 0);
        ctx->CSSetShaderResources(0, 4, inputs);
        ctx->CSSetUnorderedAccessViews(0, 1, cut.uav.GetAddressOf(), nullptr);
        ctx->Dispatch(1, 1, 1);
        ID3D11UnorderedAccessView* nullUav = nullptr;
        ID3D11ShaderResourceView* empty[4]{};
        ctx->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
        ctx->CSSetShaderResources(0, 4, empty);
        ctx->CSSetShader(nullptr, nullptr, 0);
    }

    void synthesize(ID3D11DeviceContext* ctx, Size size, const Surface& older, const Surface& newer,
                    const Surface& forward, const Surface& backward, const Surface& cut, const Surface& result,
                    float phase) const {
        ID3D11ShaderResourceView* inputs[] = {older.srv.Get(), newer.srv.Get(),
                                             forward.srv.Get(), backward.srv.Get(), cut.srv.Get()};
        const float time[4] = {phase, 0, 0, 0};
        ctx->UpdateSubresource(motionTime.Get(), 0, nullptr, time, 0, 0);
        ctx->PSSetConstantBuffers(5, 1, motionTime.GetAddressOf());
        blit(ctx, result.rtv.Get(), size, inputs, 5);
        ID3D11Buffer* empty = nullptr;
        ctx->PSSetConstantBuffers(5, 1, &empty);
    }
};

}  // namespace wiliwili::video::d3d11
