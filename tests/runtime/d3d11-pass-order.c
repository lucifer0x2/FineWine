/* Direct3D 11 promises that a draw or copy sees everything done before it, and nothing done after. Seven cases that a renderer for tile based GPUs gets
 * wrong when it keeps one Metal render pass open, or moves passes together:
 *
 *   vertex   a pixel shader writes a buffer through a UAV, the next draw reads it in the vertex shader, same render target
 *   pixel    the same, read in the pixel shader at other places than it was written from
 *   merged   the same, with a clear of another target in between that splits the pass
 *   later    a pixel shader reads the buffer, the next pass writes it. The clear of another target lies in between
 *   bound    the same without that clear: only the UAV is new, into a slot that was empty
 *   streamed stream output becomes the vertex buffer of the next draw, with the clear of another target in between
 *   resolve  drawing with four samples, a copy into the later resolve target, then the resolve
 *
 * No window. Prints the number of wrong pixels for each case and "d3d11-pass-order: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-pass-order.exe d3d11-pass-order.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"

#define SIDE 1024

static const char code[] =
"RWStructuredBuffer<uint> into : register(u1); StructuredBuffer<uint> from : register(t0); cbuffer C : register(b0) { uint round; };\n"
"struct V { float4 at : SV_Position; nointerpolation uint good : GOOD; };\n"
"V cover(uint i) { V v; float2 u = float2((i << 1) & 2, i & 2); v.at = float4(u*float2(2, -2) + float2(-1, 1), .5, 1); v.good = 1; return v; }\n"
"V vs(uint i : SV_VertexID) { return cover(i); }\n"
"V vs_read(uint i : SV_VertexID) { V v = cover(i); v.good = from[5000] == 5000 + round && from[900000] == 900000 + round; return v; }\n"
"float4 ps_write(V v) : SV_Target { uint2 p = uint2(v.at.xy); float s = v.at.x; for (int j = 0; j < 200; ++j) s = sin(s + j);\n"
"  into[p.y*1024 + p.x] = p.y*1024 + p.x + round + (s > 5); return 0; }\n"
"float4 ps_read(V v) : SV_Target { uint2 p = 1023 - uint2(v.at.xy); uint k = p.y*1024 + p.x; return from[k] == k + round; }\n"
"float4 ps_slow(V v) : SV_Target { float s = v.at.x; for (int j = 0; j < 200; ++j) s = sin(s + j); return ps_read(v) + (s > 5); }\n"
"float4 ps_good(V v) : SV_Target { return v.good; }\n"
"struct S { float4 at : SV_Position; float good : GOOD; };\n" /* 128 x 128 squares, two triangles each */
"S vs_stream(uint i : SV_VertexID) { uint n = i/6, k = i % 6; float s = i; for (int j = 0; j < 200; ++j) s = sin(s + j);\n"
"  float2 c = float2(n % 128 + (k == 1 || k == 2 || k == 4), n/128 + (k == 2 || k == 4 || k == 5));\n"
"  S o; o.at = float4(c/float2(64, -64) + float2(-1, 1), .5, 1); o.good = float(round) + (s > 5); return o; }\n"
"V vs_streamed(float4 at : POSITION, float good : GOOD) { V v; v.at = at; v.good = good == float(round); return v; }\n";

static ID3D11Device *device;
static ID3D11DeviceContext *context;

static ID3D11Texture2D *texture( int samples, int staging )
{
    D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { samples, 0 }, staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT,
                               staging ? 0 : D3D11_BIND_RENDER_TARGET, staging ? D3D11_CPU_ACCESS_READ : 0, 0 };
    ID3D11Texture2D *t;
    CHECK(ID3D11Device_CreateTexture2D( device, &d, NULL, &t ));
    return t;
}

static ID3D11RenderTargetView *view( ID3D11Texture2D *t )
{
    ID3D11RenderTargetView *v;
    CHECK(ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)t, NULL, &v ));
    return v;
}

enum { VERTICES = 128*128*6, STRIDE = 20 };

static void streamed( ID3D11RenderTargetView *other )
{
    static const D3D11_SO_DECLARATION_ENTRY out[] = { { 0, "SV_Position", 0, 0, 4, 0 }, { 0, "GOOD", 0, 0, 1, 0 } };
    static const D3D11_INPUT_ELEMENT_DESC in[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0 }, { "GOOD", 0, DXGI_FORMAT_R32_FLOAT, 0, 16 } };
    static const float black[4] = { 0 };
    static const UINT stride = STRIDE, start = 0;
    static ID3D11Buffer *buffer, *none;
    static ID3D11VertexShader *vs_stream, *vs_streamed;
    static ID3D11GeometryShader *gs;
    static ID3D11InputLayout *layout;
    static ID3D11RasterizerState *both_sides;
    ID3D11PixelShader *ps;
    if (!buffer)
    {
        const D3D11_BUFFER_DESC d = { VERTICES*STRIDE, D3D11_USAGE_DEFAULT, D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_VERTEX_BUFFER };
        const D3D11_RASTERIZER_DESC sides = { D3D11_FILL_SOLID, D3D11_CULL_NONE, .DepthClipEnable = TRUE };
        ID3DBlob *a = compile_hlsl( code, "vs_stream", "vs_5_0", NULL ), *b = compile_hlsl( code, "vs_streamed", "vs_5_0", NULL );
        CHECK(ID3D11Device_CreateBuffer( device, &d, NULL, &buffer )); CHECK(ID3D11Device_CreateRasterizerState( device, &sides, &both_sides ));
        SHADER_FROM(Vertex, a, &vs_stream); SHADER_FROM(Vertex, b, &vs_streamed);
        CHECK(ID3D11Device_CreateGeometryShaderWithStreamOutput( device, ID3D10Blob_GetBufferPointer( a ), ID3D10Blob_GetBufferSize( a ), out, 2, &stride, 1, D3D11_SO_NO_RASTERIZED_STREAM, NULL, &gs ));
        CHECK(ID3D11Device_CreateInputLayout( device, in, 2, ID3D10Blob_GetBufferPointer( b ), ID3D10Blob_GetBufferSize( b ), &layout ));
    }
    ID3D11DeviceContext_PSGetShader( context, &ps, NULL, NULL );
    ID3D11DeviceContext_VSSetShader( context, vs_stream, NULL, 0 ); ID3D11DeviceContext_GSSetShader( context, gs, NULL, 0 ); ID3D11DeviceContext_PSSetShader( context, NULL, NULL, 0 );
    ID3D11DeviceContext_SOSetTargets( context, 1, &buffer, &start );
    ID3D11DeviceContext_Draw( context, VERTICES, 0 );
    ID3D11DeviceContext_SOSetTargets( context, 1, &none, &start );
    ID3D11DeviceContext_ClearRenderTargetView( context, other, black );
    ID3D11DeviceContext_GSSetShader( context, NULL, NULL, 0 ); ID3D11DeviceContext_VSSetShader( context, vs_streamed, NULL, 0 ); ID3D11DeviceContext_PSSetShader( context, ps, NULL, 0 );
    ID3D11DeviceContext_IASetInputLayout( context, layout ); ID3D11DeviceContext_IASetVertexBuffers( context, 0, 1, &buffer, &stride, &start );
    ID3D11DeviceContext_RSSetState( context, both_sides );
    ID3D11DeviceContext_Draw( context, VERTICES, 0 );
    ID3D11DeviceContext_RSSetState( context, NULL ); ID3D11DeviceContext_IASetInputLayout( context, NULL ); ID3D11DeviceContext_IASetVertexBuffers( context, 0, 1, &none, &start, &start );
    ID3D11PixelShader_Release( ps );
}

int main( void )
{
    static const char *names[] = { "vertex", "pixel", "merged", "later", "bound", "streamed", "resolve" };
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    static const float black[4] = { 0 };
    const D3D11_VIEWPORT port = { 0, 0, SIDE, SIDE, 0, 1 };
    D3D11_BUFFER_DESC big = { SIDE*SIDE*4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
    D3D11_BUFFER_DESC small = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    ID3D11Texture2D *shown, *other, *many, *back;
    ID3D11RenderTargetView *shown_view, *other_view, *many_view;
    ID3D11UnorderedAccessView *into, *nowhere = NULL;
    ID3D11ShaderResourceView *from, *nothing = NULL;
    ID3D11Buffer *buffer, *constants, *next;
    ID3D11VertexShader *vs, *vs_read;
    ID3D11PixelShader *ps_write, *ps_read, *ps_slow, *ps_good;
    ID3D11BlendState *no_colour;
    D3D11_BLEND_DESC blend = { 0 }; /* writes no channel */
    UINT round[4] = { 0 }, x, y;
    int which, k, bad = 0;

    CHECK(D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context ));
    shown_view = view( shown = texture( 1, 0 ) ); other_view = view( other = texture( 1, 0 ) ); many_view = view( many = texture( 4, 0 ) ); back = texture( 1, 1 );
    CHECK(ID3D11Device_CreateBuffer( device, &big, NULL, &buffer )); CHECK(ID3D11Device_CreateBuffer( device, &small, NULL, &constants )); CHECK(ID3D11Device_CreateBuffer( device, &small, NULL, &next ));
    CHECK(ID3D11Device_CreateUnorderedAccessView( device, (ID3D11Resource *)buffer, NULL, &into ));
    CHECK(ID3D11Device_CreateShaderResourceView( device, (ID3D11Resource *)buffer, NULL, &from ));
    SHADER(Vertex, vs, "vs_5_0"); SHADER(Vertex, vs_read, "vs_5_0");
    SHADER(Pixel, ps_write, "ps_5_0"); SHADER(Pixel, ps_read, "ps_5_0"); SHADER(Pixel, ps_slow, "ps_5_0"); SHADER(Pixel, ps_good, "ps_5_0");
    CHECK(ID3D11Device_CreateBlendState( device, &blend, &no_colour ));
    ID3D11DeviceContext_RSSetViewports( context, 1, &port );
    ID3D11DeviceContext_IASetPrimitiveTopology( context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    ID3D11DeviceContext_VSSetConstantBuffers( context, 0, 1, &constants ); ID3D11DeviceContext_PSSetConstantBuffers( context, 0, 1, &constants );

    for (which = 0; which < 7; ++which) for (k = 0; k < 5; ++k)
    {
        D3D11_MAPPED_SUBRESOURCE m;
        int wrong = 0;
        round[0] += 1 << 21;
        ID3D11DeviceContext_UpdateSubresource( context, (ID3D11Resource *)constants, 0, NULL, round, 0, 0 );
        round[0] += 1 << 21;
        ID3D11DeviceContext_UpdateSubresource( context, (ID3D11Resource *)next, 0, NULL, round, 0, 0 );
        ID3D11DeviceContext_VSSetShaderResources( context, 0, 1, &nothing ); ID3D11DeviceContext_PSSetShaderResources( context, 0, 1, &nothing );
        ID3D11DeviceContext_ClearRenderTargetView( context, shown_view, black );
        ID3D11DeviceContext_VSSetShader( context, vs, NULL, 0 );
        if (which == 6)
        {
            ID3D11DeviceContext_ClearRenderTargetView( context, other_view, black );
            ID3D11DeviceContext_OMSetRenderTargets( context, 1, &many_view, NULL );
            ID3D11DeviceContext_PSSetShader( context, ps_good, NULL, 0 );
            ID3D11DeviceContext_Draw( context, 3, 0 );
            ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)shown, (ID3D11Resource *)other );
            ID3D11DeviceContext_ResolveSubresource( context, (ID3D11Resource *)shown, 0, (ID3D11Resource *)many, 0, DXGI_FORMAT_R8G8B8A8_UNORM );
        }
        else if (which == 5)
        {
            ID3D11DeviceContext_OMSetRenderTargets( context, 1, &shown_view, NULL );
            ID3D11DeviceContext_PSSetShader( context, ps_good, NULL, 0 );
            streamed( other_view );
        }
        else
        {
            ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews( context, 1, &shown_view, NULL, 1, 1, &into, NULL );
            ID3D11DeviceContext_PSSetShader( context, ps_write, NULL, 0 );
            ID3D11DeviceContext_Draw( context, 3, 0 );
            ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews( context, 1, &shown_view, NULL, 1, 1, &nowhere, NULL );
            if (which >= 2) ID3D11DeviceContext_ClearRenderTargetView( context, other_view, black );
            if (which) ID3D11DeviceContext_PSSetShaderResources( context, 0, 1, &from ); else ID3D11DeviceContext_VSSetShaderResources( context, 0, 1, &from );
            ID3D11DeviceContext_VSSetShader( context, which ? vs : vs_read, NULL, 0 );
            ID3D11DeviceContext_PSSetShader( context, which >= 3 ? ps_slow : which ? ps_read : ps_good, NULL, 0 );
            ID3D11DeviceContext_Draw( context, 3, 0 );
            if (which >= 3)
            {
                if (which == 3) ID3D11DeviceContext_ClearRenderTargetView( context, other_view, black );
                ID3D11DeviceContext_PSSetShaderResources( context, 0, 1, &nothing );
                ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews( context, 1, &shown_view, NULL, 1, 1, &into, NULL );
                ID3D11DeviceContext_OMSetBlendState( context, no_colour, NULL, ~0u );
                ID3D11DeviceContext_PSSetConstantBuffers( context, 0, 1, &next );
                ID3D11DeviceContext_PSSetShader( context, ps_write, NULL, 0 );
                ID3D11DeviceContext_Draw( context, 3, 0 );
                ID3D11DeviceContext_OMSetRenderTargets( context, 1, &shown_view, NULL );
                ID3D11DeviceContext_OMSetBlendState( context, NULL, NULL, ~0u );
                ID3D11DeviceContext_PSSetConstantBuffers( context, 0, 1, &constants );
            }
        }
        ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)back, (ID3D11Resource *)shown );
        CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m ));
        for (y = 0; y < SIDE; ++y) for (x = 0; x < SIDE; ++x) wrong += ((BYTE *)m.pData)[y*m.RowPitch + x*4] != 255;
        ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)back, 0 );
        printf( "%-8s %d: %d of %d pixels wrong\n", names[which], k, wrong, SIDE*SIDE );
        bad += wrong != 0;
    }
    if (bad) printf( "d3d11-pass-order: FAILED %d of 35\n", bad ); else printf( "d3d11-pass-order: ok\n" );
    return bad != 0;
}
