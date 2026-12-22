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

    Moment at(double frame) { return Timeline::at(frame, renderer->world.decoder, renderer->world.decoderYaw); }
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
        Pacer pacer(options.free, viewer.refresh);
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

    void bench() {
        GpuTimer timer(gpu, options.passes);
        std::vector<FrameSample> samples;
        Pacer pacer(options.free, viewer.refresh);
        for (int run = 0; run < options.runs; ++run) {
            double last = 0;
            for (int i = -30; i < Timeline::count; ++i) { // lead-in settles pacing
                alive();
                pacer.wait();
                double start = milliseconds();
                auto m = at(i < 0 ? 0 : i);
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
        for (int i = 0; i < 3; ++i) {
            alive();
            renderer->render(at(options.frame), options.hud, nullptr);
            gpu.present(0);
        }
        renderer->render(at(options.frame), options.hud, nullptr);
        saveBitmap(gpu, gpu.back, "frame.bmp");
        renderer->post.linearDepth(renderer->depth());
        saveFloats(gpu, renderer->post.depthCopy, "depth.f32");
        gpu.present(0);
        printf("Captured frame %g: %ux%u color, %ux%u linear depth\n", options.frame, gpu.back.w, gpu.back.h,
               renderer->sceneWidth, renderer->sceneHeight);
    }
};

int main(int argc, char **argv) {
    setbuf(stdout, nullptr);
    static App app;
    app.options = parseOptions(argc, argv);
    app.viewer.hud = app.options.hud;
    app.viewer.open(app.options.width, app.options.height, app.options.monitor, app.options.mode == Options::View);
    app.gpu.open(app.viewer.window, UINT(app.options.width), UINT(app.options.height));
    double start = milliseconds();
    static Renderer renderer(app.gpu, app.options.full);
    app.renderer = &renderer;
    printf("Adapter: %s, feature level %x\nScene %ux%u, back buffer %ux%u, clod %u triangles, setup %.0f ms\n",
           app.gpu.adapter.c_str(), unsigned(app.gpu.level), renderer.sceneWidth, renderer.sceneHeight,
           app.gpu.back.w, app.gpu.back.h, renderer.clod.triangles, milliseconds()-start);
    app.warm(48);
    if (app.options.mode == Options::View) app.view();
    else if (app.options.mode == Options::Bench) app.bench();
    else app.capture();
    puts("idvbench OK");
    return 0;
}
