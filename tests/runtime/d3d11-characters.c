/* The scene layer of the Identity V renderer (scripts/identityv/render, SceneLayer.hpp) runs the vertex shader of a character's draw again and keeps the
 * positions. This draws a small scene with all the ways to say which vertices are meant, lets DXMT paint what it recognised into the picture
 * (DXMT_IDV_SCENE_SHOW=mask) and compares each pixel with what was drawn:
 *
 *   offset     32-bit indices that start far from 0, and a negative base vertex
 *   instanced  16-bit indices, a base vertex, and three instances from the second on, moved by data for each instance and by SV_InstanceID
 *   vertices   no index buffer, a first vertex
 *   dynamic    an index buffer that is written anew for each frame, with another range each time. In the last frames the GPU has finished the
 *              scene before the composite, and the game writes other indices into the same memory meanwhile
 *   updated    an index buffer of which the GPU replaces a part while the program runs
 *   behind     partly hidden by scenery
 *   scenery    no bones: not marked
 *   strip      bones, but a triangle strip: left out, not marked
 *   clipped    SV_ClipDistance cuts a part away. Not marked. The variant of the shader once crashed the compiler
 *   counting   the vertex shader counts its vertices through a UAV. Not marked, and the count stays that of the game
 *   blended    drawn with blending, in the same place in depth: nobody can say how much of it is seen. Not marked
 *   masked     writes the depth, but no color. Not marked
 *   unpainted  the same without a pixel shader, while the color target stays bound. Not marked
 *   deep       the same with a pixel shader that writes nothing but the depth. Not marked
 *   stencil    a stencil test may leave out pixels. Not marked
 *   changed    the game writes other indices into the buffer after the draw and before the composite: marked as it was drawn
 *   large      120,000 indices, written anew for each frame, and 48,000 vertices: together a little more than a stage has at first
 *   far        indices above four million with a base vertex that takes them back: marked, without room for the ones before them
 *
 * In every frame a second scene with a depth texture of its own is drawn first, with a figure where the shown one has scenery of the same
 * shape and depth: that must not be marked either.
 *
 * CAN FREEZE THE MAC: the layer that this tests also ran in both freezes (scripts/identityv/README.md, "Locked"). It is locked, and this
 * ends at once unless the caller has set DXMT_IDV_SCENE_UNSAFE as SceneSwitch.hpp says.
 * Needs a runtime built with --scene (scripts/identityv/render/build.sh). Opens a small window that does not take the focus. Prints wrong pixels for each case and
 * "d3d11-characters: ok" or FAILED.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-characters.exe d3d11-characters.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid -luser32 */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"
#include "d3d11-characters.h"

#define FRAMES 60

enum { OFFSET, INSTANCED, VERTICES, DYNAMIC, UPDATED, BEHIND, SCENERY, STRIP, CLIPPED, COUNTING, BLENDED, MASKED, STENCIL, CHANGED, FAR_AWAY, UNPAINTED, DEEP, LARGER, CASES };
static const char *const names[CASES] = { "offset", "instanced", "vertices", "dynamic", "updated", "behind", "scenery", "strip",
                                          "clipped", "counting", "blended", "masked", "stencil", "changed", "far", "unpainted", "deep", "large" };
static const int marked[CASES] = { 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1 };
#define UNSEEN(c) ((c) == MASKED || (c) == UNPAINTED || (c) == DEEP) /* All at one place, where no color and no mark may be. */

/* Whether the pixels of a case have to be marked in a frame, -1 if that is open: while a changed index buffer is on its way to the CPU. */
static int expected( int c, int f )
{
    if (c == UPDATED && f >= 30 && f < 36) return -1;
    if (c == CHANGED && f > 40 && f < 47) return -1;
    return marked[c];
}

static void constants( ID3D11Buffer *b, const void *data ) { ID3D11DeviceContext_UpdateSubresource( context, (ID3D11Resource *)b, 0, NULL, data, 0, 0 ); }

/* Replaces the second half of 48 indices, on the GPU. */
static void second_half( ID3D11Buffer *b, const UINT *indices )
{
    const D3D11_BOX box = { 96, 0, 0, 192, 1, 1 };
    ID3D11DeviceContext_UpdateSubresource( context, (ID3D11Resource *)b, 0, &box, indices + 24, 0, 0 );
}

static void draw_case( int c, int at, struct scene *s )
{
    static const UINT strides[2] = { sizeof(struct vertex), 8 }, offsets[2] = { 0, 0 };
    const float place[4] = { -.96f + at % 4*.48f, .5f - at/4*.45f, (c + 1)*STEP/255.f };
    ID3D11Buffer *const streams[2] = { c == VERTICES || c == COUNTING ? flat_mesh : c == STRIP ? strip_mesh : c == LARGER ? large_mesh : mesh, c == INSTANCED ? instances : still };
    const int near_one = c == INSTANCED || c == SCENERY || c == BEHIND || c == LARGER;
    constants( draw, place );
    ID3D11DeviceContext_VSSetShader( context, c == SCENERY ? vs_plain : c == CLIPPED ? vs_clip : c == COUNTING ? vs_count : vs, NULL, 0 );
    ID3D11DeviceContext_IASetVertexBuffers( context, 0, 2, streams, strides, offsets );
    ID3D11DeviceContext_IASetPrimitiveTopology( context, c == STRIP ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    ID3D11DeviceContext_IASetIndexBuffer( context, c == LARGER ? large_ib : near_one ? near_ib : c == DYNAMIC ? own_ib : c == UPDATED ? half_ib : c == CHANGED ? late_ib : c == FAR_AWAY ? away_ib : far_ib,
                                          near_one ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT, 0 );
    ID3D11DeviceContext_OMSetBlendState( context, c == BLENDED ? blends[0] : c == MASKED ? blends[1] : NULL, NULL, ~0u );
    ID3D11DeviceContext_OMSetDepthStencilState( context, c == STENCIL ? stencil : writes, 0 );
    if (c == COUNTING) ID3D11DeviceContext_OMSetRenderTargetsAndUnorderedAccessViews( context, 1, &s->color_view, s->depth_view, 1, 1, &counter_view, NULL );
    if (c == UNPAINTED || c == DEEP) ID3D11DeviceContext_PSSetShader( context, c == DEEP ? ps_depth : NULL, NULL, 0 );
    switch (c)
    {
    case LARGER: ID3D11DeviceContext_DrawIndexed( context, LARGE, 0, 0 ); break;
    case INSTANCED: ID3D11DeviceContext_DrawIndexedInstanced( context, 48, 3, 0, 100, 1 ); break;
    case VERTICES: case COUNTING: ID3D11DeviceContext_Draw( context, 39, 7 ); break;
    case STRIP: ID3D11DeviceContext_Draw( context, 4, 0 ); break;
    case FAR_AWAY: ID3D11DeviceContext_DrawIndexed( context, 48, 0, 100 - 4200000 ); break;
    case BEHIND: /* scenery of the same shape in front of a part of it */
    {
        const float front[4] = { place[0] + .13f, place[1], (SCENERY + 1)*STEP/255.f, -.1f };
        ID3D11DeviceContext_DrawIndexed( context, 48, 0, 100 );
        constants( draw, front );
        ID3D11DeviceContext_VSSetShader( context, vs_plain, NULL, 0 );
        ID3D11DeviceContext_DrawIndexed( context, 48, 0, 100 );
        break;
    }
    case SCENERY: ID3D11DeviceContext_DrawIndexed( context, 48, 0, 100 ); break;
    case DYNAMIC: case UPDATED: case CHANGED: ID3D11DeviceContext_DrawIndexed( context, 48, 0, 0 ); break;
    default: ID3D11DeviceContext_DrawIndexed( context, 48, 0, -50 );
    }
    if (c == COUNTING) ID3D11DeviceContext_OMSetRenderTargets( context, 1, &s->color_view, s->depth_view );
    if (c == UNPAINTED || c == DEEP) ID3D11DeviceContext_PSSetShader( context, ps, NULL, 0 );
}

static void begin( struct scene *s )
{
    static const float black[4] = { 0 };
    ID3D11ShaderResourceView *none[2] = { 0 };
    ID3D11DeviceContext_PSSetShaderResources( context, 0, 2, none );
    ID3D11DeviceContext_ClearRenderTargetView( context, s->color_view, black );
    ID3D11DeviceContext_ClearDepthStencilView( context, s->depth_view, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0 );
    ID3D11DeviceContext_OMSetRenderTargets( context, 1, &s->color_view, s->depth_view );
    ID3D11DeviceContext_PSSetShader( context, ps, NULL, 0 );
    ID3D11DeviceContext_VSSetConstantBuffers( context, 0, 1, &bones );
    ID3D11DeviceContext_VSSetConstantBuffers( context, 1, 1, &draw ); ID3D11DeviceContext_PSSetConstantBuffers( context, 1, 1, &draw );
}

static void write_indices( ID3D11Buffer *b, UINT first )
{
    D3D11_MAPPED_SUBRESOURCE map;
    CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &map ));
    for (int i = 0; i < 48; i++) ((UINT *)map.pData)[i] = index_of( i, first );
    ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)b, 0 );
}

/* Ends the command buffer and waits for the GPU, so that memory comes back into use. */
static void finish( void )
{
    static const D3D11_QUERY_DESC d = { D3D11_QUERY_EVENT };
    ID3D11Query *q;
    BOOL done = FALSE;
    CHECK(ID3D11Device_CreateQuery( device, &d, &q ));
    ID3D11DeviceContext_End( context, (ID3D11Asynchronous *)q );
    ID3D11DeviceContext_Flush( context );
    while (ID3D11DeviceContext_GetData( context, (ID3D11Asynchronous *)q, &done, sizeof(done), 0 ) != S_OK || !done) Sleep( 1 );
    ID3D11Query_Release( q );
}

/* How often vs_count has run. */
static UINT counted( void )
{
    const D3D11_BUFFER_DESC d = { 39*4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ };
    UINT sum = 0;
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11Resource *from;
    ID3D11Buffer *to;
    CHECK(ID3D11Device_CreateBuffer( device, &d, NULL, &to ));
    ID3D11UnorderedAccessView_GetResource( counter_view, &from );
    ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)to, from );
    CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)to, 0, D3D11_MAP_READ, 0, &map ));
    for (int i = 0; i < 39; i++) sum += ((UINT *)map.pData)[i];
    return sum;
}

int main( int argc, char **argv )
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
    static const D3D11_INPUT_ELEMENT_DESC in[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0 }, { "BLENDINDICES", 0, DXGI_FORMAT_R32_UINT, 0, 12 },
                                                   { "EACH", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 } };
    const WNDCLASSA class = { .lpfnWndProc = DefWindowProcA, .lpszClassName = "characters" };
    DXGI_SWAP_CHAIN_DESC sd = { { SIDE, SIDE, { 0 }, DXGI_FORMAT_R8G8B8A8_UNORM }, { 1, 0 }, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, NULL, TRUE, DXGI_SWAP_EFFECT_FLIP_DISCARD };
    const D3D11_RASTERIZER_DESC sides = { D3D11_FILL_SOLID, D3D11_CULL_NONE, .DepthClipEnable = TRUE };
    const D3D11_VIEWPORT port = { 0, 0, SIDE, SIDE, 0, 1 };
    const char *only = argc > 1 ? argv[1] : NULL; /* the name of the only case to draw beside `offset` */
    struct scene scenes[2];
    ID3D11Texture2D *back, *read[2];
    ID3D11RenderTargetView *back_view;
    ID3D11RasterizerState *both;
    ID3D11InputLayout *layout;
    IDXGISwapChain *swap;
    ID3DBlob *blob;
    D3D11_MAPPED_SUBRESOURCE map[2];
    char path[MAX_PATH], word[32] = "";
    HANDLE file;
    DWORD n;
    UINT count, runs = 0;
    int bad = 0, stray = 0, wrong[CASES] = { 0 }, seen[CASES] = { 0 };

    GetEnvironmentVariableA( "DXMT_IDV_SCENE_UNSAFE", word, sizeof(word) );
    if (strcmp( word, "freezes-the-mac" ))
    {
        printf( "d3d11-characters: locked, it can freeze the whole Mac. See scripts/identityv/README.md, \"Locked\".\n" );
        return 2;
    }

    /* What a launcher sets. DXMT looks when the device is made. */
    GetTempPathA( sizeof(path) - 20, path );
    strcat( path, "characters.txt" );
    file = CreateFileA( path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL );
    WriteFile( file, "shadows = on\n", 13, &n, NULL );
    CloseHandle( file );
    SetEnvironmentVariableA( "IDV_NATIVE_RENDER", "v4" ); SetEnvironmentVariableA( "DXMT_IDV_DEPTH", "flow" );
    SetEnvironmentVariableA( "DXMT_IDV_CONTROL", path ); SetEnvironmentVariableA( "DXMT_IDV_SCENE_OFFER", "31" ); SetEnvironmentVariableA( "DXMT_IDV_SCENE_SHOW", "mask" );
    RegisterClassA( &class );
    sd.OutputWindow = CreateWindowExA( WS_EX_NOACTIVATE, "characters", "characters", WS_POPUP, 100, 100, SIDE, SIDE, NULL, NULL, NULL, NULL );
    ShowWindow( sd.OutputWindow, SW_SHOWNOACTIVATE );
    CHECK(D3D11CreateDeviceAndSwapChain( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &sd, &swap, &device, NULL, &context ));
    for (int i = 0; i < 2; i++) read[i] = texture( DXGI_FORMAT_R8G8B8A8_UNORM, 0, 1 ), targets( &scenes[i] );
    CHECK(IDXGISwapChain_GetBuffer( swap, 0, &IID_ID3D11Texture2D, (void **)&back ));
    CHECK(ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)back, NULL, &back_view ));
    CHECK(ID3D11Device_CreateRasterizerState( device, &sides, &both ));
    blob = compile_hlsl( code, "vs", "vs_5_0", NULL );
    SHADER_FROM(Vertex, blob, &vs);
    CHECK(ID3D11Device_CreateInputLayout( device, in, 3, ID3D10Blob_GetBufferPointer( blob ), ID3D10Blob_GetBufferSize( blob ), &layout ));
    setup();

    for (int f = 0; f < FRAMES; f++)
    {
        /* Four early frames show the second scene, so that its depth texture is known as one of a scene too. */
        struct scene *shown = &scenes[f >= 10 && f < 14], *other = &scenes[!(f >= 10 && f < 14)];
        float bone[8][4] = { { 0 } };
        UINT indices[48];
        MSG m;
        while (PeekMessageA( &m, NULL, 0, 0, PM_REMOVE )) DispatchMessageA( &m );
        for (int i = 0; i < 8; i++) bone[i][1] = .02f*((i*5 + f) % 7);
        constants( bones, bone );
        for (int i = 0; i < 48; i++) indices[i] = index_of( i, 3000 );
        if (f == 30) second_half( half_ib, indices );
        write_indices( own_ib, f % 2 ? 2000 : 3000 );
        CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)large_ib, 0, D3D11_MAP_WRITE_DISCARD, 0, map ));
        for (int i = 0; i < LARGE; i++) ((WORD *)map[0].pData)[i] = i < 48 ? index_of( i, 0 ) : 32 + (i*7 + f) % 47968;
        ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)large_ib, 0 );
        for (int i = 0; i < 48; i++) indices[i] = index_of( i, 2000 );
        if (f == 41) second_half( late_ib, indices );

        ID3D11DeviceContext_RSSetViewports( context, 1, &port ); ID3D11DeviceContext_RSSetState( context, both );
        ID3D11DeviceContext_IASetInputLayout( context, layout );
        /* A figure in the other scene, where this one has scenery of the same shape and depth. Its bones are at rest like those of scenery. */
        begin( other );
        constants( bones, (float[8][4]){ { 0 } } );
        draw_case( OFFSET, SCENERY, other );
        draw_case( OFFSET, SCENERY, other );
        constants( bones, bone );
        begin( shown );
        for (int c = 0; c < CASES; c++) if (!only || c == OFFSET || !strcmp( only, names[c] )) draw_case( c, c == UNPAINTED || c == DEEP ? MASKED : c == LARGER ? UNPAINTED : c, shown ), runs += c == COUNTING ? 39 : 0;
        for (int i = 0; i < 48; i++) indices[i] = 1000000 + i;
        if (f == 40) second_half( late_ib, indices );
        if (f >= 50)
        {
            for (int i = 0; i < 24; i++) write_indices( own_ib, 1000000 ); /* gives the memory of the draw back, for when this command buffer has ended */
            finish();
            for (int i = 0; i < 64; i++) write_indices( own_ib, 1000000 );
        }

        ID3D11DeviceContext_OMSetRenderTargets( context, 1, &back_view, NULL );
        ID3D11DeviceContext_OMSetDepthStencilState( context, off, 0 ); ID3D11DeviceContext_OMSetBlendState( context, NULL, NULL, ~0u );
        ID3D11DeviceContext_PSSetShaderResources( context, 0, 2, shown->from );
        ID3D11DeviceContext_IASetPrimitiveTopology( context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
        ID3D11DeviceContext_VSSetShader( context, vs_full, NULL, 0 ); ID3D11DeviceContext_PSSetShader( context, ps_full, NULL, 0 );
        ID3D11DeviceContext_Draw( context, 3, 0 );
        /* The settings file is read by a thread, and the first frames build pipelines. */
        if (f >= 25)
        {
            ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)read[0], (ID3D11Resource *)shown->color );
            ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)read[1], (ID3D11Resource *)back );
            for (int i = 0; i < 2; i++) CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)read[i], 0, D3D11_MAP_READ, 0, &map[i] ));
            for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++)
            {
                const BYTE *drawn = (BYTE *)map[0].pData + y*map[0].RowPitch + 4*x, *mask = (BYTE *)map[1].pData + y*map[1].RowPitch + 4*x;
                const int c = drawn[0]/STEP - 1;
                if (c < 0) { stray += mask[0] > 127; continue; }
                seen[c]++;
                wrong[c] += expected( c, f ) >= 0 && (mask[0] > 127) != expected( c, f );
            }
            for (int i = 0; i < 2; i++) ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)read[i], 0 );
        }
        CHECK(IDXGISwapChain_Present( swap, 1, 0 ));
        if (f < 25) Sleep( 80 );
    }
    for (int c = 0; c < CASES; c++)
    {
        if (only && c != OFFSET && strcmp( only, names[c] )) continue;
        if (UNSEEN(c)) seen[c] = 1, wrong[c] = stray;
        printf( "%-10s %7d of %7d pixels wrong\n", names[c], wrong[c], seen[c] );
        bad += wrong[c] != 0 || !seen[c];
    }
    count = counted();
    printf( "the shader of `counting` ran %u times, drawn were %u vertices\n", count, runs );
    bad += count != runs || stray;
    DeleteFileA( path );
    printf( "d3d11-characters: %s\n", bad ? "FAILED" : "ok" );
    return bad != 0;
}
