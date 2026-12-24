#pragma once
#include "gpu.hpp"
#include "timeline.hpp"

// Match interface with fine text, rings and bars. It is drawn after the composite,
// straight to the back buffer, so upscalers and generated frames have to handle it.
class Hud {
public:
    explicit Hud(Gpu &gpu);
    // What else a program may do with its back buffer once the scene is there, for tests of a renderer that uses it too.
    enum Extra { Nothing, Light, Alpha, Read, Part, Deep, View, Window } extra = Nothing;
    void draw(const Moment &moment);

private:
    enum Text { Goal, Decoding, Names, Status = Names+5, Prompt = Status+5, Digits, TextCount };
    static constexpr int atlasWidth = 1024, row = 40;
    Gpu &gpu;
    Image font, copy, depth;
    int widths[TextCount]{};
    ID3D11Buffer *element, *surface;
    Program panel, text, alpha;
    IDXGISwapChain *second = nullptr;
    ID3D11ShaderResourceView *view = nullptr;
    void byAlpha();
    void more();
    void shape(float x, float y, float hw, float hh, V4 color, V4 shape);
    void write(int line, float x, float y, float scale, V4 color);
    void digits(const char *value, float x, float y, float scale, V4 color);
};
