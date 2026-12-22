#include "options.hpp"
#include "gpu.hpp"
#include "timeline.hpp"
#include <cstdlib>
#include <cstring>

static const char *usage =
    "idvbench.exe [view | bench | capture N] [options]\n"
    "  --pace 60|free   60 fps like the client (default) or uncapped\n"
    "  --clod game|full thinned mesh (default) or every triangle\n"
    "  --size WxH       back buffer, default 1512x949; the scene is 1.1 times that\n"
    "  --runs N         bench repetitions, default 3\n"
    "  --monitor N      0 is the primary display (default), 1 the next one\n"
    "  --no-hud         leave out the interface\n"
    "  --passes         time each pass; this lowers the overall speed\n"
    "  --trace FILE     record the frame graph of one frame\n"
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
    for (; i < argc; ++i) {
        const char *a = argv[i];
        auto is = [&](const char *name) { return !strcmp(a, name); };
        if (is("view")) o.mode = Options::View;
        else if (is("bench")) o.mode = Options::Bench;
        else if (is("capture")) o.mode = Options::Capture, o.frame = atof(next());
        else if (is("--pace")) o.free = choice("free", "60");
        else if (is("--clod")) o.full = choice("full", "game");
        else if (is("--size")) { if (sscanf(next(), "%dx%d", &o.width, &o.height) != 2) fail("%s", usage); }
        else if (is("--runs")) o.runs = atoi(next());
        else if (is("--monitor")) o.monitor = atoi(next());
        else if (is("--no-hud")) o.hud = false;
        else if (is("--passes")) o.passes = true;
        else if (is("--trace")) o.trace = next();
        else fail("%s", usage);
    }
    if (o.width < 320 || o.height < 200 || o.width > 3840 || o.height > 2160 || o.runs < 1 || o.runs > 20 || o.monitor < 0 ||
        !(o.frame >= 0 && o.frame < Timeline::count)) fail("%s", usage);
    return o;
}
