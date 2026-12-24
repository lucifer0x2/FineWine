/* start-together.c: many programs may start at the same moment.
 * Console program: starts 16 copies of itself at once, ROUNDS times (default 20), and prints "start-together: ok" at the end.
 *
 * Every new process sends the server two Mach ports, and all processes send them to the same port of the server. Before runtime patch
 * 0171 the server threw ports away that arrived while it looked for those of another process, and later waited for them forever.
 * Before 0175 the queue of that port took only 5 messages. Five programs that had each sent the first of their two filled it, waited for
 * room, and could not ask the server to read. That is rare: it takes a busy Mac, and several runs.
 * Then nothing in the prefix goes on, this program neither: run it with a time limit, and kill the server with SIGKILL after a hang.
 * Build: x86_64-w64-mingw32-clang -O2 -o start-together.exe start-together.c */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define TOGETHER 16

static WCHAR path[MAX_PATH];
static HANDLE go;
static volatile LONG started;

static DWORD WINAPI start(void *arg)
{
    WCHAR command[MAX_PATH + 16];
    STARTUPINFOW info;
    PROCESS_INFORMATION process;
    DWORD code = 1;
    (void)arg;
    GetStartupInfoW(&info);
    wsprintfW(command, L"\"%s\" child", path);
    WaitForSingleObject(go, INFINITE);
    if (!CreateProcessW(path, command, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process)) { printf("start-together: error %lu\n", GetLastError()); return 0; }
    if (!WaitForSingleObject(process.hProcess, 60000) && GetExitCodeProcess(process.hProcess, &code) && code == 42) InterlockedIncrement(&started);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 0;
}

int main(int argc, char **argv)
{
    const int rounds = argc > 1 ? atoi(argv[1]) : 20;
    HANDLE threads[TOGETHER];
    int round, i;
    if (argc > 1 && !strcmp(argv[1], "child")) return 42;
    GetModuleFileNameW(NULL, path, MAX_PATH);
    go = CreateEventW(NULL, TRUE, FALSE, NULL);
    for (round = 0; round < rounds; ++round)
    {
        ResetEvent(go);
        for (i = 0; i < TOGETHER; ++i) threads[i] = CreateThread(NULL, 0, start, NULL, 0, NULL);
        Sleep(20);    /* until all of them wait */
        SetEvent(go);
        WaitForMultipleObjects(TOGETHER, threads, TRUE, INFINITE);
        for (i = 0; i < TOGETHER; ++i) CloseHandle(threads[i]);
    }
    if (started != rounds * TOGETHER) { printf("start-together: only %ld of %d programs ran\n", started, rounds * TOGETHER); return 1; }
    puts("start-together: ok");
    return 0;
}
