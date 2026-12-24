/* Typeless Direct3D 11 render targets: written through a view of one format, read through views of the others.
 *
 * For every family and every pair of formats: the reading view made at once, made after the texture was drawn, made for a deferred
 * context while the immediate one goes on drawing, bound in one list and used in the next, which is played first, on one level of
 * one slice, after a copy into a texture with a format and back, after an upload, and after a multisample resolve. Also a view of
 * the first format that stays bound in a vertex, pixel or compute shader while a view of the second one is made and drawn into.
 * Everything read goes through a shader as raw bits and comes back together with a plain copy of the texture. Cases that have to
 * show the same picture are compared, see `equal`. Prints a hash for each case, so two runtimes can be compared line by line. No
 * window. Ends with "d3d11-typeless-views: ok" or FAILED and how many cases were empty or wrong, which none may be.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-typeless-views.exe d3d11-typeless-views.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

#define SIDE 256

static const char code[] =
"float4 vs(uint i : SV_VertexID) : SV_Position { float2 u = float2((i << 1) & 2, i & 2); return float4(u*float2(2, -2) + float2(-1, 1), .5, 1); }\n"
"cbuffer C : register(b0) { float4 how; };\n"
"T4 paint(float4 p : SV_Position) : SV_Target { float2 q = floor(p.xy)/how.x; float4 c = float4(frac(q.x*3), frac(q.y*2 + how.y), frac((floor(q.x*9)*7 + floor(q.y*5)*13)/32), .25 + .5*q.x);\n"
"  return T4((c*2 - how.z)*how.w); }\n"
"Texture2D<T4> t : register(t0); Texture2D<T4> held : register(t2);\n"
"uint4 raw(T4 v) { return uint4(asuint(v.x), asuint(v.y), asuint(v.z), asuint(v.w)); }\n"
"struct H { float4 p : SV_Position; nointerpolation uint4 v : V; };\n"
"H vs_held(uint i : SV_VertexID) { H h; uint c = i/6, n = i % 6; uint2 q = uint2(c % 64, c/64), k = uint2(n == 1 || n == 3 || n == 4, n == 2 || n > 3);\n"
"  h.p = float4((q + k)/float2(32, -32) + float2(-1, 1), .5, 1); h.v = raw(held.Load(int3(q*4 + 1, 0))); return h; }\n"
"uint4 show(H h) : SV_Target { return h.v; }\n"
"uint4 bits_held(float4 p : SV_Position) : SV_Target { return raw(held.Load(int3(p.xy, 0))); }\n"
"RWTexture2D<uint4> out_ : register(u0);\n"
"[numthreads(8, 8, 1)] void cs_held(uint3 id : SV_DispatchThreadID) { out_[id.xy] = raw(held.Load(int3(id.xy, 0))); }\n"
"uint4 bits(float4 p : SV_Position) : SV_Target { T4 v = t.Load(int3(p.xy, 0)); return uint4(asuint(v.x), asuint(v.y), asuint(v.z), asuint(v.w)); }\n";

enum type { F, U, I }; struct format { DXGI_FORMAT id; const char *name; enum type type; int norm; };
static const struct family { DXGI_FORMAT id; const char *name; int bytes; struct format as[5]; } families[] = {
    { DXGI_FORMAT_R8G8B8A8_TYPELESS, "rgba8", 4, { { DXGI_FORMAT_R8G8B8A8_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, "srgb", F, 1 }, { DXGI_FORMAT_R8G8B8A8_SNORM, "snorm", F, 1 }, { DXGI_FORMAT_R8G8B8A8_UINT, "uint", U }, { DXGI_FORMAT_R8G8B8A8_SINT, "sint", I } } },
    { DXGI_FORMAT_B8G8R8A8_TYPELESS, "bgra8", 4, { { DXGI_FORMAT_B8G8R8A8_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, "srgb", F, 1 } } },
    { DXGI_FORMAT_R16G16B16A16_TYPELESS, "rgba16", 8, { { DXGI_FORMAT_R16G16B16A16_FLOAT, "float", F, 1 }, { DXGI_FORMAT_R16G16B16A16_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R16G16B16A16_SNORM, "snorm", F, 1 }, { DXGI_FORMAT_R16G16B16A16_UINT, "uint", U }, { DXGI_FORMAT_R16G16B16A16_SINT, "sint", I } } },
    { DXGI_FORMAT_R10G10B10A2_TYPELESS, "rgb10a2", 4, { { DXGI_FORMAT_R10G10B10A2_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R10G10B10A2_UINT, "uint", U } } },
    { DXGI_FORMAT_R16G16_TYPELESS, "rg16", 4, { { DXGI_FORMAT_R16G16_FLOAT, "float", F, 1 }, { DXGI_FORMAT_R16G16_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R16G16_SNORM, "snorm", F, 1 }, { DXGI_FORMAT_R16G16_UINT, "uint", U }, { DXGI_FORMAT_R16G16_SINT, "sint", I } } },
    { DXGI_FORMAT_R8G8_TYPELESS, "rg8", 2, { { DXGI_FORMAT_R8G8_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R8G8_SNORM, "snorm", F, 1 }, { DXGI_FORMAT_R8G8_UINT, "uint", U }, { DXGI_FORMAT_R8G8_SINT, "sint", I } } },
    { DXGI_FORMAT_R16_TYPELESS, "r16", 2, { { DXGI_FORMAT_R16_FLOAT, "float", F, 1 }, { DXGI_FORMAT_R16_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R16_SNORM, "snorm", F, 1 }, { DXGI_FORMAT_R16_UINT, "uint", U }, { DXGI_FORMAT_R16_SINT, "sint", I } } },
    { DXGI_FORMAT_R8_TYPELESS, "r8", 1, { { DXGI_FORMAT_R8_UNORM, "unorm", F, 1 }, { DXGI_FORMAT_R8_SNORM, "snorm", F, 1 }, { DXGI_FORMAT_R8_UINT, "uint", U }, { DXGI_FORMAT_R8_SINT, "sint", I } } },
    { DXGI_FORMAT_R32_TYPELESS, "r32", 4, { { DXGI_FORMAT_R32_FLOAT, "float", F }, { DXGI_FORMAT_R32_UINT, "uint", U }, { DXGI_FORMAT_R32_SINT, "sint", I } } },
    { DXGI_FORMAT_R32G32_TYPELESS, "rg32", 8, { { DXGI_FORMAT_R32G32_FLOAT, "float", F }, { DXGI_FORMAT_R32G32_UINT, "uint", U }, { DXGI_FORMAT_R32G32_SINT, "sint", I } } },
    { DXGI_FORMAT_R32G32B32A32_TYPELESS, "rgba32", 16, { { DXGI_FORMAT_R32G32B32A32_FLOAT, "float", F }, { DXGI_FORMAT_R32G32B32A32_UINT, "uint", U }, { DXGI_FORMAT_R32G32B32A32_SINT, "sint", I } } },
};

static ID3D11Device *device;
static ID3D11DeviceContext *now;
static ID3D11VertexShader *vs, *vs_held[3];
static ID3D11PixelShader *paint[3], *bits[3], *bits_held[3], *show;
static ID3D11ComputeShader *cs_held[3];
static ID3D11UnorderedAccessView *result_uav;
static ID3D11Buffer *constants;
static ID3D11BlendState *blend;
static ID3D11RasterizerState *cut, *all;
static ID3D11Texture2D *result, *result_back;
static ID3D11RenderTargetView *result_view;
static ID3D11ShaderResourceView *none;
static const float grey[4] = { 7, 7, 7, 7 };
static int cases, empty, wrong;

static void *shader( const char *entry, const char *profile, const char *type )
{
    const D3D_SHADER_MACRO macros[] = { { "T4", type }, { 0 } };
    ID3DBlob *blob = compile_hlsl( code, entry, profile, macros );
    void *out = NULL;
    if (profile[0] == 'c') SHADER_FROM(Compute, blob, (void *)&out);
    else if (profile[0] == 'v') SHADER_FROM(Vertex, blob, (void *)&out);
    else SHADER_FROM(Pixel, blob, (void *)&out);
    ID3D10Blob_Release( blob );
    return out;
}

static ID3D11Texture2D *texture( DXGI_FORMAT format, int side, int levels, int slices, int samples, int staging )
{ /* staging 2: a target that compute shaders write too */
    const UINT bind = D3D11_BIND_RENDER_TARGET | (staging ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_SHADER_RESOURCE);
    D3D11_TEXTURE2D_DESC d = { side, side, levels, slices, format, { samples, 0 }, staging == 1 ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT,
                               staging == 1 ? 0 : bind, staging == 1 ? D3D11_CPU_ACCESS_READ : 0, 0 };
    ID3D11Texture2D *t;
    CHECK(ID3D11Device_CreateTexture2D( device, &d, NULL, &t ));
    return t;
}

static ID3D11RenderTargetView *target( ID3D11Texture2D *t, DXGI_FORMAT format, int level, int slice, int slices, int samples )
{
    D3D11_RENDER_TARGET_VIEW_DESC d = { format, samples > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : slices > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DARRAY : D3D11_RTV_DIMENSION_TEXTURE2D };
    ID3D11RenderTargetView *v;
    if (slices > 1) { d.Texture2DArray.MipSlice = level; d.Texture2DArray.FirstArraySlice = slice; d.Texture2DArray.ArraySize = 1; }
    else if (samples == 1) d.Texture2D.MipSlice = level;
    CHECK(ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)t, &d, &v ));
    return v;
}

static ID3D11ShaderResourceView *source( ID3D11Texture2D *t, DXGI_FORMAT format, int level )
{
    D3D11_SHADER_RESOURCE_VIEW_DESC d = { format, D3D11_SRV_DIMENSION_TEXTURE2D };
    ID3D11ShaderResourceView *v;
    d.Texture2D.MostDetailedMip = level; d.Texture2D.MipLevels = 1;
    CHECK(ID3D11Device_CreateShaderResourceView( device, (ID3D11Resource *)t, &d, &v ));
    return v;
}

static void drop( ID3D11Texture2D *t, ID3D11RenderTargetView *w, ID3D11ShaderResourceView *r )
{
    if (r) ID3D11ShaderResourceView_Release( r ); if (w) ID3D11RenderTargetView_Release( w ); if (t) ID3D11Texture2D_Release( t );
}

static ID3D11ShaderResourceView *slice_source( ID3D11Texture2D *t, DXGI_FORMAT format, int level, int slice )
{
    /* A plain 2D view cannot name a slice, so read it back through a texture of its own family. */
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D *flat; ID3D11ShaderResourceView *v, *whole;
    D3D11_SHADER_RESOURCE_VIEW_DESC s = { format, D3D11_SRV_DIMENSION_TEXTURE2DARRAY };
    ID3D11Texture2D_GetDesc( t, &d );
    s.Texture2DArray.MipLevels = d.MipLevels; s.Texture2DArray.ArraySize = d.ArraySize;
    CHECK(ID3D11Device_CreateShaderResourceView( device, (ID3D11Resource *)t, &s, &whole )); /* the view of another format */
    ID3D11DeviceContext_PSSetShaderResources( now, 1, 1, &whole );                           /* and its use */
    flat = texture( d.Format, d.Width >> level, 1, 1, 1, 0 );
    ID3D11DeviceContext_CopySubresourceRegion( now, (ID3D11Resource *)flat, 0, 0, 0, 0, (ID3D11Resource *)t, slice*d.MipLevels + level, NULL );
    v = source( flat, format, 0 );
    drop( flat, NULL, whole ); return v;
}

static void prepare( ID3D11DeviceContext *c, int side )
{
    D3D11_VIEWPORT port = { 0, 0, side, side, 0, 1 };
    D3D11_RECT rect = { side/8, side/5, side*3/4, side*2/3 };
    ID3D11DeviceContext_RSSetViewports( c, 1, &port ); ID3D11DeviceContext_RSSetScissorRects( c, 1, &rect );
    ID3D11DeviceContext_IASetPrimitiveTopology( c, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    ID3D11DeviceContext_VSSetShader( c, vs, NULL, 0 );
    ID3D11DeviceContext_PSSetConstantBuffers( c, 0, 1, &constants );
}

/* phase 0 clears and draws everything, phase 1 draws a part over it, blended where the format allows */
static void draw( ID3D11RenderTargetView *v, const struct format *f, int side, int phase )
{
    float how[4] = { side, phase*.37f, f->type == U ? 0 : 1, f->type == F ? 1 : 100 }, clear[4] = { .3f*how[3], .6f*how[3], .1f*how[3], .5f*how[3] };
    prepare( now, side );
    ID3D11DeviceContext_UpdateSubresource( now, (ID3D11Resource *)constants, 0, NULL, how, 0, 0 );
    ID3D11DeviceContext_PSSetShaderResources( now, 0, 1, &none );
    if (!phase) ID3D11DeviceContext_ClearRenderTargetView( now, v, clear );
    ID3D11DeviceContext_OMSetRenderTargets( now, 1, &v, NULL );
    ID3D11DeviceContext_RSSetState( now, phase ? cut : NULL );
    ID3D11DeviceContext_OMSetBlendState( now, phase && f->norm ? blend : NULL, NULL, ~0u );
    ID3D11DeviceContext_PSSetShader( now, paint[f->type], NULL, 0 );
    ID3D11DeviceContext_Draw( now, 3, 0 );
    ID3D11DeviceContext_RSSetState( now, NULL ); ID3D11DeviceContext_OMSetBlendState( now, NULL, NULL, ~0u );
}

static void read_bits( ID3D11DeviceContext *c, ID3D11ShaderResourceView *v, const struct format *f, int side )
{
    prepare( c, side );
    ID3D11DeviceContext_ClearRenderTargetView( c, result_view, grey ); ID3D11DeviceContext_OMSetRenderTargets( c, 1, &result_view, NULL );
    ID3D11DeviceContext_PSSetShaderResources( c, 0, 1, &v ); ID3D11DeviceContext_PSSetShader( c, bits[f->type], NULL, 0 );
    ID3D11DeviceContext_Draw( c, 3, 0 );
    ID3D11DeviceContext_PSSetShaderResources( c, 0, 1, &none );
}

static unsigned long long add( unsigned long long hash, ID3D11Texture2D *staging, int sub, int side, int bytes, int *varied )
{
    D3D11_MAPPED_SUBRESOURCE m;
    CHECK(ID3D11DeviceContext_Map( now, (ID3D11Resource *)staging, sub, D3D11_MAP_READ, 0, &m ));
    for (int y = 0; y < side; ++y) for (int x = 0; x < side*bytes; ++x)
    {
        const BYTE *first = m.pData, value = first[y*m.RowPitch + x];
        hash = (hash ^ value)*1099511628211ull; *varied |= value != first[x % bytes];
    }
    ID3D11DeviceContext_Unmap( now, (ID3D11Resource *)staging, sub );
    return hash;
}

/* Cases with the same picture, however it came about. In the first three rows the first one needs no content moved between formats. */
static const char *const equal[][3] = { { "at once", "late, on", "deferred" }, { "copied", "late", "two lists" }, { "level, at once", "level, late" },
                                        { "held, ps", "held, cs" }, { "cleared ps", "cleared vs", "cleared cs" } };

/* What the shader read, and the texture itself. */
static void report( const struct family *f, const struct format *a, const struct format *b, const char *what, ID3D11Texture2D *t, int side )
{
    unsigned long long hash = 14695981039346656037ull, plain = hash;
    D3D11_TEXTURE2D_DESC d;
    static unsigned long long first[ARRAYSIZE(equal)][2];
    int seen = 0, held = 0, i, k, other = 0;
    ID3D11DeviceContext_CopyResource( now, (ID3D11Resource *)result_back, (ID3D11Resource *)result );
    hash = add( hash, result_back, 0, side, 16, &seen );
    ID3D11Texture2D_GetDesc( t, &d );
    ID3D11Texture2D *back = texture( d.Format, d.Width, d.MipLevels, d.ArraySize, 1, 1 );
    ID3D11DeviceContext_CopyResource( now, (ID3D11Resource *)back, (ID3D11Resource *)t );
    for (i = 0; i < (int)(d.MipLevels*d.ArraySize); ++i) plain = add( plain, back, i, d.Width >> i % d.MipLevels, f->bytes, &held );
    ID3D11Texture2D_Release( back );
    if (!strncmp( what, "cleared", 7 )) seen = 1; /* one value everywhere */
    for (i = 0; i < ARRAYSIZE(equal); ++i) for (k = 0; k < 3 && equal[i][k]; ++k) if (!strcmp( what, equal[i][k] ))
    {
        if (!k) first[i][0] = hash, first[i][1] = plain;
        other = first[i][0] != hash || first[i][1] != plain;
    }
    printf( "%-8s %-6s read as %-6s %-14s %016llx %016llx%s%s\n", f->name, a->name, b->name, what, hash, plain, seen && held ? "" : "  EMPTY", other ? "  WRONG" : "" );
    ++cases; empty += !(seen && held); wrong += other;
}

/* Reads through slot 2 with one kind of shader. Binds a view there only if one is given. */
static void held( int stage, ID3D11ShaderResourceView *v, const struct format *f )
{
    ID3D11UnorderedAccessView *nowhere = NULL;
    prepare( now, SIDE );
    ID3D11DeviceContext_ClearRenderTargetView( now, result_view, grey );
    if (v && stage == 0) ID3D11DeviceContext_PSSetShaderResources( now, 2, 1, &v );
    if (v && stage == 1) ID3D11DeviceContext_VSSetShaderResources( now, 2, 1, &v );
    if (v && stage == 2) ID3D11DeviceContext_CSSetShaderResources( now, 2, 1, &v );
    if (stage == 2)
    {
        ID3D11DeviceContext_OMSetRenderTargets( now, 0, NULL, NULL );
        ID3D11DeviceContext_CSSetUnorderedAccessViews( now, 0, 1, &result_uav, NULL );
        ID3D11DeviceContext_CSSetShader( now, cs_held[f->type], NULL, 0 );
        ID3D11DeviceContext_Dispatch( now, SIDE/8, SIDE/8, 1 );
        ID3D11DeviceContext_CSSetUnorderedAccessViews( now, 0, 1, &nowhere, NULL );
        return;
    }
    ID3D11DeviceContext_OMSetRenderTargets( now, 1, &result_view, NULL );
    ID3D11DeviceContext_RSSetState( now, all ); /* the squares of vs_held face both ways */
    if (stage == 1) ID3D11DeviceContext_VSSetShader( now, vs_held[f->type], NULL, 0 );
    ID3D11DeviceContext_PSSetShader( now, stage ? show : bits_held[f->type], NULL, 0 );
    ID3D11DeviceContext_Draw( now, stage ? 64*64*6 : 3, 0 );
    ID3D11DeviceContext_RSSetState( now, NULL );
}

int main( void )
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    static const char *types[] = { "float4", "uint4", "int4" };
    static const char *const stages[] = { "held, ps", "held, vs", "held, cs" }, *const cleared[] = { "cleared ps", "cleared vs", "cleared cs" };
    D3D11_BUFFER_DESC cb = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_BLEND_DESC bd = { FALSE, FALSE, { { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, 15 } } };
    D3D11_RASTERIZER_DESC rd = { D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, TRUE, FALSE, FALSE };
    static BYTE data[SIDE*SIDE*16];
    ID3D11DeviceContext *later;
    unsigned i, a, b, k;
    setvbuf( stdout, NULL, _IONBF, 0 );
    CHECK(D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &now )); CHECK(ID3D11Device_CreateDeferredContext( device, 0, &later ));
    CHECK(ID3D11Device_CreateBuffer( device, &cb, NULL, &constants )); CHECK(ID3D11Device_CreateBlendState( device, &bd, &blend ));
    CHECK(ID3D11Device_CreateRasterizerState( device, &rd, &cut ));
    rd.ScissorEnable = FALSE; CHECK(ID3D11Device_CreateRasterizerState( device, &rd, &all ));
    vs = shader( "vs", "vs_5_0", "float4" ); show = shader( "show", "ps_5_0", "float4" );
    for (i = 0; i < 3; ++i) { paint[i] = shader( "paint", "ps_5_0", types[i] ); bits_held[i] = shader( "bits_held", "ps_5_0", types[i] ); vs_held[i] = shader( "vs_held", "vs_5_0", types[i] ); cs_held[i] = shader( "cs_held", "cs_5_0", types[i] ); bits[i] = shader( "bits", "ps_5_0", types[i] ); }
    result = texture( DXGI_FORMAT_R32G32B32A32_UINT, SIDE, 1, 1, 1, 2 );
    CHECK(ID3D11Device_CreateUnorderedAccessView( device, (ID3D11Resource *)result, NULL, &result_uav ));
    result_back = texture( DXGI_FORMAT_R32G32B32A32_UINT, SIDE, 1, 1, 1, 1 );
    result_view = target( result, DXGI_FORMAT_R32G32B32A32_UINT, 0, 0, 1, 1 );

    for (i = 0; i < ARRAYSIZE(families); ++i) for (a = 0; a < 5; ++a) for (b = 0; b < 5; ++b)
    {
        const struct family *f = &families[i];
        const struct format *A = &f->as[a], *B = &f->as[b];
        ID3D11Texture2D *t, *typed, *many;
        ID3D11RenderTargetView *w, *w2;
        ID3D11ShaderResourceView *r, *r2;
        ID3D11CommandList *list, *first;
        if (!A->name || !B->name) continue;
        /* both views at once */
        t = texture( f->id, SIDE, 1, 1, 1, 0 ); w = target( t, A->id, 0, 0, 1, 1 ); r = source( t, B->id, 0 );
        draw( w, A, SIDE, 0 ); draw( w, A, SIDE, 1 ); read_bits( now, r, B, SIDE ); report( f, A, B, "at once", t, SIDE );
        drop( t, w, r );
        /* through a texture with a format, there and back, before any view */
        t = texture( f->id, SIDE, 1, 1, 1, 0 ); typed = texture( A->id, SIDE, 1, 1, 1, 0 ); w = target( typed, A->id, 0, 0, 1, 1 );
        draw( w, A, SIDE, 0 ); ID3D11DeviceContext_CopyResource( now, (ID3D11Resource *)t, (ID3D11Resource *)typed );
        r = source( t, B->id, 0 ); read_bits( now, r, B, SIDE );
        ID3D11DeviceContext_CopyResource( now, (ID3D11Resource *)typed, (ID3D11Resource *)t ); report( f, A, B, "copied", typed, SIDE );
        drop( t, w, r ); drop( typed, NULL, NULL );
        /* the reading view after the first draw, then on with both, and a second pass open while the view is bound */
        t = texture( f->id, SIDE, 1, 1, 1, 0 ); w = target( t, A->id, 0, 0, 1, 1 );
        draw( w, A, SIDE, 0 ); r = source( t, B->id, 0 );
        read_bits( now, r, B, SIDE ); report( f, A, B, "late", t, SIDE );
        draw( w, A, SIDE, 1 ); read_bits( now, r, B, SIDE ); report( f, A, B, "late, on", t, SIDE );
        w2 = target( t, B->id, 0, 0, 1, 1 ); r2 = source( t, A->id, 0 );
        draw( w2, B, SIDE, 1 ); read_bits( now, r2, A, SIDE ); report( f, A, B, "back", t, SIDE );
        drop( NULL, w2, r2 ); drop( t, w, r );
        /* a deferred context records with the new view, the immediate one draws on before it plays the list. Then the same with two
         * lists: the view is bound in the first, which ends with its state kept, and used in the second, which is played first */
        for (k = 0; k < 2; ++k)
        {
            t = texture( f->id, SIDE, 1, 1, 1, 0 ); w = target( t, A->id, 0, 0, 1, 1 );
            draw( w, A, SIDE, 0 ); r = source( t, B->id, 0 );
            if (!k) read_bits( later, r, B, SIDE );
            else
            {
                prepare( later, SIDE );
                ID3D11DeviceContext_PSSetShaderResources( later, 0, 1, &r );
                ID3D11DeviceContext_OMSetRenderTargets( later, 1, &result_view, NULL );
                ID3D11DeviceContext_PSSetShader( later, bits[B->type], NULL, 0 );
                CHECK(ID3D11DeviceContext_FinishCommandList( later, TRUE, &first ));
                ID3D11DeviceContext_Draw( later, 3, 0 );
            }
            CHECK(ID3D11DeviceContext_FinishCommandList( later, FALSE, &list ));
            if (!k) draw( w, A, SIDE, 1 );
            ID3D11DeviceContext_ExecuteCommandList( now, list, FALSE ); ID3D11CommandList_Release( list );
            if (k) { ID3D11DeviceContext_ExecuteCommandList( now, first, FALSE ); ID3D11CommandList_Release( first ); }
            report( f, A, B, k ? "two lists" : "deferred", t, SIDE );
            drop( t, w, r );
        }
        /* A stays bound for reading level 0 and is never bound again, while B is made later, drawn into level 1 and clears level 0 */
        for (k = 0; k < 3; ++k)
        {
            float how[4] = { .2f, .4f, .8f, 1/3.f }; /* never half way between two steps of a format, where Metal may round either way */
            if (B->type != F) for (int c = 0; c < 4; ++c) how[c] = 10 + c*7;
            t = texture( f->id, SIDE, 2, 1, 1, 0 ); w = target( t, A->id, 0, 0, 1, 1 ); r = source( t, A->id, 0 );
            draw( w, A, SIDE, 0 ); ID3D11DeviceContext_OMSetRenderTargets( now, 0, NULL, NULL );
            held( k, r, A );
            w2 = target( t, B->id, 1, 0, 1, 1 ); draw( w2, B, SIDE/2, 0 );
            held( k, NULL, A ); report( f, A, B, stages[k], t, SIDE );
            ID3D11RenderTargetView_Release( w2 ); w2 = target( t, B->id, 0, 0, 1, 1 );
            ID3D11DeviceContext_ClearRenderTargetView( now, w2, how );
            held( k, NULL, A ); report( f, A, B, cleared[k], t, SIDE );
            ID3D11DeviceContext_VSSetShaderResources( now, 2, 1, &none ); ID3D11DeviceContext_PSSetShaderResources( now, 2, 1, &none ); ID3D11DeviceContext_CSSetShaderResources( now, 2, 1, &none );
            drop( NULL, w2, NULL ); drop( t, w, r );
        }
        /* one level of one slice, the others keep what they hold. First with a view of the other format from the start */
        for (k = 0; k < 2; ++k)
        {
            t = texture( f->id, SIDE, 3, 2, 1, 0 ); w = target( t, A->id, 1, 1, 2, 1 );
            if (!k) drop( NULL, NULL, slice_source( t, B->id, 1, 1 ) );
            for (int n = 0; n < 6; ++n) { w2 = target( t, A->id, n % 3, n/3, 2, 1 ); draw( w2, A, SIDE >> n % 3, 0 ); drop( NULL, w2, NULL ); }
            drop( NULL, NULL, slice_source( t, B->id, 1, 1 ) ); draw( w, A, SIDE/2, 1 );
            r = slice_source( t, B->id, 1, 1 );
            read_bits( now, r, B, SIDE/2 ); report( f, A, B, k ? "level, late" : "level, at once", t, SIDE/2 );
            drop( t, w, r );
        }
        /* an upload, then a view of each */
        for (k = 0; k < sizeof(data); ++k) data[k] = (k*k >> 9) ^ (k >> 5) ^ a*31;
        t = texture( f->id, SIDE, 1, 1, 1, 0 );
        ID3D11DeviceContext_UpdateSubresource( now, (ID3D11Resource *)t, 0, NULL, data, SIDE*f->bytes, 0 );
        r = source( t, A->id, 0 ); r2 = source( t, B->id, 0 );
        read_bits( now, r, A, SIDE ); read_bits( now, r2, B, SIDE ); report( f, A, B, "uploaded", t, SIDE );
        drop( t, NULL, r ); drop( NULL, NULL, r2 );
        /* four samples drawn as A, resolved as B. DXMT resolves in the format of the drawing when it can join both. That differs from
         * the format asked for where a number has two bit patterns or none, so keep them apart unless the formats agree. */
        if (!A->norm || !B->norm) continue;
        t = texture( f->id, SIDE, 1, 1, 1, 0 ); many = texture( f->id, SIDE, 1, 1, 4, 0 ); w = target( many, A->id, 0, 0, 1, 4 );
        draw( w, A, SIDE, 0 );
        if (a != b) ID3D11DeviceContext_Flush( now );
        ID3D11DeviceContext_ResolveSubresource( now, (ID3D11Resource *)t, 0, (ID3D11Resource *)many, 0, B->id );
        r = source( t, B->id, 0 ); read_bits( now, r, B, SIDE ); report( f, A, B, "resolved", t, SIDE );
        drop( t, w, r ); drop( many, NULL, NULL );
    }
    printf( "d3d11-typeless-views: %s, %d of %d cases EMPTY, %d WRONG\n", empty + wrong ? "FAILED" : "ok", empty, cases, wrong );
    return empty + wrong != 0;
}
