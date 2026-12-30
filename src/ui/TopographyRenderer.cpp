#include "ui/TopographyRenderer.h"

#include <imgui_impl_dx11.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <spdlog/spdlog.h>
#include <cmath>
#include <cstring>

namespace fo76mm::ui {
    namespace {
        using Microsoft::WRL::ComPtr;
        constexpr char kShader[] = R"(
Texture2D terrain : register(t0);
SamplerState sampleTerrain : register(s0);
cbuffer Settings : register(b0) {
    float2 texel; float2 heights;
    float interval; float relief; float angle; float waterLevel;
    float stepSize; int style; float contours; float shore;
    float bathy; float3 padding;
};
struct PS { float4 pos : SV_POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; };
float heightAt(float2 p) {
    float4 t = terrain.Sample(sampleTerrain, saturate(p));
    return heights.x + dot(t.rg, float2(65280, 255)) / 65535 * (heights.y - heights.x);
}
float lineAt(float h, float every, float width) {
    float q = h / every;
    float variation = abs(ddx(q)) + abs(ddy(q));
    float aa = max(variation * width, .0001);
    float d = abs(frac(q + .5) - .5);
    // Packed-height roundoff on plateaus must not produce contour lines.
    return (1 - smoothstep(aa * .2, aa, d)) * (1 - smoothstep(.28, .8, variation)) * smoothstep(.001, .003, variation);
}
float3 blend3(float3 a, float3 b, float3 c, float t) { return t < .55 ? lerp(a, b, t / .55) : lerp(b, c, (t - .55) / .45); }
float4 main(PS i) : SV_Target {
    float2 p = i.uv;
    bool grayscale = style < 0;
    float4 t = terrain.Sample(sampleTerrain, p);
    if (t.a < .95) {
        float hatch = step(.85, frac((i.pos.x + i.pos.y) / 18));
        if (grayscale) return float4((.07 + .025 * hatch).xxx, i.col.a);
        return float4(lerp(float3(.13,.17,.14), float3(.19,.23,.19), hatch), i.col.a);
    }
    float h = heightAt(p);
    // At atlas scale a single pixel spans several height samples.
    float2 stride = grayscale ? max(1, fwidth(p) * .75 / texel) : float2(1,1);
    float2 delta = texel * stride;
    float dx = (heightAt(p + float2(delta.x,0)) - heightAt(p - float2(delta.x,0))) / (2 * stepSize * stride.x);
    float dy = (heightAt(p + float2(0,delta.y)) - heightAt(p - float2(0,delta.y))) / (2 * stepSize * stride.y);
    float3 normal = normalize(float3(-dx * relief, -dy * relief, 1));
    float3 sun = normalize(float3(sin(angle), -cos(angle), .85));
    float shade = clamp(.62 + .49 * dot(normal, sun), .22, 1.12);
    float elev = saturate((h - waterLevel) / max(heights.y - waterLevel, 1));
    float depth = saturate((waterLevel - h) / max(waterLevel - heights.x, 1));
    float slope = atan(length(float2(dx,dy))) * 57.29578;
    float wet = smoothstep(.4, .6, t.b);
    float thin = lineAt(h, interval, 1.1), thick = lineAt(h, interval * 4, 1.8);
    float lines = max(thin * .36, thick * .70) * contours;
    float waterLines = max(thin * .25, thick * .45) * bathy * contours;
    float3 color, sea, ink;
    if (grayscale) {
        color = ((.38 + .54 * sqrt(elev)) * shade).xxx;
        sea = lerp(.18, .055, sqrt(depth)).xxx;
        ink = float3(.11,.11,.11);
        lines *= .18;
        waterLines *= .3;
    } else if (style == 0) {
        color = blend3(float3(.44,.60,.42),float3(.72,.75,.53),float3(.91,.85,.67),elev) * shade;
        sea = lerp(float3(.31,.53,.54),float3(.10,.25,.31),sqrt(depth)); ink = float3(.18,.25,.17);
    } else if (style == 1) {
        color = lerp(float3(.94,.90,.78),float3(.83,.80,.68),elev) * lerp(1,shade,.28);
        sea = lerp(float3(.72,.84,.83),float3(.51,.70,.75),depth); ink = float3(.41,.33,.22);
        lines = max(thin * .46, thick * .78) * contours;
    } else if (style == 2) {
        color = lerp(float3(.035,.09,.105),float3(.10,.22,.20),elev) * shade;
        sea = lerp(float3(.035,.115,.16),float3(.015,.045,.09),depth); ink = float3(.38,.89,.71);
        lines = max(thin * .51, thick * .97) * contours;
    } else if (style == 3) {
        color = blend3(float3(.92,.88,.75),float3(.85,.56,.23),float3(.36,.19,.13),saturate(slope / 50)) * lerp(1,shade,.30);
        sea = lerp(float3(.43,.65,.69),float3(.16,.32,.43),depth); ink = float3(.27,.21,.15); lines *= .48;
    } else if (style == 4) {
        color = lerp(float3(.74,.79,.64),float3(.89,.85,.68),elev) * lerp(1,shade,.65);
        sea = blend3(float3(.60,.78,.74),float3(.14,.40,.49),float3(.045,.12,.25),floor(depth * 13) / 13) * lerp(1,shade,.52);
        ink = float3(.10,.28,.30); lines *= .4; waterLines = max(thin * .35, thick * .70) * bathy * contours;
    } else {
        color = lerp(float3(.94,.93,.86),float3(.75,.79,.68),elev) * lerp(1,shade,.4);
        sea = lerp(float3(.73,.81,.80),float3(.46,.59,.62),depth); ink = float3(.18,.24,.20);
        float hatch = 1 - smoothstep(.8,1.8,abs(frac((i.pos.x + i.pos.y) * .09) - .5) * 8);
        color = lerp(color,ink,hatch * smoothstep(.22,.8,length(float2(dx,dy))) * .27);
    }
    color = lerp(color, ink, lines);
    float3 seaInk = style == 2 ? float3(.20,.64,.64) : (style == 4 ? float3(.60,.83,.83) : ink);
    color = lerp(color, lerp(sea, seaInk, waterLines), wet);
    float coast = (1 - smoothstep(.025,max((abs(ddx(t.b)) + abs(ddy(t.b))) * 1.8,.026),abs(t.b - .5))) * shore;
    float3 coastInk = style == 2 ? float3(.65,.93,.79) : (style == 4 ? float3(.84,.91,.79) : float3(.20,.34,.28));
    if (grayscale) coastInk = float3(.65,.65,.65);
    return float4(saturate(lerp(color, coastInk, coast * .8)), i.col.a);
}
)";

        struct Constants {
            float texel[2], heights[2];
            float interval, relief, angle, waterLevel;
            float step; int style; float contours, shore;
            float bathy, padding[3]{};
        };
        static_assert(sizeof(Constants) == 64);
        struct Shader {
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11PixelShader> pixel;
            ComPtr<ID3D11Buffer> constants;
        } shader;

        bool Ensure(ID3D11Device* device) {
            if (shader.device.Get() == device) return shader.pixel && shader.constants;
            shader = {};
            shader.device = device;
            ComPtr<ID3DBlob> code, errors;
            if (FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "b21_map_topography", nullptr, nullptr,
                                 "main", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors))) {
                spdlog::error("topography shader: {}", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "compile failed");
                return false;
            }
            if (FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader.pixel))) return false;
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = sizeof(Constants);
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            return SUCCEEDED(device->CreateBuffer(&desc, nullptr, &shader.constants));
        }

        void Bind(const ImDrawList*, const ImDrawCmd* cmd) {
            const auto* render = static_cast<ImGui_ImplDX11_RenderState*>(ImGui::GetPlatformIO().Renderer_RenderState);
            if (!render) return;
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(render->DeviceContext->Map(shader.constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
            std::memcpy(mapped.pData, cmd->UserCallbackData, sizeof(Constants));
            render->DeviceContext->Unmap(shader.constants.Get(), 0);
            render->DeviceContext->PSSetShader(shader.pixel.Get(), nullptr, 0);
            ID3D11Buffer* buffers[]{shader.constants.Get()};
            render->DeviceContext->PSSetConstantBuffers(0, 1, buffers);
        }
    }

    bool PushTopographicShader(ImDrawList* list, const fusionui::Texture& texture, const topo::Terrain& terrain,
                               const ConfigState& config) {
        const int style = topo::StyleIndex(config.mapMode);
        if (!texture || (style < 0 && config.mapMode != topo::kSkyrimRelief)) return false;
        ComPtr<ID3D11Device> device;
        texture.srv->GetDevice(&device);
        if (!Ensure(device.Get())) return false;
        const Constants constants{{1.0F / terrain.width, 1.0F / terrain.height}, {terrain.minHeight, terrain.maxHeight},
            static_cast<float>(config.topoInterval >= 8 ? config.topoInterval : terrain.interval),
            static_cast<float>(config.topoRelief), static_cast<float>(config.topoLight * 0.0174532925199433), terrain.waterLevel,
            terrain.step, style, config.topoContours ? 1.0F : 0.0F,
            config.topoCoast ? 1.0F : 0.0F, config.topoUnderwater ? 1.0F : 0.0F};
        list->AddCallback(&Bind, const_cast<Constants*>(&constants), sizeof(constants));
        return true;
    }

    bool DrawTopographicImage(ImDrawList* list, const fusionui::Texture& texture, ImVec2 min, ImVec2 max,
                              const topo::Terrain& terrain, const ConfigState& config) {
        if (!PushTopographicShader(list, texture, terrain, config)) return false;
        list->AddImage(texture.Id(), min, max, {0.5F / terrain.width, 0.5F / terrain.height},
                       {1 - 0.5F / terrain.width, 1 - 0.5F / terrain.height});
        list->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        return true;
    }
}
