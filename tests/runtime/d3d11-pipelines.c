/* Many distinct Direct3D 11 pipelines, a few new ones at a time, as when a game shows something for the first time.
 *
 *   d3d11-pipelines.exe [name=number]...
 *
 *   count=200   pipelines, 1600 at most           seed=0     another seed, other shaders
 *   step=2      new ones at a time                every=6    frames from one step to the next
 *   before=0    seconds from the first frame to the first new pipeline, like a menu
 *   busy=0      threads that only burn processor time, like the rest of a game
 *   stop=0      after so many pipelines the process ends without cleaning up, like a crash
 *   release=0   1 lets the device go at the end, like a tidy program
 *
 * All shaders are compiled and created first, like a loading screen. Then the program runs at 60 frames a second and draws the
 * new pipelines, which nobody has drawn yet. Kinds: render pipelines with and without a vertex buffer, three blend states, two
 * targets, depth and four samples; geometry, tessellation and compute pipelines.
 * Every pipeline paints a tile of its own. The targets are read back at the end and written to pipelines.raw, so the pictures
 * of two runs can be compared byte for byte.
 * Compiled shaders are kept in pipelines.bin in the current folder, for quick repetitions with the same count and seed.
 *
 * Prints the time to the first frame, the frame times while new pipelines come, and "d3d11-pipelines: ok <count>".
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-pipelines.exe d3d11-pipelines.c -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -luuid -luser32 */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIDE 640
#define TILE 16
#define PER_ROW (SIDE / TILE)
#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf("line %d: %08lx\n", __LINE__, (long)hr_); exit(1); } } while (0)

static const char code[] =
"cbuffer Tile : register(b0) { float4 tile; float4 lights[8]; };\n"
"Texture2D<float4> image : register(t0); SamplerState linearly : register(s0);\n"
"struct V { float4 clip : SV_Position; float2 at : AT; float3 normal : NORMAL; };\n"
"V corner(float2 at) { V v; v.at = at; v.clip = float4(tile.xy + at*tile.zw, .5, 1);\n"
"  v.normal = normalize(float3(at*(SEED%7+1) - .5, 1 + SEED*.01)); return v; }\n"
"V vs_buffer(float2 at : POSITION) { return corner(at); }\n"
"V vs_index(uint i : SV_VertexID) { return corner(float2(i & 1, i >> 1)); }\n"
"float3 shade(V v) {\n"
"  float3 sum = image.SampleLevel(linearly, v.at*(1 + SEED%5), 0).rgb*.2, n = normalize(v.normal);\n"
"  [unroll] for (int i = 0; i < 8; ++i) {\n"
"    float3 l = normalize(lights[i].xyz + float3(SEED%11, i, 3)), h = normalize(l + float3(0, 0, 1));\n"
"    float near = saturate(1 - length(lights[i].xy - v.at)*.3), spec = pow(saturate(dot(n, h)), 4 + SEED%13 + i);\n"
"    sum += (saturate(dot(n, l))*float3(.1, .08, .06) + spec*.1)*near + frac(sin(dot(v.at, float2(12.9, 78.2) + i + SEED))*.7)*.02;\n"
"  }\n"
"  return sum + float3(SEED%3, SEED%4, SEED%5)*.1; }\n"
"float4 ps(V v) : SV_Target { return float4(shade(v), .75); }\n"
"struct P { float2 at : AT; };\n"
"P vs_point(uint i : SV_VertexID) { P p; p.at = float2(i & 1, i >> 1); return p; }\n"
"[maxvertexcount(4)] void gs(point P p[1], inout TriangleStream<V> out_) {\n"
"  for (uint i = 0; i < 4; ++i) out_.Append(corner(p[0].at + float2(i & 1, i >> 1)*(.3 + SEED%5*.1))); }\n"
"struct F { float e[4] : SV_TessFactor; float i[2] : SV_InsideTessFactor; };\n"
"F factors(InputPatch<P, 4> p) { F f; f.e[0] = f.e[1] = f.e[2] = f.e[3] = f.i[0] = f.i[1] = 2 + SEED%3; return f; }\n"
"[domain(\"quad\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")][outputcontrolpoints(4)][patchconstantfunc(\"factors\")]\n"
"P hs(InputPatch<P, 4> p, uint i : SV_OutputControlPointID) { return p[i]; }\n"
"[domain(\"quad\")] V ds(F f, float2 uv : SV_DomainLocation, const OutputPatch<P, 4> p) {\n"
"  return corner(lerp(lerp(p[0].at, p[1].at, uv.x), lerp(p[2].at, p[3].at, uv.x), uv.y)*(.7 + SEED%4*.1)); }\n"
"RWTexture2D<float> grid : register(u0);\n"
"[numthreads(8, 8, 1)] void cs(uint3 id : SV_DispatchThreadID) {\n"
"  V v; v.at = id.xy/16.; v.clip = 0; v.normal = float3(v.at, 1); grid[id.xy + uint2(tile.xy)] = shade(v).x + SEED; }\n";

enum kind { RENDER, GEOMETRY, TESSELLATION, COMPUTE };
struct pipe { enum kind kind; ID3D11DeviceChild *vs, *ps, *gs, *hs, *ds, *cs; int buffer; };

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11InputLayout *layout;
static FILE *store;
static int storing;
static LARGE_INTEGER frequency;

static double now(void) { LARGE_INTEGER t; QueryPerformanceCounter( &t ); return t.QuadPart * 1000. / frequency.QuadPart; }

/* A shader from the file, or compiled and added to it. */
static ID3D11DeviceChild *shader( const char *entry, const char *profile, int seed )
{
    ID3D11DeviceChild *out = NULL;
    ID3DBlob *blob = NULL, *errors = NULL;
    void *data;
    DWORD size;
    if (!storing && fread( &size, 4, 1, store ) == 1)
    {
        data = malloc( size );
        if (fread( data, 1, size, store ) != size) exit( 1 );
    }
    else
    {
        char number[16];
        D3D_SHADER_MACRO macros[] = { { "SEED", number }, { 0 } };
        sprintf( number, "%d", seed );
        if (FAILED(D3DCompile( code, sizeof(code) - 1, "pipelines", macros, NULL, entry, profile, 0, 0, &blob, &errors )))
        {
            printf( "%s: %s\n", entry, errors ? (char *)ID3D10Blob_GetBufferPointer( errors ) : "?" );
            exit( 1 );
        }
        data = ID3D10Blob_GetBufferPointer( blob );
        size = ID3D10Blob_GetBufferSize( blob );
        fwrite( &size, 4, 1, store );
        fwrite( data, 1, size, store );
    }
    switch (profile[0])
    {
    case 'v': CHECK(ID3D11Device_CreateVertexShader( device, data, size, NULL, (ID3D11VertexShader **)&out )); break;
    case 'p': CHECK(ID3D11Device_CreatePixelShader( device, data, size, NULL, (ID3D11PixelShader **)&out )); break;
    case 'g': CHECK(ID3D11Device_CreateGeometryShader( device, data, size, NULL, (ID3D11GeometryShader **)&out )); break;
    case 'h': CHECK(ID3D11Device_CreateHullShader( device, data, size, NULL, (ID3D11HullShader **)&out )); break;
    case 'd': CHECK(ID3D11Device_CreateDomainShader( device, data, size, NULL, (ID3D11DomainShader **)&out )); break;
    case 'c': CHECK(ID3D11Device_CreateComputeShader( device, data, size, NULL, (ID3D11ComputeShader **)&out )); break;
    }
    if (!layout && !strcmp( entry, "vs_buffer" ))
    {
        D3D11_INPUT_ELEMENT_DESC element = { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
        CHECK(ID3D11Device_CreateInputLayout( device, &element, 1, data, size, &layout ));
    }
    if (blob) ID3D10Blob_Release( blob ); else free( data );
    return out;
}

static int option( int argc, char **argv, const char *name, int value )
{
    const size_t length = strlen( name );
    int i;
    for (i = 1; i < argc; ++i) if (!strncmp( argv[i], name, length ) && argv[i][length] == '=') value = atoi( argv[i] + length + 1 );
    return value;
}

static DWORD WINAPI burn( void *arg )
{
    volatile double x = 1;
    for (;;) x = x * 1.0000001 + 1e-9;
    return 0;
}

static int compare( const void *a, const void *b ) { double d = *(double *)a - *(double *)b; return d < 0 ? -1 : d > 0; }

int main( int argc, char **argv )
{
    const int count = option( argc, argv, "count", 200 ), step = option( argc, argv, "step", 2 ), every = option( argc, argv, "every", 6 );
    const int before = option( argc, argv, "before", 0 ) * 60, stop = option( argc, argv, "stop", 0 ), seed = option( argc, argv, "seed", 0 );
    static const float corners[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    struct { float tile[4]; float lights[8][4]; } constants = {0};
    struct pipe *pipes = calloc( count, sizeof(*pipes) );
    double *times, begin, start, last;
    int i, frame, drawn = 0, taken = 0, frames, n = 0, late = 0, long_ones = 0;
    ID3D11Texture2D *color[3], *depth, *back, *plain, *staging;
    ID3D11RenderTargetView *views[3], *back_view;
    ID3D11UnorderedAccessView *writes;
    ID3D11ShaderResourceView *image_view;
    ID3D11DepthStencilView *depth_view;
    ID3D11BlendState *blends[3];
    ID3D11SamplerState *sampler;
    ID3D11Buffer *vertices, *buffer;
    IDXGISwapChain *chain;
    HWND window;
    FILE *raw;

    if (count < 1 || count > PER_ROW * PER_ROW || step < 1 || every < 1) return 2;
    setvbuf( stdout, NULL, _IONBF, 0 );
    QueryPerformanceFrequency( &frequency );
    window = CreateWindowExA( WS_EX_NOACTIVATE, "STATIC", "pipelines", WS_POPUP, 0, 0, 320, 200, NULL, NULL, NULL, NULL );
    {
        DXGI_SWAP_CHAIN_DESC desc = { { 320, 200, { 60, 1 }, DXGI_FORMAT_R8G8B8A8_UNORM }, { 1 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, window, TRUE, DXGI_SWAP_EFFECT_FLIP_DISCARD };
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        begin = now();
        CHECK(D3D11CreateDeviceAndSwapChain( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &desc, &chain, &device, NULL, &context ));
    }
    CHECK(IDXGISwapChain_GetBuffer( chain, 0, &IID_ID3D11Texture2D, (void **)&back ));
    CHECK(ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)back, NULL, &back_view ));
    for (i = 0; i < 3; ++i)
    {
        /* 0: 8 bits with depth, 1: 16-bit floats with four samples, 2: written by compute shaders */
        static const DXGI_FORMAT formats[] = { DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R32_FLOAT };
        D3D11_TEXTURE2D_DESC desc = { SIDE, SIDE, 1, 1, formats[i], { i == 1 ? 4 : 1 }, D3D11_USAGE_DEFAULT,
                                      i == 2 ? D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET : D3D11_BIND_RENDER_TARGET };
        static const float black[4];
        CHECK(ID3D11Device_CreateTexture2D( device, &desc, NULL, &color[i] ));
        CHECK(ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)color[i], NULL, &views[i] ));
        ID3D11DeviceContext_ClearRenderTargetView( context, views[i], black );
        if (i == 2) CHECK(ID3D11Device_CreateUnorderedAccessView( device, (ID3D11Resource *)color[i], NULL, &writes ));
    }
    {
        D3D11_TEXTURE2D_DESC desc = { SIDE, SIDE, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, { 1 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL };
        D3D11_TEXTURE2D_DESC small = { 4, 4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
        D3D11_BUFFER_DESC desc_vertices = { sizeof(corners), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER };
        D3D11_BUFFER_DESC desc_constants = { sizeof(constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
        D3D11_SAMPLER_DESC desc_sampler = { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_WRAP };
        unsigned pixels[16];
        D3D11_SUBRESOURCE_DATA data = { pixels, 16 }, data_vertices = { corners };
        for (i = 0; i < 16; ++i) pixels[i] = 0xff000000u + i * 0x0f0b07u;
        CHECK(ID3D11Device_CreateTexture2D( device, &desc, NULL, &depth ));
        CHECK(ID3D11Device_CreateDepthStencilView( device, (ID3D11Resource *)depth, NULL, &depth_view ));
        ID3D11DeviceContext_ClearDepthStencilView( context, depth_view, D3D11_CLEAR_DEPTH, 1, 0 );
        CHECK(ID3D11Device_CreateTexture2D( device, &small, &data, &plain ));
        CHECK(ID3D11Device_CreateShaderResourceView( device, (ID3D11Resource *)plain, NULL, &image_view ));
        CHECK(ID3D11Device_CreateBuffer( device, &desc_vertices, &data_vertices, &vertices ));
        CHECK(ID3D11Device_CreateBuffer( device, &desc_constants, NULL, &buffer ));
        CHECK(ID3D11Device_CreateSamplerState( device, &desc_sampler, &sampler ));
    }
    for (i = 0; i < 3; ++i)
    {
        D3D11_BLEND_DESC desc = { FALSE, FALSE, { { i > 0, D3D11_BLEND_SRC_ALPHA, i == 1 ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD,
                                                    D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, i == 2 ? 7 : 15 } } };
        CHECK(ID3D11Device_CreateBlendState( device, &desc, &blends[i] ));
    }
    for (i = 0; i < 8; ++i) constants.lights[i][0] = i * .3f, constants.lights[i][1] = 1 - i * .2f, constants.lights[i][2] = i * .1f;

    store = fopen( "pipelines.bin", "rb" );
    if (!store) store = fopen( "pipelines.bin", "wb" ), storing = 1;
    for (i = 0; i < count; ++i)
    {
        struct pipe *p = &pipes[i];
        p->kind = i % 10 < 7 ? RENDER : i % 10 - 6;
        if (p->kind == COMPUTE) { p->cs = shader( "cs", "cs_5_0", seed + i ); continue; }
        p->ps = shader( "ps", "ps_5_0", seed + i );
        p->buffer = p->kind == RENDER && i % 2;
        p->vs = p->kind == RENDER ? shader( p->buffer ? "vs_buffer" : "vs_index", "vs_5_0", (seed + i) / 2 ) : shader( "vs_point", "vs_5_0", 0 );
        if (p->kind == GEOMETRY) p->gs = shader( "gs", "gs_5_0", seed + i );
        if (p->kind == TESSELLATION) p->hs = shader( "hs", "hs_5_0", seed + i ), p->ds = shader( "ds", "ds_5_0", seed + i );
    }
    fclose( store );
    printf( "shaders created after %.0f ms\n", now() - begin );

    for (i = option( argc, argv, "busy", 0 ); i > 0; --i) CloseHandle( CreateThread( NULL, 0, burn, NULL, 0, NULL ) );
    frames = (count + step - 1) / step * every + before + 60;
    times = calloc( frames, sizeof(*times) );
    start = last = now();
    for (frame = 0; frame < frames; ++frame)
    {
        const float grey[4] = { frame % 60 / 60.f, .5f, .5f, 1 };
        const int fresh = frame - before;
        ID3D11DeviceContext_ClearRenderTargetView( context, back_view, grey );
        for (n = 0; fresh > 0 && fresh % every == 0 && n < step && drawn < count; ++n, ++drawn)
        {
            struct pipe *p = &pipes[drawn];
            const int target = p->kind == COMPUTE ? 2 : drawn / 10 % 2;
            const UINT stride = 8, offset = 0;
            const float x = drawn % PER_ROW, y = drawn / PER_ROW;
            D3D11_VIEWPORT viewport = { 0, 0, SIDE, SIDE, 0, 1 };
            constants.tile[0] = target == 2 ? x * TILE : x * 2 / PER_ROW - 1;
            constants.tile[1] = target == 2 ? y * TILE : y * 2 / PER_ROW - 1;
            constants.tile[2] = constants.tile[3] = 2.f / PER_ROW;
            ID3D11DeviceContext_UpdateSubresource( context, (ID3D11Resource *)buffer, 0, NULL, &constants, 0, 0 );
            ID3D11DeviceContext_CSSetShader( context, (ID3D11ComputeShader *)p->cs, NULL, 0 );
            ID3D11DeviceContext_VSSetShader( context, (ID3D11VertexShader *)p->vs, NULL, 0 );
            ID3D11DeviceContext_PSSetShader( context, (ID3D11PixelShader *)p->ps, NULL, 0 );
            ID3D11DeviceContext_GSSetShader( context, (ID3D11GeometryShader *)p->gs, NULL, 0 );
            ID3D11DeviceContext_HSSetShader( context, (ID3D11HullShader *)p->hs, NULL, 0 );
            ID3D11DeviceContext_DSSetShader( context, (ID3D11DomainShader *)p->ds, NULL, 0 );
#define ALL(stage) ID3D11DeviceContext_##stage##SetConstantBuffers( context, 0, 1, &buffer ); \
                   ID3D11DeviceContext_##stage##SetShaderResources( context, 0, 1, &image_view ); \
                   ID3D11DeviceContext_##stage##SetSamplers( context, 0, 1, &sampler );
            if (p->kind == COMPUTE)
            {
                ALL(CS)
                ID3D11DeviceContext_CSSetUnorderedAccessViews( context, 0, 1, &writes, NULL );
                ID3D11DeviceContext_Dispatch( context, TILE / 8, TILE / 8, 1 );
                continue;
            }
            ALL(VS) ALL(PS) ALL(GS) ALL(DS)
            ID3D11DeviceContext_IASetInputLayout( context, p->buffer ? layout : NULL );
            ID3D11DeviceContext_IASetVertexBuffers( context, 0, 1, &vertices, &stride, &offset );
            ID3D11DeviceContext_IASetPrimitiveTopology( context, p->kind == RENDER ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP :
                p->kind == GEOMETRY ? D3D11_PRIMITIVE_TOPOLOGY_POINTLIST : D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST );
            {
                static ID3D11RasterizerState *both_sides;
                D3D11_RASTERIZER_DESC desc = { D3D11_FILL_SOLID, D3D11_CULL_NONE };
                desc.DepthClipEnable = TRUE;
                if (!both_sides) CHECK(ID3D11Device_CreateRasterizerState( device, &desc, &both_sides ));
                ID3D11DeviceContext_RSSetState( context, both_sides );
            }
            ID3D11DeviceContext_RSSetViewports( context, 1, &viewport );
            ID3D11DeviceContext_OMSetBlendState( context, blends[drawn % 3], NULL, ~0u );
            ID3D11DeviceContext_OMSetRenderTargets( context, 1, &views[target], target ? NULL : depth_view );
            ID3D11DeviceContext_Draw( context, p->kind == GEOMETRY ? 1 : 4, 0 );
        }
        CHECK(IDXGISwapChain_Present( chain, 0, 0 ));
        if (!frame) printf( "first frame %.0f ms after the device\n", now() - begin );
        if (stop && drawn >= stop) TerminateProcess( GetCurrentProcess(), 0 );
        times[frame] = now() - last;
        while (now() - last < 1000. / 60) Sleep( now() - last < 13 ? 1 : 0 );
        last = now();
    }
    for (i = before + 1; i < frames; ++i) { times[taken++] = times[i]; late += times[i] > 1000. / 60; long_ones += times[i] > 50; }
    qsort( times, taken, sizeof(*times), compare );
    printf( "%d frames, time in them: median %.2f ms, 99%% %.2f, longest %.2f; %d over 16.7 ms, %d over 50\n", taken, times[taken / 2], times[taken * 99 / 100],
            times[taken - 1], late, long_ones );

    raw = fopen( "pipelines.raw", "wb" );
    for (i = 0; i < 3; ++i)
    {
        D3D11_TEXTURE2D_DESC desc;
        D3D11_MAPPED_SUBRESOURCE map;
        ID3D11Texture2D *from = color[i];
        ID3D11Texture2D_GetDesc( from, &desc );
        if (desc.SampleDesc.Count > 1)
        {
            desc.SampleDesc.Count = 1;
            CHECK(ID3D11Device_CreateTexture2D( device, &desc, NULL, &from ));
            ID3D11DeviceContext_ResolveSubresource( context, (ID3D11Resource *)from, 0, (ID3D11Resource *)color[i], 0, desc.Format );
        }
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        CHECK(ID3D11Device_CreateTexture2D( device, &desc, NULL, &staging ));
        ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)staging, (ID3D11Resource *)from );
        CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map ));
        for (n = 0; n < SIDE; ++n) fwrite( (char *)map.pData + n * map.RowPitch, 1, SIDE * (i == 1 ? 8 : 4), raw );
        ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)staging, 0 );
    }
    fclose( raw );
    printf( "d3d11-pipelines: ok %d after %.1f s\n", drawn, (now() - start) / 1000 );
    if (option( argc, argv, "release", 0 ))
    {
        ID3D11DeviceContext_ClearState( context );
        ID3D11DeviceContext_Release( context );
        n = ID3D11Device_Release( device );
        printf( "released, %d references left\n", n );
    }
    return 0;
}
