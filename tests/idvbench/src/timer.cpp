#include "timer.hpp"

GpuTimer::GpuTimer(Gpu &g, bool passes) : gpu(g), detailed(passes) {
    for (auto &s : samples) {
        D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        CHECK(gpu.dev->CreateQuery(&d, &s.clock));
        d.Query = D3D11_QUERY_TIMESTAMP;
        for (auto &q : s.stamp) CHECK(gpu.dev->CreateQuery(&d, &q));
    }
}

void GpuTimer::stamp(const char *name) {
    auto &s = samples[current];
    if (s.used == slots) fail("Too many timer marks");
    s.names[s.used] = name;
    gpu.ctx->End(s.stamp[s.used++]);
}

void GpuTimer::begin(int tag) {
    auto &s = samples[current];
    if (s.pending) collect(s, true);
    s.used = 0;
    s.tag = tag;
    gpu.ctx->Begin(s.clock);
    stamp("begin");
}

void GpuTimer::mark(const char *name) {
    if (detailed) stamp(name);
}

void GpuTimer::end() {
    auto &s = samples[current];
    if (!detailed) stamp("frame");
    gpu.ctx->End(s.clock);
    s.pending = true;
    current = (current+1)%ring;
}

bool GpuTimer::collect(Sample &s, bool wait) {
    auto get = [&](ID3D11Query *q, void *data, UINT size) {
        HRESULT hr;
        const auto start = GetTickCount64();
        while ((hr = gpu.ctx->GetData(q, data, size, 0)) == S_FALSE && wait) {
            if (GetTickCount64()-start > 5000) fail("GPU timer timed out");
            Sleep(0);
        }
        checkResult(hr, "GetData", __LINE__);
        return hr == S_OK;
    };
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock;
    UINT64 t[slots];
    if (!get(s.clock, &clock, sizeof clock)) return false;
    for (int i = 0; i < s.used; ++i) if (!get(s.stamp[i], &t[i], sizeof t[i])) return false;
    s.pending = false;
    if (s.tag < 0 || clock.Disjoint || !clock.Frequency || t[s.used-1] <= t[0]) return true;
    const double ms = 1000./double(clock.Frequency);
    frames[s.tag] = double(t[s.used-1]-t[0])*ms;
    if (detailed)
        for (int i = 1; i < s.used; ++i) passes[s.names[i]].push_back(t[i] > t[i-1] ? double(t[i]-t[i-1])*ms : 0);
    return true;
}

void GpuTimer::drain() {
    for (auto &s : samples) if (s.pending) collect(s, true);
}
