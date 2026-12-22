#include "world.hpp"
#include <algorithm>

void World::place(Kind kind, V3 position, float yaw, float size, V3 tint) {
    const Model &m = models[kind];
    Mat world = translate(position) * rotateY(yaw) * scale({size,size,size});
    Instance i{kind, world, transform(world, (m.lo+m.hi)*.5f), tint, m.centerDistance*size, {1e9f,1e9f,1e9f}, {-1e9f,-1e9f,-1e9f}};
    bool solid = m.solidHi.y > m.solidLo.y;
    for (int c = 0; solid && c < 8; ++c) {
        V3 p = transform(world, {c&1 ? m.solidHi.x : m.solidLo.x, c&2 ? m.solidHi.y : m.solidLo.y, c&4 ? m.solidHi.z : m.solidLo.z});
        i.lo = {std::min(i.lo.x,p.x), std::min(i.lo.y,p.y), std::min(i.lo.z,p.z)};
        i.hi = {std::max(i.hi.x,p.x), std::max(i.hi.y,p.y), std::max(i.hi.z,p.z)};
    }
    instances.push_back(i);
    if (kind == Lamp) lamps.push_back(transform(world, {.5f,2.5f,0}));
}

void World::build() {
    buildProps();
    Random r;
    for (int z = 0; z < 8; ++z)
        for (int x = 0; x < 8; ++x) place(Ground, {-21.f+6*x, -.015f, -21.f+6*z}, 0);
    for (int i = 0; i < 10; ++i) {
        float t = -18.f + 4*i;
        place(i == 4 ? Gate : Wall, {t,0,-20}, 0);
        place(Wall, {t,0,20}, PI);
        place(Wall, {-20,0,t}, PI/2);
        place(i == 6 ? Gate : Wall, {20,0,t}, -PI/2);
    }
    place(Shack, {13.5f,0,-13}, -.5f);
    place(Shack, {-13.5f,0,12.5f}, 2.5f);
    decoder = {-10.6f,0,-4.6f};
    decoderYaw = 1.15f;
    place(Decoder, decoder, decoderYaw);
    const float lampAngle[] = {.35f, 1.2f, 2.0f, 2.75f, 3.45f, 4.25f, 5.0f, 5.75f};
    for (float a : lampAngle) place(Lamp, {std::cos(a)*10.8f,0,std::sin(a)*10.8f}, -a+PI);

    // Rejection sampling keeps the running lane and existing props clear.
    struct { Kind kind; int count; float inner; } groups[] = {
        {Ruin,14,11}, {Decoder,4,11.5f}, {Chair,7,10}, {Tree,24,10.5f}, {Crate,30,9.8f}, {Barrel,18,9.8f}, {Grave,26,9.8f}};
    for (auto g : groups)
        for (int n = 0, tries = 0; n < g.count && tries < 4000; ++tries) {
            V3 p{r.range(-18.8f,18.8f), 0, r.range(-18.8f,18.8f)};
            float yaw = r.next()*2*PI, size = r.range(.88f,1.14f), shade = r.range(.78f,1.08f);
            float radius = models[g.kind].centerDistance*.62f;
            bool free = length(p) > g.inner;
            for (auto &i : instances)
                if (i.kind != Ground && length(V3{i.center.x-p.x,0,i.center.z-p.z}) < radius + i.radius*.62f) free = false;
            if (length(p - decoder) < 4.4f) free = false; // leave room for the close-up camera
            if (!free) continue;
            place(g.kind, p, yaw, size, {shade,shade*r.range(.95f,1.02f),shade*r.range(.92f,1.05f)});
            ++n;
        }
}

static bool blocked(const std::vector<Instance> &walls, V3 from, V3 to) {
    V3 d = to-from;
    for (auto &w : walls) {
        float a = .002f, b = .998f;
        const float o[] = {from.x,from.y,from.z}, v[] = {d.x,d.y,d.z}, lo[] = {w.lo.x,w.lo.y,w.lo.z}, hi[] = {w.hi.x,w.hi.y,w.hi.z};
        for (int k = 0; k < 3 && a <= b; ++k) {
            float inv = 1 / (std::fabs(v[k]) < 1e-6f ? 1e-6f : v[k]);
            float t0 = (lo[k]-o[k])*inv, t1 = (hi[k]-o[k])*inv;
            a = std::max(a, std::min(t0,t1));
            b = std::min(b, std::max(t0,t1));
        }
        if (a <= b) return true;
    }
    return false;
}

// Top-down irradiance for the ground plane: warm lamps with hard visibility and
// cool sky light with short-range occlusion. Props reuse it at their footprint.
std::vector<uint8_t> World::bake() const {
    const int n = lightSize;
    std::vector<V3> light(n*n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            V3 p{(2*(x+.5f)/n-1)*extent, .03f, (2*(y+.5f)/n-1)*extent};
            std::vector<Instance> near;
            for (auto &i : instances)
                if (i.hi.y > i.lo.y && length(V3{i.center.x-p.x,0,i.center.z-p.z}) < i.radius+9) near.push_back(i);
            float open = 0;
            for (int k = 0; k < 8; ++k) {
                float a = k*2.399963f, h = .35f+.08f*k;
                open += !blocked(near, p, p + V3{std::cos(a)*(1-h*.5f),h,std::sin(a)*(1-h*.5f)}*2.6f);
            }
            V3 sum = V3{.17f,.21f,.30f} * (.25f+.75f*open/8);
            for (V3 lamp : lamps) {
                V3 d = lamp-p;
                float q = dot(d,d);
                if (q > 81 || blocked(near, p, lamp)) continue;
                sum = sum + V3{1,.60f,.27f} * (13.5f*(d.y/std::sqrt(q))/(q+1.2f)*smooth(81,30,q));
            }
            light[y*n+x] = sum;
        }
    std::vector<uint8_t> out(n*n*4, 255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            V3 sum{};
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                    sum = sum + light[std::clamp(y+j,0,n-1)*n + std::clamp(x+i,0,n-1)]*(1/9.f);
            const float c[] = {sum.x,sum.y,sum.z};
            for (int k = 0; k < 3; ++k) out[4*(y*n+x)+k] = uint8_t(255*std::sqrt(clamp(c[k]/4,0,1))+.5f);
        }
    return out;
}
