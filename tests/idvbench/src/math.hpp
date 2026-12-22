#pragma once
#include <cmath>

// Right-handed world, +Y up. Matrices are column-major and multiply column vectors.
struct V3 { float x = 0, y = 0, z = 0; };
struct V4 { float x = 0, y = 0, z = 0, w = 0; };
struct Mat { float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; };

constexpr float PI = 3.14159265f;

inline V3 operator+(V3 a, V3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x*s, a.y*s, a.z*s}; }
inline float dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a) { return a * (1 / std::fmax(length(a), 1e-9f)); }
inline V3 mix(V3 a, V3 b, float t) { return a + (b-a)*t; }
inline float clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
inline float smooth(float a, float b, float x) {
    float t = clamp((x-a)/(b-a), 0, 1);
    return t*t*(3-2*t);
}

inline Mat operator*(const Mat &a, const Mat &b) {
    Mat r;
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += a.m[k*4+i] * b.m[c*4+k];
            r.m[c*4+i] = sum;
        }
    return r;
}

inline V3 transform(const Mat &a, V3 p) {
    return {a.m[0]*p.x + a.m[4]*p.y + a.m[8]*p.z + a.m[12],
            a.m[1]*p.x + a.m[5]*p.y + a.m[9]*p.z + a.m[13],
            a.m[2]*p.x + a.m[6]*p.y + a.m[10]*p.z + a.m[14]};
}

inline Mat translate(V3 p) { Mat r; r.m[12] = p.x; r.m[13] = p.y; r.m[14] = p.z; return r; }
inline Mat scale(V3 s) { Mat r; r.m[0] = s.x; r.m[5] = s.y; r.m[10] = s.z; return r; }
inline Mat rotateX(float a) {
    Mat r; float c = std::cos(a), s = std::sin(a);
    r.m[5] = c; r.m[6] = s; r.m[9] = -s; r.m[10] = c; return r;
}
inline Mat rotateY(float a) {
    Mat r; float c = std::cos(a), s = std::sin(a);
    r.m[0] = c; r.m[2] = -s; r.m[8] = s; r.m[10] = c; return r;
}
inline Mat rotateZ(float a) {
    Mat r; float c = std::cos(a), s = std::sin(a);
    r.m[0] = c; r.m[1] = s; r.m[4] = -s; r.m[5] = c; return r;
}

inline Mat lookAt(V3 eye, V3 target) {
    V3 z = normalize(eye - target), x = normalize(cross({0,1,0}, z)), y = cross(z, x);
    Mat r;
    const float v[16] = {x.x,y.x,z.x,0, x.y,y.y,z.y,0, x.z,y.z,z.z,0, -dot(x,eye),-dot(y,eye),-dot(z,eye),1};
    for (int i = 0; i < 16; ++i) r.m[i] = v[i];
    return r;
}

// Forward depth, near 0 and far 1.
inline Mat perspective(float fovY, float aspect, float zn, float zf) {
    Mat r = scale({0,0,0});
    float f = 1 / std::tan(fovY/2);
    r.m[0] = f/aspect; r.m[5] = f; r.m[10] = zf/(zn-zf); r.m[11] = -1; r.m[14] = zn*zf/(zn-zf); r.m[15] = 0;
    return r;
}

inline Mat ortho(float half, float zn, float zf) {
    Mat r = scale({1/half, 1/half, 1/(zn-zf)});
    r.m[14] = zn/(zn-zf);
    return r;
}

// Small deterministic generator, the same constants as the terrain demo.
struct Random {
    unsigned state = 0x5eed;
    float next() {
        state = state*1664525u + 1013904223u;
        return float(state >> 8) / 16777216.f;
    }
    float range(float a, float b) { return a + (b-a)*next(); }
};
