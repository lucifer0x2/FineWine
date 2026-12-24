/* Direct3D 11 draws without a render target or depth buffer, only into a UAV. How large such a pass is and how many samples it has
 * follow from the rasterizer state alone. Draws offscreen, the pixel shader marks each pixel and sample it runs for.
 *
 *   samples   the rasterizer state forces 1, 4, 1 and 16 samples. The pass and the pipeline have to follow.
 *   viewport  a small viewport, then a larger one in the same pass, and one that does not begin in the corner. The pass ended
 *             where the first viewport did, or as far from the corner as the viewport is wide.
 *   scissor   the same with a scissor that lets half of the larger viewport through.
 *
 * Prints what was drawn and "d3d11-no-targets: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-no-targets.exe d3d11-no-targets.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { SIDE = 64, SAMPLES = 16, BYTES = SIDE*SIDE*SAMPLES*4 };

static const char code[] =
"RWStructuredBuffer<uint> runs : register(u0);\n"
"float4 vs(uint i : SV_VertexID) : SV_Position { float2 u = float2((i << 1) & 2, i & 2); return float4(u*float2(2, -2) + float2(-1, 1), .5, 1); }\n"
"void ps(float4 at : SV_Position, uint i : SV_SampleIndex) { runs[(uint(at.y)*64 + uint(at.x))*16 + i] = 1; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Device1 *device1;
static ID3D11Buffer *runs, *back;
static ID3D11UnorderedAccessView *uav;

static void create(void)
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    D3D11_BUFFER_DESC desc = { BYTES, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    CHECK(ID3D11Device_QueryInterface(device, &IID_ID3D11Device1, (void **)&device1));
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &runs));
    CHECK(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)runs, NULL, &uav));
    desc = (D3D11_BUFFER_DESC){ BYTES, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &back));
    SHADER(Vertex, vs, "vs_5_0"); SHADER(Pixel, ps, "ps_5_0");
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0); ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
}

static void state(UINT forced, int scissor)
{
    D3D11_RASTERIZER_DESC1 desc = { D3D11_FILL_SOLID, D3D11_CULL_NONE, .DepthClipEnable = TRUE, .ScissorEnable = scissor, .ForcedSampleCount = forced };
    ID3D11RasterizerState1 *to;
    CHECK(ID3D11Device1_CreateRasterizerState1(device1, &desc, &to));
    ID3D11DeviceContext_RSSetState(context, (ID3D11RasterizerState *)to);
    ID3D11RasterizerState1_Release(to);
}

static void draw(float x, float y, float side)
{
    const D3D11_VIEWPORT port = { x, y, side, side, 0, 1 };
    ID3D11DeviceContext_RSSetViewports(context, 1, &port);
    ID3D11DeviceContext_Draw(context, 3, 0);
}

static void begin(void)
{
    static const UINT zero[4] = { 0 };
    ID3D11UnorderedAccessView *none = NULL;
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(context, 0, NULL, NULL, 0, 1, &none, NULL);
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(context, uav, zero);
    ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews(context, 0, NULL, NULL, 0, 1, &uav, NULL);
}

/* The marks from pixel x, y on in a square, and all there are. They have to be the same. */
static int marks(const char *name, int x, int y, int side, int samples)
{
    const int expected = side*side*samples;
    D3D11_MAPPED_SUBRESOURCE map;
    int inside = 0, all = 0;
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)back, (ID3D11Resource *)runs);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &map));
    for (int i = 0; i < SIDE*SIDE*SAMPLES; ++i)
    {
        const int px = i/SAMPLES % SIDE - x, py = i/SAMPLES/SIDE - y, is = ((UINT *)map.pData)[i] == 1;
        all += is; inside += is && px >= 0 && px < side && py >= 0 && py < side && i % SAMPLES < samples;
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)back, 0);
    printf("%s: %d marks, %d of them in place, expected %d\n", name, all, inside, expected);
    return all != expected || inside != expected;
}

static int samples(void)
{
    static const UINT forced[] = { 1, 4, 1, 16 };
    int bad = 0;
    for (int i = 0; i < ARRAYSIZE(forced); ++i)
    {
        UINT has = forced[i], levels = 0;
        /* No Apple GPU has 16. It gets the most there is, which for this is what it has for textures. */
        for (; has > 1; has /= 2) { CHECK(ID3D11Device_CheckMultisampleQualityLevels(device, DXGI_FORMAT_R8G8B8A8_UNORM, has, &levels)); if (levels) break; }
        begin();
        if (i == 1) { state(1, 0); draw(0, 0, SIDE); } /* in the same pass if the state is not looked at */
        state(forced[i], 0); draw(0, 0, SIDE);
        bad += marks("samples", 0, 0, SIDE, has);
    }
    return bad;
}

static int viewport(void)
{
    int bad;
    state(0, 0);
    begin(); draw(0, 0, 8); draw(0, 0, 48); bad = marks("viewport, larger", 0, 0, 48, 1);
    begin(); draw(24, 16, 32); bad += marks("viewport, not in the corner", 24, 16, 32, 1);
    begin(); draw(0, 0, 48); draw(0, 0, 8); draw(4, 4, 40); return bad + marks("viewport, smaller in between", 0, 0, 48, 1);
}

static int scissor(void)
{
    const D3D11_RECT rect = { 16, 16, 40, 40 };
    state(0, 1);
    begin(); ID3D11DeviceContext_RSSetScissorRects(context, 1, &rect);
    draw(0, 0, 8); draw(0, 0, 48);
    return marks("scissor", 16, 16, 24, 1);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void); } cases[] = { { "samples", samples }, { "viewport", viewport }, { "scissor", scissor } };
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    create();
    for (int i = 0; i < ARRAYSIZE(cases); ++i) if (argc < 2 || !strcmp(argv[1], cases[i].name)) failed += cases[i].run() != 0;
    printf("d3d11-no-targets: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
