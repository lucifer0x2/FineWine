#pragma once
#include <d3d11_1.h>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <utility>

// Records one frame's bindings in the terms used by DXMT's DepthTrace. The host
// replay feeds the file through the real matcher. State is read back from the
// context at every draw, never copied from what the renderer meant to set.
class Trace {
public:
    bool active = false;
    void begin(const char *path);
    void draw(ID3D11DeviceContext *ctx, uint32_t reads);
    void clearDepth(ID3D11DepthStencilView *view, float value);
    void operation(const char *name, ID3D11Resource *dst, ID3D11Resource *src);
    void present(ID3D11Texture2D *back);

private:
    FILE *file = nullptr;
    std::string last;
    unsigned repeat = 0;
    std::map<ID3D11Resource *, int> textures;
    std::map<ID3D11View *, int> views;
    int texture(ID3D11Resource *resource);
    int view(ID3D11View *view) { return views.try_emplace(view, int(views.size())+1).first->second; }
    std::string depth(ID3D11DepthStencilView *view);
    void emit(const std::string &line);
    void flush();
};
