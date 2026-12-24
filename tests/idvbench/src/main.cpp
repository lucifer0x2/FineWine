#include "options.hpp"
#include "pacer.hpp"
#include "renderer.hpp"
#include "report.hpp"
#include "viewer.hpp"
#include <cstdio>

struct App {
    Options options;
    Viewer viewer;
    Gpu gpu;
    Renderer *renderer = nullptr;

    Moment at(double frame) {
        auto m = Timeline::at(frame, renderer->world.decoder, renderer->world.decoderYaw);
        for (int i = 0; i < 5; ++i) if (auto &p = options.place[i]; p.moved) m.dolls[i].position = {p.x, 0, p.z};
        return m;
    }
    void extra(int frame) { renderer->hud.extra = Hud::Extra(frame >= options.extraFrom ? options.extra : 0); }
    void alive() { if (!viewer.pump()) fail("The window closed before the run finished"); }

    // Visit every shot so that pipelines and textures exist before timing. The
    // frame before a trace must have been presented, as in a running client.
    void warm(int frames) {
        for (int i = 0; i < frames; ++i) {
            alive();
            renderer->render(at((i*97)%Timeline::count), options.hud, nullptr);
            gpu.present(0);
        }
        if (!options.trace) return;
        gpu.trace.begin(options.trace);
        renderer->render(at(240), options.hud, nullptr);
        gpu.present(0);
    }

    void view() {
        double last = milliseconds(), clock = 0;
        GpuTimer timer(gpu, false);
        Pacer pacer(Pace(options.pace), viewer.refresh);
        std::vector<double> intervals;
        for (int i = 0; viewer.pump(); ++i) {
            pacer.wait();
            double t = milliseconds(), step = t-last;
            last = t;
            if (!viewer.paused) clock += std::fmin(step, 100);
            auto m = at(std::fmod(clock*Timeline::rate/1000, Timeline::count));
            viewer.apply(m);
            timer.begin(i);
            renderer->render(m, viewer.hud, &timer);
            timer.end();
            gpu.present(pacer.sync());
            intervals.push_back(step);
            if (intervals.size() < 60) continue;
            double sum = 0, cost = 0;
            for (double v : intervals) sum += v;
            for (auto &[tag, ms] : timer.frames) cost += ms;
            char title[160];
            snprintf(title, sizeof title, "FineWine render benchmark | %.1f fps | GPU %.2f ms | %u draws | %llu triangles",
                     60000/sum, timer.frames.empty() ? 0 : cost/double(timer.frames.size()), gpu.draws,
                     (unsigned long long)gpu.triangles);
            SetWindowTextA(viewer.window, title);
            intervals.clear();
            timer.frames.clear();
        }
    }

    // What happens to a game's window while it runs. `i` counts the frames of a run.
    void trouble(int i) {
        static HWND cover;
        HWND w = viewer.window;
        auto size = [&](int width, int height) {
            RECT r{0, 0, width, height};
            AdjustWindowRect(&r, DWORD(GetWindowLongA(w, GWL_STYLE)), FALSE);
            SetWindowPos(w, nullptr, 0, 0, r.right-r.left, r.bottom-r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            alive();
            gpu.resize(UINT(width), UINT(height));
            printf("frame %d: %dx%d\n", i, width, height);
        };
        auto show = [&](int how, const char *what) { ShowWindow(w, how); printf("frame %d: %s\n", i, what); };
        if (i == 60) size(1200, 753);
        if (i >= 100 && i < 130) size(1200+8*(i-99), 753+5*(i-99)); // somebody drags the corner
        if (i == 130) size(options.width, options.height);
        if (i == 180) show(SW_SHOWMINNOACTIVE, "minimised");
        if (i == 240) show(SW_SHOWNOACTIVATE, "restored");
        if (i == 300) show(SW_HIDE, "hidden");
        if (i == 340) show(SW_SHOWNOACTIVATE, "shown");
        if (i == 400) {
            RECT r;
            GetWindowRect(w, &r);
            cover = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOPMOST, "STATIC", "cover", WS_POPUP, r.left-20, r.top-20, r.right-r.left+40, r.bottom-r.top+40, nullptr, nullptr, nullptr, nullptr);
            ShowWindow(cover, SW_SHOWNOACTIVATE);
            printf("frame %d: covered\n", i);
        }
        if (i == 520) gpu.renew(), printf("frame %d: another swap chain\n", i);
        if (i == 460) DestroyWindow(cover), printf("frame %d: uncovered\n", i);
    }

    void bench() {
        GpuTimer timer(gpu, options.passes);
        std::vector<FrameSample> samples;
        Pacer pacer(Pace(options.pace), viewer.refresh);
        if (options.mouse) viewer.hand.begin(viewer.window, Hand::Way(options.mouse), (options.runs*(Timeline::count+30)+90)/60.);
        for (int run = 0; run < options.runs; ++run) {
            double last = 0;
            for (int i = -30; i < Timeline::count; ++i) { // lead-in settles pacing
                alive();
                if (options.trouble) trouble(i);
                extra(i);
                pacer.wait();
                double start = milliseconds();
                auto m = at(i < 0 ? 0 : i);
                viewer.hand.apply(m, run*Timeline::count + i);
                timer.begin(i < 0 ? -1 : run*Timeline::count + i);
                renderer->render(m, options.hud, &timer);
                timer.end();
                double cpu = milliseconds()-start;
                gpu.present(pacer.sync());
                double end = milliseconds();
                if (i >= 0) samples.push_back({run, i, end-last, cpu, -1, gpu.draws, gpu.triangles});
                last = end;
            }
        }
        timer.drain();
        for (auto &s : samples) {
            auto it = timer.frames.find(s.run*Timeline::count + s.frame);
            if (it != timer.frames.end()) s.gpu = it->second;
        }
        writeReport(gpu, renderer->sceneWidth, renderer->sceneHeight, pacer.name(), viewer.refresh,
                    options.full ? "full" : "game", samples, timer);
    }

    void capture() {
        extra(options.extraFrom);
        Pacer pacer(Pace::Sixty, viewer.refresh);
        for (int i = options.lead ? options.lead : 3; i > 0; --i) {
            alive();
            if (options.lead) pacer.wait();
            renderer->render(at(options.lead ? options.frame-i : options.frame), options.hud, nullptr);
            gpu.present(options.lead ? pacer.sync() : 0);
        }
        renderer->render(at(options.frame), options.hud, nullptr);
        saveBitmap(gpu, gpu.back, "frame.bmp");
        saveFloats(gpu, gpu.back, "frame.rgba"); // with its alpha, which a picture for people does not have
        renderer->post.linearDepth(renderer->depth());
        saveFloats(gpu, renderer->post.depthCopy, "depth.f32");
        gpu.present(0);
        printf("Captured frame %g: %ux%u color, %ux%u linear depth\n", options.frame, gpu.back.w, gpu.back.h,
               renderer->sceneWidth, renderer->sceneHeight);
    }

    // The last frames as in a running client, then nothing new for a while.
    void hold() {
        Pacer pacer(Pace(options.pace), viewer.refresh);
        const int end = int(options.frame);
        for (int i = std::min(options.from, end); i < end; ++i) {
            alive();
            pacer.wait();
            extra(i);
            renderer->render(at(i), options.hud, nullptr);
            gpu.present(pacer.sync());
        }
        const Moment interfaceOf = at(options.hudAt >= 0 ? options.hudAt : options.frame);
        renderer->interfaceOf = &interfaceOf;
        alive();
        pacer.wait();
        extra(end);
        renderer->render(at(options.last >= 0 ? options.last : options.frame), options.hud, nullptr);
        renderer->interfaceOf = nullptr;
        gpu.present(pacer.sync());
        for (double start = milliseconds(); milliseconds()-start < 1500; Sleep(10)) alive();
        saveBitmap(gpu, gpu.back, "frame.bmp");
        saveFloats(gpu, gpu.back, "frame.rgba"); // with its alpha, which a picture for people does not have
        renderer->post.linearDepth(renderer->depth());
        saveFloats(gpu, renderer->post.depthCopy, "depth.f32");
        printf("Rested on frame %g\n", options.last >= 0 ? options.last : options.frame);
    }
};

int main(int argc, char **argv) {
    setbuf(stdout, nullptr);
    static App app;
    app.options = parseOptions(argc, argv);
    if (app.options.mode == Options::HandProcess) return Hand::drive(app.options.start, app.options.seconds);
    app.viewer.hud = app.options.hud;
    app.viewer.open(app.options.width, app.options.height, app.options.monitor, app.options.mode == Options::View, app.options.whole);
    app.gpu.readable = app.options.extra == Hud::View;
    app.gpu.open(app.viewer.window, UINT(app.options.width), UINT(app.options.height));
    double start = milliseconds();
    static Renderer renderer(app.gpu, app.options.full);
    app.renderer = &renderer;
    renderer.figures = app.options.figures;
    renderer.figureShadows = app.options.figureShadows;
    renderer.without = app.options.without;
    renderer.plain = app.options.plain;
    printf("Adapter: %s, feature level %x\nScene %ux%u, back buffer %ux%u, clod %u triangles, setup %.0f ms\n",
           app.gpu.adapter.c_str(), unsigned(app.gpu.level), renderer.sceneWidth, renderer.sceneHeight,
           app.gpu.back.w, app.gpu.back.h, renderer.clod.triangles, milliseconds()-start);
    app.warm(48);
    if (app.options.mode == Options::View) app.view();
    else if (app.options.mode == Options::Bench) app.bench();
    else if (app.options.mode == Options::Hold) app.hold();
    else app.capture();
    printf("Device held by %lu references\n", app.gpu.close());
    puts("idvbench OK");
    return 0;
}
