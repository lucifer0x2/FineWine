/* What DXMT draws by itself must not depend on what the program has drawn before. Two calls of Direct3D 11 become a draw of its own:
 * a copy from a staging texture into a depth buffer with stencil, and ClearView with a rectangle. It can end up in the Metal render
 * pass of the draw before it, and then found that draw's scissor and rasterizer state still set.
 *
 *   upload   a draw into a depth buffer, then the copy into the same one. All of it has to arrive, depth and stencil.
 *   colour   a draw into a layer of a texture array, then ClearView of a rectangle in the same view
 *   depth    the same with a depth buffer
 *
 * Each case runs with a rasterizer state that hides nothing, a small scissor, one that culls what DXMT draws, and wire frame.
 * No window. Prints the wrong pixels of each case and "d3d11-inherited-state: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-inherited-state.exe d3d11-inherited-state.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

enum { SIDE = 256, STATES = 4 };
static const D3D11_RECT area = { 32, 48, 224, 200 }; /* for ClearView */

static const char code[] =
"float4 vs(uint i : SV_VertexID) : SV_Position { float2 u = float2((i << 1) & 2, i & 2); return float4(u*float2(2, -2) + float2(-1, 1), .5, 1); }\n"
"float4 ps() : SV_Target { return 0; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11DeviceContext1 *context1;
static ID3D11VertexShader *vs;
static ID3D11PixelShader *ps;
static ID3D11RasterizerState *states[STATES];
static const char *names[STATES] = { "plain", "scissor", "culled", "lines" };

static ID3D11Texture2D *texture(DXGI_FORMAT format, UINT bind, UINT cpu)
{
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, format, { 1 }, cpu ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, bind, cpu };
    ID3D11Texture2D *t;
    CHECK(ID3D11Device_CreateTexture2D(device, &d, NULL, &t));
    return t;
}

static void create(void)
{
    static const D3D11_RASTERIZER_DESC kinds[STATES] = {
        { D3D11_FILL_SOLID, D3D11_CULL_NONE, .DepthClipEnable = TRUE }, { D3D11_FILL_SOLID, D3D11_CULL_NONE, .DepthClipEnable = TRUE, .ScissorEnable = TRUE },
        { D3D11_FILL_SOLID, D3D11_CULL_BACK, .FrontCounterClockwise = TRUE, .DepthClipEnable = TRUE }, { D3D11_FILL_WIREFRAME, D3D11_CULL_NONE, .DepthClipEnable = TRUE } };
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
    const D3D11_VIEWPORT port = { 0, 0, SIDE, SIDE, 0, 1 };
    const D3D11_RECT corner = { 0, 0, 16, 16 };
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
    CHECK(ID3D11DeviceContext_QueryInterface(context, &IID_ID3D11DeviceContext1, (void **)&context1));
    for (int i = 0; i < STATES; ++i) CHECK(ID3D11Device_CreateRasterizerState(device, &kinds[i], &states[i]));
    SHADER(Vertex, vs, "vs_5_0"); SHADER(Pixel, ps, "ps_5_0");
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_RSSetViewports(context, 1, &port);
    ID3D11DeviceContext_RSSetScissorRects(context, 1, &corner);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

/* The draw of the program: without a pixel shader into depth only, otherwise black into the target */
static void draw(int state, ID3D11RenderTargetView *rtv, ID3D11DepthStencilView *dsv)
{
    ID3D11DeviceContext_OMSetRenderTargets(context, rtv != NULL, &rtv, dsv);
    ID3D11DeviceContext_PSSetShader(context, rtv ? ps : NULL, NULL, 0);
    ID3D11DeviceContext_RSSetState(context, states[state]);
    ID3D11DeviceContext_Draw(context, 3, 0);
}

/* Counts the pixels whose units of 32 bits are not in[] inside of the area, or not out[] outside of it. */
static int wrong(const char *name, int state, ID3D11Texture2D *t, DXGI_FORMAT format, const D3D11_RECT *r, const DWORD in[2], const DWORD out[2], int units)
{
    ID3D11Texture2D *back = texture(format, 0, D3D11_CPU_ACCESS_READ);
    D3D11_MAPPED_SUBRESOURCE m;
    int bad = 0;
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)back, (ID3D11Resource *)t);
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m));
    for (int y = 0; y < SIDE; ++y) for (int x = 0; x < SIDE; ++x)
    {
        const DWORD *is = (DWORD *)((char *)m.pData + y*m.RowPitch) + x*units, *want = x >= r->left && x < r->right && y >= r->top && y < r->bottom ? in : out;
        bad += is[0] != want[0] || (units == 2 && (is[1] & 255) != want[1]);
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)back, 0);
    ID3D11Texture2D_Release(back);
    printf("%-14s %-8s %5d of %d pixels wrong\n", name, names[state], bad, SIDE*SIDE);
    return bad != 0;
}

static int upload(const char *name, int state, DXGI_FORMAT format, DXGI_FORMAT depth, DWORD first, DWORD second, int units)
{
    const D3D11_DEPTH_STENCIL_VIEW_DESC as = { depth, D3D11_DSV_DIMENSION_TEXTURE2D };
    static const D3D11_RECT all = { 0, 0, SIDE, SIDE };
    const DWORD want[2] = { first, second };
    ID3D11Texture2D *z = texture(format, D3D11_BIND_DEPTH_STENCIL, 0), *from = texture(format, 0, D3D11_CPU_ACCESS_WRITE);
    ID3D11DepthStencilView *dsv;
    D3D11_MAPPED_SUBRESOURCE m;
    int bad;
    CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z, &as, &dsv));
    CHECK(ID3D11DeviceContext_Map(context, (ID3D11Resource *)from, 0, D3D11_MAP_WRITE, 0, &m));
    for (int y = 0; y < SIDE; ++y) for (int x = 0; x < SIDE*units; ++x) ((DWORD *)((char *)m.pData + y*m.RowPitch))[x] = want[x % units];
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)from, 0);
    ID3D11DeviceContext_ClearDepthStencilView(context, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 1);
    draw(state, NULL, dsv);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)z, (ID3D11Resource *)from);
    bad = wrong(name, state, z, format, &all, want, want, units);
    ID3D11DepthStencilView_Release(dsv); ID3D11Texture2D_Release(z); ID3D11Texture2D_Release(from);
    return bad;
}
static int upload24(int state) { return upload("upload D24S8", state, DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT, 0x2a400000, 0, 1); }
static int upload32(int state) { return upload("upload D32S8", state, DXGI_FORMAT_R32G8X24_TYPELESS, DXGI_FORMAT_D32_FLOAT_S8X24_UINT, 0x3e800000, 0x2a, 2); }

static int colour(int state)
{
    static const float white[4] = { 1, 1, 1, 1 };
    static const DWORD in = 0xffffffff, out = 0;
    const D3D11_RENDER_TARGET_VIEW_DESC layer = { DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_RTV_DIMENSION_TEXTURE2DARRAY, .Texture2DArray = { 0, 0, 1 } };
    ID3D11Texture2D *t = texture(layer.Format, D3D11_BIND_RENDER_TARGET, 0);
    ID3D11RenderTargetView *rtv;
    static const float black[4] = { 0 };
    int bad;
    CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)t, &layer, &rtv));
    ID3D11DeviceContext_ClearRenderTargetView(context, rtv, black);
    draw(state, rtv, NULL);
    ID3D11DeviceContext1_ClearView(context1, (ID3D11View *)rtv, white, &area, 1);
    bad = wrong("colour", state, t, layer.Format, &area, &in, &out, 1);
    ID3D11RenderTargetView_Release(rtv); ID3D11Texture2D_Release(t);
    return bad;
}

static int depth(int state)
{
    static const float quarter[4] = { .25f };
    static const DWORD in = 0x3e800000, out = 0x3f000000; /* .25 and .5 */
    const D3D11_DEPTH_STENCIL_VIEW_DESC layer = { DXGI_FORMAT_D32_FLOAT, D3D11_DSV_DIMENSION_TEXTURE2DARRAY, .Texture2DArray = { 0, 0, 1 } };
    ID3D11Texture2D *z = texture(DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL, 0);
    ID3D11DepthStencilView *dsv;
    int bad;
    CHECK(ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *)z, &layer, &dsv));
    ID3D11DeviceContext_ClearDepthStencilView(context, dsv, D3D11_CLEAR_DEPTH, .5f, 0);
    draw(state, NULL, dsv);
    ID3D11DeviceContext1_ClearView(context1, (ID3D11View *)dsv, quarter, &area, 1);
    bad = wrong("depth", state, z, DXGI_FORMAT_R32_TYPELESS, &area, &in, &out, 1);
    ID3D11DepthStencilView_Release(dsv); ID3D11Texture2D_Release(z);
    return bad;
}

int main(void)
{
    int (*const cases[])(int) = { upload24, upload32, colour, depth };
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    create();
    for (int i = 0; i < ARRAYSIZE(cases); ++i) for (int state = 0; state < STATES; ++state) failed += cases[i](state);
    if (failed) printf("d3d11-inherited-state: FAILED %d of 16\n", failed); else printf("d3d11-inherited-state: ok\n");
    return failed != 0;
}
