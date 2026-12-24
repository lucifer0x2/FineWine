#include "renderer.hpp"
#include "paint.hpp"

static constexpr float nearZ = .3f, farZ = 120, fov = 55*PI/180;

Renderer::Renderer(Gpu &g, bool fullClod) :
    sceneWidth(g.back.w*11/10), sceneHeight(g.back.h*11/10), post(g, sceneWidth, sceneHeight), hud(g), gpu(g) {
    clod.load(gpu, "clod.pack", fullClod);
    world.build();
    auto baked = world.bake();
    light = gpu.texture(World::lightSize, World::lightSize, baked.data(), false, false);
    for (int m = 0; m < MaterialCount; ++m) {
        auto p = paint(Material(m));
        surfaces[m] = {gpu.texture(Painted::size, Painted::size, p.albedo.data(), true, true),
                       gpu.texture(Painted::size, Painted::size, p.normal.data(), false, true),
                       gpu.texture(Painted::size, Painted::size, p.surface.data(), false, true)};
    }
    auto &s = world.shapes;
    vertices = gpu.buffer(s.vertices.data(), UINT(s.vertices.size()*sizeof(Vertex)), D3D11_BIND_VERTEX_BUFFER);
    indices = gpu.buffer(s.indices.data(), UINT(s.indices.size()*4), D3D11_BIND_INDEX_BUFFER);
    frameBuffer = gpu.buffer(nullptr, sizeof(FrameConstants), D3D11_BIND_CONSTANT_BUFFER);
    objectBuffer = gpu.buffer(nullptr, sizeof(ObjectConstants), D3D11_BIND_CONSTANT_BUFFER);
    boneBuffer = gpu.buffer(nullptr, sizeof(Mat)*6, D3D11_BIND_CONSTANT_BUFFER);

    shadow = gpu.depth(shadowSize, shadowSize, DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_R16_UNORM);
    scene = gpu.color(sceneWidth, sceneHeight, DXGI_FORMAT_R16G16B16A16_FLOAT);
    z = gpu.depth(sceneWidth, sceneHeight, DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT,
                  DXGI_FORMAT_R24_UNORM_X8_TYPELESS);

    prop = gpu.program("scene.hlsl", "propVS", "propPS", Layout::Prop);
    outline = gpu.program("scene.hlsl", "propVS", "outlinePS", Layout::Prop);
    still = gpu.program("scene.hlsl", "stillVS", "propPS", Layout::Prop);
    propShadow = gpu.program("scene.hlsl", "propVS", nullptr, Layout::Prop);
    clodProgram = gpu.program("scene.hlsl", "clodVS", "clodPS", Layout::Clod);
    clodShadow = gpu.program("scene.hlsl", "clodVS", nullptr, Layout::Clod);
    sky = gpu.program("scene.hlsl", "skyVS", "skyPS", Layout::None);
    card = gpu.program("scene.hlsl", "cardVS", "cardPS", Layout::None);
}

void Renderer::bindMesh(ID3D11Buffer *vb, ID3D11Buffer *ib, UINT stride) {
    UINT offset = 0;
    gpu.ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    gpu.ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);
}

void Renderer::drawModel(const Model &model, const Mat &at, V3 tint, V4 options, bool materials) {
    for (auto &p : model.parts) {
        ObjectConstants object{at, {p.tint.x*tint.x,p.tint.y*tint.y,p.tint.z*tint.z,p.glow}, options};
        gpu.constants(1, objectBuffer, &object);
        auto &s = surfaces[p.material];
        if (materials) gpu.textures(0, {&s.albedo, &s.normal, &s.surface});
        gpu.draw(p.count, p.first);
    }
}

void Renderer::drawDoll(const Pose &pose, bool hunter, float time, V4 options, bool materials) {
    const float k = hunter ? 1.36f : 1, swing = .75f*pose.stride*std::sin(pose.gait);
    const float breath = .012f*std::sin(time*2.1f + pose.position.x), type = .09f*pose.work*std::sin(time*19);
    auto joint = [](V3 pivot, Mat turn) { return translate(pivot)*turn*translate(pivot*-1); };
    const Mat torso = translate({0,.04f*pose.stride*std::fabs(std::sin(pose.gait))+breath,0})*rotateX(.16f*pose.stride);
    const Mat bones[6] = {
        torso,
        torso*joint({0,1.15f*k,0}, rotateY(.10f*std::sin(time*.8f+pose.position.z))*rotateX(.25f*pose.work)),
        torso*joint({-.19f,1.08f*k,0}, rotateX(-swing - 1.25f*pose.work + type)*rotateZ(-.12f)),
        torso*joint({.19f,1.08f*k,0}, rotateX(swing - 1.25f*pose.work - type - (hunter ? .5f : 0))*rotateZ(.12f)),
        joint({-.10f,.66f*k,0}, rotateX(swing)),
        joint({.10f,.66f*k,0}, rotateX(-swing))};
    gpu.constants(2, boneBuffer, bones);
    options.x = 1;
    drawModel(world.models[hunter ? Hunter : Survivor], translate(pose.position)*rotateY(pose.yaw), {1,1,1}, options, materials);
}

void Renderer::shadows(const Moment &moment, const FrameConstants &frame) {
    gpu.target(nullptr, &shadow, Depth::Write);
    gpu.clearDepth(shadow);
    FrameConstants cast = frame;
    cast.viewProj = frame.shadowProj;
    gpu.constants(0, frameBuffer, &cast);
    gpu.state(Blend::Off, Depth::Write, Cull::None, true);
    bindMesh(vertices, indices, sizeof(Vertex));
    gpu.use(propShadow);
    for (auto &i : world.instances) {
        if (i.kind == Ground || length(i.center - moment.target) > 17 + i.radius) continue;
        drawModel(world.models[i.kind], i.world, i.tint, {}, false);
    }
    for (int d = 0; figureShadows && d < 5; ++d) if (d != without) drawDoll(moment.dolls[d], d == 4, moment.time, {}, false);
    bindMesh(clod.vertices, clod.indices, 48);
    gpu.use(clodShadow);
    ObjectConstants object{scale({World::clodScale,World::clodScale,World::clodScale}), {1,1,1,0}, {}};
    gpu.constants(1, objectBuffer, &object);
    for (auto &c : clod.chunks) gpu.draw(c.count, c.first);
}

// Sphere against the clip planes, enough to give a camera-dependent draw count.
static bool visible(const Mat &m, V3 c, float r) {
    for (int k = 0; k < 5; ++k) {
        int axis = k/2;
        float sign = k & 1 ? -1.f : 1.f;
        V4 p{m.m[3]+sign*m.m[axis], m.m[7]+sign*m.m[4+axis], m.m[11]+sign*m.m[8+axis], m.m[15]+sign*m.m[12+axis]};
        if (k == 4) p = {m.m[3]-m.m[2], m.m[7]-m.m[6], m.m[11]-m.m[10], m.m[15]-m.m[14]};
        if (p.x*c.x + p.y*c.y + p.z*c.z + p.w < -r*length(V3{p.x,p.y,p.z})) return false;
    }
    return true;
}

void Renderer::opaque(const Moment &moment, const Mat &viewProj) {
    gpu.target(&scene, &z, Depth::Write);
    gpu.clear(scene, 0, 0, 0, 1);
    gpu.clearDepth(z);
    gpu.textures(3, {&light, &shadow});
    gpu.state(Blend::Off, Depth::Write, Cull::Back);
    gpu.use(prop);
    bindMesh(vertices, indices, sizeof(Vertex));
    for (int d = 0; figures && d < 5; ++d) if (d != without) drawDoll(moment.dolls[d], d == 4, moment.time, {0,0,.9f,0}, true);
    if (plain) gpu.use(still);
    for (auto &i : world.instances)
        if (visible(viewProj, i.center, i.radius)) drawModel(world.models[i.kind], i.world, i.tint, {0,0,.10f,0}, true);

    // Inverted hulls for the characters and interactive props.
    gpu.use(outline);
    gpu.state(Blend::Off, Depth::Write, Cull::Front);
    for (int d = 0; figures && d < 5; ++d) if (d != without) drawDoll(moment.dolls[d], d == 4, moment.time, {0,.0022f,0,0}, false);
    for (auto &i : world.instances)
        if ((i.kind == Decoder || i.kind == Chair || i.kind == Crate || i.kind == Barrel) && visible(viewProj, i.center, i.radius))
            drawModel(world.models[i.kind], i.world, i.tint, {0,.0015f,0,0}, false);

    gpu.use(clodProgram);
    gpu.state(Blend::Off, Depth::Write, Cull::None);
    bindMesh(clod.vertices, clod.indices, 48);
    ObjectConstants object{scale({World::clodScale,World::clodScale,World::clodScale}), {1,1,1,0}, {}};
    gpu.constants(1, objectBuffer, &object);
    for (auto &c : clod.chunks) gpu.draw(c.count, c.first);

    gpu.target(&scene, &z, Depth::Read);
    gpu.state(Blend::Off, Depth::Read, Cull::None);
    gpu.use(sky);
    gpu.ctx->Draw(3, 0);
    gpu.trace.draw(gpu.ctx, 0);
    ++gpu.draws;
}

void Renderer::mist(const Moment &moment) {
    gpu.target(&scene, &z, Depth::Read);
    gpu.use(card);
    gpu.state(Blend::Alpha, Depth::Read, Cull::None);
    Random r;
    for (int i = 0; i < 28; ++i) {
        float a = r.next()*2*PI + moment.time*.02f, d = r.range(5, 18), size = r.range(1.8f, 3.6f);
        ObjectConstants card{translate({std::cos(a)*d, .55f, std::sin(a)*d}), {0,0,0,r.range(.16f,.34f)}, {size*1.6f,size*.42f,0,r.next()*40}};
        gpu.constants(1, objectBuffer, &card);
        gpu.quad();
    }
    gpu.state(Blend::Add, Depth::Read, Cull::None);
    for (int i = 0; i < 24; ++i) { // sparks above the active decoder
        float life = std::fmod(moment.time*r.range(.5f,1.1f) + r.next(), 1.f), a = r.next()*2*PI;
        V3 p = world.decoder + V3{std::cos(a)*.3f*life+.05f, 1.15f+life*.9f, std::sin(a)*.3f*life};
        ObjectConstants spark{translate(p), {1,.58f,.2f,3.5f*(1-life)}, {.012f,.012f,1,0}};
        gpu.constants(1, objectBuffer, &spark);
        gpu.quad();
    }
}

void Renderer::render(const Moment &m, bool showHud, GpuTimer *timer) {
    auto mark = [&](const char *name) { if (timer) timer->mark(name); };
    gpu.draws = 0;
    gpu.triangles = 0;
    const Mat view = lookAt(m.eye, m.target);
    const V3 moonDir = normalize({-.48f,.72f,.50f});
    V3 anchor = m.target;
    const float texel = 28.f/shadowSize; // whole-texel steps stop shadow crawl
    const Mat turn = lookAt(moonDir, {});
    V3 local = transform(turn, anchor);
    local.x = std::round(local.x/texel)*texel, local.y = std::round(local.y/texel)*texel;
    const float gust = m.time*3.8f;
    FrameConstants f{};
    f.viewProj = perspective(fov, float(sceneWidth)/float(sceneHeight), nearZ, farZ)*view;
    f.shadowProj = ortho(14, -30, 30)*translate(local*-1)*turn;
    f.eye = {m.eye.x,m.eye.y,m.eye.z,std::tan(fov/2)};
    f.moon = {moonDir.x,moonDir.y,moonDir.z,.62f};
    f.fog = {.070f,.092f,.112f,.026f};
    f.wind = {std::sin(gust),std::cos(gust),std::sin(gust*2),std::cos(gust*2)};
    f.screen = {float(sceneWidth),float(sceneHeight),1.f/sceneWidth,1.f/sceneHeight};
    f.lens = {nearZ,farZ,m.focus,m.time};
    f.right = {view.m[0],view.m[4],view.m[8],0};
    f.up = {view.m[1],view.m[5],view.m[9],0};
    f.forward = {-view.m[2],-view.m[6],-view.m[10],0};

    shadows(m, f);
    mark("shadow");
    gpu.constants(0, frameBuffer, &f);
    opaque(m, f.viewProj);
    mark("scene");
    post.occlusion(scene, z);
    mark("ssao");
    mist(m);
    mark("mist");
    post.finish(scene, z);
    mark("post");
    if (showHud) hud.draw(interfaceOf ? *interfaceOf : m);
    mark("hud");
}
