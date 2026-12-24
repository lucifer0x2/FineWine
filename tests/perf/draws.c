/* draws.c: tests/runtime/bench-d3d11.c with and without write-combined memory for dynamic buffers. Run by tests/perf/run.sh.
 *
 * DXMT leaves write-combining out when a library named dxgitrace.dll is loaded before the device is made. An empty library
 * of that name shows what the memory costs without a new build of DXMT. PERF_CACHED=1 loads it. Dynamic textures with
 * more than one level ignore it. A DXMT that never uses such memory gives the same numbers with and without it.
 *
 * After the lines of bench-d3d11 come larger constant buffers, and dynamic textures on their own: 500 times 16 KB, then
 * one draw that shows them. With one level DXMT maps the texture itself, with two it copies from a buffer on the GPU.
 * Each is written once by integers and once by vectors. FEX makes only the stores of integers ordered ones, and
 * each of those waits until write-combined memory has taken it. */
#include <windows.h>
#include <stdlib.h>
#include <xmmintrin.h>
#define main bench_main
#include "../runtime/bench-d3d11.c"
#undef main

static const char larger[] =
    "cbuffer C : register(b0) { float4 all[COUNT]; };\n"
    "Texture2D<float4> image : register(t0);\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { return float4(float2(i == 1, i == 2) * 0.04 - 0.02 + all[0].xy, 0, 1); }\n"
    "float4 ps() : SV_Target { return all[COUNT - 1]; }\n"
    "float4 vs_all(uint i : SV_VertexID) : SV_Position { return float4(float2(i == 1, i == 2) * 4 - 1, 0, 1); }\n"
    "float4 ps_image(float4 at : SV_Position) : SV_Target { return image.Load(int3(at.xy % 64, 0)); }\n";

/* The same 16 bytes again and again. The loops must not become a call of memcpy, which is not the program's own code. */
static __attribute__((noinline)) void put(void *to, size_t bytes, const float value[4], int vectors)
{
    UINT64 half[2];
    memcpy(half, value, 16);
    if (vectors) for (size_t i = 0; i < bytes / 16; i++) { _mm_storeu_ps((float *)to + i * 4, _mm_loadu_ps(value)); __asm__ volatile("" ::: "memory"); }
    else for (size_t i = 0; i < bytes / 8; i++) ((volatile UINT64 *)to)[i] = half[i & 1];
}

static HRESULT compile(const char *count, const char *entry, const char *profile, ID3DBlob **out)
{
    const D3D_SHADER_MACRO macros[] = { { "COUNT", count }, { 0 } };
    return D3DCompile(larger, sizeof(larger) - 1, "larger", macros, NULL, entry, profile, 0, 0, out, NULL);
}

static int more(void)
{
    enum { SIZE = 1024, FRAMES = 10 };
    static const struct { const char *name, *count; UINT bytes, writes, levels; int vectors; } tests[] = {
        { "10k draws, 256 bytes, integers", "16", 256, 10000, 0, 0 },
        { "10k draws, 256 bytes, vectors", "16", 256, 10000, 0, 1 },
        { "2k draws, 4 KB, integers", "256", 4096, 2000, 0, 0 },
        { "2k draws, 4 KB, vectors", "256", 4096, 2000, 0, 1 },
        { "500 textures, integers", "1", 16384, 500, 1, 0 },
        { "500 textures, vectors", "1", 16384, 500, 1, 1 },
        { "500 textures, two levels, integers", "1", 16384, 500, 2, 0 },
        { "500 textures, two levels, vectors", "1", 16384, 500, 2, 1 },
    };
    static const D3D_FEATURE_LEVEL wanted[] = { D3D_FEATURE_LEVEL_11_0 };
    static const float clear[4] = { 0, 0, 0, 1 };
    ID3D11Device *device; ID3D11DeviceContext *ctx; ID3D11Texture2D *target, *staging; ID3D11RenderTargetView *view;
    ID3D11RasterizerState *rs; D3D11_MAPPED_SUBRESOURCE map; HRESULT hr;
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, wanted, 1, D3D11_SDK_VERSION, &device, NULL, &ctx); CHECK(hr, "D3D11CreateDevice");
    D3D11_TEXTURE2D_DESC td = { SIZE, SIZE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    hr = ID3D11Device_CreateTexture2D(device, &td, NULL, &target); CHECK(hr, "CreateTexture2D");
    hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &view); CHECK(hr, "CreateRenderTargetView");
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(device, &td, NULL, &staging); CHECK(hr, "CreateTexture2D (staging)");
    D3D11_RASTERIZER_DESC rsd = { D3D11_FILL_SOLID, D3D11_CULL_NONE }; rsd.DepthClipEnable = TRUE;
    hr = ID3D11Device_CreateRasterizerState(device, &rsd, &rs); CHECK(hr, "CreateRasterizerState");
    const D3D11_VIEWPORT vp = { 0, 0, SIZE, SIZE, 0, 1 };

    for (size_t t = 0; t < sizeof(tests) / sizeof(*tests); t++) {
        const UINT bytes = tests[t].bytes, writes = tests[t].writes, levels = tests[t].levels;
        ID3DBlob *vsb = NULL, *psb = NULL; ID3D11VertexShader *vs; ID3D11PixelShader *ps;
        ID3D11Resource *resource; ID3D11ShaderResourceView *image = NULL;
        hr = compile(tests[t].count, levels ? "vs_all" : "vs", "vs_4_0", &vsb); CHECK(hr, "D3DCompile (vs)");
        hr = compile(tests[t].count, levels ? "ps_image" : "ps", "ps_4_0", &psb); CHECK(hr, "D3DCompile (ps)");
        hr = ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), NULL, &vs); CHECK(hr, "CreateVertexShader");
        hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(psb), ID3D10Blob_GetBufferSize(psb), NULL, &ps); CHECK(hr, "CreatePixelShader");
        if (levels) {
            D3D11_TEXTURE2D_DESC desc = { 64, 64, levels, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1 }, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE };
            hr = ID3D11Device_CreateTexture2D(device, &desc, NULL, (ID3D11Texture2D **)&resource); CHECK(hr, "CreateTexture2D (dynamic)");
            hr = ID3D11Device_CreateShaderResourceView(device, resource, NULL, &image); CHECK(hr, "CreateShaderResourceView");
        } else {
            D3D11_BUFFER_DESC desc = { bytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE };
            hr = ID3D11Device_CreateBuffer(device, &desc, NULL, (ID3D11Buffer **)&resource); CHECK(hr, "CreateBuffer (constants)");
        }
        double total = 0, worst = 0;
        for (int f = 0; f < FRAMES + 3; f++) {
            const double t0 = now_ms();
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &view, NULL);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
            ID3D11DeviceContext_RSSetState(ctx, rs);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, view, clear);
            ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
            ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
            if (levels) ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &image);
            else {
                ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, (ID3D11Buffer **)&resource);
                ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, (ID3D11Buffer **)&resource);
            }
            for (UINT d = 0; d < writes; d++) {
                const float first[4] = { (d % 100) * 0.02f - 0.99f, (d / 100) * (200.f / writes) - 0.99f, 1, 1 };
                hr = ID3D11DeviceContext_Map(ctx, resource, 0, D3D11_MAP_WRITE_DISCARD, 0, &map); CHECK(hr, "Map (dynamic)");
                if (levels) for (int y = 0; y < 64; y++) put((char *)map.pData + y * map.RowPitch, 256, first, tests[t].vectors);
                else put(map.pData, bytes, first, tests[t].vectors);
                ID3D11DeviceContext_Unmap(ctx, resource, 0);
                if (!levels) ID3D11DeviceContext_Draw(ctx, 3, 0);
            }
            if (levels) ID3D11DeviceContext_Draw(ctx, 3, 0);
            const D3D11_BOX box = { SIZE / 2, SIZE / 2, 0, SIZE / 2 + 1, SIZE / 2 + 1, 1 };
            ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)staging, 0, 0, 0, 0, (ID3D11Resource *)target, 0, &box);
            hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map); CHECK(hr, "Map (read back)");
            const DWORD pixel = *(DWORD *)map.pData & 0xffffff;
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
            if (!pixel) { printf("draws: %s: nothing was drawn\n", tests[t].name); return 1; }
            const double ms = now_ms() - t0;
            if (f >= 3) { total += ms; if (ms > worst) worst = ms; }     /* the first frames warm up */
        }
        printf("%-34s %9.2f ms per frame (worst %.2f), %.0f writes per ms\n", tests[t].name, total / FRAMES, worst, writes / (total / FRAMES));
        ID3D11DeviceContext_ClearState(ctx);
        if (image) ID3D11ShaderResourceView_Release(image);
        ID3D11Resource_Release(resource); ID3D11VertexShader_Release(vs); ID3D11PixelShader_Release(ps);
        ID3D10Blob_Release(vsb); ID3D10Blob_Release(psb);
    }
    return 0;
}

int main(void)
{
    int failed;
    if (getenv("PERF_CACHED") && !LoadLibraryA("dxgitrace.dll")) { printf("draws: no dxgitrace.dll\n"); return 1; }
    failed = bench_main();
    return failed ? failed : more();
}
