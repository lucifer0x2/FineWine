#include "shapes.hpp"
#include <algorithm>

void Shapes::begin() {
    model = {};
    activeBone = 0;
}

void Shapes::part(Material material, V3 tint, float glow) {
    model.parts.push_back({unsigned(indices.size()), 0, material, tint, glow});
}

uint32_t Shapes::add(V3 p, V3 n, float u, float v) {
    vertices.push_back({p, n, u, v, activeBone});
    model.lo = {std::min(model.lo.x,p.x), std::min(model.lo.y,p.y), std::min(model.lo.z,p.z)};
    model.hi = {std::max(model.hi.x,p.x), std::max(model.hi.y,p.y), std::max(model.hi.z,p.z)};
    return uint32_t(vertices.size()-1);
}

// Counterclockwise from outside. The vertex normals decide the winding.
void Shapes::triangle(uint32_t a, uint32_t b, uint32_t c) {
    auto &A = vertices[a], &B = vertices[b], &C = vertices[c];
    V3 n = cross(B.p-A.p, C.p-A.p);
    if (length(n) < 1e-9f) return;
    if (dot(n, A.n+B.n+C.n) < 0) std::swap(b, c);
    indices.insert(indices.end(), {a, b, c});
    model.parts.back().count += 3;
}

void Shapes::box(V3 center, V3 half, float yaw, float roll) {
    const Mat turn = rotateY(yaw) * rotateZ(roll);
    const V3 axes[] = {{1,0,0}, {0,1,0}, {0,0,1}};
    const float size[] = {half.x, half.y, half.z};
    for (int axis = 0; axis < 3; ++axis)
        for (float sign : {-1.f, 1.f}) {
            int a = axis == 0 ? 2 : 0, b = axis == 1 ? 2 : 1;
            V3 n = transform(turn, axes[axis]*sign);
            uint32_t v[4];
            for (int i = 0; i < 4; ++i) {
                float s = i & 1 ? 1.f : -1.f, t = i & 2 ? 1.f : -1.f;
                V3 p = axes[axis]*(sign*size[axis]) + axes[a]*(s*size[a]) + axes[b]*(t*size[b]);
                v[i] = add(center + transform(turn, p), n, s*size[a]*.5f + center.x*.37f, -t*size[b]*.5f + center.y*.5f);
            }
            triangle(v[0], v[1], v[2]);
            triangle(v[1], v[3], v[2]);
        }
}

void Shapes::tube(V3 a, V3 b, float ra, float rb, int sides) {
    V3 axis = normalize(b-a);
    V3 u = normalize(cross(axis, std::fabs(axis.y) > .9f ? V3{1,0,0} : V3{0,1,0})), w = cross(axis, u);
    float len = length(b-a);
    uint32_t base = uint32_t(vertices.size());
    for (int i = 0; i <= sides; ++i) {
        float t = 2*PI*i/sides;
        V3 d = u*std::cos(t) + w*std::sin(t);
        V3 n = normalize(d + axis*((ra-rb)/std::fmax(len, 1e-3f)));
        float wrap = float(i)/sides*std::fmax(1.f, std::round(4*ra));
        add(a + d*ra, n, wrap, 0);
        add(b + d*rb, n, wrap, len*.5f);
    }
    for (int i = 0; i < sides; ++i) {
        uint32_t k = base + 2*i;
        triangle(k, k+2, k+1);
        triangle(k+1, k+2, k+3);
    }
    for (int end = 0; end < 2; ++end) {
        V3 center = end ? b : a, n = end ? axis : axis*-1;
        float r = end ? rb : ra;
        if (r < .004f) continue;
        uint32_t hub = add(center, n, .5f, .5f);
        for (int i = 0; i <= sides; ++i) {
            float t = 2*PI*i/sides;
            add(center + (u*std::cos(t) + w*std::sin(t))*r, n, .5f+std::cos(t)*r, .5f+std::sin(t)*r);
        }
        for (int i = 0; i < sides; ++i) triangle(hub, hub+1+i, hub+2+i);
    }
}

void Shapes::ball(V3 center, V3 radius, int sides, int rings) {
    uint32_t base = uint32_t(vertices.size());
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= sides; ++i) {
            float t = PI*j/rings, a = 2*PI*i/sides;
            V3 d{std::sin(t)*std::cos(a), std::cos(t), std::sin(t)*std::sin(a)};
            add(center + V3{d.x*radius.x, d.y*radius.y, d.z*radius.z},
                normalize({d.x/radius.x, d.y/radius.y, d.z/radius.z}), float(i)/sides, float(j)/rings*.5f);
        }
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < sides; ++i) {
            uint32_t k = base + j*(sides+1) + i;
            triangle(k, k+1, k+sides+1);
            triangle(k+1, k+sides+2, k+sides+1);
        }
}

void Shapes::plane(V3 center, float half, int cells) {
    uint32_t base = uint32_t(vertices.size());
    for (int z = 0; z <= cells; ++z)
        for (int x = 0; x <= cells; ++x) {
            V3 p = center + V3{half*(2.f*x/cells-1), 0, half*(2.f*z/cells-1)};
            add(p, {0,1,0}, p.x/3, p.z/3);
        }
    for (int z = 0; z < cells; ++z)
        for (int x = 0; x < cells; ++x) {
            uint32_t k = base + z*(cells+1) + x;
            triangle(k, k+cells+1, k+1);
            triangle(k+1, k+cells+1, k+cells+2);
        }
}

Model Shapes::end() {
    model.centerDistance = length(model.hi - model.lo)*.5f;
    model.solidLo = model.lo;
    model.solidHi = model.hi;
    return model;
}
