/* x64 DXMT baseline. Scene.bin contains the same indexed vertices and column-major
 * view, light and camera constants as the Swift reference. */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { HRESULT result = (expr); if (FAILED(result)) { \
    fprintf(stderr, "D3D11 line %d: %#lx\n", __LINE__, result); return 1; } } while (0)

static const char shader[] =
    "cbuffer Scene : register(b0) { float4x4 vp, prev, shadow; float4 eye, light, wind, previousWind, raster; };"
    "struct Out { float4 clip : SV_Position; float4 p : TEXCOORD0; float4 n : TEXCOORD1; };"
    "Out vs(float4 p : POSITION, float4 n : NORMAL, float4 flex : TEXCOORD0) {"
    "  p.xyz+=float3(1,-.13,.35)*dot(flex,wind);"
    "  Out o; o.clip=mul(vp,float4(p.xyz,1)); o.p=p; o.n=n; return o;"
    "}"
    "float4 ps(Out o) : SV_Target {"
    "  float3 n=normalize(o.n.xyz), v=normalize(eye.xyz-o.p.xyz);"
    "  float m=o.p.w, wet=0;"
    "  float grain=frac(sin(dot(floor(o.p.xyz*155),float3(12.98,78.23,37.72)))*4375.8);"
    "  float3 base=float3(.051,.095,.029)*(.63+.57*grain);"
    "  if(m>.5) {"
    "    wet=1-smoothstep(.55,.8,length((o.p.xz-float2(-.35,.28))*float2(1.35,2.1)));"
    "    base=float3(.17,.07,.026)*(1-.56*wet)*(.35+grain+frac(m));"
    "  }"
    "  if(m>1.5) { wet=0; base=lerp(float3(.043,.037,.032),float3(.34,.30,.24),m-2)*(.52+.86*grain); }"
    "  if(m>3.1) base=float3(.28,.128,.046)*(.3+grain);"
    "  float t=frac(m);"
    "  if(m>=4 && dot(n,v)<0) n=-n;"
    "  if(m>=4) base=lerp(float3(.014,.05,.005),float3(.37,.60,.055),t*t);"
    "  if(m>=5) base=lerp(float3(.008,.058,.015),float3(.108,.285,.026),t)*(1+.7*(1-smoothstep(0,.07,abs(o.n.w))));"
    "  if(m>=6) base=lerp(float3(.94,.61,.18),float3(1,.97,.88),saturate(t*2.8));"
    "  if(m>=7) base=lerp(float3(.86,.082,.002),float3(1,.69,.018),t);"
    "  if(m>=8) base=lerp(float3(.22,.022,.43),float3(.81,.36,.98),t);"
    "  if(m>=9) base=lerp(float3(.72,.16,.005),float3(1,.75,.018),t);"
    "  if(m>=10) base=lerp(float3(.015,.065,.018),float3(.12,.34,.04),t);"
    "  if(m>=12) base=lerp(float3(.18,.15,.04),float3(.72,.58,.25),t);"
    "  float sun=saturate(dot(n,light.xyz));"
    "  float spec=pow(saturate(dot(n,normalize(v+light.xyz))),20+50*wet);"
    "  float3 ambient=lerp(float3(.17,.11,.08),float3(.36,.42,.5),saturate(n.y));"
    "  if(m>=4) ambient+=float3(.05,.08,.025)+.42*saturate(dot(-n,light.xyz));"
    "  float3 col=base*(ambient+float3(2.85,2.19,1.26)*sun)+spec*(.025+1.15*wet)*sun;"
    "  col=col*(1.89*col+.47)/(col*(1.84*col+.93)+.48);"
    "  return float4(pow(saturate(col),.454545),1);"
    "}";

static ID3DBlob *compile(const char *entry, const char *profile)
{
    ID3DBlob *code = NULL, *error = NULL;
    HRESULT hr = D3DCompile(shader, sizeof(shader)-1, "terrain", NULL, NULL, entry, profile, 0, 0, &code, &error);
    if (FAILED(hr)) {
        fprintf(stderr, "%s: %s\n", entry, error ? (char *)ID3D10Blob_GetBufferPointer(error) : "compile failed");
        exit(1);
    }
    return code;
}

static double now(void)
{
    LARGE_INTEGER count, freq;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&freq);
    return 1000.0 * count.QuadPart / freq.QuadPart;
}

static int compare(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x>y) - (x<y);
}

enum { width=1920, height=1080, frames=240, warm=24, samples=frames-warm };

static void report(const char *name, double *a)
{
    int stalls=0;
    qsort(a, samples, sizeof(double), compare);
    for (int i=0; i<samples; ++i) stalls += a[i]>33.3;
    printf("%s n=%d median/p99 %.3f/%.3f ms stalls=%d\n", name, samples,
           (a[samples/2-1]+a[samples/2])/2, a[(samples*99+99)/100-1], stalls);
}

int main(void)
{
    setbuf(stdout, NULL);
    FILE *in = fopen("scene.bin","rb");
    UINT h[3], stride=48, offset=0;
    float constants[frames][68];
    if (!in || fread(h,4,3,in)!=3 || !h[0] || h[0]>1000000 || !h[1] || h[1]>6000000 || h[2]!=frames)
        return 1;
    void *vertices = malloc(h[0]*stride), *indices = malloc(h[1]*4);
    if (!vertices || !indices || fread(vertices,stride,h[0],in)!=h[0] || fread(indices,4,h[1],in)!=h[1] ||
        fread(constants,sizeof(constants),1,in)!=1) return 1;
    fclose(in);

    WNDCLASSA cls = {0};
    cls.lpfnWndProc = DefWindowProcA;
    cls.hInstance = GetModuleHandleA(NULL);
    cls.lpszClassName = "TerrainDXMT";
    RegisterClassA(&cls);
    HWND window = CreateWindowA(cls.lpszClassName, "Terrain | D3D11 x64 | 1920 x 1080 | SR off",
                                WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 80, 960, 540, NULL, NULL, cls.hInstance, NULL);
    DXGI_SWAP_CHAIN_DESC sd = {0};
    sd.BufferCount=2;
    sd.BufferDesc.Width=width;
    sd.BufferDesc.Height=height;
    sd.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.SampleDesc.Count=1;
    sd.Windowed=TRUE;
    sd.OutputWindow=window;
    sd.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain *swap;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    CHECK(D3D11CreateDeviceAndSwapChain(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,0,NULL,0,D3D11_SDK_VERSION,
                                       &sd,&swap,&dev,NULL,&ctx));
    IDXGIDevice *dxgi;
    IDXGIAdapter *adapter;
    DXGI_ADAPTER_DESC ad;
    CHECK(ID3D11Device_QueryInterface(dev,&IID_IDXGIDevice,(void **)&dxgi));
    CHECK(IDXGIDevice_GetAdapter(dxgi,&adapter));
    CHECK(IDXGIAdapter_GetDesc(adapter,&ad));
    printf("Adapter: %ls\n", ad.Description);

    ID3D11Texture2D *back, *depth, *copy;
    ID3D11RenderTargetView *rt;
    ID3D11DepthStencilView *ds;
    CHECK(IDXGISwapChain_GetBuffer(swap,0,&IID_ID3D11Texture2D,(void **)&back));
    CHECK(ID3D11Device_CreateRenderTargetView(dev,(ID3D11Resource *)back,NULL,&rt));
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D_GetDesc(back,&td);
    if (td.Width!=width || td.Height!=height) return 1;
    td.BindFlags=0;
    td.MiscFlags=0;
    td.Usage=D3D11_USAGE_STAGING;
    td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    CHECK(ID3D11Device_CreateTexture2D(dev,&td,NULL,&copy));
    td.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    td.Usage=D3D11_USAGE_DEFAULT;
    td.CPUAccessFlags=0;
    td.Format=DXGI_FORMAT_D32_FLOAT;
    CHECK(ID3D11Device_CreateTexture2D(dev,&td,NULL,&depth));
    CHECK(ID3D11Device_CreateDepthStencilView(dev,(ID3D11Resource *)depth,NULL,&ds));

    ID3DBlob *v=compile("vs","vs_4_0"), *p=compile("ps","ps_4_0");
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    D3D11_INPUT_ELEMENT_DESC attrs[] = {
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0}
    };
    CHECK(ID3D11Device_CreateVertexShader(dev,ID3D10Blob_GetBufferPointer(v),ID3D10Blob_GetBufferSize(v),NULL,&vs));
    CHECK(ID3D11Device_CreatePixelShader(dev,ID3D10Blob_GetBufferPointer(p),ID3D10Blob_GetBufferSize(p),NULL,&ps));
    CHECK(ID3D11Device_CreateInputLayout(dev,attrs,3,ID3D10Blob_GetBufferPointer(v),ID3D10Blob_GetBufferSize(v),&layout));
    ID3D11Buffer *vb,*ib,*cb;
    D3D11_BUFFER_DESC bd={h[0]*stride,D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER};
    D3D11_SUBRESOURCE_DATA init={vertices};
    CHECK(ID3D11Device_CreateBuffer(dev,&bd,&init,&vb));
    bd.ByteWidth=h[1]*4;
    bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
    init.pSysMem=indices;
    CHECK(ID3D11Device_CreateBuffer(dev,&bd,&init,&ib));
    bd.ByteWidth=sizeof(constants[0]);
    bd.Usage=D3D11_USAGE_DEFAULT;
    bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    CHECK(ID3D11Device_CreateBuffer(dev,&bd,NULL,&cb));
    D3D11_RASTERIZER_DESC rd={D3D11_FILL_SOLID,D3D11_CULL_NONE};
    rd.DepthClipEnable=TRUE;
    ID3D11RasterizerState *rs;
    CHECK(ID3D11Device_CreateRasterizerState(dev,&rd,&rs));
    D3D11_VIEWPORT vp={0,0,width,height,0,1};
    ID3D11DeviceContext_RSSetState(ctx,rs);
    ID3D11DeviceContext_RSSetViewports(ctx,1,&vp);
    ID3D11DeviceContext_IASetInputLayout(ctx,layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx,0,1,&vb,&stride,&offset);
    ID3D11DeviceContext_IASetIndexBuffer(ctx,ib,DXGI_FORMAT_R32_UINT,0);
    ID3D11DeviceContext_VSSetShader(ctx,vs,NULL,0);
    ID3D11DeviceContext_PSSetShader(ctx,ps,NULL,0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx,0,1,&cb);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx,0,1,&cb);
    ID3D11Query *clock=NULL, *begin=NULL, *end=NULL;
    D3D11_QUERY_DESC q={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    int timing=SUCCEEDED(ID3D11Device_CreateQuery(dev,&q,&clock));
    q.Query=D3D11_QUERY_TIMESTAMP;
    timing=timing && SUCCEEDED(ID3D11Device_CreateQuery(dev,&q,&begin)) &&
           SUCCEEDED(ID3D11Device_CreateQuery(dev,&q,&end));
    const float black[4]={0,0,0,1};
    for (int run=0;run<3;++run) {
        double times[samples], gpu[samples];
        for (int i=0;i<frames;++i) {
            MSG msg;
            while (PeekMessageA(&msg,NULL,0,0,PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
            if (!IsWindow(window)) return 1;
            double start=now();
            if (timing) {
                ID3D11DeviceContext_Begin(ctx,(ID3D11Asynchronous *)clock);
                ID3D11DeviceContext_End(ctx,(ID3D11Asynchronous *)begin);
            }
            ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource *)cb,0,NULL,constants[i],0,0);
            ID3D11DeviceContext_OMSetRenderTargets(ctx,1,&rt,ds);
            ID3D11DeviceContext_ClearRenderTargetView(ctx,rt,black);
            ID3D11DeviceContext_ClearDepthStencilView(ctx,ds,D3D11_CLEAR_DEPTH,1,0);
            ID3D11DeviceContext_DrawIndexed(ctx,h[1],0,0);
            if (timing) {
                ID3D11DeviceContext_End(ctx,(ID3D11Asynchronous *)end);
                ID3D11DeviceContext_End(ctx,(ID3D11Asynchronous *)clock);
            }
            D3D11_MAPPED_SUBRESOURCE map;
            D3D11_BOX box={0,0,0,1,1,1};
            int capture=run==0 && i==15;
            if (capture) ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource *)copy,(ID3D11Resource *)back);
            else ID3D11DeviceContext_CopySubresourceRegion(ctx,(ID3D11Resource *)copy,0,0,0,0,(ID3D11Resource *)back,0,&box);
            CHECK(ID3D11DeviceContext_Map(ctx,(ID3D11Resource *)copy,0,D3D11_MAP_READ,0,&map));
            if (timing) {
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq;
                UINT64 a,b;
                timing=ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)clock,&freq,sizeof(freq),0)==S_OK &&
                       !freq.Disjoint && freq.Frequency &&
                       ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)begin,&a,sizeof(a),0)==S_OK &&
                       ID3D11DeviceContext_GetData(ctx,(ID3D11Asynchronous *)end,&b,sizeof(b),0)==S_OK && b>a;
                if (timing && i>=warm) gpu[i-warm]=1000.0*(b-a)/freq.Frequency;
            }
            if (capture) {
                FILE *out=fopen("guest.rgba","wb");
                if (!out) return 1;
                unsigned soil=0, floor=0;
                for (int y=0;y<height;++y) {
                    unsigned char *row=(unsigned char *)map.pData+y*map.RowPitch;
                    if (fwrite(row,4,width,out)!=width) return 1;
                    for (int x=0;x<width;++x) {
                        soil+=row[4*x]>row[4*x+2]+20;
                        floor+=row[4*x+1]>row[4*x];
                    }
                }
                fclose(out);
                printf("Readback 1920x1080: %u warm, %u cool pixels\n",soil,floor);
                if (soil<100000 || floor<100000) return 1;
            }
            ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource *)copy,0);
            CHECK(IDXGISwapChain_Present(swap,0,0));
            if (i>=warm) times[i-warm]=now()-start;
        }
        report("D3D11 x64 wall",times);
        if (timing) report("D3D11 GPU",gpu);
        else puts("No valid D3D11 timestamps");
    }
    DestroyWindow(window);
    puts("Terrain guest OK");
    return 0;
}
