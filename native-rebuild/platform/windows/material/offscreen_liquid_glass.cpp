#include "offscreen_liquid_glass.h"
#include "glass_constants.h"
#include "material-shader-bytecode.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace lume::platform::windows::material {
namespace {
using Microsoft::WRL::ComPtr;
constexpr float MaxTextureSize = static_cast<float>(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION);
bool Finite(float value) { return std::isfinite(value); }
bool PositiveSize(float width, float height) {
    return Finite(width) && Finite(height) && width > 0 && height > 0 &&
        width <= MaxTextureSize && height <= MaxTextureSize;
}
struct PixelRect {
    unsigned left, top, right, bottom;
    unsigned Width() const { return right - left; }
    unsigned Height() const { return bottom - top; }
};
PixelRect Expand(Rect lens, float reach, unsigned width, unsigned height) {
    return {
        static_cast<unsigned>(std::clamp(std::floor(lens.left - reach), 0.f, static_cast<float>(width))),
        static_cast<unsigned>(std::clamp(std::floor(lens.top - reach), 0.f, static_cast<float>(height))),
        static_cast<unsigned>(std::clamp(std::ceil(lens.right + reach), 0.f, static_cast<float>(width))),
        static_cast<unsigned>(std::clamp(std::ceil(lens.bottom + reach), 0.f, static_cast<float>(height)))
    };
}
}
struct OffscreenLiquidGlass::Impl {
    bool attempted = false, ready = false;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> material, blit;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> rasterizer;
    ComPtr<ID3D11Texture2D> input, backdrop, surface, staging;
    ComPtr<ID3D11ShaderResourceView> inputView, backdropView;
    ComPtr<ID3D11RenderTargetView> backdropTarget, surfaceTarget;
    unsigned inputWidth = 0, inputHeight = 0, backdropWidth = 0, backdropHeight = 0;
    unsigned surfaceWidth = 0, surfaceHeight = 0;
    bool Initialize(Driver driver) {
        if (attempted) return ready;
        attempted = true;
        const auto kind = driver == Driver::Warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
        constexpr D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0};
        if (FAILED(D3D11CreateDevice(nullptr, kind, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels, 1, D3D11_SDK_VERSION, &device, nullptr, &context))) return false;
        namespace shaders = lume_material_bytecode;
        if (FAILED(device->CreateVertexShader(shaders::vertex, sizeof(shaders::vertex), nullptr, &vertex)) ||
            FAILED(device->CreatePixelShader(shaders::liquidStudio, sizeof(shaders::liquidStudio), nullptr, &material)) ||
            FAILED(device->CreatePixelShader(shaders::sceneBlit, sizeof(shaders::sceneBlit), nullptr, &blit))) return false;
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth = sizeof(GlassConstants);
        buffer.Usage = D3D11_USAGE_DEFAULT;
        buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(device->CreateBuffer(&buffer, nullptr, &constants))) return false;
        D3D11_SAMPLER_DESC sample{};
        sample.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sample.AddressU = sample.AddressV = sample.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sample.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sample, &sampler))) return false;
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&raster, &rasterizer))) return false;
        ready = true;
        return true;
    }
    bool EnsureInput(unsigned width, unsigned height) {
        if (input && inputView && inputWidth == width && inputHeight == height) return true;
        inputView.Reset(); input.Reset();
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width = width; texture.Height = height;
        texture.MipLevels = texture.ArraySize = 1;
        texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM; texture.SampleDesc.Count = 1;
        texture.Usage = D3D11_USAGE_DEFAULT; texture.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&texture, nullptr, &input)) ||
            FAILED(device->CreateShaderResourceView(input.Get(), nullptr, &inputView))) return false;
        inputWidth = width; inputHeight = height;
        return true;
    }
    bool EnsureBackdrop(unsigned width, unsigned height) {
        if (backdrop && backdropView && backdropTarget && backdropWidth == width && backdropHeight == height) return true;
        backdropTarget.Reset(); backdropView.Reset(); backdrop.Reset();
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width = width; texture.Height = height; texture.MipLevels = 0; texture.ArraySize = 1;
        texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM; texture.SampleDesc.Count = 1;
        texture.Usage = D3D11_USAGE_DEFAULT;
        texture.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        texture.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (FAILED(device->CreateTexture2D(&texture, nullptr, &backdrop)) ||
            FAILED(device->CreateShaderResourceView(backdrop.Get(), nullptr, &backdropView)) ||
            FAILED(device->CreateRenderTargetView(backdrop.Get(), nullptr, &backdropTarget))) return false;
        backdropWidth = width; backdropHeight = height;
        return true;
    }
    bool EnsureSurface(unsigned width, unsigned height) {
        if (surface && surfaceTarget && staging && surfaceWidth == width && surfaceHeight == height) return true;
        surfaceTarget.Reset(); surface.Reset(); staging.Reset();
        D3D11_TEXTURE2D_DESC texture{};
        texture.Width = width; texture.Height = height; texture.MipLevels = texture.ArraySize = 1;
        texture.Format = DXGI_FORMAT_B8G8R8A8_UNORM; texture.SampleDesc.Count = 1;
        texture.Usage = D3D11_USAGE_DEFAULT; texture.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device->CreateTexture2D(&texture, nullptr, &surface)) ||
            FAILED(device->CreateRenderTargetView(surface.Get(), nullptr, &surfaceTarget))) return false;
        texture.Usage = D3D11_USAGE_STAGING; texture.BindFlags = 0; texture.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device->CreateTexture2D(&texture, nullptr, &staging))) return false;
        surfaceWidth = width; surfaceHeight = height;
        return true;
    }
    void Bind() {
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vertex.Get(), nullptr, 0);
        context->PSSetSamplers(0, 1, sampler.GetAddressOf());
        context->RSSetState(rasterizer.Get());
        context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    }
    void Unbind() {
        ID3D11ShaderResourceView* empty = nullptr;
        context->PSSetShaderResources(0, 1, &empty);
        context->OMSetRenderTargets(0, nullptr, nullptr);
    }
};
OffscreenLiquidGlass::OffscreenLiquidGlass(Driver driver) : driver_(driver) {}
OffscreenLiquidGlass::~OffscreenLiquidGlass() = default;
void OffscreenLiquidGlass::Reset() { impl_.reset(); }
bool OffscreenLiquidGlass::Render(const std::uint32_t* source, unsigned sourceWidth, unsigned sourceHeight,
    float paneWidthDip, float paneHeightDip, Rect lensDip, float dpiScale,
    const LumeStudioSettings& settings, Frame& output, float cornerRadiusDip) {
    if (!source || !PositiveSize(static_cast<float>(sourceWidth), static_cast<float>(sourceHeight)) ||
        !Finite(dpiScale) || dpiScale <= 0 || !PositiveSize(paneWidthDip * dpiScale, paneHeightDip * dpiScale) ||
        !Finite(lensDip.left) || !Finite(lensDip.top) || !Finite(lensDip.right) || !Finite(lensDip.bottom) ||
        !Finite(cornerRadiusDip) || lensDip.right <= lensDip.left || lensDip.bottom <= lensDip.top) return false;
    const float paneWidth = paneWidthDip * dpiScale, paneHeight = paneHeightDip * dpiScale;
    const auto panePixelWidth = static_cast<unsigned>(std::ceil(paneWidth));
    const auto panePixelHeight = static_cast<unsigned>(std::ceil(paneHeight));
    const Rect lens{lensDip.left * dpiScale, lensDip.top * dpiScale, lensDip.right * dpiScale, lensDip.bottom * dpiScale};
    if (!PositiveSize(lens.right - lens.left, lens.bottom - lens.top) ||
        lens.right <= 0 || lens.bottom <= 0 || lens.left >= paneWidth || lens.top >= paneHeight) return false;
    const auto profile = lume_studio_shape::Sanitized(settings);
    const float shadow = lume_studio_shape::ShadowReach(profile) * dpiScale + 2.f;
    const auto surface = Expand(lens, shadow, panePixelWidth, panePixelHeight);
    const float bend = 1414.213562f * profile.refDistance * std::sqrt(profile.refFactor * profile.refFactor - 1.f) *
        (1.f + .02f * profile.refDispersion) * dpiScale;
    const float sampleReach = std::max(shadow, bend + profile.blurRadius * (2.f / 3.f) + 3.f);
    const auto backdrop = Expand(lens, sampleReach, panePixelWidth, panePixelHeight);
    const float cover = std::max(paneWidth / sourceWidth, paneHeight / sourceHeight);
    const float imageWidth = sourceWidth * cover, imageHeight = sourceHeight * cover;
    const D3D11_VIEWPORT sourceViewport{(paneWidth - imageWidth) * .5f - backdrop.left,
        (paneHeight - imageHeight) * .5f - backdrop.top, imageWidth, imageHeight, 0, 1};
    if (sourceViewport.TopLeftX < D3D11_VIEWPORT_BOUNDS_MIN || sourceViewport.TopLeftY < D3D11_VIEWPORT_BOUNDS_MIN ||
        imageWidth > D3D11_VIEWPORT_BOUNDS_MAX || imageHeight > D3D11_VIEWPORT_BOUNDS_MAX ||
        !surface.Width() || !surface.Height() || !backdrop.Width() || !backdrop.Height()) return false;
    if (!impl_) impl_ = std::make_unique<Impl>();
    auto& gpu = *impl_;
    if (!gpu.Initialize(driver_) || !gpu.EnsureInput(sourceWidth, sourceHeight) ||
        !gpu.EnsureBackdrop(backdrop.Width(), backdrop.Height()) || !gpu.EnsureSurface(surface.Width(), surface.Height())) return false;
    gpu.context->UpdateSubresource(gpu.input.Get(), 0, nullptr, source, sourceWidth * 4u, 0);
    gpu.Bind();
    constexpr float clear[4]{};
    gpu.context->OMSetRenderTargets(1, gpu.backdropTarget.GetAddressOf(), nullptr);
    gpu.context->ClearRenderTargetView(gpu.backdropTarget.Get(), clear);
    gpu.context->RSSetViewports(1, &sourceViewport);
    gpu.context->PSSetShader(gpu.blit.Get(), nullptr, 0);
    gpu.context->PSSetShaderResources(0, 1, gpu.inputView.GetAddressOf());
    gpu.context->Draw(3, 0); gpu.Unbind();
    gpu.context->GenerateMips(gpu.backdropView.Get());
    GlassConstants values{};
    values.surfaceOrigin[0] = static_cast<float>(surface.left); values.surfaceOrigin[1] = static_cast<float>(surface.top);
    values.surfaceSize[0] = static_cast<float>(surface.Width()); values.surfaceSize[1] = static_cast<float>(surface.Height());
    values.outputOrigin[0] = static_cast<float>(backdrop.left); values.outputOrigin[1] = static_cast<float>(backdrop.top);
    values.outputSize[0] = static_cast<float>(backdrop.Width()); values.outputSize[1] = static_cast<float>(backdrop.Height());
    values.lensOrigin[0] = lens.left; values.lensOrigin[1] = lens.top;
    values.lensSize[0] = lens.right - lens.left; values.lensSize[1] = lens.bottom - lens.top;
    values.effect[0] = .69f; values.effect[1] = .18f; values.effect[2] = 1.1f; values.effect[3] = dpiScale;
    values.sampleBoundsMin[0] = static_cast<float>(backdrop.left); values.sampleBoundsMin[1] = static_cast<float>(backdrop.top);
    values.sampleBoundsMax[0] = static_cast<float>(backdrop.right - 1); values.sampleBoundsMax[1] = static_cast<float>(backdrop.bottom - 1);
    const float radius = cornerRadiusDip < 0 ? std::min(values.lensSize[0], values.lensSize[1]) * .5f :
        lume_studio_shape::LensRadius(values.lensSize[0], values.lensSize[1], cornerRadiusDip, dpiScale);
    values.studio = lume_studio_shape::BuildShaderConstants(values.lensSize[0], values.lensSize[1], radius, dpiScale);
    values.controls = lume_studio_shape::BuildControlConstants(profile);
    gpu.context->UpdateSubresource(gpu.constants.Get(), 0, nullptr, &values, 0, 0);
    const D3D11_VIEWPORT viewport{0, 0, values.surfaceSize[0], values.surfaceSize[1], 0, 1};
    gpu.context->OMSetRenderTargets(1, gpu.surfaceTarget.GetAddressOf(), nullptr);
    gpu.context->ClearRenderTargetView(gpu.surfaceTarget.Get(), clear);
    gpu.context->RSSetViewports(1, &viewport);
    gpu.context->PSSetShader(gpu.material.Get(), nullptr, 0);
    gpu.context->PSSetConstantBuffers(0, 1, gpu.constants.GetAddressOf());
    gpu.context->PSSetShaderResources(0, 1, gpu.backdropView.GetAddressOf());
    gpu.context->Draw(3, 0); gpu.Unbind();
    output.pixels.resize(static_cast<std::size_t>(surface.Width()) * surface.Height());
    gpu.context->CopyResource(gpu.staging.Get(), gpu.surface.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(gpu.context->Map(gpu.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) { gpu.ready = false; return false; }
    for (unsigned y = 0; y < surface.Height(); ++y)
        std::memcpy(output.pixels.data() + static_cast<std::size_t>(y) * surface.Width(),
            static_cast<const std::uint8_t*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch,
            static_cast<std::size_t>(surface.Width()) * sizeof(std::uint32_t));
    gpu.context->Unmap(gpu.staging.Get(), 0);
    output.width = surface.Width(); output.height = surface.Height();
    output.rect = {surface.left / dpiScale, surface.top / dpiScale, surface.right / dpiScale, surface.bottom / dpiScale};
    return true;
}
}  // namespace lume::platform::windows::material
