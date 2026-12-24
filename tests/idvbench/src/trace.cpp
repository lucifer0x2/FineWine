#include "trace.hpp"
#include "gpu.hpp"

static std::string text(const char *format, auto... args) {
    char buffer[256];
    snprintf(buffer, sizeof buffer, format, args...);
    return buffer;
}

void Trace::begin(const char *path) {
    file = fopen(path, "wb");
    if (!file) fail("Cannot write trace %s", path);
    active = true;
}

void Trace::flush() {
    if (repeat) fprintf(file, "%s n=%u\n", last.c_str(), repeat);
    repeat = 0;
}

void Trace::emit(const std::string &line) {
    if (repeat && line == last) { ++repeat; return; }
    flush();
    last = line;
    repeat = 1;
}

int Trace::texture(ID3D11Resource *resource) {
    if (!resource) return 0;
    auto [it, fresh] = textures.try_emplace(resource, int(textures.size())+1);
    if (fresh) {
        ID3D11Texture2D *tex = nullptr;
        CHECK(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void **)&tex));
        D3D11_TEXTURE2D_DESC d;
        tex->GetDesc(&d);
        tex->Release();
        flush();
        fprintf(file, "texture id=%d w=%u h=%u format=%d samples=%u mips=%u layers=%u srv=%d\n", it->second,
                d.Width, d.Height, d.Format, d.SampleDesc.Count, d.MipLevels, d.ArraySize,
                !!(d.BindFlags & D3D11_BIND_SHADER_RESOURCE));
    }
    return it->second;
}

std::string Trace::depth(ID3D11DepthStencilView *dsv) {
    if (!dsv) return " z=0";
    ID3D11Resource *resource;
    dsv->GetResource(&resource);
    D3D11_DEPTH_STENCIL_VIEW_DESC d;
    dsv->GetDesc(&d);
    auto line = text(" z=%d view=%d zformat=%d readonly=%d", texture(resource), view(dsv), d.Format,
                     !!(d.Flags & D3D11_DSV_READ_ONLY_DEPTH));
    resource->Release();
    return line;
}

void Trace::draw(ID3D11DeviceContext *ctx, uint32_t reads) {
    if (!active) return;
    ID3D11RenderTargetView *rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView *dsv = nullptr;
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
    int targets = 0, color = 0;
    for (int i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
        if (!rtv[i]) continue;
        targets = i+1;
        if (!i) {
            ID3D11Resource *resource;
            rtv[i]->GetResource(&resource);
            color = texture(resource);
            resource->Release();
        }
        rtv[i]->Release();
    }
    std::string line = "draw" + depth(dsv);
    if (dsv) dsv->Release();
    ID3D11DepthStencilState *state = nullptr;
    UINT stencil;
    D3D11_DEPTH_STENCIL_DESC ds{};
    ctx->OMGetDepthStencilState(&state, &stencil);
    ds.DepthEnable = TRUE, ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL, ds.DepthFunc = D3D11_COMPARISON_LESS;
    if (state) state->GetDesc(&ds), state->Release();
    UINT ports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ctx->RSGetViewports(&ports, vp);
    ID3D11RasterizerState *raster = nullptr;
    D3D11_RASTERIZER_DESC rs{};
    ctx->RSGetState(&raster);
    if (raster) raster->GetDesc(&rs), raster->Release();
    line += text(" rt=%d targets=%d enable=%d func=%d mask=%d ports=%u vp=%g,%g,%g,%g,%g,%g scissor=%d", color,
                 targets, ds.DepthEnable, ds.DepthFunc, ds.DepthWriteMask, ports, vp[0].TopLeftX, vp[0].TopLeftY,
                 vp[0].Width, vp[0].Height, vp[0].MinDepth, vp[0].MaxDepth, rs.ScissorEnable);
    ID3D11ShaderResourceView *srvs[16]{};
    ctx->PSGetShaderResources(0, 16, srvs);
    line += " reads=";
    for (int i = 0; i < 16; ++i) {
        if (!srvs[i]) continue;
        if (reads & (1u << i)) {
            ID3D11Resource *resource;
            D3D11_SHADER_RESOURCE_VIEW_DESC d;
            srvs[i]->GetResource(&resource);
            srvs[i]->GetDesc(&d);
            line += text("%d:%d:%d,", i, texture(resource), d.Format);
            resource->Release();
        }
        srvs[i]->Release();
    }
    emit(line);
}

void Trace::clearDepth(ID3D11DepthStencilView *dsv, float value) {
    if (active) emit("clear" + depth(dsv) + text(" value=%g", value));
}

void Trace::operation(const char *name, ID3D11Resource *dst, ID3D11Resource *src) {
    if (!active) return;
    int to = texture(dst), from = texture(src);
    emit(text("op name=%s rt=%d src=%d", name, to, from));
}

void Trace::present(ID3D11Texture2D *back) {
    if (!active) return;
    int id = texture(back);
    flush();
    fprintf(file, "present rt=%d\n", id);
    fclose(file);
    file = nullptr;
    active = false;
}
