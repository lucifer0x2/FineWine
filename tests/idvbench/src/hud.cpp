#include "hud.hpp"
#include <cstdio>
#include <vector>

static const char *const lines[] = {
    "Decoders remaining", "Decoding", "Tailor", "Clockmaker", "Gardener", "Archivist", "The Collector",
    "Running", "Decoding", "Hidden", "Healthy", "Hunting", "Hold to calibrate", "0123456789:%"};

Hud::Hud(Gpu &g) : gpu(g) {
    const int height = row*TextCount;
    static_assert(sizeof lines/sizeof *lines == TextCount);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), atlasWidth, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HFONT face = CreateFontA(-28, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Tahoma");
    if (!bitmap || !face) fail("Cannot rasterize the HUD font");
    SelectObject(dc, bitmap);
    SelectObject(dc, face);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255,255,255));
    for (int i = 0; i < TextCount; ++i) {
        int n = int(strlen(lines[i]));
        if (i == Digits) { // fixed cells
            for (int k = 0; k < n; ++k) TextOutA(dc, k*32+4, i*row+2, lines[i]+k, 1);
            continue;
        }
        SIZE size;
        GetTextExtentPoint32A(dc, lines[i], n, &size);
        widths[i] = size.cx+2;
        TextOutA(dc, 1, i*row+2, lines[i], n);
    }
    GdiFlush();
    font = gpu.texture(atlasWidth, height, bits, false, false);
    DeleteDC(dc);
    DeleteObject(bitmap);
    DeleteObject(face);
    element = gpu.buffer(nullptr, 64, D3D11_BIND_CONSTANT_BUFFER);
    surface = gpu.buffer(nullptr, 16, D3D11_BIND_CONSTANT_BUFFER);
    panel = gpu.program("hud.hlsl", "hudVS", "panelPS", Layout::None);
    text = gpu.program("hud.hlsl", "hudVS", "textPS", Layout::None);
}

void Hud::shape(float x, float y, float hw, float hh, V4 color, V4 shape) {
    const V4 data[4] = {{x,y,hw,hh}, color, {}, shape};
    gpu.use(panel);
    gpu.constants(1, element, data);
    gpu.quad();
}

void Hud::write(int line, float x, float y, float s, V4 color) {
    const float w = float(widths[line]), h = float(row*TextCount);
    const V4 data[4] = {{x+w*s/2, y, w*s/2, row*s/2}, color, {0, line*row/h, w/atlasWidth, (line+1)*row/h}, {}};
    gpu.use(text);
    gpu.constants(1, element, data);
    gpu.quad();
}

void Hud::digits(const char *value, float x, float y, float s, V4 color) {
    const float h = float(row*TextCount);
    for (; *value; ++value, x += 19*s) {
        const char *at = strchr(lines[Digits], *value);
        if (!at) continue;
        float u = float((at-lines[Digits])*32);
        const V4 data[4] = {{x+16*s, y, 16*s, row*s/2}, color, {u/atlasWidth, Digits*row/h, (u+32)/atlasWidth, 1}, {}};
        gpu.use(text);
        gpu.constants(1, element, data);
        gpu.quad();
    }
}

void Hud::draw(const Moment &m) {
    const float w = float(gpu.back.w), h = float(gpu.back.h);
    const V4 ink{.03f,.03f,.05f,.62f}, paper{.93f,.89f,.80f,1}, dim{.72f,.70f,.66f,.9f}, gold{.94f,.72f,.32f,1}, red{.80f,.20f,.18f,1};
    gpu.target(&gpu.back, nullptr, Depth::Off);
    gpu.state(Blend::Alpha, Depth::Off, Cull::None);
    gpu.textures(0, {&font});
    const V4 size{w,h,0,0};
    gpu.constants(2, surface, &size);

    shape(w/2, 34, 178, 22, ink, {0,8,1,0});
    write(Goal, w/2-160, 34, .62f, paper);
    digits("3", w/2+28, 34, .72f, gold);
    char clock[8];
    int seconds = 227 - int(m.time);
    snprintf(clock, sizeof clock, "%d:%02d", seconds/60, seconds%60);
    digits(clock, w/2+92, 34, .66f, paper);

    const float health[] = {1, .5f, 1, .75f, 1};
    for (int i = 0; i < 5; ++i) {
        float y = i < 4 ? 150.f+76*i : 150, x = i < 4 ? 46 : w-46, side = i < 4 ? 1.f : -1.f;
        shape(x+side*88, y, 112, 29, ink, {0,10,1,0});
        shape(x, y, 24, 24, i == 4 ? red : V4{.36f+.08f*i,.45f,.58f-.07f*i,1}, {0,23,1,0});
        shape(x, y, 28, 28, i == 4 ? red : paper, {1,3,health[i],0});
        float left = i < 4 ? x+38 : x-190;
        write(Names+i, left, y-10, .54f, paper);
        write(Status+i, left, y+13, .44f, dim);
    }
    // Circular skill buttons, with cooldowns that keep moving.
    for (int i = 0; i < 4; ++i) {
        float x = w-70-(i%2)*92.f, y = h-76-(i/2)*88.f;
        shape(x, y, 34, 34, ink, {0,33,1,0});
        shape(x, y, 36, 36, gold, {1,4,std::fmod(m.time*.13f+.27f*i, 1.f),0});
        char cooldown[4];
        snprintf(cooldown, sizeof cooldown, "%d", 1+(int(m.time*2)+i*3)%9);
        digits(cooldown, x-13, y, .78f, paper);
    }
    shape(w/2, h-86, 220, 7, gold, {0,6,m.decode,0});
    write(Decoding, w/2-220, h-112, .58f, paper);
    char percent[8];
    snprintf(percent, sizeof percent, "%d%%", int(m.decode*100));
    digits(percent, w/2+166, h-112, .58f, paper);
    write(Prompt, w/2-84, h-54, .52f, dim);
    shape(110, h-110, 74, 74, {.6f,.6f,.66f,.35f}, {1,3,1,0});
    shape(110+22*std::sin(m.time*1.3f), h-126, 28, 28, {.8f,.8f,.84f,.45f}, {0,27,1,0});
    more();
}
