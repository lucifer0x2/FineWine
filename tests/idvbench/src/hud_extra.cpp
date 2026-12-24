#include "hud.hpp"

void Hud::byAlpha() {
    gpu.state(Blend::ByAlpha, ::Depth::Off, Cull::None);
    shape(float(gpu.back.w)/2, float(gpu.back.h)*.5f, 100, 30, {.9f,.5f,.2f,1}, {});
    gpu.state(Blend::Alpha, ::Depth::Off, Cull::None);
}

// None of this is in the client as far as we know. It is what a renderer must not get wrong if it is.
void Hud::more() {
    const float w = float(gpu.back.w), h = float(gpu.back.h);
    switch (extra) {
    case Nothing: return;
    case Light: // a cross of light, whose middle is brighter than white
        gpu.state(Blend::Add, ::Depth::Off, Cull::None);
        for (int i = 0; i < 5; ++i) {
            const V4 light{.10f+.05f*i, .16f, .09f, 0};
            shape(w/2, h*.4f, 70.f-9*i, 2.f+i, light, {});
            shape(w/2, h*.4f, 2.f+i, 70.f-9*i, light, {});
        }
        return;
    case Alpha: // an opaque panel, and light that goes by what the panel has left in the alpha
        shape(w/2, h*.5f, 150, 60, {.1f,.1f,.14f,1}, {0,4,1,0});
        return byAlpha();
    case View: // the program could read its back buffer in a shader at any time
        if (!view) CHECK(gpu.dev->CreateShaderResourceView(gpu.back.tex, nullptr, &view));
        return;
    case Window: { // another window of the same program shows something in the middle of this one's interface
        shape(w/2, h*.5f, 150, 60, {.1f,.1f,.14f,1}, {0,4,1,0});
        if (!second) {
            DXGI_SWAP_CHAIN_DESC d;
            CHECK(gpu.swap->GetDesc(&d));
            d.BufferDesc.Width = d.BufferDesc.Height = 64;
            d.OutputWindow = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "STATIC", "", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
            IDXGIFactory *factory;
            CHECK(gpu.swap->GetParent(__uuidof(IDXGIFactory), (void **)&factory));
            CHECK(factory->CreateSwapChain(gpu.dev, &d, &second));
            factory->Release();
        }
        CHECK(second->Present(0, 0));
        return byAlpha();
    }
    case Read: { // the picture is copied and its alpha shown, as a menu may blur what is behind it
        if (!copy.tex) copy = gpu.color(gpu.back.w, gpu.back.h, DXGI_FORMAT_R8G8B8A8_UNORM), alpha = gpu.program("hud.hlsl", "hudVS", "alphaPS", Layout::None);
        shape(w/2, h*.5f, 150, 60, {.1f,.1f,.14f,1}, {0,4,1,0});
        gpu.copy(copy.tex, gpu.back);
        gpu.textures(0, {&copy});
        const V4 data[4] = {{w*.3f, h*.5f, w*.1f, h*.1f}, {1,1,1,1}, {0,0,1,1}, {}};
        gpu.use(alpha);
        gpu.constants(1, element, data);
        gpu.quad();
        gpu.textures(0, {&font});
        return;
    }
    case Part: { // a rectangle is cleared, which is no draw
        ID3D11DeviceContext1 *context;
        CHECK(gpu.ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void **)&context));
        const float color[4] = {.2f, .3f, .5f, 1};
        const D3D11_RECT r{LONG(w*.4f), LONG(h*.6f), LONG(w*.6f), LONG(h*.7f)};
        context->ClearView(gpu.back.rtv, color, &r, 1);
        context->Release();
        return;
    }
    case Deep: // a thing with a depth of its own, such as a figure in a menu
        if (!depth.tex) depth = gpu.depth(gpu.back.w, gpu.back.h, DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_R24_UNORM_X8_TYPELESS);
        gpu.clearDepth(depth);
        gpu.target(&gpu.back, &depth, ::Depth::Write);
        gpu.state(Blend::Alpha, ::Depth::Write, Cull::None);
        shape(w*.75f, h*.4f, 60, 120, {.7f,.4f,.3f,.8f}, {0,20,1,0});
        gpu.target(&gpu.back, nullptr, ::Depth::Off);
        gpu.state(Blend::Alpha, ::Depth::Off, Cull::None);
        return;
    }
}
