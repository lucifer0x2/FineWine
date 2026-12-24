#pragma once
#include "clod.hpp"
#include "gpu.hpp"
#include "hud.hpp"
#include "post.hpp"
#include "timer.hpp"
#include "timeline.hpp"
#include "world.hpp"

struct FrameConstants {
    Mat viewProj, shadowProj;
    V4 eye, moon, fog, wind, screen, lens, right, up, forward;
};
struct ObjectConstants {
    Mat world;
    V4 tint, options;
};

// Frame graph: shadow map, forward scene, outlines, sky, SSAO, mist, post, HUD.
class Renderer {
public:
    // Sizes measured in the client. The scene is 1.1 times the back buffer.
    static constexpr UINT shadowSize = 1024;
    UINT sceneWidth, sceneHeight;

    Renderer(Gpu &gpu, bool fullClod);
    void render(const Moment &moment, bool hud, GpuTimer *timer);
    const Image &depth() const { return z; }
    bool figures = true, figureShadows = true; // the second in the benchmark's own shadow map
    int without = -1;                          // a figure that is not there at all
    bool plain = false; // What stands still is drawn without bones in the vertex shader.
    Post post;
    World world;
    Clod clod;
    Hud hud;
    const Moment *interfaceOf = nullptr; // Null: the interface belongs to the frame like everything else.

private:
    struct Surface { Image albedo, normal, surface; };
    Gpu &gpu;
    Image shadow, scene, z, light;
    Surface surfaces[MaterialCount];
    ID3D11Buffer *vertices, *indices, *frameBuffer, *objectBuffer, *boneBuffer;
    Program prop, outline, still, clodProgram, sky, card, propShadow, clodShadow;

    void bindMesh(ID3D11Buffer *vb, ID3D11Buffer *ib, UINT stride);
    void drawModel(const Model &model, const Mat &at, V3 tint, V4 options, bool materials);
    void drawDoll(const Pose &pose, bool hunter, float time, V4 options, bool materials);
    void shadows(const Moment &moment, const FrameConstants &frame);
    void opaque(const Moment &moment, const Mat &viewProj);
    void mist(const Moment &moment);
};
