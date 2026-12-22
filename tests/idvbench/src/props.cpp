#include "world.hpp"

static void doll(Shapes &s, bool hunter) {
    // Oversized head, narrow waist, stick limbs and button eyes.
    const float k = hunter ? 1.36f : 1.f, reach = hunter ? .62f : .43f;
    const V3 coat = hunter ? V3{.30f,.07f,.07f} : V3{.32f,.42f,.55f}, dark{.12f,.10f,.11f};
    const V3 skin = hunter ? V3{.62f,.66f,.60f} : V3{1,.86f,.72f};
    s.begin();
    s.part(Cloth, coat);
    s.bone(0);
    s.tube({0,.62f*k,0}, {0,.86f*k,0}, .235f, .115f, 14);
    s.tube({0,.86f*k,0}, {0,1.10f*k,0}, .115f, .165f, 14);
    s.ball({0,1.09f*k,0}, {.18f,.075f,.13f});
    for (int side = 0; side < 2; ++side) {
        float x = side ? .19f : -.19f;
        s.bone(2+side);
        s.tube({x,1.08f*k,0}, {x*1.25f,(1.08f-reach*.5f)*k,0}, .055f, .048f, 8);
        s.tube({x*1.25f,(1.08f-reach*.5f)*k,0}, {x*1.3f,(1.08f-reach)*k,.03f}, .048f, .062f, 8);
    }
    s.part(Wood, dark);
    for (int side = 0; side < 2; ++side) {
        float x = side ? .10f : -.10f;
        s.bone(4+side);
        s.tube({x,.66f*k,0}, {x,.06f,0}, .068f, .045f, 8);
        s.box({x,.05f,.05f}, {.065f,.05f,.13f});
    }
    s.part(Skin, skin);
    s.bone(1);
    s.ball({0,1.33f*k,0}, {.215f,.225f,.20f}, 24, 16);
    s.ball({0,1.30f*k,.20f}, {.022f,.03f,.03f}, 8, 6);
    for (int side = 0; side < 2; ++side) {
        s.bone(2+side);
        s.ball({(side ? .25f : -.25f),(1.04f-reach)*k,.03f}, {.05f,.06f,.05f}, 10, 8);
    }
    s.part(Metal, dark);
    s.bone(1);
    for (float x : {-.082f, .082f}) s.tube({x,1.345f*k,.155f}, {x*1.06f,1.345f*k,.205f}, .045f, .045f, 14);
    s.part(Cloth, hunter ? dark : V3{.34f,.20f,.11f});
    s.tube({0,1.45f*k,0}, {0,1.47f*k,0}, .34f, .33f, 20);
    s.tube({0,1.47f*k,0}, {0,(hunter ? 1.86f : 1.66f)*k,-.02f}, .20f, hunter ? .06f : .18f, 18);
    if (hunter) {
        s.part(Metal, {.8f,.8f,.85f});
        s.bone(3);
        s.tube({.25f,.62f,.03f}, {.25f,.50f,.85f}, .03f, .003f, 8);
    }
}

static void tree(Shapes &s, Random &r) {
    s.begin();
    s.part(Bark);
    V3 p{};
    float radius = .26f;
    for (int i = 0; i < 6; ++i) {
        V3 q = p + V3{r.range(-.28f,.28f), .78f, r.range(-.28f,.28f)};
        s.tube(p, q, radius, radius*.8f, 9);
        if (i > 1)
            for (int b = 0; b < 3; ++b) {
                float a = r.next()*2*PI, len = r.range(.7f, 1.6f);
                V3 mid = q + V3{std::cos(a)*len*.6f, len*.3f, std::sin(a)*len*.6f};
                V3 tip = mid + V3{std::cos(a+.6f)*len*.6f, len*.45f, std::sin(a+.6f)*len*.6f};
                s.tube(q, mid, radius*.42f, radius*.24f, 6);
                s.tube(mid, tip, radius*.24f, .008f, 5);
                s.tube(mid, mid + V3{std::cos(a-.9f)*.5f, .35f, std::sin(a-.9f)*.5f}, radius*.16f, .006f, 5);
            }
        p = q;
        radius *= .8f;
    }
}

void World::buildProps() {
    Shapes &s = shapes;
    Random r;
    auto store = [&](Kind kind) { models[kind] = s.end(); };

    s.begin(); s.part(Dirt); s.plane({0,0,0}, 3, 8); store(Ground);
    models[Ground].solidHi = models[Ground].solidLo;

    s.begin(); s.part(Brick);
    s.box({0,1.25f,0}, {2,1.25f,.17f});
    for (float x : {-1.86f, 1.86f}) s.box({x,1.4f,0}, {.2f,1.4f,.24f});
    s.part(Roof, {.8f,.8f,.85f}); s.box({0,2.56f,0}, {2.05f,.07f,.25f}); store(Wall);

    s.begin(); s.part(Brick);
    for (int i = 0; i < 8; ++i) {
        float h = .5f + 1.5f*std::fabs(std::sin(i*1.7f + .8f));
        s.box({-1.75f+.5f*i, h*.5f, 0}, {.25f, h*.5f, .16f});
    }
    s.part(Dirt, {.8f,.75f,.7f});
    for (int i = 0; i < 9; ++i) s.box({r.range(-1.8f,1.8f),.07f,r.range(.25f,.7f)}, {.13f,.08f,.09f}, r.next()*3, .2f);
    store(Ruin);

    s.begin(); s.part(Wood); s.box({0,.45f,0}, {.42f,.42f,.42f});
    s.part(Wood, {.55f,.45f,.38f});
    for (float x : {-.4f, .4f}) for (float z : {-.4f, .4f}) s.box({x,.45f,z}, {.06f,.46f,.06f});
    for (float y : {.05f, .85f}) for (float z : {-.4f, .4f}) s.box({0,y,z}, {.44f,.055f,.055f});
    s.part(Metal); s.box({0,.5f,.43f}, {.08f,.07f,.02f}); store(Crate);

    s.begin(); s.part(Wood, {.75f,.6f,.5f});
    s.tube({0,0,0}, {0,.45f,0}, .27f, .34f, 16); s.tube({0,.45f,0}, {0,.9f,0}, .34f, .27f, 16);
    s.part(Metal, {.6f,.5f,.45f});
    for (float y : {.14f, .45f, .74f}) s.tube({0,y,0}, {0,y+.05f,0}, .345f, .345f, 16);
    store(Barrel);

    s.begin(); s.part(Wood, {.6f,.42f,.36f});
    s.box({0,.55f,0}, {.36f,.05f,.34f}); s.box({0,1.15f,-.32f}, {.36f,.58f,.05f});
    for (float x : {-.36f, .36f}) { s.box({x,.8f,0}, {.05f,.04f,.34f}); s.box({x,.4f,.28f}, {.05f,.4f,.05f}); s.box({x,.4f,-.3f}, {.05f,.4f,.05f}); }
    s.part(Cloth, {.55f,.10f,.10f}); s.box({0,.63f,.02f}, {.31f,.05f,.28f}); s.box({0,1.2f,-.26f}, {.28f,.42f,.03f});
    s.part(Metal, {.8f,.65f,.4f}); s.tube({0,0,0}, {0,.5f,0}, .3f, .1f, 12); s.tube({0,1.7f,-.32f}, {0,2.0f,-.32f}, .16f, .01f, 10);
    store(Chair);

    s.begin(); s.part(Metal, {.35f,.36f,.40f});
    s.tube({0,0,0}, {0,.35f,0}, .17f, .09f, 12); s.tube({0,.35f,0}, {0,2.9f,0}, .055f, .045f, 10);
    s.box({.25f,2.86f,0}, {.3f,.03f,.03f}); s.tube({.5f,2.84f,0}, {.5f,2.72f,0}, .17f, .2f, 8); s.tube({.5f,2.36f,0}, {.5f,2.3f,0}, .13f, .1f, 8);
    s.part(Skin, {1,.62f,.26f}, 9); s.tube({.5f,2.72f,0}, {.5f,2.36f,0}, .15f, .11f, 8); store(Lamp);
    models[Lamp].solidHi = models[Lamp].solidLo;

    s.begin(); s.part(Wood, {.7f,.5f,.4f}); s.box({0,.72f,0}, {.62f,.05f,.38f});
    for (float x : {-.54f, .54f}) for (float z : {-.3f, .3f}) s.tube({x,0,z}, {x,.7f,z}, .035f, .05f, 8);
    s.part(Metal, {.5f,.48f,.42f}); s.box({0,.95f,-.06f}, {.42f,.19f,.24f});
    for (int i = 0; i < 24; ++i) s.tube({-.33f+.094f*(i%8), .80f+.03f*(i/8), .30f-.07f*(i/8)}, {-.33f+.094f*(i%8), .84f+.03f*(i/8), .30f-.07f*(i/8)}, .03f, .03f, 8);
    s.tube({.3f,1.14f,-.1f}, {.3f,2.1f,-.1f}, .02f, .012f, 6); s.tube({-.2f,1.14f,-.1f}, {-.2f,1.3f,-.1f}, .11f, .11f, 14);
    s.part(Skin, {1,.78f,.36f}, 5); s.box({0,1.0f,.19f}, {.26f,.07f,.012f}); s.ball({.3f,2.13f,-.1f}, {.05f,.05f,.05f}, 10, 8); store(Decoder);

    tree(s, r); store(Tree);
    models[Tree].solidLo = {-.2f,0,-.2f}; models[Tree].solidHi = {.2f,3,.2f};

    s.begin(); s.part(Brick, {.75f,.78f,.8f});
    s.box({0,.09f,0}, {.36f,.09f,.2f}); s.box({0,.55f,0}, {.27f,.4f,.08f}); s.tube({0,.95f,-.08f}, {0,.95f,.08f}, .27f, .27f, 18);
    store(Grave);

    s.begin(); s.part(Brick);
    s.box({0,1.5f,-2.4f}, {3,1.5f,.15f}); s.box({-3,1.5f,0}, {.15f,1.5f,2.5f}); s.box({3,1.5f,0}, {.15f,1.5f,2.5f});
    s.box({-2,1.5f,2.4f}, {1,1.5f,.15f}); s.box({2,1.5f,2.4f}, {1,1.5f,.15f}); s.box({0,2.7f,2.4f}, {1,.3f,.15f});
    s.part(Roof);
    s.box({0,3.75f,1.35f}, {3.4f,.07f,1.75f}); s.box({0,3.75f,-1.35f}, {3.4f,.07f,1.75f}); s.box({0,4.0f,0}, {3.45f,.12f,.3f});
    s.part(Wood); s.box({-1.35f,1.2f,2.75f}, {.05f,1.2f,.45f}, .5f); s.box({0,3.15f,0}, {3.1f,.1f,.1f});
    store(Shack);

    s.begin(); s.part(Metal, {.32f,.33f,.37f});
    for (int i = 0; i < 14; ++i) s.tube({-1.95f+.3f*i,0,0}, {-1.95f+.3f*i,2.7f+.4f*std::sin(PI*i/13),0}, .025f, .02f, 6);
    for (float y : {.3f, 1.5f, 2.5f}) s.box({0,y,0}, {2,.04f,.03f});
    store(Gate); models[Gate].solidHi = models[Gate].solidLo;

    doll(s, false); store(Survivor);
    doll(s, true); store(Hunter);
}
