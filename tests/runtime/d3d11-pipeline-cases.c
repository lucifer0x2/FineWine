/* Direct3D 11 pipelines in the cases that DXMT got wrong. Draws offscreen and reads the results back.
 *
 *   geometry      Draw, DrawIndexed and a change of the index format, with nothing else changed in between. Geometry and
 *   tessellation  tessellation pipelines read the indices themselves, so each of these draws needs a pipeline of its own.
 *   missing       A pixel shader reads what the vertex shader does not write. Metal refuses that pipeline. The draw has to be
 *                 left out. It used the pipeline of the draw before.
 *   output        One vertex shader and two stream output layouts. The second one used the pipeline of the first.
 *   depth         Draws without a pixel shader, first with depth switched off and then on. Only the second kind rasterizes at
 *                 all, which is part of the pipeline. Without a new one the depth buffer stayed empty.
 *   release       20 times: a device goes away while its pipelines are still being built. They were destroyed under the
 *                 threads that build and use them. New shaders in every run, or Metal has them in its cache.
 *
 * Without an argument all of them run. Each tile of 8 is one vertex: "tiles 01010110" says which ones were painted.
 * Prints "d3d11-pipeline-cases: ok" or FAILED. The caller has to give up after a time limit.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-pipeline-cases.exe d3d11-pipeline-cases.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { TILES = 8, DEVICES = 20, PIPELINES = 12 };
#define SET(stage, shader) ID3D11DeviceContext_##stage##SetShader(context, shader, NULL, 0)

static const char code[] =
"#ifndef SEED\n#define SEED 1\n#endif\n"
"struct P { float tile : TILE; }; struct V { float4 clip : SV_Position; }; struct W { float4 clip : SV_Position; float more : MORE; };\n"
"float4 corner(float tile, float2 at) { return float4((tile + at.x)/4 - 1, at.y*2 - 1, .5, 1); }\n"
"P vs_tile(float number : NUMBER) { P p; p.tile = number; return p; }\n"
"V vs_quad(float number : NUMBER) { V v; uint i = number, k = i%6; v.clip = corner(i/6, float2(k == 1 || k == 2 || k == 4, k == 2 || k == 4 || k == 5)); return v; }\n"
"[maxvertexcount(4)] void gs(point P p[1], inout TriangleStream<V> s) {\n"
"  for (uint i = 0; i < 4; ++i) { V v; v.clip = corner(p[0].tile, float2(i & 1, i >> 1)); s.Append(v); } }\n"
"struct F { float e[4] : SV_TessFactor; float i[2] : SV_InsideTessFactor; };\n"
"F factors(InputPatch<P, 1> p) { F f; f.e[0] = f.e[1] = f.e[2] = f.e[3] = f.i[0] = f.i[1] = 1; return f; }\n"
"[domain(\"quad\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")][outputcontrolpoints(1)][patchconstantfunc(\"factors\")]\n"
"P hs(InputPatch<P, 1> p, uint i : SV_OutputControlPointID) { return p[i]; }\n"
"[domain(\"quad\")] V ds(F f, float2 uv : SV_DomainLocation, const OutputPatch<P, 1> p) { V v; v.clip = corner(p[0].tile, uv); return v; }\n"
"float4 ps(V v) : SV_Target { return 1; }\n"
"float4 ps_more(W w) : SV_Target { return w.more + 1; }\n"
"float4 ps_new(V v) : SV_Target { float s = 0; [unroll] for (int i = 0; i < 24; ++i) s += sin(v.clip.x*(SEED + i)) + pow(abs(v.clip.y), i + SEED%7); return s; }\n"
"struct O { float4 clip : SV_Position; float4 a : A; float4 b : B; };\n"
"O vs_out(uint i : SV_VertexID) { O o; o.clip = 0; o.a = i + float4(10, 20, 30, 40); o.b = i + float4(50, 60, 70, 80); return o; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Texture2D *target, *staging;
static ID3D11RenderTargetView *view;
static ID3D11RasterizerState *both_sides;

/* Shaders of their own for every seed, or Metal has them in its cache. */
#define SEEDED(entry, seed, out) do { char number_[16]; D3D_SHADER_MACRO macros_[] = { { "SEED", number_ }, { 0 } }; \
    sprintf(number_, "%u", seed); SHADER_WITH(Pixel, entry, "ps_5_0", macros_, out); } while (0)

static ID3D11Buffer *buffer(UINT size, UINT bind, const void *data)
{
    D3D11_BUFFER_DESC desc = { size, bind ? D3D11_USAGE_DEFAULT : D3D11_USAGE_STAGING, bind, bind ? 0 : D3D11_CPU_ACCESS_READ };
    D3D11_SUBRESOURCE_DATA from = { data };
    ID3D11Buffer *out;
    CHECK(ID3D11Device_CreateBuffer(device, &desc, data ? &from : NULL, &out));
    return out;
}

static void create(void)
{
    D3D11_TEXTURE2D_DESC desc = { TILES, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    D3D11_RASTERIZER_DESC sides = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
    D3D11_VIEWPORT viewport = { 0, 0, TILES, 1, 0, 1 };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const float black[4] = { 0 };
    sides.DepthClipEnable = TRUE;
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &target));
    CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &view));
    desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &staging));
    CHECK(ID3D11Device_CreateRasterizerState(device, &sides, &both_sides));
    ID3D11DeviceContext_RSSetState(context, both_sides);
    ID3D11DeviceContext_RSSetViewports(context, 1, &viewport);
    ID3D11DeviceContext_ClearRenderTargetView(context, view, black);
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, NULL);
}

/* The vertex shader, and a buffer in which each vertex has its number. SV_VertexID does not count the first vertex of a draw. */
static void vertices(const char *entry)
{
    static const D3D11_INPUT_ELEMENT_DESC element = { "NUMBER", 0, DXGI_FORMAT_R32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
    const UINT stride = 4, offset = 0;
    ID3DBlob *blob = compile_hlsl(code, entry, "vs_5_0", NULL);
    ID3D11VertexShader *vs;
    ID3D11InputLayout *layout;
    ID3D11Buffer *from;
    float numbers[TILES * 6];
    int i;
    for (i = 0; i < TILES * 6; ++i) numbers[i] = i;
    from = buffer(sizeof(numbers), D3D11_BIND_VERTEX_BUFFER, numbers);
    SHADER_FROM(Vertex, blob, &vs);
    CHECK(ID3D11Device_CreateInputLayout(device, &element, 1, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), &layout));
    ID3D11DeviceContext_IASetInputLayout(context, layout);
    ID3D11DeviceContext_IASetVertexBuffers(context, 0, 1, &from, &stride, &offset);
    SET(VS, vs);
    ID3D11Buffer_Release(from); ID3D11InputLayout_Release(layout); ID3D11VertexShader_Release(vs); ID3D10Blob_Release(blob);
}

/* Releases what create made, and the device with it. */
static int destroy(void)
{
    ID3D11DeviceContext_ClearState(context);
    ID3D11DeviceContext_Flush(context);
    ID3D11RasterizerState_Release(both_sides);
    ID3D11RenderTargetView_Release(view);
    ID3D11Texture2D_Release(target);
    ID3D11Texture2D_Release(staging);
    ID3D11DeviceContext_Release(context);
    return ID3D11Device_Release(device);
}

static int tiles(const char *name, const char *expected)
{
    D3D11_MAPPED_SUBRESOURCE map;
    char found[TILES + 1] = { 0 };
    int i;
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)staging, (ID3D11Resource *)target);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map));
    for (i = 0; i < TILES; ++i) found[i] = ((unsigned char *)map.pData)[i * 4] ? '1' : '0';
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
    printf("%s: tiles %s, expected %s\n", name, found, expected);
    return strcmp(found, expected) != 0;
}

static int indexed(const char *name, D3D11_PRIMITIVE_TOPOLOGY topology)
{
    static const unsigned short narrow[2] = { 3, 0 };
    static const unsigned wide[1] = { 5 };
    ID3D11DeviceContext_IASetPrimitiveTopology(context, topology);
    ID3D11DeviceContext_IASetIndexBuffer(context, buffer(sizeof(narrow), D3D11_BIND_INDEX_BUFFER, narrow), DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_Draw(context, 1, 1);
    ID3D11DeviceContext_DrawIndexed(context, 1, 0, 0);
    ID3D11DeviceContext_IASetIndexBuffer(context, buffer(sizeof(wide), D3D11_BIND_INDEX_BUFFER, wide), DXGI_FORMAT_R32_UINT, 0);
    ID3D11DeviceContext_DrawIndexed(context, 1, 0, 0);
    ID3D11DeviceContext_Draw(context, 1, 6);
    return tiles(name, "01010110");
}

static int geometry(void)
{
    ID3D11GeometryShader *gs; ID3D11PixelShader *ps;
    SHADER_WITH(Geometry, "gs", "gs_5_0", NULL, &gs); SHADER_WITH(Pixel, "ps", "ps_5_0", NULL, &ps);
    vertices("vs_tile"); SET(GS, gs); SET(PS, ps);
    return indexed("geometry", D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
}

static int tessellation(void)
{
    ID3D11HullShader *hs; ID3D11DomainShader *ds; ID3D11PixelShader *ps;
    SHADER_WITH(Hull, "hs", "hs_5_0", NULL, &hs); SHADER_WITH(Domain, "ds", "ds_5_0", NULL, &ds); SHADER_WITH(Pixel, "ps", "ps_5_0", NULL, &ps);
    vertices("vs_tile"); SET(HS, hs); SET(DS, ds); SET(PS, ps);
    return indexed("tessellation", D3D11_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST);
}

static int missing(void)
{
    ID3D11PixelShader *ps[2];
    int i;
    SHADER_WITH(Pixel, "ps_more", "ps_5_0", NULL, &ps[0]); SHADER_WITH(Pixel, "ps", "ps_5_0", NULL, &ps[1]);
    vertices("vs_quad");
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (i = 0; i < 4; ++i) { SET(PS, ps[i & 1]); ID3D11DeviceContext_Draw(context, 6, i * 6); }
    return tiles("missing", "01010000");
}

static int output(void)
{
    static const D3D11_SO_DECLARATION_ENTRY layouts[2] = { { 0, "A", 0, 0, 2, 0 }, { 0, "B", 0, 0, 4, 0 } };
    static const float expected[2][8] = { { 10, 20, 11, 21, 12, 22, 13, 23 }, { 50, 60, 70, 80, 51, 61, 71, 81 } };
    static const UINT strides[2] = { 8, 16 };
    ID3DBlob *blob = compile_hlsl(code, "vs_out", "vs_5_0", NULL);
    ID3D11VertexShader *vs;
    int i, k, bad = 0;
    SHADER_FROM(Vertex, blob, &vs);
    SET(VS, vs); SET(PS, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    for (i = 0; i < 2; ++i)
    {
        ID3D11Buffer *to = buffer(64, D3D11_BIND_STREAM_OUTPUT, NULL), *back = buffer(64, 0, NULL), *none = NULL;
        ID3D11GeometryShader *layout;
        D3D11_MAPPED_SUBRESOURCE map;
        const UINT offset = 0;
        CHECK(ID3D11Device_CreateGeometryShaderWithStreamOutput(device, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
            &layouts[i], 1, &strides[i], 1, D3D11_SO_NO_RASTERIZED_STREAM, NULL, &layout));
        SET(GS, layout);
        ID3D11DeviceContext_SOSetTargets(context, 1, &to, &offset);
        ID3D11DeviceContext_Draw(context, 4, 0);
        ID3D11DeviceContext_SOSetTargets(context, 1, &none, &offset);
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)back, (ID3D11Resource *)to);
        CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &map));
        printf("output: layout %d:", i + 1);
        for (k = 0; k < 8; ++k) { const float f = ((float *)map.pData)[k]; printf(" %g", f); bad += f != expected[i][k]; }
        printf("\n");
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)back, 0);
    }
    return bad;
}

static int depth(void)
{
    D3D11_TEXTURE2D_DESC desc = { TILES, 1, 1, 1, DXGI_FORMAT_D32_FLOAT, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL };
    D3D11_DEPTH_STENCIL_DESC state = { FALSE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS };
    ID3D11DepthStencilState *off, *less, *equal;
    ID3D11DepthStencilView *dsv;
    ID3D11Texture2D *z;
    ID3D11PixelShader *ps;
    int i;
    CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &z));
    CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z, NULL, &dsv));
    CHECK(ID3D11Device_CreateDepthStencilState(device, &state, &off));
    state.DepthEnable = TRUE; CHECK(ID3D11Device_CreateDepthStencilState(device, &state, &less));
    state.DepthFunc = D3D11_COMPARISON_EQUAL; CHECK(ID3D11Device_CreateDepthStencilState(device, &state, &equal));
    SHADER_WITH(Pixel, "ps", "ps_5_0", NULL, &ps);
    vertices("vs_quad"); SET(PS, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_ClearDepthStencilView(context, dsv, D3D11_CLEAR_DEPTH, 1, 0);
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, dsv);
    for (i = 0; i < 6; ++i) { ID3D11DeviceContext_OMSetDepthStencilState(context, i & 1 ? less : off, 0); ID3D11DeviceContext_Draw(context, 6, i * 6); }
    ID3D11DeviceContext_OMSetDepthStencilState(context, equal, 0); SET(PS, ps);
    ID3D11DeviceContext_Draw(context, TILES * 6, 0);
    return tiles("depth", "01010100");
}

static int release(void)
{
    const unsigned seed = GetTickCount() % 1000000 * 1000;
    int round, i, left = 0;
    for (round = 0; round < DEVICES; ++round)
    {
        ID3D11PixelShader *ps[PIPELINES];
        if (round) create();
        for (i = 0; i < PIPELINES; ++i) SEEDED("ps_new", seed + round * PIPELINES + i, &ps[i]);
        vertices("vs_quad");
        ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (i = 0; i < PIPELINES; ++i) { SET(PS, ps[i]); ID3D11DeviceContext_Draw(context, 6, 0); }
        ID3D11DeviceContext_Flush(context);
        for (i = 0; i < PIPELINES; ++i) ID3D11PixelShader_Release(ps[i]);
        if (round % 4) Sleep(round % 4 * 5);
        left += destroy();
    }
    create();
    printf("release: %d devices, %d references left\n", DEVICES, left);
    return left;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void); } cases[] = { { "geometry", geometry }, { "tessellation", tessellation },
        { "missing", missing }, { "output", output }, { "depth", depth }, { "release", release } };
    int i, failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (i = 0; i < ARRAYSIZE(cases); ++i) if (argc < 2 || !strcmp(argv[1], cases[i].name)) { create(); failed += cases[i].run() != 0; }
    printf("d3d11-pipeline-cases: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
