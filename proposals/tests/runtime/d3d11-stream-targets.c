/* The targets of stream output in Direct3D 11 belong to the state of a context. DXMT forgot them wherever it brings that state back:
 *
 *   restored   ExecuteCommandList with RestoreContextState: the list streams into a buffer of its own, the draw after it goes on
 *              in the buffer that was bound before
 *   released   the same with a list that ends without any target
 *   kept       FinishCommandList with RestoreDeferredContextState: the next list goes on with the targets of the one before,
 *              although another list with other targets is played in between
 *   swapped    SwapDeviceContextState, there and back again
 *   cleared    ClearState on the immediate context, then a list that streams without any target. Nothing may be written.
 *   unbound    a million numbers without a target. They went into other buffers and ended in a page fault of the GPU, which took
 *              the draws after them along.
 *   uav        a compute shader wrote into a UAV that is no longer bound, because the shader before it had used it
 *
 * With MTL_SHADER_VALIDATION=1 in the environment Metal reports invalid stores in the log of DXMT. A vertex shader must not have
 * any. `uav` has one at offset 0: DXMT sends what lies outside of a view there.
 * Without a rasterized stream only. DXMT has no stream output with one, CreateGeometryShaderWithStreamOutput logs an error.
 * Every draw writes eight numbers. No window. Prints what is in the buffers and "d3d11-stream-targets: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-stream-targets.exe d3d11-stream-targets.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { NUMBERS = 8 };

static const char code[] =
"cbuffer C : register(b0) { float first; };\n"
"struct O { float4 at : SV_Position; float number : NUMBER; };\n"
"O vs(uint i : SV_VertexID) { O o; o.at = 0; o.number = first + i; return o; }\n"
"RWByteAddressBuffer into : register(u0);\n"
"[numthreads(8, 1, 1)] void cs_first(uint i : SV_DispatchThreadID) { into.Store(4*i, asuint(100.f + i)); }\n"
"[numthreads(8, 1, 1)] void cs_second(uint i : SV_DispatchThreadID) { into.Store(4*i, asuint(200.f + i)); }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *immediate, *deferred;
static ID3D11VertexShader *vs;
static ID3D11GeometryShader *stream;
static ID3D11Buffer *constants[4], *mine, *other; /* the constants begin at 100, 200, 300 and 400 */

static ID3D11Buffer *buffer(UINT size, D3D11_USAGE usage, UINT bind, const void *data)
{
    D3D11_BUFFER_DESC desc = { size, usage, bind, usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0 };
    D3D11_SUBRESOURCE_DATA from = { data };
    ID3D11Buffer *out;
    CHECK(ID3D11Device_CreateBuffer(device, &desc, data ? &from : NULL, &out));
    return out;
}

static void create(void)
{
    static const D3D11_SO_DECLARATION_ENTRY layout = { 0, "NUMBER", 0, 0, 1, 0 };
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
    const UINT stride = 4;
    ID3DBlob *blob = compile_hlsl(code, "vs", "vs_5_0", NULL);
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &immediate));
    CHECK(ID3D11Device_CreateDeferredContext(device, 0, &deferred));
    SHADER_FROM(Vertex, blob, &vs);
    CHECK(ID3D11Device_CreateGeometryShaderWithStreamOutput(device, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob),
        &layout, 1, &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, NULL, &stream));
    for (int i = 0; i < 4; ++i) { const float first[4] = { (i + 1)*100 }; constants[i] = buffer(16, D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, first); }
}

static void target(ID3D11DeviceContext *context, ID3D11Buffer *to)
{
    const UINT offset = 0;
    ID3D11DeviceContext_SOSetTargets(context, 1, &to, &offset);
}

static void shaders(ID3D11DeviceContext *context)
{
    /* DXMT leaves out draws without a target */
    static ID3D11RenderTargetView *view;
    if (!view)
    {
        D3D11_TEXTURE2D_DESC desc = { 4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
        ID3D11Texture2D *t;
        CHECK(ID3D11Device_CreateTexture2D(device, &desc, NULL, &t));
        CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, NULL, &view));
    }
    ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(context, stream, NULL, 0);
}

static void draw(ID3D11DeviceContext *context, int number)
{
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &constants[number - 1]);
    ID3D11DeviceContext_Draw(context, NUMBERS, 0);
}

static ID3D11CommandList *finish(BOOL restore)
{
    ID3D11CommandList *list;
    CHECK(ID3D11DeviceContext_FinishCommandList(deferred, restore, &list));
    return list;
}

/* expected is the number of the draw that has to be in the buffer, or 0 if it has to be as it was made */
static int look(const char *name, const char *which, ID3D11Buffer *b, int expected)
{
    ID3D11Buffer *back = buffer(NUMBERS*4, D3D11_USAGE_STAGING, 0, NULL);
    D3D11_MAPPED_SUBRESOURCE m;
    int bad = 0;
    ID3D11DeviceContext_CopyResource(immediate, (ID3D11Resource *)back, (ID3D11Resource *)b);
    CHECK(ID3D11DeviceContext_Map(immediate, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m));
    for (int i = 0; i < NUMBERS; ++i) bad += ((float *)m.pData)[i] != (expected ? expected*100 + i : -1);
    printf("%s: %s begins with %g, expected %d%s\n", name, which, *(float *)m.pData, expected ? expected*100 : -1, bad ? ", WRONG" : "");
    ID3D11DeviceContext_Unmap(immediate, (ID3D11Resource *)back, 0);
    ID3D11Buffer_Release(back);
    return bad != 0;
}

static int played(const char *name, BOOL ends_without)
{
    ID3D11CommandList *list;
    shaders(deferred); target(deferred, other); draw(deferred, 1);
    if (ends_without) target(deferred, NULL);
    list = finish(FALSE);
    shaders(immediate); target(immediate, mine);
    ID3D11DeviceContext_ExecuteCommandList(immediate, list, TRUE);
    draw(immediate, 2);
    ID3D11CommandList_Release(list);
    return look(name, "mine", mine, 2) + look(name, "other", other, 1);
}
static int restored(void) { return played("restored", FALSE); }
static int released(void) { return played("released", TRUE); }

static int kept(void)
{
    ID3D11CommandList *first, *second, *between;
    ID3D11DeviceContext *mind = deferred;
    shaders(deferred); target(deferred, mine); draw(deferred, 1); first = finish(TRUE);
    draw(deferred, 3); second = finish(FALSE);
    CHECK(ID3D11Device_CreateDeferredContext(device, 0, &deferred));
    shaders(deferred); target(deferred, other); draw(deferred, 2); between = finish(FALSE);
    ID3D11DeviceContext_Release(deferred); deferred = mind;
    ID3D11DeviceContext_ExecuteCommandList(immediate, first, FALSE);
    ID3D11DeviceContext_ExecuteCommandList(immediate, between, FALSE);
    ID3D11DeviceContext_ExecuteCommandList(immediate, second, FALSE);
    ID3D11CommandList_Release(first); ID3D11CommandList_Release(second); ID3D11CommandList_Release(between);
    return look("kept", "mine", mine, 3) + look("kept", "other", other, 2);
}

static int swapped(void)
{
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ID3D11Device1 *device1; ID3D11DeviceContext1 *context1;
    ID3DDeviceContextState *fresh, *before, *after;
    CHECK(ID3D11Device_QueryInterface(device, &IID_ID3D11Device1, (void **)&device1));
    CHECK(ID3D11DeviceContext_QueryInterface(immediate, &IID_ID3D11DeviceContext1, (void **)&context1));
    CHECK(ID3D11Device1_CreateDeviceContextState(device1, 0, &level, 1, D3D11_SDK_VERSION, &IID_ID3D11Device, NULL, &fresh));
    shaders(immediate); target(immediate, mine);
    ID3D11DeviceContext1_SwapDeviceContextState(context1, fresh, &before);
    shaders(immediate); target(immediate, other); draw(immediate, 1);
    ID3D11DeviceContext1_SwapDeviceContextState(context1, before, &after);
    draw(immediate, 2);
    return look("swapped", "mine", mine, 2) + look("swapped", "other", other, 1);
}

static int cleared(void)
{
    ID3D11CommandList *list;
    shaders(deferred); draw(deferred, 1); list = finish(FALSE);
    shaders(immediate); target(immediate, mine); draw(immediate, 2);
    ID3D11DeviceContext_ClearState(immediate);
    ID3D11DeviceContext_ExecuteCommandList(immediate, list, FALSE);
    shaders(immediate); draw(immediate, 4);
    ID3D11CommandList_Release(list);
    return look("cleared", "mine", mine, 2) + look("cleared", "other", other, 0);
}

static int unbound(void)
{
    shaders(immediate); target(immediate, NULL);
    ID3D11DeviceContext_VSSetConstantBuffers(immediate, 0, 1, &constants[0]);
    ID3D11DeviceContext_Draw(immediate, 1000000, 0);
    target(immediate, mine); draw(immediate, 2);
    return look("unbound", "mine", mine, 2) + look("unbound", "other", other, 0);
}

static int uav(void)
{
    D3D11_BUFFER_DESC desc = { NUMBERS*4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS };
    D3D11_UNORDERED_ACCESS_VIEW_DESC raw = { DXGI_FORMAT_R32_TYPELESS, D3D11_UAV_DIMENSION_BUFFER, .Buffer = { 0, NUMBERS, D3D11_BUFFER_UAV_FLAG_RAW } };
    ID3D11ComputeShader *cs_first, *cs_second;
    ID3D11UnorderedAccessView *view, *none = NULL;
    ID3D11Buffer *b;
    int bad;
    SHADER(Compute, cs_first, "cs_5_0"); SHADER(Compute, cs_second, "cs_5_0");
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &b));
    CHECK(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)b, &raw, &view));
    ID3D11DeviceContext_CSSetUnorderedAccessViews(immediate, 0, 1, &view, NULL);
    ID3D11DeviceContext_CSSetShader(immediate, cs_first, NULL, 0); ID3D11DeviceContext_Dispatch(immediate, 1, 1, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(immediate, 0, 1, &none, NULL);
    ID3D11DeviceContext_CSSetShader(immediate, cs_second, NULL, 0); ID3D11DeviceContext_Dispatch(immediate, 1, 1, 1);
    bad = look("uav", "the buffer", b, 1);
    ID3D11UnorderedAccessView_Release(view); ID3D11Buffer_Release(b); ID3D11ComputeShader_Release(cs_first); ID3D11ComputeShader_Release(cs_second);
    return bad;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void); } cases[] = { { "restored", restored }, { "released", released }, { "kept", kept },
        { "swapped", swapped }, { "cleared", cleared }, { "unbound", unbound }, { "uav", uav } };
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    create();
    for (int i = 0; i < ARRAYSIZE(cases); ++i) if (argc < 2 || !strcmp(argv[1], cases[i].name))
    {
        float empty[NUMBERS];
        for (int k = 0; k < NUMBERS; ++k) empty[k] = -1;
        mine = buffer(sizeof(empty), D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT, empty); other = buffer(sizeof(empty), D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT, empty);
        failed += cases[i].run() != 0;
        ID3D11DeviceContext_ClearState(immediate); ID3D11DeviceContext_ClearState(deferred);
        ID3D11Buffer_Release(mine); ID3D11Buffer_Release(other);
    }
    printf("d3d11-stream-targets: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
