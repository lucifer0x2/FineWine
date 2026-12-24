#include "gpu.hpp"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

void fail(const char *format, ...) {
    va_list args;
    va_start(args, format);
    fputs("idvbench: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    fflush(stderr);
    ExitProcess(1);
}

void checkResult(HRESULT hr, const char *what, int line) {
    if (FAILED(hr)) fail("line %d: %s = %#lx", line, what, (unsigned long)hr);
}

void Gpu::open(HWND hwnd, UINT w, UINT h) {
    window = hwnd;
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = w;
    sd.BufferDesc.Height = h;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | (readable ? DXGI_USAGE_SHADER_INPUT : 0);
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.OutputWindow = hwnd;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    CHECK(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                        D3D11_SDK_VERSION, &sd, &swap, &dev, &level, &ctx));
    IDXGIDevice *dxgi;
    IDXGIAdapter *card;
    DXGI_ADAPTER_DESC ad;
    CHECK(dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi));
    CHECK(dxgi->GetAdapter(&card));
    CHECK(card->GetDesc(&ad));
    char name[128]{};
    WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, name, sizeof name - 1, nullptr, nullptr);
    adapter = name;
    CHECK(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back.tex));
    CHECK(dev->CreateRenderTargetView(back.tex, nullptr, &back.rtv));
    D3D11_TEXTURE2D_DESC td;
    back.tex->GetDesc(&td);
    back.w = td.Width;
    back.h = td.Height;
    if (back.w != w || back.h != h) fail("Swap chain is %ux%u, expected %ux%u", back.w, back.h, w, h);
    createStates();
}

void Gpu::createStates() {
    for (int i = 0; i < 5; ++i) {
        D3D11_BLEND_DESC d{};
        auto &t = d.RenderTarget[0];
        t.BlendEnable = i != 0;
        t.SrcBlend = i == 4 ? D3D11_BLEND_DEST_ALPHA : i == 1 ? D3D11_BLEND_SRC_ALPHA : i == 2 ? D3D11_BLEND_ONE : D3D11_BLEND_ZERO;
        t.DestBlend = i == 4 ? D3D11_BLEND_ZERO : i == 1 ? D3D11_BLEND_INV_SRC_ALPHA : i == 2 ? D3D11_BLEND_ONE : D3D11_BLEND_SRC_COLOR;
        t.SrcBlendAlpha = D3D11_BLEND_ZERO;
        t.DestBlendAlpha = D3D11_BLEND_ONE;
        t.BlendOp = t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        CHECK(dev->CreateBlendState(&d, &blends[i]));
    }
    for (int i = 0; i < 3; ++i) {
        D3D11_DEPTH_STENCIL_DESC d{};
        d.DepthEnable = i != 0;
        d.DepthWriteMask = i == 1 ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        d.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        CHECK(dev->CreateDepthStencilState(&d, &depths[i]));
    }
    for (int cull = 0; cull < 3; ++cull)
        for (int bias = 0; bias < 2; ++bias) {
            D3D11_RASTERIZER_DESC d{};
            d.FillMode = D3D11_FILL_SOLID;
            d.CullMode = D3D11_CULL_MODE(cull == 0 ? D3D11_CULL_NONE : cull == 1 ? D3D11_CULL_BACK : D3D11_CULL_FRONT);
            d.FrontCounterClockwise = TRUE;
            d.DepthClipEnable = TRUE;
            d.DepthBias = bias ? 60 : 0;
            d.SlopeScaledDepthBias = bias ? 2.f : 0;
            CHECK(dev->CreateRasterizerState(&d, &rasters[cull][bias]));
        }
    ID3D11SamplerState *samplers[3];
    for (int i = 0; i < 3; ++i) {
        D3D11_SAMPLER_DESC d{};
        d.Filter = i == 0 ? D3D11_FILTER_ANISOTROPIC : i == 1 ? D3D11_FILTER_MIN_MAG_MIP_LINEAR
                 : D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        d.AddressU = d.AddressV = d.AddressW = i == 0 ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
        d.MaxAnisotropy = 4;
        d.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        d.MaxLOD = D3D11_FLOAT32_MAX;
        CHECK(dev->CreateSamplerState(&d, &samplers[i]));
    }
    ctx->PSSetSamplers(0, 3, samplers);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

void Gpu::constants(UINT slot, ID3D11Buffer *buffer, const void *data) {
    ctx->UpdateSubresource(buffer, 0, nullptr, data, 0, 0);
    ctx->VSSetConstantBuffers(slot, 1, &buffer);
    ctx->PSSetConstantBuffers(slot, 1, &buffer);
}

void Gpu::target(const Image *color, const Image *depth, Depth mode) {
    // An input that is still bound would silently null the new output.
    ID3D11ShaderResourceView *none[8]{};
    ctx->PSSetShaderResources(0, 8, none);
    ctx->OMSetRenderTargets(color ? 1 : 0, color ? &color->rtv : nullptr,
                            depth ? mode == Depth::Read ? depth->readonly : depth->dsv : nullptr);
    const Image *size = color ? color : depth;
    D3D11_VIEWPORT vp{0, 0, float(size->w), float(size->h), 0, 1};
    ctx->RSSetViewports(1, &vp);
}

void Gpu::textures(UINT slot, std::initializer_list<const Image *> images) {
    ID3D11ShaderResourceView *views[8]{};
    UINT n = 0;
    for (auto image : images) views[n++] = image ? image->srv : nullptr;
    ctx->PSSetShaderResources(slot, n, views);
}

void Gpu::state(Blend blend, Depth depth, Cull cull, bool bias) {
    ctx->OMSetBlendState(blends[int(blend)], nullptr, ~0u);
    ctx->OMSetDepthStencilState(depths[int(depth)], 0);
    ctx->RSSetState(rasters[int(cull)][bias]);
}

void Gpu::use(const Program &program) {
    ctx->IASetInputLayout(program.layout);
    ctx->VSSetShader(program.vs, nullptr, 0);
    ctx->PSSetShader(program.ps, nullptr, 0);
    reads = program.reads;
}

void Gpu::draw(UINT count, UINT first) {
    ctx->DrawIndexed(count, first, 0);
    trace.draw(ctx, reads);
    ++draws;
    triangles += count/3;
}

void Gpu::quad() {
    ctx->Draw(6, 0);
    trace.draw(ctx, reads);
    ++draws;
    triangles += 2;
}

void Gpu::fullscreen(const Program &program, const Image &dst, std::initializer_list<const Image *> src, Blend blend) {
    target(&dst, nullptr, Depth::Off);
    state(blend, Depth::Off, Cull::None);
    textures(0, src);
    use(program);
    ctx->Draw(3, 0);
    trace.draw(ctx, reads);
    ++draws;
    ++triangles;
}

void Gpu::clear(const Image &image, float r, float g, float b, float a) {
    const float value[4] = {r, g, b, a};
    trace.operation("reset", image.tex, nullptr);
    ctx->ClearRenderTargetView(image.rtv, value);
}

void Gpu::clearDepth(const Image &image) {
    trace.clearDepth(image.dsv, 1);
    ctx->ClearDepthStencilView(image.dsv, D3D11_CLEAR_DEPTH, 1, 0);
}

void Gpu::copy(ID3D11Resource *dst, const Image &src) {
    trace.operation("copy", dst, src.tex);
    ctx->CopyResource(dst, src.tex);
}

HRESULT Gpu::present(UINT sync) {
    trace.present(back.tex);
    HRESULT hr = swap->Present(sync, 0);
    checkResult(hr, "Present", __LINE__);
    return hr;
}

void Gpu::resize(UINT w, UINT h) {
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    back.rtv->Release();
    back.tex->Release();
    CHECK(swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0));
    CHECK(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back.tex));
    CHECK(dev->CreateRenderTargetView(back.tex, nullptr, &back.rtv));
    back.w = w;
    back.h = h;
}

void Gpu::renew() {
    DXGI_SWAP_CHAIN_DESC sd;
    CHECK(swap->GetDesc(&sd));
    IDXGIFactory *factory;
    CHECK(swap->GetParent(__uuidof(IDXGIFactory), (void **)&factory));
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    back.rtv->Release();
    back.tex->Release();
    swap->Release();
    ctx->Flush();
    CHECK(factory->CreateSwapChain(dev, &sd, &swap));
    factory->Release();
    CHECK(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back.tex));
    CHECK(dev->CreateRenderTargetView(back.tex, nullptr, &back.rtv));
}

unsigned long Gpu::close() {
    ctx->ClearState();
    back.rtv->Release();
    back.tex->Release();
    swap->Release();
    ctx->Flush();
    dev->AddRef();
    return dev->Release();
}
