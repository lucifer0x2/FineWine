#include "gpu.hpp"
#include <d3dcompiler.h>
#include <cstdio>
#include <vector>

Image Gpu::color(UINT w, UINT h, DXGI_FORMAT format) {
    Image image;
    image.w = w, image.h = h;
    D3D11_TEXTURE2D_DESC d{w, h, 1, 1, format, {1, 0}, D3D11_USAGE_DEFAULT,
                           D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    CHECK(dev->CreateTexture2D(&d, nullptr, &image.tex));
    CHECK(dev->CreateRenderTargetView(image.tex, nullptr, &image.rtv));
    CHECK(dev->CreateShaderResourceView(image.tex, nullptr, &image.srv));
    return image;
}

Image Gpu::depth(UINT w, UINT h, DXGI_FORMAT typeless, DXGI_FORMAT view, DXGI_FORMAT read) {
    Image image;
    image.w = w, image.h = h;
    D3D11_TEXTURE2D_DESC d{w, h, 1, 1, typeless, {1, 0}, D3D11_USAGE_DEFAULT,
                           D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    CHECK(dev->CreateTexture2D(&d, nullptr, &image.tex));
    D3D11_DEPTH_STENCIL_VIEW_DESC z{};
    z.Format = view;
    z.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    CHECK(dev->CreateDepthStencilView(image.tex, &z, &image.dsv));
    z.Flags = D3D11_DSV_READ_ONLY_DEPTH;
    CHECK(dev->CreateDepthStencilView(image.tex, &z, &image.readonly));
    D3D11_SHADER_RESOURCE_VIEW_DESC s{};
    s.Format = read;
    s.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    s.Texture2D.MipLevels = 1;
    CHECK(dev->CreateShaderResourceView(image.tex, &s, &image.srv));
    return image;
}

Image Gpu::texture(UINT w, UINT h, const void *rgba, bool srgb, bool mips) {
    Image image;
    image.w = w, image.h = h;
    D3D11_TEXTURE2D_DESC d{w, h, mips ? 0u : 1u, 1, srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM,
                           {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    if (mips) {
        d.BindFlags |= D3D11_BIND_RENDER_TARGET;
        d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    }
    CHECK(dev->CreateTexture2D(&d, nullptr, &image.tex));
    ctx->UpdateSubresource(image.tex, 0, nullptr, rgba, w*4, 0);
    CHECK(dev->CreateShaderResourceView(image.tex, nullptr, &image.srv));
    if (mips) ctx->GenerateMips(image.srv);
    return image;
}

ID3D11Buffer *Gpu::buffer(const void *data, UINT bytes, UINT bind) {
    ID3D11Buffer *result;
    D3D11_BUFFER_DESC d{(bytes + 15) & ~15u, data ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT, bind, 0, 0, 0};
    if (data) d.ByteWidth = bytes;
    D3D11_SUBRESOURCE_DATA init{data, 0, 0};
    CHECK(dev->CreateBuffer(&d, data ? &init : nullptr, &result));
    return result;
}

static std::string slurp(const std::string &path) {
    FILE *in = fopen(path.c_str(), "rb");
    if (!in) fail("Missing %s", path.c_str());
    std::string text;
    char block[4096];
    for (size_t n; (n = fread(block, 1, sizeof block, in)) > 0;) text.append(block, n);
    fclose(in);
    return text;
}

static ID3DBlob *compile(const std::string &source, const char *file, const char *entry, const char *profile) {
    ID3DBlob *code = nullptr, *error = nullptr;
    HRESULT hr = D3DCompile(source.data(), source.size(), file, nullptr, nullptr, entry, profile,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &error);
    if (FAILED(hr)) fail("%s %s: %s", file, entry, error ? (char *)error->GetBufferPointer() : "compile failed");
    return code;
}

// MinGW has no __uuidof for this interface. d3dcompiler_47 value.
static const GUID reflection = {0x8d536ca1, 0x0cca, 0x4956, {0xa8, 0x37, 0x78, 0x69, 0x63, 0x75, 0x55, 0x84}};

Program Gpu::program(const char *file, const char *vs, const char *ps, Layout layout) {
    Program p;
    auto source = slurp("shaders/common.hlsl") + "\n#line 1\n" + slurp(std::string("shaders/") + file);
    auto v = compile(source, file, vs, "vs_5_0");
    CHECK(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &p.vs));
    if (ps) {
        auto f = compile(source, file, ps, "ps_5_0");
        CHECK(dev->CreatePixelShader(f->GetBufferPointer(), f->GetBufferSize(), nullptr, &p.ps));
        ID3D11ShaderReflection *info;
        CHECK(D3DReflect(f->GetBufferPointer(), f->GetBufferSize(), reflection, (void **)&info));
        D3D11_SHADER_DESC desc;
        CHECK(info->GetDesc(&desc));
        for (UINT i = 0; i < desc.BoundResources; ++i) {
            D3D11_SHADER_INPUT_BIND_DESC b;
            CHECK(info->GetResourceBindingDesc(i, &b));
            if (b.Type == D3D_SIT_TEXTURE) p.reads |= 1u << b.BindPoint;
        }
        info->Release();
        f->Release();
    }
    const auto V = D3D11_INPUT_PER_VERTEX_DATA;
    const D3D11_INPUT_ELEMENT_DESC prop[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, V, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, V, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, V, 0}};
    const D3D11_INPUT_ELEMENT_DESC clod[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, V, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, V, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, V, 0}};
    if (layout != Layout::None)
        CHECK(dev->CreateInputLayout(layout == Layout::Prop ? prop : clod, 3, v->GetBufferPointer(),
                                     v->GetBufferSize(), &p.layout));
    v->Release();
    return p;
}
