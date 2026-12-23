/* The depth buffer of Direct3D 11 between passes that only read it and clears. DXMT folds a clear into the pass after it, joins
 * passes, and does not store what a clear is about to replace. Draws offscreen and reads the results back.
 *
 *   pixel    a clear of depth, then a pass that has it bound read-only and samples it in the pixel shader. A clear in the load
 *   vertex   action of that pass is not in memory yet, so the shaders read the depth from before. The same in the vertex shader.
 *   kept     one pass writes depth, the next only tests it, then the depth is copied and after that cleared. The clear must not
 *            keep the two passes from storing what the copy reads.
 *
 * Only depth is cleared, in a format with stencil, so that the texture keeps its memory. Every case runs eight times.
 * Prints the pixels that are wrong and "d3d11-depth-passes: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-depth-passes.exe d3d11-depth-passes.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { SIDE = 512, ROUNDS = 8 };

static const char code[] =
"cbuffer C : register(b0) { float4 z; }; Texture2D<float> depth : register(t0);\n"
"struct V { float4 at : SV_Position; nointerpolation float seen : SEEN; };\n"
"V cover(uint i, float z) { V v; float2 u = float2((i << 1) & 2, i & 2); v.at = float4(u.x*2 - 1, 1 - u.y*2, z, 1); v.seen = 0; return v; }\n"
"V vs(uint i : SV_VertexID) { return cover(i, z.x); }\n"
"V vs_seen(uint i : SV_VertexID) { V v = cover(i, 0); v.seen = depth.Load(int3(100 + 100*i, 300, 0)); return v; }\n"
"float4 ps(V v) : SV_Target { return 0; }\n"
"float4 ps_seen(V v) : SV_Target { return v.seen; }\n"
"float4 ps_depth(V v) : SV_Target { return depth.Load(int3(511 - v.at.xy, 0)); }\n"; /* the pixel on the opposite side */

typedef struct { ID3D11Texture2D *t; ID3D11DepthStencilView *write, *read; ID3D11ShaderResourceView *srv; } Depth;
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Buffer *constants[3];
static ID3D11VertexShader *vs, *vs_seen;
static ID3D11PixelShader *ps, *ps_seen, *ps_depth;
static ID3D11DepthStencilState *write, *test, *off;
static ID3D11Texture2D *picture, *staging;
static ID3D11RenderTargetView *view;

static void create(void)
{
    static const float depths[3][4] = { { .25f }, { .5f }, { .75f } };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    D3D11_BUFFER_DESC b = { 16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER };
    D3D11_TEXTURE2D_DESC t = { SIDE, SIDE, 1, 1, DXGI_FORMAT_R32_FLOAT, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    D3D11_DEPTH_STENCIL_DESC z = { TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_ALWAYS };
    const D3D11_VIEWPORT port = { 0, 0, SIDE, SIDE, 0, 1 };
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    for (int i = 0; i < 3; ++i) { D3D11_SUBRESOURCE_DATA from = { depths[i] }; CHECK(ID3D11Device_CreateBuffer(device, &b, &from, &constants[i])); }
    CHECK(ID3D11Device_CreateTexture2D(device, &t, NULL, &picture));
    CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)picture, NULL, &view));
    t.Usage = D3D11_USAGE_STAGING; t.BindFlags = 0; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(device, &t, NULL, &staging));
    CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &write));
    z.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; z.DepthFunc = D3D11_COMPARISON_LESS; CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &test));
    z.DepthEnable = FALSE; CHECK(ID3D11Device_CreateDepthStencilState(device, &z, &off));
    SHADER(Vertex, vs, "vs_5_0"); SHADER(Vertex, vs_seen, "vs_5_0");
    SHADER(Pixel, ps, "ps_5_0"); SHADER(Pixel, ps_seen, "ps_5_0"); SHADER(Pixel, ps_depth, "ps_5_0");
    ID3D11DeviceContext_RSSetViewports(context, 1, &port);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

static Depth depth(void)
{
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, DXGI_FORMAT_R32G8X24_TYPELESS, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE };
    D3D11_DEPTH_STENCIL_VIEW_DESC v = { DXGI_FORMAT_D32_FLOAT_S8X24_UINT, D3D11_DSV_DIMENSION_TEXTURE2D };
    D3D11_SHADER_RESOURCE_VIEW_DESC s = { DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D };
    Depth z;
    CHECK(ID3D11Device_CreateTexture2D(device, &d, NULL, &z.t));
    CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z.t, &v, &z.write));
    v.Flags = D3D11_DSV_READ_ONLY_DEPTH | D3D11_DSV_READ_ONLY_STENCIL; CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z.t, &v, &z.read));
    s.Texture2D.MipLevels = 1; CHECK(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)z.t, &s, &z.srv));
    return z;
}
static void drop(Depth *z) { ID3D11ShaderResourceView_Release(z->srv); ID3D11DepthStencilView_Release(z->write); ID3D11DepthStencilView_Release(z->read); ID3D11Texture2D_Release(z->t); }

static void draw(ID3D11DepthStencilView *dsv, ID3D11DepthStencilState *state, int constant, ID3D11VertexShader *v, ID3D11PixelShader *p, ID3D11ShaderResourceView *srv)
{
    ID3D11ShaderResourceView *none = NULL;
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, dsv);
    ID3D11DeviceContext_OMSetDepthStencilState(context, state, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants[constant]);
    ID3D11DeviceContext_VSSetShaderResources(context, 0, 1, &srv); ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &srv);
    ID3D11DeviceContext_VSSetShader(context, v, NULL, 0); ID3D11DeviceContext_PSSetShader(context, p, NULL, 0);
    ID3D11DeviceContext_Draw(context, 3, 0);
    ID3D11DeviceContext_VSSetShaderResources(context, 0, 1, &none); ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &none);
}

static int expect(const char *name, float value)
{
    D3D11_MAPPED_SUBRESOURCE m;
    int wrong = 0;
    float first = 0;
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)staging, (ID3D11Resource *)picture);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < SIDE; ++y) for (int x = 0; x < SIDE; ++x) { const float is = ((float *)((char *)m.pData + y*m.RowPitch))[x]; if (is != value && !wrong++) first = is; }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
    if (wrong) printf("%s: %d of %d pixels wrong, first %g instead of %g\n", name, wrong, SIDE*SIDE, first, value);
    return wrong != 0;
}

/* Depth is .25 in memory, then cleared to .75, and the pass right after that looks at it. */
static int cleared(const char *name, ID3D11VertexShader *v, ID3D11PixelShader *p)
{
    int bad = 0;
    for (int i = 0; i < ROUNDS; ++i)
    {
        Depth z = depth();
        draw(z.write, write, 0, vs, ps, NULL);
        draw(NULL, off, 0, vs, ps_depth, z.srv);
        bad += expect(name, .25f);
        ID3D11DeviceContext_ClearDepthStencilView(context, z.write, D3D11_CLEAR_DEPTH, .75f, 0);
        draw(z.read, off, 0, v, p, z.srv);
        bad += expect(name, .75f);
        drop(&z);
    }
    return bad;
}
static int pixel(void) { return cleared("pixel", vs, ps_depth); }
static int vertex(void) { return cleared("vertex", vs_seen, ps_seen); }

static int kept(void)
{
    int bad = 0;
    for (int i = 0; i < ROUNDS; ++i)
    {
        Depth z = depth(), copy = depth();
        draw(z.write, write, 2, vs, ps, NULL);
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy.t, (ID3D11Resource *)z.t);
        ID3D11DeviceContext_Flush(context);
        draw(z.write, write, 0, vs, ps, NULL);  /* depth .25 */
        draw(z.read, test, 1, vs, ps, NULL);    /* fails everywhere */
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy.t, (ID3D11Resource *)z.t);
        ID3D11DeviceContext_ClearDepthStencilView(context, z.write, D3D11_CLEAR_DEPTH, .5f, 0); /* no pass that could take it in */
        ID3D11DeviceContext_Flush(context);
        draw(NULL, off, 0, vs, ps_depth, copy.srv);
        bad += expect("kept, the copy", .25f);
        draw(NULL, off, 0, vs, ps_depth, z.srv);
        bad += expect("kept, after the clear", .5f);
        drop(&z); drop(&copy);
    }
    return bad;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void); } cases[] = { { "pixel", pixel }, { "vertex", vertex }, { "kept", kept } };
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    create();
    for (unsigned i = 0; i < ARRAYSIZE(cases); ++i)
        if (argc < 2 || !strcmp(argv[1], cases[i].name)) { const int bad = cases[i].run(); printf("%s %s\n", cases[i].name, bad ? "FAILED" : "ok"); failed += bad != 0; }
    printf("d3d11-depth-passes: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
