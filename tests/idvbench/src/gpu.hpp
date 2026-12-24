#pragma once
#include <windows.h>
#include <d3d11_1.h>
#include <cstdint>
#include <initializer_list>
#include <string>
#include "trace.hpp"

[[noreturn]] void fail(const char *format, ...);
void checkResult(HRESULT hr, const char *what, int line);
#define CHECK(expr) checkResult((expr), #expr, __LINE__)

struct Image {
    ID3D11Texture2D *tex = nullptr;
    ID3D11RenderTargetView *rtv = nullptr;
    ID3D11ShaderResourceView *srv = nullptr;
    ID3D11DepthStencilView *dsv = nullptr, *readonly = nullptr;
    UINT w = 0, h = 0;
};

struct Program {
    ID3D11VertexShader *vs = nullptr;
    ID3D11PixelShader *ps = nullptr;
    ID3D11InputLayout *layout = nullptr;
    uint32_t reads = 0; // t-registers the pixel shader declares
};

enum class Layout { None, Prop, Clod };
enum class Depth { Off, Write, Read };
enum class Blend { Off, Alpha, Add, Multiply, ByAlpha }; // the last takes the target's alpha for the source
enum class Cull { None, Back, Front };

// Thin D3D11 layer. Objects live until the process ends, so nothing is released.
// All draws go through here so that Trace sees what DXMT's depth matcher sees.
class Gpu {
public:
    HWND window = nullptr;
    IDXGISwapChain *swap = nullptr;
    ID3D11Device *dev = nullptr;
    ID3D11DeviceContext *ctx = nullptr;
    Image back;
    Trace trace;
    D3D_FEATURE_LEVEL level{};
    std::string adapter;
    unsigned draws = 0;
    uint64_t triangles = 0;

    bool readable = false; // The back buffer may be a shader resource.
    void open(HWND hwnd, UINT w, UINT h);

    Image color(UINT w, UINT h, DXGI_FORMAT format);
    Image depth(UINT w, UINT h, DXGI_FORMAT typeless, DXGI_FORMAT dsv, DXGI_FORMAT srv);
    Image texture(UINT w, UINT h, const void *rgba, bool srgb, bool mips);
    ID3D11Buffer *buffer(const void *data, UINT bytes, UINT bind);
    Program program(const char *file, const char *vs, const char *ps, Layout layout);

    void constants(UINT slot, ID3D11Buffer *buffer, const void *data);
    void target(const Image *color, const Image *depth, Depth mode);
    void textures(UINT slot, std::initializer_list<const Image *> images);
    void state(Blend blend, Depth depth, Cull cull, bool bias = false);
    void use(const Program &program);
    void draw(UINT count, UINT first = 0);
    void quad();
    void fullscreen(const Program &program, const Image &dst, std::initializer_list<const Image *> src,
                    Blend blend = Blend::Off);
    void clear(const Image &image, float r, float g, float b, float a);
    void clearDepth(const Image &image);
    void copy(ID3D11Resource *dst, const Image &src);
    HRESULT present(UINT sync);
    void resize(UINT w, UINT h); // the back buffer alone, the scene keeps its size
    void renew();                // another swap chain for the same window
    unsigned long close();       // the swap chain goes; how many references hold the device then

private:
    ID3D11BlendState *blends[5]{};
    ID3D11DepthStencilState *depths[3]{};
    ID3D11RasterizerState *rasters[3][2]{};
    uint32_t reads = 0;
    void createStates();
};
