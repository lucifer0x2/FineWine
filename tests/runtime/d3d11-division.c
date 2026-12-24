/* How exactly Direct3D 11 shaders divide. x * (1 / y) is allowed and much faster on Apple GPUs, so pixel shaders that only write
 * colours and compute shaders may be off by 2 units in the last place. A pixel shader that writes depth divides exactly, because
 * another pass may compare its depth for equality.
 *
 * Divides 262144 pairs and reads the quotients back, no window. Prints for each kind how many are exact and how far off the others
 * are, and "d3d11-division: ok" or FAILED. All of them exact is allowed too, it means that this build does not use the reciprocal.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-division.exe d3d11-division.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { SIDE = 512, PAIRS = SIDE*SIDE };

static const char code[] =
"StructuredBuffer<float2> pairs : register(t0); RWStructuredBuffer<float> into : register(u0);\n"
"float4 vs(uint i : SV_VertexID) : SV_Position { float2 u = float2((i << 1) & 2, i & 2); return float4(u*float2(2, -2) + float2(-1, 1), .5, 1); }\n"
"float quotient(float4 at) { uint2 p = uint2(at.xy); float2 v = pairs[p.y*512 + p.x]; return v.x/v.y; }\n"
"float ps_colour(float4 at : SV_Position) : SV_Target { return quotient(at); }\n"
"struct O { float colour : SV_Target; float depth : SV_Depth; };\n"
"O ps_depth(float4 at : SV_Position) { O o; o.colour = quotient(at); o.depth = saturate(o.colour); return o; }\n"
"[numthreads(64, 1, 1)] void cs(uint i : SV_DispatchThreadID) { float2 v = pairs[i]; into[i] = v.x/v.y; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static float pairs[PAIRS][2];

/* Numbers from 2^-20 to 2^20 with either sign, and small whole ones like 41 / 41 */
static float number(unsigned *seed, int whole)
{
    union { unsigned u; float f; } v;
    *seed = *seed*1664525 + 1013904223;
    if (whole) return 1 + (*seed >> 20) % 100;
    v.u = (*seed & 0x80000000) | (107 + (*seed >> 23 & 255)*40/255) << 23 | (*seed >> 2 & 0x7fffff);
    return v.f;
}

/* Distance in representable numbers */
static int apart(float a, float b)
{
    union { float f; int i; } x = { a }, y = { b };
    if (x.i < 0) x.i = 0x80000000 - x.i;
    if (y.i < 0) y.i = 0x80000000 - y.i;
    return x.i > y.i ? x.i - y.i : y.i - x.i;
}

static int check(const char *name, const char *data, UINT pitch, int allowed)
{
    int k, exact = 0, largest = 0;
    for (k = 0; k < PAIRS; ++k)
    {
        const int d = apart(((const float *)(data + k/SIDE*pitch))[k % SIDE], pairs[k][0]/pairs[k][1]);
        exact += !d;
        if (d > largest) largest = d;
    }
    printf("%s: %d of %d exact, largest error %d ULP, allowed %d\n", name, exact, PAIRS, largest, allowed);
    return largest > allowed;
}

int main(void)
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    D3D11_BUFFER_DESC b = { sizeof(pairs), D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 8 };
    D3D11_TEXTURE2D_DESC t = { SIDE, SIDE, 1, 1, DXGI_FORMAT_R32_FLOAT, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    const D3D11_VIEWPORT port = { 0, 0, SIDE, SIDE, 0, 1 };
    D3D11_SUBRESOURCE_DATA data = { pairs };
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11Buffer *from, *to, *copy;
    ID3D11Texture2D *picture, *staging, *z;
    ID3D11RenderTargetView *view;
    ID3D11DepthStencilView *dsv;
    ID3D11ShaderResourceView *srv;
    ID3D11UnorderedAccessView *uav;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps_colour, *ps_depth;
    ID3D11ComputeShader *cs;
    unsigned seed = 1;
    int k, bad = 0;

    for (k = 0; k < PAIRS; ++k) { pairs[k][0] = number(&seed, k % 8 == 0); pairs[k][1] = number(&seed, k % 8 == 0); }
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    CHECK(ID3D11Device_CreateBuffer(device, &b, &data, &from)); CHECK(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *)from, NULL, &srv));
    b.ByteWidth = PAIRS*4; b.StructureByteStride = 4; b.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    CHECK(ID3D11Device_CreateBuffer(device, &b, NULL, &to)); CHECK(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)to, NULL, &uav));
    b.Usage = D3D11_USAGE_STAGING; b.BindFlags = b.MiscFlags = 0; b.CPUAccessFlags = D3D11_CPU_ACCESS_READ; CHECK(ID3D11Device_CreateBuffer(device, &b, NULL, &copy));
    CHECK(ID3D11Device_CreateTexture2D(device, &t, NULL, &picture)); CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)picture, NULL, &view));
    t.Usage = D3D11_USAGE_STAGING; t.BindFlags = 0; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ; CHECK(ID3D11Device_CreateTexture2D(device, &t, NULL, &staging));
    t.Usage = D3D11_USAGE_DEFAULT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL; t.CPUAccessFlags = 0; t.Format = DXGI_FORMAT_D32_FLOAT;
    CHECK(ID3D11Device_CreateTexture2D(device, &t, NULL, &z)); CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z, NULL, &dsv));
    SHADER(Vertex, vs, "vs_5_0"); SHADER(Pixel, ps_colour, "ps_5_0"); SHADER(Pixel, ps_depth, "ps_5_0"); SHADER(Compute, cs, "cs_5_0");

    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_RSSetViewports(context, 1, &port);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(context, 0, 1, &srv);
    for (k = 0; k < 2; ++k)
    {
        ID3D11DeviceContext_ClearDepthStencilView(context, dsv, D3D11_CLEAR_DEPTH, 1, 0);
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, k ? dsv : NULL);
        ID3D11DeviceContext_PSSetShader(context, k ? ps_depth : ps_colour, NULL, 0);
        if (k) { D3D11_DEPTH_STENCIL_DESC all = { TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_ALWAYS }; ID3D11DepthStencilState *state; CHECK(ID3D11Device_CreateDepthStencilState(device, &all, &state)); ID3D11DeviceContext_OMSetDepthStencilState(context, state, 0); }
        ID3D11DeviceContext_Draw(context, 3, 0);
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)staging, (ID3D11Resource *)picture);
        CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map));
        bad += check(k ? "pixel shader with depth" : "pixel shader", map.pData, map.RowPitch, k ? 0 : 2);
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
    }
    ID3D11DeviceContext_CSSetShader(context, cs, NULL, 0);
    ID3D11DeviceContext_CSSetShaderResources(context, 0, 1, &srv); ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &uav, NULL);
    ID3D11DeviceContext_Dispatch(context, PAIRS/64, 1, 1);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)to);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map));
    bad += check("compute shader", map.pData, SIDE*4, 2);
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
    printf("d3d11-division: %s\n", bad ? "FAILED" : "ok");
    return bad;
}
