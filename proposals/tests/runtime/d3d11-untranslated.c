/* A shader that DXMT cannot translate. The program is told that it could be created, so its draws have to be left out one by one.
 *
 *   pixel     the draw had a pipeline without a pixel shader. It left no colour, but its depth, and hid what was drawn behind it.
 *   vertex    Metal ends the whole program when it is asked for a pipeline without a vertex function,
 *   compute   or without a compute function.
 *
 * Every case makes one such draw or dispatch and one with a shader that is right, and looks at both.
 * The broken shaders are good ones whose loop has lost its end, which DXMT notices only when it translates them. Direct3D of
 * Windows refuses them at once, so this test is for DXMT only.
 *
 * No window. Prints "d3d11-untranslated: ok" or FAILED, or ends without a word.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-untranslated.exe d3d11-untranslated.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { SIDE = 8, ENDLOOP = 22, CUSTOMDATA = 53, NOP = 58 };

static const char code[] =
"cbuffer C : register(b0) { uint n; }; RWStructuredBuffer<uint> into : register(u0);\n"
"float slow(float x) { float s = 0; [loop] for (uint k = 0; k < n; ++k) s += sin(k + x); return s; }\n"
"float4 cover(uint i, float z) { float2 u = float2((i << 1) & 2, i & 2); return float4(u*float2(2, -2) + float2(-1, 1), z, 1); }\n"
"float4 vs_near(uint i : SV_VertexID) : SV_Position { return cover(i, .25); }\n"
"float4 vs_far(uint i : SV_VertexID) : SV_Position { return cover(i, .75); }\n"
"float4 vs_loop(uint i : SV_VertexID) : SV_Position { return cover(i, .25 + slow(i)); }\n"
"float4 ps() : SV_Target { return 1; }\n"
"float4 ps_loop(float4 at : SV_Position) : SV_Target { return .5 + slow(at.x); }\n"
"[numthreads(1, 1, 1)] void cs(uint3 i : SV_DispatchThreadID) { into[1] = 7; }\n"
"[numthreads(1, 1, 1)] void cs_loop(uint3 i : SV_DispatchThreadID) { into[0] = 7 + slow(i.x); }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11VertexShader *vs_near, *vs_far;
static ID3D11PixelShader *ps;

/* Compiles a shader and turns the end of its loop into nothing. */
static ID3DBlob *broken(const char *entry, const char *profile)
{
    ID3DBlob *blob = compile_hlsl(code, entry, profile, NULL);
    DWORD *file = ID3D10Blob_GetBufferPointer(blob);
    int changed = 0;
    for (DWORD i = 0; i < file[7]; ++i)
    {
        DWORD *chunk = file + file[8 + i]/4, *at = chunk + 4, *end = chunk + 2 + chunk[1]/4;
        if (memcmp(chunk, "SHEX", 4) && memcmp(chunk, "SHDR", 4)) continue;
        while (at < end)
        {
            const DWORD opcode = *at & 0x7ff, length = opcode == CUSTOMDATA ? at[1] : *at >> 24 & 0x7f;
            if (opcode == ENDLOOP) { *at = (*at & ~0x7ff) | NOP; ++changed; }
            if (!length) break;
            at += length;
        }
    }
    if (changed != 1) { printf("%s: %d loops instead of one\n", entry, changed); exit(1); }
    return blob;
}

static ID3D11Texture2D *texture(DXGI_FORMAT format, UINT bind)
{
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, format, { 1 }, bind ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING, bind, bind ? 0 : D3D11_CPU_ACCESS_READ };
    ID3D11Texture2D *t;
    CHECK(ID3D11Device_CreateTexture2D(device, &d, NULL, &t));
    return t;
}

/* The first draw is near and has the broken shader, the second one is far and white. */
static int draws(const char *name, ID3D11VertexShader *first_vs, ID3D11PixelShader *first_ps)
{
    static const float black[4] = { 0 };
    const D3D11_VIEWPORT port = { 0, 0, SIDE, SIDE, 0, 1 };
    ID3D11Texture2D *t = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET), *back = texture(DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    ID3D11Texture2D *z = texture(DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL);
    ID3D11RenderTargetView *rtv;
    ID3D11DepthStencilView *dsv;
    D3D11_MAPPED_SUBRESOURCE m;
    int white = 0;
    CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &rtv));
    CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z, NULL, &dsv));
    ID3D11DeviceContext_ClearRenderTargetView(context, rtv, black);
    ID3D11DeviceContext_ClearDepthStencilView(context, dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &rtv, dsv);
    ID3D11DeviceContext_RSSetViewports(context, 1, &port);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(context, first_vs, NULL, 0); ID3D11DeviceContext_PSSetShader(context, first_ps, NULL, 0);
    ID3D11DeviceContext_Draw(context, 3, 0);
    ID3D11DeviceContext_VSSetShader(context, vs_far, NULL, 0); ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
    ID3D11DeviceContext_Draw(context, 3, 0);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)back, (ID3D11Resource *)t);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < SIDE; ++y) for (int x = 0; x < SIDE; ++x) white += ((DWORD *)((char *)m.pData + y*m.RowPitch))[x] == ~0u;
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)back, 0);
    printf("%s: %d of %d pixels show the second draw\n", name, white, SIDE*SIDE);
    return white != SIDE*SIDE;
}

static int pixel(void)
{
    ID3D11PixelShader *bad;
    ID3DBlob *blob = broken("ps_loop", "ps_5_0");
    SHADER_FROM(Pixel, blob, &bad);
    return draws("pixel", vs_near, bad);
}

static int vertex(void)
{
    ID3D11VertexShader *bad;
    ID3DBlob *blob = broken("vs_loop", "vs_5_0");
    SHADER_FROM(Vertex, blob, &bad);
    return draws("vertex", bad, ps);
}

static int compute(void)
{
    const D3D11_BUFFER_DESC desc = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
    const D3D11_BUFFER_DESC read = { 16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    const UINT zero[4] = { 0 };
    ID3D11ComputeShader *bad, *cs;
    ID3D11UnorderedAccessView *uav;
    ID3D11Buffer *b, *back;
    ID3DBlob *blob = broken("cs_loop", "cs_5_0");
    D3D11_MAPPED_SUBRESOURCE m;
    const UINT *found;
    SHADER_FROM(Compute, blob, &bad); SHADER(Compute, cs, "cs_5_0");
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &b)); CHECK(ID3D11Device_CreateBuffer(device, &read, NULL, &back));
    CHECK(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)b, NULL, &uav));
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(context, uav, zero);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &uav, NULL);
    ID3D11DeviceContext_CSSetShader(context, bad, NULL, 0); ID3D11DeviceContext_Dispatch(context, 1, 1, 1);
    ID3D11DeviceContext_CSSetShader(context, cs, NULL, 0); ID3D11DeviceContext_Dispatch(context, 1, 1, 1);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)back, (ID3D11Resource *)b);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m));
    found = m.pData;
    printf("compute: %u %u, expected 0 7\n", found[0], found[1]);
    return found[0] != 0 || found[1] != 7;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void); } cases[] = { { "pixel", pixel }, { "vertex", vertex }, { "compute", compute } };
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    SHADER(Vertex, vs_near, "vs_5_0"); SHADER(Vertex, vs_far, "vs_5_0"); SHADER(Pixel, ps, "ps_5_0");
    for (int i = 0; i < ARRAYSIZE(cases); ++i) if (argc < 2 || !strcmp(argv[1], cases[i].name)) failed += cases[i].run() != 0;
    printf("d3d11-untranslated: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
