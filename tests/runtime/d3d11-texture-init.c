/* New Direct3D 11 textures hold what they were made with, however many are made before the first draw.
 *
 *   d3d11-texture-init.exe [count]      24000 textures of 4x4 with data, a quarter as many arrays with levels, and render targets without data
 *
 * DXMT collects these uploads and clears in a heap of 1 MB. When it was full, the texture whose turn it was came away empty.
 * Every texture is copied into one large picture, which is read back once. No window.
 * Prints how many are wrong and "d3d11-texture-init: ok".
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-texture-init.exe d3d11-texture-init.c -ld3d11 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf("line %d: %08lx\n", __LINE__, (long)hr_); exit(1); } } while (0)
#define PLACES 256 /* 4x4 places in a row and a column of the large picture */

static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Texture2D *picture, *back;

static ID3D11Texture2D *texture( int side, int levels, int slices, UINT bind, D3D11_USAGE usage, const D3D11_SUBRESOURCE_DATA *data )
{
    D3D11_TEXTURE2D_DESC d = { side, side, levels, slices, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, usage, bind, usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0, 0 };
    ID3D11Texture2D *t;
    CHECK(ID3D11Device_CreateTexture2D( device, &d, data, &t ));
    return t;
}

static UINT value( UINT part ) { return (part + 1)*2654435761u | 0x01010101; } /* no byte is zero */

/* Makes `count` textures in one go, then looks at the 4x4 pixels in the corner of each level and slice. */
static int batch( const char *what, int count, int levels, int slices, int with_data )
{
    const int parts = levels*slices, side = 4 << (levels - 1);
    ID3D11Texture2D **t = calloc( count, sizeof(*t) );
    D3D11_SUBRESOURCE_DATA *data = calloc( parts, sizeof(*data) );
    UINT *pixels = malloc( side*side*4*parts );
    int i, k, wrong = 0, n = 0, total = count*parts;
    for (i = 0; i < count; ++i)
    {
        for (k = 0; k < parts; ++k)
        {
            int j;
            data[k].pSysMem = pixels + k*side*side; data[k].SysMemPitch = side*4;
            for (j = 0; with_data && j < side*side; ++j) pixels[k*side*side + j] = value( i*parts + k );
        }
        t[i] = texture( side, levels, slices, with_data ? D3D11_BIND_SHADER_RESOURCE : D3D11_BIND_RENDER_TARGET, D3D11_USAGE_DEFAULT, with_data ? data : NULL );
    }
    while (n < total)
    {
        const int first = n;
        D3D11_MAPPED_SUBRESOURCE m;
        for (; n < total && n < first + PLACES*PLACES; ++n)
        {
            const D3D11_BOX corner = { 0, 0, 0, 4, 4, 1 };
            ID3D11DeviceContext_CopySubresourceRegion( context, (ID3D11Resource *)picture, 0, (n - first) % PLACES*4, (n - first)/PLACES*4, 0,
                                                       (ID3D11Resource *)t[n/parts], n % parts, &corner );
        }
        ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)back, (ID3D11Resource *)picture );
        CHECK(ID3D11DeviceContext_Map( context, (ID3D11Resource *)back, 0, D3D11_MAP_READ, 0, &m ));
        for (k = first; k < n; ++k)
        {
            int x, y, bad = 0;
            for (y = 0; y < 4; ++y) for (x = 0; x < 4; ++x)
                bad |= *(UINT *)((BYTE *)m.pData + ((k - first)/PLACES*4 + y)*m.RowPitch + ((k - first) % PLACES*4 + x)*4) != (with_data ? value( k ) : 0);
            if (bad && ++wrong <= 3) printf( "%s: texture %d, level %d, slice %d is wrong\n", what, k/parts, k % parts % levels, k % parts/levels );
        }
        ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)back, 0 );
    }
    printf( "%s: %d of %d wrong\n", what, wrong, total );
    for (i = 0; i < count; ++i) ID3D11Texture2D_Release( t[i] );
    free( t ); free( data ); free( pixels );
    return wrong;
}

int main( int argc, char **argv )
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const int count = argc > 1 ? atoi( argv[1] ) : 24000;
    int bad = 0;
    CHECK(D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context ));
    picture = texture( PLACES*4, 1, 1, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, NULL );
    back = texture( PLACES*4, 1, 1, 0, D3D11_USAGE_STAGING, NULL );
    bad += batch( "with data", count, 1, 1, 1 );
    bad += batch( "with data, 4 levels, 6 slices", count/24, 4, 6, 1 );
    bad += batch( "render targets", count/4, 1, 1, 0 );
    if (bad) printf( "d3d11-texture-init: FAILED %d\n", bad ); else printf( "d3d11-texture-init: ok\n" );
    return bad != 0;
}
