/* What d3d11-characters.c draws with: shaders, targets, meshes, index buffers and states. */
#define SIDE 512
#define STEP 12 /* between the colors of two cases */
#define LARGE 120000

static const char code[] =
"cbuffer Bones : register(b0) { float4 bone[8]; }; cbuffer Draw : register(b1) { float4 shift; };\n"
"struct V { float4 at : SV_Position; };\n"
"V vs(float3 p : POSITION, uint b : BLENDINDICES, float2 each : EACH, uint i : SV_InstanceID) {\n"
"  V v; v.at = float4(p.xy + bone[b].xy + shift.xy + each + float2(0, .12*i), p.z, 1); return v; }\n"
"V vs_plain(float3 p : POSITION) { V v; v.at = float4(p.xy + shift.xy, p.z + shift.w, 1); return v; }\n"
"float4 ps(V v) : SV_Target { return shift.z; }\n"
"float ps_depth(V v) : SV_Depth { return v.at.z; }\n"
"struct W { float4 at : SV_Position; float cut : SV_ClipDistance0; };\n"
"W vs_clip(float3 p : POSITION, uint b : BLENDINDICES, float2 each : EACH) { W w; w.at = float4(p.xy + bone[b].xy + shift.xy + each, p.z, 1); w.cut = p.x - .1; return w; }\n"
"#ifdef COUNTS\n"
"RWStructuredBuffer<uint> counter : register(u1);\n" /* one place for each vertex, because Wine's compiler knows no atomic functions */
"V vs_count(float3 p : POSITION, uint b : BLENDINDICES, float2 each : EACH, uint i : SV_VertexID) { V v; counter[i] = counter[i] + 1;\n"
"  v.at = float4(p.xy + bone[b].xy + shift.xy + each, p.z, 1); return v; }\n"
"#endif\n"
"V vs_full(uint i : SV_VertexID) { V v; float2 u = float2((i << 1) & 2, i & 2); v.at = float4(u*float2(2, -2) + float2(-1, 1), 0, 1); return v; }\n"
"Texture2D picture : register(t0); Texture2D depth : register(t1);\n"
"float4 ps_full(V v) : SV_Target { return picture.Load(int3(v.at.xy, 0)) + 1e-9*depth.Load(int3(v.at.xy, 0)).x; }\n";

struct vertex { float p[3]; UINT bone; };
struct scene { ID3D11RenderTargetView *color_view; ID3D11DepthStencilView *depth_view; ID3D11ShaderResourceView *from[2]; ID3D11Texture2D *color; };
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Buffer *mesh, *flat_mesh, *strip_mesh, *instances, *still, *far_ib, *near_ib, *own_ib, *half_ib, *late_ib, *away_ib, *large_mesh, *large_ib, *bones, *draw;
static ID3D11VertexShader *vs, *vs_plain, *vs_full, *vs_clip, *vs_count;
static ID3D11PixelShader *ps, *ps_full, *ps_depth;
static ID3D11BlendState *blends[2];
static ID3D11DepthStencilState *writes, *off, *stencil;
static ID3D11UnorderedAccessView *counter_view;

static ID3D11Buffer *buffer( UINT bytes, UINT bind, const void *data, int dynamic )
{
    const D3D11_BUFFER_DESC d = { bytes, dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT, bind, dynamic ? D3D11_CPU_ACCESS_WRITE : 0,
                                  bind & D3D11_BIND_UNORDERED_ACCESS ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0, 4 };
    const D3D11_SUBRESOURCE_DATA s = { data };
    ID3D11Buffer *b;
    CHECK(ID3D11Device_CreateBuffer( device, &d, data ? &s : NULL, &b ));
    return b;
}

static ID3D11Texture2D *texture( DXGI_FORMAT format, UINT bind, int staging )
{
    const D3D11_TEXTURE2D_DESC d = { SIDE, SIDE, 1, 1, format, { 1, 0 }, staging ? D3D11_USAGE_STAGING : D3D11_USAGE_DEFAULT, bind, staging ? D3D11_CPU_ACCESS_READ : 0 };
    ID3D11Texture2D *t;
    CHECK(ID3D11Device_CreateTexture2D( device, &d, NULL, &t ));
    return t;
}

static void targets( struct scene *s )
{
    const D3D11_DEPTH_STENCIL_VIEW_DESC dd = { DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_DSV_DIMENSION_TEXTURE2D };
    const D3D11_SHADER_RESOURCE_VIEW_DESC rd = { DXGI_FORMAT_R24_UNORM_X8_TYPELESS, D3D11_SRV_DIMENSION_TEXTURE2D, { .Texture2D = { 0, 1 } } };
    ID3D11Texture2D *depth = texture( DXGI_FORMAT_R24G8_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 0 );
    s->color = texture( DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0 );
    CHECK(ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)s->color, NULL, &s->color_view ));
    CHECK(ID3D11Device_CreateDepthStencilView( device, (ID3D11Resource *)depth, &dd, &s->depth_view ));
    CHECK(ID3D11Device_CreateShaderResourceView( device, (ID3D11Resource *)s->color, NULL, &s->from[0] ));
    CHECK(ID3D11Device_CreateShaderResourceView( device, (ID3D11Resource *)depth, &rd, &s->from[1] ));
}

/* A row of eight squares, 32 vertices. The index of each vertex counts from `first`. */
static void squares( struct vertex *v )
{
    for (int i = 0; i < 32; i++) v[i] = (struct vertex){ { i/4*.05f + (i % 4 & 1)*.04f, (i % 4 >> 1)*.1f, .5f }, i/4 };
}
static UINT index_of( int i, UINT first ) { static const UINT quad[6] = { 0, 1, 2, 2, 1, 3 }; return first + i/6*4 + quad[i % 6]; }

static void setup( void )
{
    static struct vertex many[48000], vertices[4096], flat[48], strip[4] = { { { 0, 0, .5f } }, { { .3f, 0, .5f } }, { { 0, .1f, .5f } }, { { .3f, .1f, .5f } } };
    static const float each[5][2] = { { 9, 9 }, { 0, 0 }, { .01f, 0 }, { .02f, 0 }, { 9, 9 } }, zero[2] = { 0 };
    const D3D11_DEPTH_STENCIL_DESC on = { TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL }, no = { 0 };
    const D3D11_DEPTH_STENCILOP_DESC equal = { D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_EQUAL };
    const D3D11_DEPTH_STENCIL_DESC tests = { TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL, TRUE, 255, 255, equal, equal };
    const D3D11_BLEND_DESC mixes = { FALSE, FALSE, { { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, 15 } } }, hides = { 0 };
    const D3D_SHADER_MACRO counts[] = { { "COUNTS", "1" }, { 0 } };
    static const UINT nothing[39] = { 0 };
    UINT far_indices[48], half[48], late[48], away[48];
    WORD near_indices[48];

    CHECK(ID3D11Device_CreateDepthStencilState( device, &on, &writes )); CHECK(ID3D11Device_CreateDepthStencilState( device, &no, &off ));
    CHECK(ID3D11Device_CreateDepthStencilState( device, &tests, &stencil ));
    CHECK(ID3D11Device_CreateBlendState( device, &mixes, &blends[0] )); CHECK(ID3D11Device_CreateBlendState( device, &hides, &blends[1] ));
    SHADER(Vertex, vs_plain, "vs_5_0"); SHADER(Vertex, vs_full, "vs_5_0"); SHADER(Vertex, vs_clip, "vs_5_0"); SHADER(Pixel, ps, "ps_5_0"); SHADER(Pixel, ps_full, "ps_5_0"); SHADER(Pixel, ps_depth, "ps_5_0");
    SHADER_WITH(Vertex, "vs_count", "vs_5_0", counts, &vs_count);

    /* The squares lie at vertex 100, 2000 and 3000. Everything else is far outside the picture. */
    for (int i = 0; i < 4096; i++) vertices[i] = (struct vertex){ { 50, 50, .5f }, 0 };
    squares( vertices + 100 ); squares( vertices + 2000 ); squares( vertices + 3000 );
    for (int i = 0; i < 48; i++)
    {
        far_indices[i] = index_of( i, 2050 ), near_indices[i] = index_of( i, 0 ), half[i] = index_of( i < 24 ? i : 0, 3000 ); /* the second half is empty */
        late[i] = index_of( i, 2000 ), away[i] = index_of( i, 4200000 );
        flat[i] = vertices[index_of( i, 100 )];
    }
    mesh = buffer( sizeof(vertices), D3D11_BIND_VERTEX_BUFFER, vertices, 0 );
    for (int i = 0; i < 48000; i++) many[i] = vertices[0];
    squares( many );
    large_mesh = buffer( sizeof(many), D3D11_BIND_VERTEX_BUFFER, many, 0 ); large_ib = buffer( LARGE*sizeof(WORD), D3D11_BIND_INDEX_BUFFER, NULL, 1 );
    memmove( flat + 7, flat, sizeof(*flat)*41 );
    flat_mesh = buffer( sizeof(flat), D3D11_BIND_VERTEX_BUFFER, flat, 0 );
    strip_mesh = buffer( sizeof(strip), D3D11_BIND_VERTEX_BUFFER, strip, 0 );
    instances = buffer( sizeof(each), D3D11_BIND_VERTEX_BUFFER, each, 0 ); still = buffer( sizeof(zero), D3D11_BIND_VERTEX_BUFFER, zero, 0 );
    far_ib = buffer( sizeof(far_indices), D3D11_BIND_INDEX_BUFFER, far_indices, 0 ); near_ib = buffer( sizeof(near_indices), D3D11_BIND_INDEX_BUFFER, near_indices, 0 );
    half_ib = buffer( sizeof(half), D3D11_BIND_INDEX_BUFFER, half, 0 ); late_ib = buffer( sizeof(late), D3D11_BIND_INDEX_BUFFER, late, 0 );
    away_ib = buffer( sizeof(away), D3D11_BIND_INDEX_BUFFER, away, 0 ); own_ib = buffer( 4096, D3D11_BIND_INDEX_BUFFER, NULL, 1 );
    bones = buffer( 128, D3D11_BIND_CONSTANT_BUFFER, NULL, 0 ); draw = buffer( 16, D3D11_BIND_CONSTANT_BUFFER, NULL, 0 );
    CHECK(ID3D11Device_CreateUnorderedAccessView( device, (ID3D11Resource *)buffer( sizeof(nothing), D3D11_BIND_UNORDERED_ACCESS, nothing, 0 ), NULL, &counter_view ));
}
