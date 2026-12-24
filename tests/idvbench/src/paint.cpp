#include "paint.hpp"
#include <algorithm>

namespace {
uint32_t hash(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x*374761393u + y*668265263u + seed*2246822519u;
    h = (h ^ (h >> 13))*1274126177u;
    return h ^ (h >> 16);
}
float cell(int x, int y, int period, uint32_t seed) {
    return float(hash(uint32_t(((x%period)+period)%period), uint32_t(((y%period)+period)%period), seed) & 0xffff)/65535.f;
}
float noise(float u, float v, int px, int py, uint32_t seed) {
    float x = u*px, y = v*py;
    int i = int(std::floor(x)), j = int(std::floor(y));
    float a = x-i, b = y-j;
    a = a*a*(3-2*a), b = b*b*(3-2*b);
    auto at = [&](int s, int t) {
        return float(hash(uint32_t(((s%px)+px)%px), uint32_t(((t%py)+py)%py), seed) & 0xffff)/65535.f;
    };
    return (at(i,j)*(1-a)+at(i+1,j)*a)*(1-b) + (at(i,j+1)*(1-a)+at(i+1,j+1)*a)*b;
}
float fbm(float u, float v, int px, int py, uint32_t seed) {
    float sum = 0, weight = .5f;
    for (int i = 0; i < 4; ++i, px *= 2, py *= 2, weight *= .5f) sum += weight*noise(u, v, px, py, seed+i);
    return sum/.9375f;
}
struct Texel { V3 color; float height, rough, metal; };

Texel sample(Material m, float u, float v) {
    float broad = fbm(u, v, 4, 4, 11+m), fine = fbm(u, v, 24, 24, 40+m);
    // Long overlapping strokes with stepped tone give the brushed look.
    float stroke = noise(u + .02f*broad, v, 9, 70, 70+m);
    float tone = std::floor((.55f*broad+.45f*stroke)*7)/7;
    switch (m) {
    case Dirt: {
        float grass = smooth(.50f, .62f, fbm(u, v, 5, 5, 3)), pebble = smooth(.80f, .90f, noise(u, v, 72, 72, 9));
        V3 c = mix(mix({.17f,.125f,.095f}, {.33f,.25f,.18f}, tone), mix({.10f,.14f,.08f}, {.25f,.30f,.15f}, stroke), grass);
        return {mix(c, {.42f,.39f,.35f}, pebble*.45f), .45f*broad+.35f*fine+.25f*pebble, .92f-.25f*pebble, 0};
    }
    case Brick: {
        float y = v*12; int row = int(std::floor(y));
        float x = u*6 + (row & 1)*.5f; int col = int(std::floor(x));
        float fx = x-col, fy = y-row;
        float edge = std::min(std::min(fx, 1-fx)*2, std::min(fy, 1-fy)) + .05f*(fine-.5f);
        float face = smooth(.05f, .13f, edge), pick = cell(col, row, 12*6, 5);
        V3 brick = mix({.20f,.13f,.12f}, {.42f,.29f,.25f}, .5f*tone+.5f*pick);
        return {mix({.13f,.125f,.13f}, brick*(.86f+.28f*face*fy), face), .7f*face+.2f*fine+.1f*pick, .86f, 0};
    }
    case Wood: {
        float plank = u*5; int id = int(std::floor(plank));
        float gap = smooth(.0f, .045f, std::min(plank-id, 1-(plank-id)));
        float grain = noise(u + .012f*noise(u, v, 4, 6, 8), v, 90, 4, 21+id);
        V3 c = mix({.20f,.125f,.075f}, {.46f,.31f,.19f}, .6f*grain+.4f*cell(id, 0, 5, 3));
        return {c*(.35f+.65f*gap), .75f*gap+.25f*grain, .74f, 0};
    }
    case Metal: {
        float rust = smooth(.52f, .66f, fbm(u, v, 7, 7, 31));
        return {mix(mix({.36f,.37f,.40f}, {.56f,.56f,.58f}, stroke), {.34f,.17f,.08f}, rust), .3f*fine+.3f*rust, .36f+.5f*rust, 1-.85f*rust};
    }
    case Cloth: {
        float weave = .5f+.25f*std::sin(u*512*PI*.5f)+.25f*std::sin(v*512*PI*.5f);
        float seam = smooth(.0f, .02f, std::fabs(u-.5f)) * smooth(.0f, .02f, std::fabs(v-.25f));
        float c = (.62f+.38f*tone)*(.95f+.05f*weave)*(.55f+.45f*seam);
        return {{c,c*.98f,c*.95f}, .08f*weave+.5f*broad+.3f*seam, .93f, 0};
    }
    case Roof: {
        float y = v*10; int row = int(std::floor(y));
        float x = u*8 + (row & 1)*.5f; int col = int(std::floor(x));
        float fx = x-col, fy = y-row, lip = smooth(0, .12f, std::min(fx, 1-fx))*smooth(0, .1f, 1-fy);
        V3 c = mix({.13f,.15f,.20f}, {.30f,.33f,.39f}, .5f*tone+.5f*cell(col, row, 80, 7));
        return {c*(.4f+.6f*lip), .5f*fy+.5f*lip, .66f, 0};
    }
    case Bark: {
        float ridge = std::fabs(noise(u + .05f*broad, v, 18, 5, 61)-.5f)*2;
        return {mix({.10f,.085f,.08f}, {.33f,.28f,.24f}, ridge*.7f+.3f*fine), ridge, .9f, 0};
    }
    default: {
        float c = .88f+.12f*tone, blush = .10f*smooth(.5f, .8f, broad);
        return {{c,c*(.97f-blush),c*(.94f-blush)}, .2f*broad+.1f*fine, .62f, 0};
    }
    }
}
}

Painted paint(Material material) {
    const int n = Painted::size;
    std::vector<Texel> texels(n*n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) texels[y*n+x] = sample(material, (x+.5f)/n, (y+.5f)/n);
    Painted out;
    for (auto map : {&out.albedo, &out.normal, &out.surface}) map->resize(n*n*4, 255);
    auto byte = [](float v) { return uint8_t(255*clamp(v,0,1)+.5f); };
    auto height = [&](int x, int y) { return texels[(y&(n-1))*n + (x&(n-1))].height; };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            auto &t = texels[y*n+x];
            int at = 4*(y*n+x);
            V3 slope = normalize({(height(x-1,y)-height(x+1,y))*3.2f, (height(x,y-1)-height(x,y+1))*3.2f, 1});
            const float color[] = {t.color.x,t.color.y,t.color.z}, normal[] = {slope.x*.5f+.5f,slope.y*.5f+.5f,slope.z*.5f+.5f};
            float around = (height(x-3,y)+height(x+3,y)+height(x,y-3)+height(x,y+3))*.25f;
            const float surface[] = {t.rough, t.metal, 1-clamp((around-t.height)*2,0,.7f)};
            for (int k = 0; k < 3; ++k) {
                out.albedo[at+k] = byte(color[k]);
                out.normal[at+k] = byte(normal[k]);
                out.surface[at+k] = byte(surface[k]);
            }
        }
    return out;
}
