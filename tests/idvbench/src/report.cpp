#include "report.hpp"
#include "timeline.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return -1;
    std::sort(v.begin(), v.end());
    double at = p*double(v.size()-1);
    size_t i = size_t(at);
    return i+1 < v.size() ? v[i] + (v[i+1]-v[i])*(at-double(i)) : v[i];
}

static void block(FILE *out, const char *name, const std::vector<const FrameSample *> &group, bool last) {
    std::vector<double> interval, cpu, gpu;
    double total = 0, draws = 0, triangles = 0;
    int late = 0, stalls = 0;
    for (auto s : group) {
        interval.push_back(s->interval);
        cpu.push_back(s->cpu);
        if (s->gpu >= 0) gpu.push_back(s->gpu);
        total += s->interval;
        draws += s->draws;
        triangles += double(s->triangles);
        late += s->interval > 25;
        stalls += s->interval > 33.4;
    }
    auto slow = interval;
    std::sort(slow.rbegin(), slow.rend());
    size_t n = std::max<size_t>(1, slow.size()/100);
    double worst = 0;
    for (size_t i = 0; i < n; ++i) worst += slow[i];
    const double count = double(group.size());
    printf("  %-8s %7.2f fps  1%%low %6.2f  interval %6.2f/%6.2f  cpu %5.2f/%5.2f  gpu %5.2f/%5.2f  >25ms %d  draws %.0f\n", name,
           1000*count/total, 1000*double(n)/worst, percentile(interval,.5), percentile(interval,.99),
           percentile(cpu,.5), percentile(cpu,.99), percentile(gpu,.5), percentile(gpu,.99), late, draws/count);
    fprintf(out, "    \"%s\": {\"frames\": %d, \"fps\": %.3f, \"low1\": %.3f, \"interval_ms\": [%.3f, %.3f], "
            "\"cpu_ms\": [%.3f, %.3f], \"gpu_ms\": [%.3f, %.3f], \"gpu_samples\": %d, \"over_25ms\": %d, "
            "\"over_33ms\": %d, \"draws\": %.1f, \"triangles\": %.0f}%s\n", name, int(count), 1000*count/total,
            1000*double(n)/worst, percentile(interval,.5), percentile(interval,.99), percentile(cpu,.5), percentile(cpu,.99),
            percentile(gpu,.5), percentile(gpu,.99), int(gpu.size()), late, stalls, draws/count, triangles/count, last ? "" : ",");
}

void writeReport(const Gpu &gpu, UINT sw, UINT sh, const char *pace, int refresh, const char *lod,
                 const std::vector<FrameSample> &samples, GpuTimer &timer) {
    FILE *csv = fopen("frames.csv", "wb"), *out = fopen("results.json", "wb");
    if (!csv || !out) fail("Cannot write the report");
    fputs("run,frame,shot,interval_ms,cpu_ms,gpu_ms,draws,triangles\n", csv);
    for (auto &s : samples)
        fprintf(csv, "%d,%d,%s,%.4f,%.4f,%.4f,%u,%llu\n", s.run, s.frame, Timeline::shot(s.frame), s.interval, s.cpu,
                s.gpu, s.draws, (unsigned long long)s.triangles);
    fclose(csv);
    fprintf(out, "{\n  \"format\": 1, \"adapter\": \"%s\", \"feature_level\": \"%x\", \"pace\": \"%s\", \"refresh_hz\": %d, \"clod\": \"%s\",\n"
            "  \"scene\": [%u, %u], \"backbuffer\": [%u, %u], \"note\": \"pairs are median and p99\",\n",
            gpu.adapter.c_str(), unsigned(gpu.level), pace, refresh, lod, sw, sh, gpu.back.w, gpu.back.h);
    int runs = samples.empty() ? 0 : samples.back().run+1;
    for (int r = -1; r < runs; ++r) {
        char title[32];
        if (r < 0) snprintf(title, sizeof title, "all");
        else snprintf(title, sizeof title, "run%d", r+1);
        printf("%s (median/p99 ms)\n", title);
        fprintf(out, "  \"%s\": {\n", title);
        const char *shots[] = {"idle", "chase", "decode", "spin", "total"};
        for (int k = 0; k < 5; ++k) {
            std::vector<const FrameSample *> group;
            for (auto &s : samples)
                if ((r < 0 || s.run == r) && (k == 4 || !strcmp(shots[k], Timeline::shot(s.frame)))) group.push_back(&s);
            block(out, shots[k], group, k == 4);
        }
        fputs("  },\n", out);
    }
    fputs("  \"passes_ms\": {", out);
    bool first = true;
    for (auto &[name, values] : timer.passes) {
        printf("  pass %-7s %6.3f/%6.3f\n", name.c_str(), percentile(values,.5), percentile(values,.99));
        fprintf(out, "%s\"%s\": [%.4f, %.4f]", first ? "" : ", ", name.c_str(), percentile(values,.5), percentile(values,.99));
        first = false;
    }
    fputs("}\n}\n", out);
    fclose(out);
}
