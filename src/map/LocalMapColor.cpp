#include "map/LocalMapColor.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <spdlog/spdlog.h>
#include <cstring>

namespace fo76mm::interior {
    namespace {
        using Microsoft::WRL::ComPtr;
        constexpr char shaderSource[] = R"(
Texture2D<float4> albedo : register(t0);
Texture2D<float4> normals : register(t1);
RWTexture2D<float4> outputMap : register(u0);
[numthreads(8, 8, 1)]
void main(uint3 pixel : SV_DispatchThreadID) {
    uint width, height;
    outputMap.GetDimensions(width, height);
    if (pixel.x >= width || pixel.y >= height) return;
    float3 color = albedo.Load(int3(pixel.xy, 0)).rgb;
    float3 encodedNormal = normals.Load(int3(pixel.xy, 0)).xyz;
    float3 normal = encodedNormal * 2 - 1;
    // shortcut: fixed soft light; use scene lighting if time-of-day matching is required.
    float shade = .65 + .35 * saturate(dot(normal / max(length(normal), .001), normalize(float3(-.4, -.3, .85))));
    // The native normal buffer clears to zero; keep the original map visible where no geometry was drawn.
    outputMap[pixel.xy] = float4(pow(saturate(color * shade), 1.0 / 2.2), any(encodedNormal != 0) ? 1 : 0);
})";
    }

    fusionui::Texture RenderLocalMapColor(ID3D11ShaderResourceView* albedo, ID3D11ShaderResourceView* normals) {
        if (!albedo || !normals) return {};
        ComPtr<ID3D11Device> device;
        albedo->GetDevice(&device);
        static ComPtr<ID3DBlob> code;
        if (!code) {
            ComPtr<ID3DBlob> errors;
            if (FAILED(D3DCompile(shaderSource, std::strlen(shaderSource), "LocalMapColor", nullptr, nullptr, "main", "cs_5_0", 0, 0, &code, &errors))) {
                spdlog::error("local map color shader: {}", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "compile failed");
                return {};
            }
        }
        ComPtr<ID3D11ComputeShader> shader;
        if (FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader))) return {};
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> input;
        albedo->GetResource(&resource);
        if (FAILED(resource.As(&input))) return {};
        D3D11_TEXTURE2D_DESC description{};
        input->GetDesc(&description);
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.MipLevels = description.ArraySize = 1;
        description.SampleDesc = {1, 0};
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        description.CPUAccessFlags = description.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> output;
        ComPtr<ID3D11UnorderedAccessView> target;
        ComPtr<ID3D11ShaderResourceView> view;
        if (FAILED(device->CreateTexture2D(&description, nullptr, &output)) ||
            FAILED(device->CreateUnorderedAccessView(output.Get(), nullptr, &target)) ||
            FAILED(device->CreateShaderResourceView(output.Get(), nullptr, &view))) return {};
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        ComPtr<ID3D11ComputeShader> previousShader;
        ComPtr<ID3D11UnorderedAccessView> previousTarget;
        ID3D11ShaderResourceView* previousViews[2]{};
        context->CSGetShader(&previousShader, nullptr, nullptr);
        context->CSGetShaderResources(0, 2, previousViews);
        context->CSGetUnorderedAccessViews(0, 1, &previousTarget);
        ID3D11ShaderResourceView* inputs[]{albedo, normals};
        auto* unordered = target.Get();
        context->CSSetShader(shader.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 2, inputs);
        context->CSSetUnorderedAccessViews(0, 1, &unordered, nullptr);
        context->Dispatch((description.Width + 7) / 8, (description.Height + 7) / 8, 1);
        auto* oldTarget = previousTarget.Get();
        context->CSSetUnorderedAccessViews(0, 1, &oldTarget, nullptr);
        context->CSSetShaderResources(0, 2, previousViews);
        context->CSSetShader(previousShader.Get(), nullptr, 0);
        for (auto* oldView : previousViews) if (oldView) oldView->Release();
        return {view.Detach(), static_cast<int>(description.Width), static_cast<int>(description.Height)};
    }
}
