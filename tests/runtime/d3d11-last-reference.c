/* Where the last reference to a Direct3D 11 device can go. Destroying the device waits until the GPU is done with what was
 * committed, which a thread of the device itself cannot do, and nobody can once the process ends.
 *
 *   query  A query has the device in its private data, and only a command list that the GPU still works on has the query. The
 *          thread that finishes command lists lets go of both.
 *   cross  Two devices, and the query of each has the other one in its private data. Both finishing threads let go of the last
 *          reference to the other device, and must not wait for each other.
 *   open   A command list was executed but never flushed when its device goes away, 50 times.
 *   exit   The device goes away while the process ends, in the callback of a fiber local slot. All other threads are gone by then.
 *          Whether that hangs depends on the moment, so this case runs up to ten times.
 *   live   The process ends with a device that nobody released, and with work under way.
 *
 * Each case is a process of its own with 20 seconds of time. Prints "d3d11-last-reference: ok" or FAILED. No window.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o d3d11-last-reference.exe d3d11-last-reference.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "d3d11-shaders.h"


static const char code[] =
"RWStructuredBuffer<float> into : register(u0);\n"
"[numthreads(32, 32, 1)] void cs(uint3 at : SV_DispatchThreadID) { float s = at.x; for (int i = 0; i < 4000; ++i) s = sin(s + i); into[at.x + at.y*1024] = s; }\n";
static const GUID name = { 0x6f1c2a51, 0x3b7e, 0x4d11, { 0x9a, 0x10, 0x2e, 0x44, 0x51, 0x7c, 0x08, 0x33 } };
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static HANDLE gone; /* set when the device is destroyed */

static HRESULT WINAPI query_interface(IUnknown *self, REFIID iid, void **out) { *out = self; return S_OK; }
static LONG references = 1;
static ULONG WINAPI add_ref(IUnknown *self) { return InterlockedIncrement(&references); }
static ULONG WINAPI release(IUnknown *self) { const ULONG left = InterlockedDecrement(&references); if (!left) SetEvent(gone); return left; }
static IUnknownVtbl functions = { query_interface, add_ref, release };
static IUnknown witness = { &functions };

static void create(void)
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context));
}

/* Keeps the GPU busy for some tenths of a second. */
static void work(void)
{
    D3D11_BUFFER_DESC desc = { 1 << 22, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
    ID3D11ComputeShader *cs;
    ID3D11UnorderedAccessView *uav;
    ID3D11Buffer *to;
    SHADER(Compute, cs, "cs_5_0");
    CHECK(ID3D11Device_CreateBuffer(device, &desc, NULL, &to));
    CHECK(ID3D11Device_CreateUnorderedAccessView(device, (ID3D11Resource *)to, NULL, &uav));
    ID3D11DeviceContext_CSSetShader(context, cs, NULL, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(context, 0, 1, &uav, NULL);
    for (int i = 0; i < 8; ++i) ID3D11DeviceContext_Dispatch(context, 32, 32, 1);
    ID3D11DeviceContext_ClearState(context);
    ID3D11UnorderedAccessView_Release(uav); ID3D11Buffer_Release(to); ID3D11ComputeShader_Release(cs);
}

static ID3D11Query *event(void)
{
    static const D3D11_QUERY_DESC desc = { D3D11_QUERY_EVENT };
    ID3D11Query *q;
    CHECK(ID3D11Device_CreateQuery(device, &desc, &q));
    return q;
}

/* Executes a command list that ends a query, and lets go of the list. */
static void execute(ID3D11Query *q)
{
    ID3D11DeviceContext *deferred;
    ID3D11CommandList *list;
    CHECK(ID3D11Device_CreateDeferredContext(device, 0, &deferred));
    ID3D11DeviceContext_End(deferred, (ID3D11Asynchronous *)q);
    CHECK(ID3D11DeviceContext_FinishCommandList(deferred, FALSE, &list));
    ID3D11DeviceContext_ExecuteCommandList(context, list, FALSE);
    ID3D11CommandList_Release(list); ID3D11DeviceContext_Release(deferred);
}

static int query(void)
{
    ID3D11Query *q;
    int too_early;
    gone = CreateEventA(NULL, TRUE, FALSE, NULL);
    create();
    CHECK(ID3D11Device_SetPrivateDataInterface(device, &name, &witness));
    witness.lpVtbl->Release(&witness);
    q = event();
    CHECK(ID3D11Query_SetPrivateDataInterface(q, &name, (IUnknown *)device));
    work(); execute(q);
    ID3D11DeviceContext_Flush(context);
    ID3D11Query_Release(q); ID3D11DeviceContext_Release(context); ID3D11Device_Release(device);
    too_early = WaitForSingleObject(gone, 0) == WAIT_OBJECT_0;
    if (too_early) printf("query: the device was gone at once, so this tested nothing\n");
    if (WaitForSingleObject(gone, 10000)) { printf("query: the device was never destroyed\n"); return 1; }
    create(); work(); ID3D11DeviceContext_Flush(context);
    return too_early;
}

static int cross(void)
{
    ID3D11Device *devices[2];
    ID3D11DeviceContext *contexts[2];
    ID3D11Query *queries[2];
    gone = CreateEventA(NULL, TRUE, FALSE, NULL);
    for (int i = 0; i < 2; ++i)
    {
        create(); devices[i] = device; contexts[i] = context; queries[i] = event();
        CHECK(ID3D11Device_SetPrivateDataInterface(device, &name, &witness)); /* set when both are gone */
        work();
    }
    witness.lpVtbl->Release(&witness);
    for (int i = 0; i < 2; ++i)
    {
        device = devices[i]; context = contexts[i];
        CHECK(ID3D11Query_SetPrivateDataInterface(queries[i], &name, (IUnknown *)devices[!i]));
        execute(queries[i]);
    }
    for (int i = 0; i < 2; ++i) ID3D11DeviceContext_Flush(contexts[i]);
    for (int i = 0; i < 2; ++i) { ID3D11Query_Release(queries[i]); ID3D11DeviceContext_Release(contexts[i]); ID3D11Device_Release(devices[i]); }
    if (WaitForSingleObject(gone, 10000)) { printf("cross: the devices were never destroyed\n"); return 1; }
    return 0;
}

static int open_list(void)
{
    for (int i = 0; i < 50; ++i)
    {
        ID3D11Query *q;
        create(); q = event();
        execute(q);
        ID3D11Query_Release(q); ID3D11DeviceContext_Release(context);
        if (ID3D11Device_Release(device)) { printf("open: references left\n"); return 1; }
    }
    return 0;
}

static void WINAPI last(void *unused) { ID3D11DeviceContext_Release(context); ID3D11Device_Release(device); }
static int at_exit(void)
{
    create(); work(); ID3D11DeviceContext_Flush(context);
    if (!FlsSetValue(FlsAlloc(last), device)) return 1;
    ExitProcess(0);
}

static int live(void) { create(); work(); ID3D11DeviceContext_Flush(context); ExitProcess(0); }

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*run)(void), rounds; } cases[] = { { "query", query, 1 }, { "cross", cross, 1 }, { "open", open_list, 1 }, { "exit", at_exit, 10 }, { "live", live, 1 } };
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int i = 0; i < ARRAYSIZE(cases); ++i)
    {
        STARTUPINFOA start = { sizeof(start) };
        PROCESS_INFORMATION process;
        char line[MAX_PATH + 16], self[MAX_PATH];
        DWORD code = ~0u;
        if (argc > 1) { if (!strcmp(argv[1], cases[i].name)) return cases[i].run(); continue; }
        GetModuleFileNameA(NULL, self, sizeof(self));
        sprintf(line, "\"%s\" %s", self, cases[i].name);
        for (int round = 0; round < cases[i].rounds && (!round || !code); ++round)
        {
            if (!CreateProcessA(NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &start, &process)) { printf("CreateProcess: %lu\n", GetLastError()); return 1; }
            if (WaitForSingleObject(process.hProcess, 20000)) { printf("%s: still there after 20 seconds\n", cases[i].name); TerminateProcess(process.hProcess, 99); WaitForSingleObject(process.hProcess, 5000); }
            GetExitCodeProcess(process.hProcess, &code);
        }
        printf("%s %s\n", cases[i].name, code ? "FAILED" : "ok");
        failed += code != 0;
    }
    printf("d3d11-last-reference: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
