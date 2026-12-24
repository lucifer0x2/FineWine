/* Direct3D 11 render passes that DXMT joins, or whose old content it does not load or store. Draws offscreen, reads back.
 *
 *   cover    a triangle over the whole target, and draws that nearly cover it: what they leave out has to stay
 *   depth    a clear of depth or stencil between draws into the same colour target, with and without depth tests before it
 *   between  a pass whose result is read before the next pass overwrites it
 *   resolve  more draws into the source after it was resolved, and a second resolve
 *   discard  DiscardView and DiscardResource, then a draw into a part of the target
 *   sampled  a pass reads the depth buffer it has bound read-only, between passes that clear it and write to it
 *   query    an occlusion query that ends with its pass counts nothing of the pass after it
 *
 * Without an argument all of them run. Prints one line per failure and "d3d11-passes: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-passes.exe d3d11-passes.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { SIDE = 64, RED = 0xff0000ff, GREEN = 0xff00ff00, BLUE = 0xffff0000 };

static const char code[] =
"cbuffer C : register(b0) { float4 colour; float4 box; float z; };\n"
"float4 vs_cover(uint i : SV_VertexID) : SV_Position { float2 u = float2((i << 1) & 2, i & 2); return float4(u*2 - 1, 0, 1); }\n"
"float4 vs_short(uint i : SV_VertexID) : SV_Position { float2 u = float2((i << 1) & 2, i & 2); return float4(u*1.9 - 1, 0, 1); }\n"
"float4 vs_box(uint i : SV_VertexID) : SV_Position { float2 u = float2(i == 1 || i == 2 || i == 4, i == 2 || i == 4 || i == 5); return float4(box.xy + u*box.zw, z, 1); }\n"
"float4 ps(float4 p : SV_Position) : SV_Target { return colour; }\n"
"float4 ps_holes(float4 p : SV_Position) : SV_Target { if (p.x < 32) discard; return colour; }\n"
"struct M { float4 c : SV_Target; uint m : SV_Coverage; };\n"
"M ps_mask(float4 p : SV_Position) { M o; o.c = colour; o.m = p.x < 32 ? 0 : 1; return o; }\n"
"struct T { float4 b : SV_Target1; };\n"
"T ps_second(float4 p : SV_Position) { T o; o.b = colour; return o; }\n"
"Texture2D<float4> image : register(t0);\n"
"float4 ps_copy(float4 p : SV_Position) : SV_Target { return image.Load(int3(p.xy, 0)); }\n"
"float4 ps_depth(float4 p : SV_Position) : SV_Target { float d = image.Load(int3(64 - p.xy, 0)).x; return float4(d == .75, d == .25, d == 0, 1); }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11DeviceContext1 *context1;
static ID3D11Buffer *constants;
static ID3D11VertexShader *vs_cover, *vs_short, *vs_box;
static ID3D11PixelShader *ps, *ps_holes, *ps_mask, *ps_second, *ps_copy, *ps_depth;
static ID3D11RasterizerState *no_cull, *cull_back, *cull_front, *scissor;
static ID3D11DepthStencilState *no_depth, *less, *stencil_set, *stencil_equal;
static ID3D11BlendState *add, *only_red;
static int failures;

typedef struct { ID3D11Texture2D *t; ID3D11RenderTargetView *rtv; ID3D11DepthStencilView *dsv; ID3D11ShaderResourceView *srv; } Target;

static Target target(DXGI_FORMAT format, UINT samples)
{
    const int depth = format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, format, { samples }, D3D11_USAGE_DEFAULT,
        depth ? D3D11_BIND_DEPTH_STENCIL : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE };
    Target o = { 0 };
    CHECK(ID3D11Device_CreateTexture2D(device, &d, NULL, &o.t));
    if (depth) CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)o.t, NULL, &o.dsv));
    else {
        CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)o.t, NULL, &o.rtv));
        CHECK(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)o.t, NULL, &o.srv));
    }
    return o;
}

static void create(void)
{
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
    D3D11_BUFFER_DESC b = { 48, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
    D3D11_RASTERIZER_DESC r = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    D3D11_DEPTH_STENCIL_DESC z = { FALSE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS };
    D3D11_BLEND_DESC blend = { 0 };
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    CHECK(ID3D11DeviceContext_QueryInterface(context, &IID_ID3D11DeviceContext1, (void **)&context1));
    CHECK(ID3D11Device_CreateBuffer(device, &b, NULL, &constants));
    SHADER(Vertex, vs_cover, "vs_5_0"); SHADER(Vertex, vs_short, "vs_5_0"); SHADER(Vertex, vs_box, "vs_5_0");
    SHADER(Pixel, ps, "ps_5_0"); SHADER(Pixel, ps_holes, "ps_5_0"); SHADER(Pixel, ps_mask, "ps_5_0"); SHADER(Pixel, ps_second, "ps_5_0"); SHADER(Pixel, ps_copy, "ps_5_0"); SHADER(Pixel, ps_depth, "ps_5_0");
    r.DepthClipEnable = TRUE;
    CHECK(ID3D11Device_CreateRasterizerState(device, &r, &no_cull));
    r.CullMode = D3D11_CULL_BACK; CHECK(ID3D11Device_CreateRasterizerState(device, &r, &cull_back));
    r.CullMode = D3D11_CULL_FRONT; CHECK(ID3D11Device_CreateRasterizerState(device, &r, &cull_front));
    r.CullMode = D3D11_CULL_NONE; r.ScissorEnable = TRUE; CHECK(ID3D11Device_CreateRasterizerState(device, &r, &scissor));
    CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &no_depth));
    z.DepthEnable = TRUE; CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &less));
    z.DepthEnable = FALSE; z.StencilEnable = TRUE; z.StencilReadMask = z.StencilWriteMask = 0xff;
    z.FrontFace.StencilFailOp = z.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
    z.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE; z.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS; z.BackFace = z.FrontFace;
    CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &stencil_set));
    z.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP; z.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL; z.BackFace = z.FrontFace;
    CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &stencil_equal));
    blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
    CHECK(ID3D11Device_CreateBlendState(device, &blend, &only_red));
    blend.RenderTarget[0] = (D3D11_RENDER_TARGET_BLEND_DESC){ TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD,
        D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 0xf };
    CHECK(ID3D11Device_CreateBlendState(device, &blend, &add));
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &constants);
}

static void view(float w, float h) { D3D11_VIEWPORT v = { 0, 0, w, h, 0, 1 }; ID3D11DeviceContext_RSSetViewports(context, 1, &v); }
static void into(Target *t, Target *z) { ID3D11DeviceContext_OMSetRenderTargets(context, 1, &t->rtv, z ? z->dsv : NULL); view(SIDE, SIDE); }
static void plain(void)
{
    ID3D11DeviceContext_RSSetState(context, no_cull);
    ID3D11DeviceContext_OMSetDepthStencilState(context, no_depth, 0);
    ID3D11DeviceContext_OMSetBlendState(context, NULL, NULL, ~0u);
}
static void set(UINT colour, float x, float y, float w, float h, float z)
{
    float v[12] = { (colour & 255)/255.f, (colour >> 8 & 255)/255.f, (colour >> 16 & 255)/255.f, (colour >> 24)/255.f, x, y, w, h, z };
    ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *)constants, 0, NULL, v, 0, 0);
}
/* A box in parts of the target, from the upper left corner */
static void box(UINT colour, float x, float y, float w, float h, float z)
{
    set(colour, x*2 - 1, 1 - y*2, w*2, -h*2, z);
    ID3D11DeviceContext_VSSetShader(context, vs_box, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
    ID3D11DeviceContext_Draw(context, 6, 0);
}
static void clear(Target *t, UINT c) { float v[4] = { (c & 255)/255.f, (c >> 8 & 255)/255.f, (c >> 16 & 255)/255.f, (c >> 24)/255.f }; ID3D11DeviceContext_ClearRenderTargetView(context, t->rtv, v); }

static void expect(const char *name, Target *t, UINT left, UINT right)
{
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1 }, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *s;
    unsigned wrong = 0, first = 0;
    CHECK(ID3D11Device_CreateTexture2D(device, &d, NULL, &s));
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)s, (ID3D11Resource *)t->t);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)s, 0, D3D11_MAP_READ, 0, &m));
    for (unsigned y = 0; y < SIDE; ++y) for (unsigned x = 0; x < SIDE; ++x) {
        UINT is = *(UINT *)((char *)m.pData + y*m.RowPitch + x*4);
        if (is != (x < SIDE/2 ? left : right) && !wrong++) first = is;
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)s, 0);
    ID3D11Texture2D_Release(s);
    if (wrong) { printf("%s: %u pixels wrong, first %08x\n", name, wrong, first); failures++; }
}

/* The target is red and stored. Then comes one draw in a pass of its own. */
static void cover_one(const char *name, ID3D11VertexShader *vs, ID3D11PixelShader *shader, ID3D11RasterizerState *rs, ID3D11BlendState *blend, Target *z, float width, UINT start, UINT left, UINT right)
{
    Target t = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), other = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    D3D11_RECT half = { SIDE/2, 0, SIDE, SIDE };
    ID3D11RenderTargetView *two[2] = { t.rtv, other.rtv };
    clear(&t, RED); plain(); into(&t, NULL); box(RED, 0, 0, 1, 1, 0);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)other.t, (ID3D11Resource *)t.t);
    if (z) ID3D11DeviceContext_ClearDepthStencilView(context, z->dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0, 0);
    into(&t, z);
    if (shader == ps_second) ID3D11DeviceContext_OMSetRenderTargets(context, 2, two, NULL);
    view(width, SIDE);
    set(GREEN, 0, 0, 0, 0, 0);
    ID3D11DeviceContext_RSSetState(context, rs);
    ID3D11DeviceContext_RSSetScissorRects(context, 1, &half);
    ID3D11DeviceContext_OMSetBlendState(context, blend, NULL, ~0u);
    if (z) ID3D11DeviceContext_OMSetDepthStencilState(context, less, 0);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, shader, NULL, 0);
    ID3D11DeviceContext_Draw(context, 3, start);
    expect(name, &t, left, right);
    if (shader == ps_second) expect("cover, second target", &other, GREEN, GREEN);
}

static void cover(void)
{
    Target z = target(DXGI_FORMAT_D32_FLOAT_S8X24_UINT, 1);
    cover_one("cover, whole", vs_cover, ps, no_cull, NULL, NULL, SIDE, 0, GREEN, GREEN);
    cover_one("cover, back faces culled", vs_cover, ps, cull_back, NULL, NULL, SIDE, 0, RED, RED);
    cover_one("cover, front faces culled", vs_cover, ps, cull_front, NULL, NULL, SIDE, 0, GREEN, GREEN);
    cover_one("cover, scissor", vs_cover, ps, scissor, NULL, NULL, SIDE, 0, RED, GREEN);
    cover_one("cover, viewport", vs_cover, ps, no_cull, NULL, NULL, SIDE/2, 0, GREEN, RED);
    cover_one("cover, blending", vs_cover, ps, no_cull, add, NULL, SIDE, 0, RED | GREEN, RED | GREEN);
    cover_one("cover, one channel", vs_cover, ps, no_cull, only_red, NULL, SIDE, 0, 0xff000000, 0xff000000);
    cover_one("cover, discard", vs_cover, ps_holes, no_cull, NULL, NULL, SIDE, 0, RED, GREEN);
    cover_one("cover, coverage mask", vs_cover, ps_mask, no_cull, NULL, NULL, SIDE, 0, RED, GREEN);
    cover_one("cover, depth test fails", vs_cover, ps, no_cull, NULL, &z, SIDE, 0, RED, RED);
    cover_one("cover, target without output", vs_cover, ps_second, no_cull, NULL, NULL, SIDE, 0, RED, RED);
    {   /* This triangle leaves the upper right corner out. Look only at that and at the opposite one. */
        Target t = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), s = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1);
        plain(); into(&t, NULL); box(RED, 0, 0, 1, 1, 0);
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)s.t, (ID3D11Resource *)t.t);
        into(&t, NULL); set(GREEN, 0, 0, 0, 0, 0);
        ID3D11DeviceContext_VSSetShader(context, vs_short, NULL, 0);
        ID3D11DeviceContext_Draw(context, 3, 0);
        D3D11_BOX lower = { 0, 0, 0, 1, 1, 1 }, upper = { SIDE - 1, 0, 0, SIDE, 1, 1 };
        plain(); clear(&s, 0);
        for (UINT x = 0; x < SIDE; ++x) for (UINT y = 0; y < SIDE; ++y)
            ID3D11DeviceContext_CopySubresourceRegion(context, (ID3D11Resource *)s.t, 0, x, y, 0, (ID3D11Resource *)t.t, 0, x < SIDE/2 ? &lower : &upper);
        expect("cover, too short", &s, GREEN, RED);
    }
}

static void depth_case(const char *name, int tested, UINT planes)
{
    Target t = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), z = target(DXGI_FORMAT_D32_FLOAT_S8X24_UINT, 1);
    clear(&t, BLUE); plain();
    ID3D11DeviceContext_ClearDepthStencilView(context, z.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    into(&t, &z);
    if (tested & 1) ID3D11DeviceContext_OMSetDepthStencilState(context, less, 0);
    box(RED, 0, 0, 1, 1, .25f);
    if (tested & 1) box(BLUE, 0, 0, 1, 1, .5f); /* behind, so it must not show */
    if (tested & 2) { ID3D11DeviceContext_OMSetDepthStencilState(context, stencil_set, 7); box(RED, 0, 0, 1, 1, .25f); }
    ID3D11DeviceContext_ClearDepthStencilView(context, z.dsv, planes, 1, 3);
    if (tested & 2) { /* stencil is 3 after its clear, else still 7 */
        ID3D11DeviceContext_OMSetDepthStencilState(context, stencil_equal, planes & D3D11_CLEAR_STENCIL ? 3 : 7);
        box(GREEN, 0, 0, .5f, 1, .75f);
        ID3D11DeviceContext_OMSetDepthStencilState(context, stencil_equal, planes & D3D11_CLEAR_STENCIL ? 7 : 3);
        box(BLUE, 0, 0, 1, 1, .75f);
        expect(name, &t, GREEN, RED);
        return;
    }
    ID3D11DeviceContext_OMSetDepthStencilState(context, less, 0);
    box(GREEN, 0, 0, .5f, 1, .75f);
    box(BLUE, 0, 0, .5f, 1, .8f);
    expect(name, &t, (tested & 1) && !(planes & D3D11_CLEAR_DEPTH) ? RED : GREEN, RED);
}

static void depth(void)
{
    const UINT both = D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL;
    depth_case("depth, nothing tested before", 0, both);
    depth_case("depth, tested before", 1, both);
    depth_case("depth, only depth cleared", 1, D3D11_CLEAR_DEPTH);
    depth_case("depth, only stencil cleared", 1, D3D11_CLEAR_STENCIL);
    depth_case("depth, stencil used before", 2, both);
    depth_case("depth, stencil kept", 2, D3D11_CLEAR_DEPTH);
}

static void between(void)
{
    Target a = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), b = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    ID3D11ShaderResourceView *none = NULL;
    clear(&a, BLUE); plain(); into(&a, NULL); box(RED, .5f, 0, .5f, 1, 0);
    into(&b, NULL);
    ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &a.srv);
    ID3D11DeviceContext_VSSetShader(context, vs_cover, NULL, 0); ID3D11DeviceContext_PSSetShader(context, ps_copy, NULL, 0);
    ID3D11DeviceContext_Draw(context, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &none);
    into(&a, NULL); set(GREEN, 0, 0, 0, 0, 0);
    ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0); ID3D11DeviceContext_Draw(context, 3, 0);
    expect("between, the copy", &b, BLUE, RED);
    expect("between, the target", &a, GREEN, GREEN);
}

static void resolve(void)
{
    Target m = target(DXGI_FORMAT_R8G8B8A8_UNORM, 4), one = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), two = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    clear(&m, BLUE); plain(); into(&m, NULL); box(RED, .5f, 0, .5f, 1, 0);
    ID3D11DeviceContext_ResolveSubresource(context, (ID3D11Resource *)one.t, 0, (ID3D11Resource *)m.t, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    into(&m, NULL); box(GREEN, 0, 0, .5f, 1, 0);
    ID3D11DeviceContext_ResolveSubresource(context, (ID3D11Resource *)two.t, 0, (ID3D11Resource *)m.t, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    expect("resolve, first", &one, BLUE, RED);
    expect("resolve, source used again", &two, GREEN, RED);
    clear(&m, GREEN); into(&m, NULL); box(RED, .5f, 0, .5f, 1, 0);
    ID3D11DeviceContext_ResolveSubresource(context, (ID3D11Resource *)one.t, 0, (ID3D11Resource *)m.t, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    expect("resolve, source cleared", &one, GREEN, RED);
}

static void discard(void)
{
    Target t = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1);
    for (int whole = 0; whole < 2; ++whole) {
        clear(&t, BLUE); plain(); into(&t, NULL); box(RED, 0, 0, 1, 1, 0);
        if (whole) ID3D11DeviceContext1_DiscardResource(context1, (ID3D11Resource *)t.t);
        else ID3D11DeviceContext1_DiscardView(context1, (ID3D11View *)t.rtv);
        into(&t, NULL); box(GREEN, 0, 0, .5f, 1, 0); box(RED, .5f, 0, .5f, 1, 0);
        expect(whole ? "discard, resource" : "discard, view", &t, GREEN, RED);
    }
}

/* The shader paints .75 red, .25 green and 0 blue, and looks at the pixel on the opposite side. */
static void sampled(void)
{
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, DXGI_FORMAT_R32G8X24_TYPELESS, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE };
    D3D11_DEPTH_STENCIL_VIEW_DESC v = { DXGI_FORMAT_D32_FLOAT_S8X24_UINT, D3D11_DSV_DIMENSION_TEXTURE2D };
    D3D11_SHADER_RESOURCE_VIEW_DESC s = { DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D };
    ID3D11ShaderResourceView *none = NULL;
    for (int written = 0; written < 2; ++written) for (int round = 0; round < 8; ++round) {
        Target t = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), z = { 0 }, only = { 0 };
        CHECK(ID3D11Device_CreateTexture2D(device, &d, NULL, &z.t));
        v.Flags = 0; CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z.t, &v, &z.dsv));
        v.Flags = D3D11_DSV_READ_ONLY_DEPTH | D3D11_DSV_READ_ONLY_STENCIL; CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z.t, &v, &only.dsv));
        s.Texture2D.MipLevels = 1; CHECK(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)z.t, &s, &z.srv));
        clear(&t, BLUE); plain();
        ID3D11DeviceContext_ClearDepthStencilView(context, z.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, .75f, 0);
        if (written) { into(&t, &z); ID3D11DeviceContext_OMSetDepthStencilState(context, less, 0); box(BLUE, 0, 0, .5f, 1, .25f); }
        into(&t, &only); plain();
        ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &z.srv);
        ID3D11DeviceContext_VSSetShader(context, vs_cover, NULL, 0); ID3D11DeviceContext_PSSetShader(context, ps_depth, NULL, 0);
        ID3D11DeviceContext_Draw(context, 3, 0);
        ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &none);
        into(&t, &z); ID3D11DeviceContext_OMSetDepthStencilState(context, less, 0);
        ID3D11DeviceContext_OMSetBlendState(context, add, NULL, ~0u);
        box(0, 0, 0, 1, 1, 0); /* writes depth 0 everywhere and leaves the picture */
        expect(written ? "sampled, after draws" : "sampled, after a clear", &t, RED, written ? GREEN : RED);
    }
}

static void query(void)
{
    Target t = target(DXGI_FORMAT_R8G8B8A8_UNORM, 1), z = target(DXGI_FORMAT_D32_FLOAT_S8X24_UINT, 1);
    D3D11_QUERY_DESC d = { D3D11_QUERY_OCCLUSION };
    ID3D11Query *q;
    UINT64 count = 0;
    CHECK(ID3D11Device_CreateQuery(device, &d, &q));
    clear(&t, BLUE); plain(); into(&t, &z);
    ID3D11DeviceContext_Begin(context, (ID3D11Asynchronous *)q);
    box(RED, 0, 0, .5f, .5f, .5f);
    ID3D11DeviceContext_ClearDepthStencilView(context, z.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
    ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)q);
    box(GREEN, 0, 0, .5f, 1, .5f); box(RED, .5f, 0, .5f, 1, .5f);
    ID3D11DeviceContext_Flush(context);
    while (ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)q, &count, sizeof(count), 0) == S_FALSE) Sleep(1);
    if (count != SIDE*SIDE/4) { printf("query: %u samples, expected %u\n", (UINT)count, SIDE*SIDE/4); failures++; }
    expect("query, picture", &t, GREEN, RED);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } cases[] = {
        { "cover", cover }, { "depth", depth }, { "between", between }, { "resolve", resolve }, { "discard", discard }, { "sampled", sampled }, { "query", query } };
    setvbuf(stdout, NULL, _IONBF, 0);
    create();
    for (unsigned i = 0; i < ARRAYSIZE(cases); ++i)
        if (argc < 2 || !strcmp(argv[1], cases[i].name)) { int before = failures; cases[i].run(); printf("%s %s\n", cases[i].name, failures == before ? "ok" : "FAILED"); }
    printf("d3d11-passes: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
