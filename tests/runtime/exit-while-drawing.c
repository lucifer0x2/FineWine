/* A program that ends while its Direct3D 11 renderer is in the middle of a Metal pass.
 *
 * Wine ends the other threads of a process with a signal, wherever they are. On macOS such a thread left with
 * pthread_exit, which empties its autorelease pool. DXMT's encoding thread had an open Metal encoder in there, and
 * Metal aborts the process for that ("Command encoder released without endEncoding"): a crash report, and what a
 * library does at the end of the process never ran.
 *
 *   exit   The victim calls ExitProcess(42) while another thread draws. Its exit code has to be 42, and its FLS
 *          callback, which ExitProcess calls after it has ended the other threads, has to finish 30 ms of work.
 *   kill   TerminateProcess(victim, 7) from outside. Windows cannot see here whether the process crashed as well, so the
 *          caller has to look for "failed assertion" in stderr, which counts for both cases.
 *
 * Usage: exit-while-drawing [exit|kill|all] [rounds, 100 without it] [first round]. Each victim draws offscreen, 4000 draws a pass,
 * and ends 0 to 20 ms after its tenth frame. Prints "exit-while-drawing: ok", or FAILED with the number of each fault,
 * and how long the victims needed to end. Builds for x64, 32-bit and ARM64.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o exit-while-drawing.exe exit-while-drawing.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DRAWS = 4000, WIDTH = 512, LIMIT = 20000, MOST_CODE = 8192, LAST_WORK = 30 };
#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf("line %d: %08lx\n", __LINE__, (long)hr_); exit(1); } } while (0)

struct shared
{
    volatile LONG frames, finished;
    LONGLONG ended;                       /* performance counter just before the end */
    SIZE_T vs_size, ps_size;
    unsigned char vs[MOST_CODE], ps[MOST_CODE];
};
static struct shared *shared;

/* Runs in ExitProcess, when the other threads have been told to end. It takes its time, as a library that saves a file. */
static void WINAPI at_exit(void *value)
{
    if (!shared->ended) return;
    Sleep(LAST_WORK);
    shared->finished = 1;
}

static const char code[] =
"cbuffer C : register(b0) { float4 shift; };\n"
"float4 vs(uint i : SV_VertexID) : SV_Position { return float4((i & 1)*.1 + shift.x, (i >> 1)*.1 + shift.y, .5, 1); }\n"
"float4 ps() : SV_Target { return shift; }\n";

static SIZE_T compile(const char *entry, const char *profile, unsigned char *to)
{
    ID3DBlob *blob = NULL;
    SIZE_T size;
    CHECK(D3DCompile(code, sizeof(code) - 1, "exit", NULL, NULL, entry, profile, 0, 0, &blob, NULL));
    size = ID3D10Blob_GetBufferSize(blob);
    if (size > MOST_CODE) exit(1);
    memcpy(to, ID3D10Blob_GetBufferPointer(blob), size);
    ID3D10Blob_Release(blob);
    return size;
}

static LONGLONG now(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

static DWORD WINAPI draw(void *arg)
{
    D3D11_TEXTURE2D_DESC texture = { WIDTH, WIDTH, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    D3D11_BUFFER_DESC constants = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
    D3D11_QUERY_DESC event = { D3D11_QUERY_EVENT };
    ID3D11Buffer *buffer[2];
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11Texture2D *target;
    ID3D11RenderTargetView *view;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Query *done[3];
    int i, frame;

    CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL, &context));
    CHECK(ID3D11Device_CreateTexture2D(device, &texture, NULL, &target));
    CHECK(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &view));
    CHECK(ID3D11Device_CreateVertexShader(device, shared->vs, shared->vs_size, NULL, &vs));
    CHECK(ID3D11Device_CreatePixelShader(device, shared->ps, shared->ps_size, NULL, &ps));
    for (i = 0; i < 3; ++i) CHECK(ID3D11Device_CreateQuery(device, &event, &done[i]));
    for (i = 0; i < 2; ++i)
    {
        float shift[4] = { i * .5f - .5f, 0, 1, 1 };
        D3D11_SUBRESOURCE_DATA data = { shift };
        CHECK(ID3D11Device_CreateBuffer(device, &constants, &data, &buffer[i]));
    }
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
    for (frame = 0;; ++frame)
    {
        const float black[4] = { 0 };
        BOOL finished;
        if (frame >= 3) while (ID3D11DeviceContext_GetData(context, (ID3D11Asynchronous *)done[frame % 3], &finished, sizeof(finished), 0) == S_FALSE) SwitchToThread();
        ID3D11DeviceContext_OMSetRenderTargets(context, 1, &view, NULL);
        ID3D11DeviceContext_ClearRenderTargetView(context, view, black);
        for (i = 0; i < DRAWS; ++i)
        {
            D3D11_VIEWPORT viewport = { i % 7, i % 5, WIDTH, WIDTH, 0, 1 };
            ID3D11DeviceContext_RSSetViewports(context, 1, &viewport);
            ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &buffer[i & 1]);
            ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &buffer[i & 1]);
            ID3D11DeviceContext_Draw(context, 4, 0);
        }
        ID3D11DeviceContext_End(context, (ID3D11Asynchronous *)done[frame % 3]);
        ID3D11DeviceContext_Flush(context);
        InterlockedIncrement(&shared->frames);
    }
}

/* waits until frames have reached the GPU, then a time that is different in each round */
static BOOL into_a_pass(int round, HANDLE process)
{
    LARGE_INTEGER second;
    LONGLONG until;
    DWORD start = GetTickCount();
    while (shared->frames < 10)
    {
        if (GetTickCount() - start > LIMIT || (process && !WaitForSingleObject(process, 0))) return FALSE;
        Sleep(1);
    }
    QueryPerformanceFrequency(&second);
    until = now() + second.QuadPart * (round * 7919 % 2000) / 100000;
    while (now() < until) YieldProcessor();
    return TRUE;
}

static int by_size(const void *a, const void *b) { double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }

static int run(BOOL kill, int rounds, int first)
{
    int i, no_start = 0, hung = 0, wrong_code = 0, cut_off = 0, ends = 0, bad;
    const char *name = kill ? "kill" : "exit";
    double *ms = calloc(rounds, sizeof(*ms));
    LARGE_INTEGER second;

    QueryPerformanceFrequency(&second);
    for (i = first; i < first + rounds; ++i)
    {
        STARTUPINFOA info = { sizeof(info) };
        PROCESS_INFORMATION process;
        char line[2 * MAX_PATH], path[MAX_PATH];
        DWORD result = 0, expected = kill ? 7 : 42;

        shared->frames = shared->finished = 0;
        shared->ended = 0;
        GetModuleFileNameA(NULL, path, sizeof(path));
        snprintf(line, sizeof(line), "\"%s\" victim %lu %d %d", path, GetCurrentProcessId(), kill, i);
        if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process)) { printf("CreateProcess: %lu\n", GetLastError()); exit(1); }
        CloseHandle(process.hThread);
        if (kill && into_a_pass(i, process.hProcess)) { shared->ended = now(); TerminateProcess(process.hProcess, 7); }
        if (WaitForSingleObject(process.hProcess, 2 * LIMIT))
        {
            printf("%s %d: did not end\n", name, i);
            TerminateProcess(process.hProcess, 1);
            ++hung;
        }
        else if (!shared->ended) { printf("%s %d: ended before its tenth frame\n", name, i); ++no_start; }
        else
        {
            ms[ends++] = (now() - shared->ended) * 1000. / second.QuadPart;
            GetExitCodeProcess(process.hProcess, &result);
            if (result != expected) { printf("%s %d: exit code %#lx\n", name, i, result); ++wrong_code; }
            if (!kill && !shared->finished) { printf("%s %d: cut off before its last work\n", name, i); ++cut_off; }
        }
        CloseHandle(process.hProcess);
    }
    qsort(ms, ends, sizeof(*ms), by_size);
    bad = no_start + hung + wrong_code + cut_off;
    printf("%s: %d rounds, %d not started, %d hung, %d wrong exit codes, %d cut off", name, rounds, no_start, hung, wrong_code, cut_off);
    if (ends) printf("; end took %.1f ms (median), %.1f ms (longest)", ms[ends / 2], ms[ends - 1]);
    printf("\n");
    fflush(stdout);
    free(ms);
    return bad;
}

int main(int argc, char **argv)
{
    char name[64];
    HANDLE section;
    const char *what = argc > 1 ? argv[1] : "all";
    int rounds = argc > 2 ? atoi(argv[2]) : 100, first = argc > 3 ? atoi(argv[3]) : 0, bad = 0;

    BOOL is_victim = argc == 5 && !strcmp(what, "victim");
    snprintf(name, sizeof(name), "exit-while-drawing-%s", is_victim ? argv[2] : "");
    if (!is_victim) snprintf(name, sizeof(name), "exit-while-drawing-%lu", GetCurrentProcessId());
    section = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(*shared), name);
    shared = section ? MapViewOfFile(section, FILE_MAP_ALL_ACCESS, 0, 0, 0) : NULL;
    if (!shared) return 1;
    if (is_victim)
    {
        CloseHandle(CreateThread(NULL, 0, draw, NULL, 0, NULL));
        if (atoi(argv[3])) Sleep(INFINITE);
        if (!into_a_pass(atoi(argv[4]), NULL)) return 1;
        FlsSetValue(FlsAlloc(at_exit), shared);
        shared->ended = now();
        ExitProcess(42);
    }
    shared->vs_size = compile("vs", "vs_5_0", shared->vs);
    shared->ps_size = compile("ps", "ps_5_0", shared->ps);
    if (strcmp(what, "kill")) bad += run(FALSE, rounds, first);
    if (strcmp(what, "exit")) bad += run(TRUE, rounds, first);
    printf(bad ? "exit-while-drawing: FAILED\n" : "exit-while-drawing: ok\n");
    return !!bad;
}
