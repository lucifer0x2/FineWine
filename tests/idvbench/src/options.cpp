#include "options.hpp"
#include "gpu.hpp"
#include "timeline.hpp"
#include <cstdlib>
#include <cstring>

static const char *usage =
    "idvbench.exe [view | bench | capture N | hold N] [options]\n"
    "  --pace 60|free|display   60 fps like the client (default), uncapped, or 60 held by the display\n"
    "  --clod game|full thinned mesh (default) or every triangle\n"
    "  --size WxH       back buffer, default 1512x949; the scene is 1.1 times that\n"
    "  --runs N         bench repetitions, default 3\n"
    "  --monitor N      0 is the primary display (default), 1 the next one\n"
    "  --no-hud         leave out the interface\n"
    "  --no-figures     leave the five figures out of the picture, their shadows stay\n"
    "  --lead N         capture: show the N frames before it first, as in a running game\n"
    "  --passes         time each pass; this lowers the overall speed\n"
    "  --trace FILE     record the frame graph of one frame\n"
    "  --mouse KIND     bench: a scripted mouse turns the camera behind the first figure, see hand.hpp: raw, poll, other\n"
    "  --interface KIND more of an interface, see hud_extra.cpp: light, alpha, read, part, depth, view, window\n"
    "  --interface-from N only from frame N of the run on\n"
    "  --whole          a window without a frame over the whole display\n"
    "  --trouble        bench: resize, minimise, hide and cover the window on the way\n"
    "hold plays the timeline up to frame N at 60 fps and rests on it, for what the renderer makes of it:\n"
    "  --from N         where it begins, default 120\n"
    "  --last F         show frame F in place of N, also half frames, as the truth between two frames\n"
    "  --hud-at F       the interface of the last frame is that of frame F\n"
    "  --figure-shadows on|off  off leaves the figures out of the shadow map\n"
    "  --props plain|bones  things that stand still get a vertex shader without bones (default bones)\n"
    "  --without N      figure 0 to 4 is not in the scene at all\n"
    "  --place N X Z    figure 0 to 4 stands there instead, more than once for several\n"
    "capture accepts half frames such as 240.5 for interpolation truth.";

Options parseOptions(int argc, char **argv) {
    Options o;
    int i = 1;
    auto next = [&]() -> const char * {
        if (i+1 >= argc) fail("%s", usage);
        return argv[++i];
    };
    auto choice = [&](const char *yes, const char *no) {
        const char *v = next();
        if (strcmp(v, yes) && strcmp(v, no)) fail("%s", usage);
        return !strcmp(v, yes);
    };
    auto one = [&](std::initializer_list<const char *> names) { // its place, from 1
        const char *v = next();
        int k = 0;
        for (auto name : names) if (++k; !strcmp(v, name)) return k;
        fail("%s", usage);
    };
    for (; i < argc; ++i) {
        const char *a = argv[i];
        auto is = [&](const char *name) { return !strcmp(a, name); };
        if (is("view")) o.mode = Options::View;
        else if (is("bench")) o.mode = Options::Bench;
        else if (is("capture")) o.mode = Options::Capture, o.frame = atof(next());
        else if (is("hold")) o.mode = Options::Hold, o.frame = atof(next());
        else if (is("--last")) o.last = atof(next());
        else if (is("--hud-at")) o.hudAt = atof(next());
        else if (is("--from")) o.from = atoi(next());
        else if (is("hand")) o.mode = Options::HandProcess, o.start = atof(next()), o.seconds = atof(next());
        else if (is("--mouse")) o.mouse = one({"raw", "poll", "other"});
        else if (is("--interface")) o.extra = one({"light", "alpha", "read", "part", "depth", "view", "window"});
        else if (is("--interface-from")) o.extraFrom = atoi(next());
        else if (is("--whole")) o.whole = true;
        else if (is("--trouble")) o.trouble = true;
        else if (is("--no-figures")) o.figures = false;
        else if (is("--pace")) o.pace = one({"60", "free", "display"})-1;
        else if (is("--clod")) o.full = choice("full", "game");
        else if (is("--size")) { if (sscanf(next(), "%dx%d", &o.width, &o.height) != 2) fail("%s", usage); }
        else if (is("--runs")) o.runs = atoi(next());
        else if (is("--monitor")) o.monitor = atoi(next());
        else if (is("--no-hud")) o.hud = false;
        else if (is("--lead")) o.lead = atoi(next());
        else if (is("--passes")) o.passes = true;
        else if (is("--trace")) o.trace = next();
        else if (is("--figure-shadows")) o.figureShadows = choice("on", "off");
        else if (is("--props")) o.plain = choice("plain", "bones");
        else if (is("--without")) o.without = atoi(next());
        else if (is("--place")) {
            const int n = atoi(next());
            if (n < 0 || n > 4) fail("%s", usage);
            o.place[n].moved = true, o.place[n].x = float(atof(next())), o.place[n].z = float(atof(next()));
        }
        else fail("%s", usage);
    }
    if (o.width < 320 || o.height < 200 || o.width > 3840 || o.height > 2160 || o.runs < 1 || o.runs > 20 || o.monitor < 0 || o.lead < 0 || o.lead > o.frame ||
        o.without > 4 || o.last >= Timeline::count || o.hudAt >= Timeline::count || o.from < 0 ||
        !(o.frame >= 0 && o.frame < Timeline::count)) fail("%s", usage);
    return o;
}
