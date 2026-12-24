/* registry-save.c: the server's periodic save keeps every change, leaves a whole file and holds nobody up.
 *
 *   registry-save.exe write [SECONDS [REST]]   set 50,000 values below HKLM, then change keys for a while (default 75) and note what has
 *                                       to be there at the end. With REST only single changes, up to so many ms apart, as in a game
 *   wineserver -k, wineserver -w        the server writes its files and ends
 *   registry-save.exe check             a new server reads them; compare every value. Prints "registry-save: ok"
 *   registry-save.exe count             check the numbers that the last call left behind, print the newest one, and go on counting until
 *                                       somebody kills the server. For tests that kill it during a save
 *   registry-save.exe last              only check and print
 *
 * Every 30 s the server writes the registry to disk, 3 MB and more. Runtime patch 0170 copies the keys in short parts and
 * writes the copy on a thread. If a key changes between two parts, the copy starts again.
 * `write` makes, changes, renames and deletes keys and values, now and then many at once. Meanwhile the main thread waits for a timer
 * of the server over and over and prints how late the worst wait ended, and when the late ones were (Count is the time on the
 * performance counter, which the server's monotonic_counter() counts too).
 * `count` writes the numbers 1, 2, 3... to the values of a ring, one after the other, and now and then only moves a volatile key. The
 * newest numbers have to be in the file without a gap, or a part of it is missing or old. Half of the ring lies at the start of
 * Software and half at the end of System, so that a copy with keys of different moments has gaps too.
 * More saves in less time: a server with save_period = -TICKS_PER_SEC / 4 and copy_retry = -TICKS_PER_SEC / 20 in server/registry.c.
 * After SIGKILL for the server the services of the prefix stay alive. End them too.
 * Build: x86_64-w64-mingw32-clang -O2 -o registry-save.exe registry-save.c -ladvapi32 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEYS 8400
#define VALUES 6
#define ROOT "Software\\0 FineWineTest\\registry-save"
#define RING "Software\\0 FineWineTest\\registry-count"
#define FAR_RING "System\\~ FineWineTest\\registry-count"    /* every second key of the ring, the last ones that a save copies */
#define SPAN 5000    /* values of the ring, RING_VALUES in a key */
#define RING_VALUES 5
#define NOTES "C:\\registry-save.bin"

/* What a key holds: name 0 means no key, another number is part of its name. A value is 0 or the seed of its content. */
struct state { int name, values[VALUES]; };
static struct state model[KEYS];
static HKEY root, far_root;
static LSTATUS (WINAPI *pRegRenameKey)(HKEY, LPCWSTR, LPCWSTR);
static volatile LONG stop, changes;
static int failures, rest;

static void fail(const char *what, int key, int value, LONG got)
{
    if (++failures <= 20) printf("registry-save: %s, key %d, value %d: %ld\n", what, key, value, got);
}

static void key_name(WCHAR *out, int key, int name) { wsprintfW(out, L"key %04d [%d] \xe4 \x1ea1\x4e00", key, name); }

static DWORD content(int seed, BYTE *data, DWORD *type)
{
    static const DWORD types[] = {REG_DWORD, REG_SZ, REG_BINARY, REG_MULTI_SZ, REG_EXPAND_SZ};
    static const WCHAR letters[] = L"abc\\\"[]%\t\n09\x1ea1\x4e00\xe9 ";
    unsigned state = seed * 2654435761u;
    DWORD i, count;
    *type = types[seed % 5];
    if (*type == REG_DWORD) { memcpy(data, &state, 4); return 4; }
    count = (seed % 97 ? 10 + state % 120 : 3000) & ~1u;
    for (i = 0; i < count; ++i)
    {
        state = state * 1664525 + 1013904223;
        if (*type == REG_BINARY) data[i] = state >> 24;
        else ((WCHAR *)data)[i] = letters[(state >> 16) % (ARRAYSIZE(letters) - 1)];
    }
    if (*type == REG_BINARY) return count;
    if (*type == REG_MULTI_SZ) ((WCHAR *)data)[count / 2] = 0, ((WCHAR *)data)[count++] = 0;
    ((WCHAR *)data)[count++] = 0;
    return count * sizeof(WCHAR);
}

static HKEY open_key(int key)
{
    WCHAR name[64];
    HKEY handle = NULL;
    LONG err;
    if (!model[key].name) model[key].name = 1 + rand() % 1000;
    key_name(name, key, model[key].name);
    if ((err = RegCreateKeyExW(root, name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &handle, NULL))) fail("RegCreateKeyEx", key, 0, err);
    return handle;
}

static void set(HKEY handle, int key, int v)
{
    static BYTE data[8192];
    WCHAR value[8];
    DWORD type, len;
    LONG err;
    wsprintfW(value, L"v%d", v);
    model[key].values[v] = 1 + rand();
    len = content(model[key].values[v], data, &type);
    if ((err = RegSetValueExW(handle, v ? value : NULL, 0, type, data, len))) fail("RegSetValueEx", key, v, err);
}

static void change(int key)
{
    struct state *s = &model[key];
    WCHAR name[64], next[64], value[8];
    const int what = rand() % 20, v = rand() % VALUES;
    HKEY handle;
    LONG err;

    InterlockedIncrement(&changes);
    key_name(name, key, s->name);
    if (s->name && what == 0)
    {
        if ((err = RegDeleteKeyW(root, name))) fail("RegDeleteKey", key, 0, err);
        memset(s, 0, sizeof(*s));
        return;
    }
    if (s->name && what == 1 && pRegRenameKey)
    {
        key_name(next, key, s->name + 1);
        if ((err = pRegRenameKey(root, name, next))) fail("RegRenameKey", key, 0, err);
        else ++s->name;
        return;
    }
    if (!(handle = open_key(key))) return;
    if (s->values[v] && what < 6)
    {
        wsprintfW(value, L"v%d", v);
        if ((err = RegDeleteValueW(handle, v ? value : NULL))) fail("RegDeleteValue", key, v, err);
        s->values[v] = 0;
    }
    else set(handle, key, v);
    RegCloseKey(handle);
}

/* Compare the registry with the model. */
static void compare(void)
{
    static BYTE data[8192], expected[8192];
    DWORD count = 0, exist = 0, compared = 0;
    int k, v;
    LONG err;
    for (k = 0; k < KEYS; ++k)
    {
        WCHAR name[64], value[8];
        DWORD values = 0, found = 0;
        HKEY handle;
        if (!model[k].name) continue;
        ++exist;
        key_name(name, k, model[k].name);
        if ((err = RegOpenKeyExW(root, name, 0, KEY_READ, &handle))) { fail("key is missing", k, 0, err); continue; }
        for (v = 0; v < VALUES; ++v)
        {
            DWORD type, len = sizeof(data), wanted_type, wanted;
            if (!model[k].values[v]) continue;
            ++values;
            wsprintfW(value, L"v%d", v);
            wanted = content(model[k].values[v], expected, &wanted_type);
            if ((err = RegQueryValueExW(handle, v ? value : NULL, NULL, &type, data, &len))) fail("value is missing", k, v, err);
            else if (type != wanted_type || len != wanted || memcmp(data, expected, len)) fail("value differs", k, v, len);
            else ++compared;
        }
        RegQueryInfoKeyW(handle, NULL, NULL, NULL, NULL, NULL, NULL, &found, NULL, NULL, NULL, NULL);
        if (found != values) fail("number of values", k, values, found);
        RegCloseKey(handle);
    }
    RegQueryInfoKeyW(root, NULL, NULL, NULL, &count, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    if (count != exist) fail("number of keys", exist, 0, count);
    printf("registry-save: %lu keys, %lu values are right\n", count, compared);
}

static DWORD WINAPI changer(void *arg)
{
    int k, v, burst;
    (void)arg;
    srand(GetTickCount());
    for (k = 0; k < KEYS && !stop && !rest; ++k)
    {
        HKEY handle = open_key(k);
        for (v = 0; v < VALUES; ++v) set(handle, k, v);
        RegCloseKey(handle);
    }
    while (!stop && rest) { change(rand() % KEYS); Sleep(rand() % rest); }
    while (!stop)
    {
        for (burst = rand() % 8 ? 1 + rand() % 30 : 4000; burst && !stop; --burst) change(rand() % KEYS);
        Sleep(rand() % 4 ? rand() % 100 : rand() % 3000);
    }
    return 0;
}

static double now(void)
{
    LARGE_INTEGER count, frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return 1e3 * (double)count.QuadPart / (double)frequency.QuadPart;
}

static void wait_and_change(int seconds)
{
    const double end = now() + 1e3 * seconds;
    HANDLE thread = CreateThread(NULL, 0, changer, NULL, 0, NULL), timer = CreateWaitableTimerW(NULL, TRUE, NULL);
    static struct { double begin, set, late; } list[40];
    double worst = 0, second = 0;
    int waits = 0, over = 0, listed = 0, i;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (now() < end)
    {
        const double begin = now();
        LARGE_INTEGER due;
        double late, set;
        due.QuadPart = -70000;
        SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE);
        set = now() - begin;
        WaitForSingleObject(timer, INFINITE);
        late = now() - begin - 7;
        ++waits;
        over += late > 5;
        if (late > 2 && listed < 40) list[listed].begin = begin, list[listed].set = set, list[listed++].late = late;
        if (late > worst) second = worst, worst = late;
        else if (late > second) second = late;
    }
    stop = 1;
    WaitForSingleObject(thread, INFINITE);
    printf("registry-save: %ld changes, %d waits of 7 ms, worst %.2f and %.2f ms late, %d over 5\n", changes, waits, worst, second, over);
    for (i = 0; i < listed; ++i)
        printf("registry-save: %.2f ms late at %.3f s, count %.3f ms, timer set in %.2f ms\n",
               list[i].late, (list[i].begin - end) / 1e3 + seconds, list[i].begin, list[i].set);
}

static LSTATUS ring(DWORD number, BOOL write, DWORD *data)
{
    const DWORD slot = number % SPAN;
    DWORD len = sizeof(*data);
    char key[32], value[8];
    HKEY handle;
    LSTATUS err;
    sprintf(key, "%lu", slot / RING_VALUES);
    sprintf(value, "%lu", slot % RING_VALUES);
    if ((err = RegCreateKeyExA(slot / RING_VALUES % 2 ? far_root : root, key, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &handle, NULL))) return err;
    err = write ? RegSetValueExA(handle, value, 0, REG_DWORD, (const BYTE *)&number, 4) : RegQueryValueExA(handle, value, NULL, NULL, (BYTE *)data, &len);
    RegCloseKey(handle);
    return err;
}

/* Each number overwrites the one that is SPAN older. So the newest numbers have to be there, SPAN of them. */
static DWORD newest_number(void)
{
    DWORD i, number, newest = 0;
    for (i = 0; i < SPAN; ++i) if (!ring(i, FALSE, &number) && number > newest) newest = number;
    for (i = newest > SPAN ? newest - SPAN + 1 : 1; i <= newest; ++i)
        if (ring(i, FALSE, &number) || number != i) fail("gap in the numbers", i, newest, number);
    return newest;
}

/* A key that is never saved moves from the first place among its neighbours to the last one and back. */
static void move_volatile_key(int times)
{
    HKEY handle;
    if (RegCreateKeyExW(root, L"!", 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &handle, NULL)) return;
    RegCloseKey(handle);
    while (pRegRenameKey && times--) if (pRegRenameKey(root, L"!", L"~") || pRegRenameKey(root, L"~", L"!")) return;
}

static int count(BOOL go_on)
{
    DWORD number, end;
    HKEY handle;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, RING, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &root, NULL) ||
        RegCreateKeyExA(HKEY_LOCAL_MACHINE, FAR_RING, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &far_root, NULL)) { puts("registry-save: no root key"); return 1; }
    if (!RegOpenKeyA(root, "!", &handle) || !RegOpenKeyA(root, "~", &handle)) fail("a volatile key was saved", 0, 0, 0);
    number = newest_number();
    printf("registry-save: %s, newest number %lu\n", failures ? "torn" : "whole", number);
    fflush(stdout);
    srand(GetTickCount());
    for (end = number + 100000000; go_on && number < end; ++number)
    {
        if (ring(number + 1, TRUE, NULL)) return 1;
        if (!(rand() % 1000)) Sleep(rand() % 100);    /* so that saves meet both many changes and none */
        if (!(rand() % 5000)) move_volatile_key(rand() % 10000);
    }
    return failures != 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";
    const int check = !strcmp(mode, "check");
    FILE *notes;
    *(FARPROC *)&pRegRenameKey = GetProcAddress(GetModuleHandleA("advapi32"), "RegRenameKey");
    if (!strcmp(mode, "count") || !strcmp(mode, "last")) return count(mode[0] == 'c');
    if (!check && strcmp(mode, "write")) { puts("registry-save.exe write [SECONDS [REST]] | check | count | last"); return 2; }
    if (!check) RegDeleteTreeA(HKEY_LOCAL_MACHINE, ROOT);
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, ROOT, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &root, NULL)) { puts("registry-save: no root key"); return 1; }
    if (!(notes = fopen(NOTES, check ? "rb" : "wb"))) { puts("registry-save: no notes, run write first"); return 1; }
    if (check) { if (fread(model, sizeof(model), 1, notes) != 1) fail("notes", 0, 0, 0); }
    else rest = argc > 3 ? atoi(argv[3]) : 0, wait_and_change(argc > 2 ? atoi(argv[2]) : 75);
    compare();
    if (!check) fwrite(model, sizeof(model), 1, notes);
    fclose(notes);
    if (check) RegDeleteTreeA(HKEY_LOCAL_MACHINE, ROOT);
    printf(failures ? "registry-save: %d failure(s)\n" : check ? "registry-save: ok\n" : "registry-save: written\n", failures);
    return failures != 0;
}
