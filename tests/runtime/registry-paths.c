/* registry-paths.c: a change of the registry is saved, however the key was made, and a load that fails leaves no key.
 *
 *   registry-paths.exe set [SECONDS]    wait until a periodic save has written everything (default 65), then make in three branches of
 *                                       the registry, each without any other change: a key by its full path without a root handle
 *                                       (HKCU), a key loaded from a file (HKLM), a volatile key in one without values (HKU\.Default).
 *                                       Then load a file that is no hive and one that does not exist
 *   wineserver -k, wineserver -w        the server writes its files and ends
 *   registry-paths.exe check            a new server reads them. Prints "registry-paths: ok"
 *
 * The first two did not mark the branch as modified, so they were lost if nothing else changed in it; the program waits because
 * something always changes at the start. The third left out the parent, as if it were saved together with its subkey, and that is not
 * saved. A load that failed left an empty key behind, and that was saved. Runtime patch 0173.
 * Build: x86_64-w64-mingw32-clang -O2 -o registry-paths.exe registry-paths.c -ladvapi32 -lntdll */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_NAME "C:\\registry-paths.hiv"
#define USER_KEY "Software\\0 registry-paths"
#define TEXT_NAME "C:\\registry-paths.txt"
#define LOADED_KEY "0 registry-paths loaded"
#define REFUSED_KEY "0 registry-paths refused"
#define TEMPLATE_KEY "Software\\0 registry-paths template"    /* below HKLM */
#define PARENT_KEY ".Default\\Software\\0 registry-paths"    /* below HKEY_USERS */

NTSTATUS NTAPI NtCreateKey(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG, PUNICODE_STRING, ULONG, PULONG);
NTSTATUS NTAPI NtSetValueKey(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
NTSTATUS NTAPI RtlFormatCurrentUserKeyPath(PUNICODE_STRING);
NTSTATUS NTAPI RtlAdjustPrivilege(ULONG, BOOLEAN, BOOLEAN, PBOOLEAN);

static int failures;
static void test(const char *what, LONG error)
{
    if (error) ++failures;
    printf("registry-paths: %s: %s (%ld)\n", what, error ? "FAILED" : "ok", error);
    fflush(stdout);
}

static LONG value_of(HKEY root, const char *name, DWORD wanted)
{
    DWORD data = 0, len = sizeof(data);
    HKEY key;
    LONG err = RegOpenKeyExA(root, name, 0, KEY_READ, &key);
    if (err) return err;
    err = RegQueryValueExA(key, "v", NULL, NULL, (BYTE *)&data, &len);
    RegCloseKey(key);
    return err ? err : data == wanted ? 0 : -1;
}

/* 0 if the refused file has left no key */
static LONG no_key(void)
{
    HKEY key;
    LONG err = RegOpenKeyExA(HKEY_LOCAL_MACHINE, REFUSED_KEY, 0, KEY_READ, &key);
    if (!err) RegCloseKey(key);
    return err == ERROR_FILE_NOT_FOUND ? 0 : err ? err : -2;
}

static LONG refused(const char *file, LONG wanted)
{
    LONG err = RegLoadKeyA(HKEY_LOCAL_MACHINE, REFUSED_KEY, file);
    return err == wanted ? no_key() : err ? err : -1;
}

static LONG make_by_path(void)
{
    static WCHAR path[400];
    UNICODE_STRING user, name, value;
    OBJECT_ATTRIBUTES attr;
    DWORD data = 7;
    HANDLE key;
    NTSTATUS status = RtlFormatCurrentUserKeyPath(&user);
    if (status) return status;
    lstrcpynW(path, user.Buffer, user.Length / sizeof(WCHAR) + 1);
    lstrcatW(path, L"\\Software\\0 registry-paths");
    RtlInitUnicodeString(&name, path);
    RtlInitUnicodeString(&value, L"v");
    InitializeObjectAttributes(&attr, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if ((status = NtCreateKey(&key, KEY_ALL_ACCESS, &attr, 0, NULL, 0, NULL))) return status;
    status = NtSetValueKey(key, &value, 0, REG_DWORD, &data, sizeof(data));
    NtClose(key);
    return status;
}

int main(int argc, char **argv)
{
    const int set = argc > 1 && !strcmp(argv[1], "set");
    DWORD data = 9;
    HKEY key, child;
    BOOLEAN old;
    LONG err;
    FILE *text;

    if (!set && (argc < 2 || strcmp(argv[1], "check"))) { puts("registry-paths.exe set [SECONDS] | check"); return 2; }
    RtlAdjustPrivilege(17 /* SeBackupPrivilege */, TRUE, FALSE, &old);
    RtlAdjustPrivilege(18 /* SeRestorePrivilege */, TRUE, FALSE, &old);
    if (set)
    {
        RegDeleteTreeA(HKEY_CURRENT_USER, USER_KEY);
        RegDeleteTreeA(HKEY_LOCAL_MACHINE, LOADED_KEY);
        RegDeleteTreeA(HKEY_LOCAL_MACHINE, REFUSED_KEY);
        DeleteFileA(FILE_NAME);
        if (!(text = fopen(TEXT_NAME, "w"))) { test("file that is no hive", GetLastError()); return 1; }
        fputs("no hive\n", text);
        fclose(text);
        if ((err = RegCreateKeyA(HKEY_LOCAL_MACHINE, TEMPLATE_KEY, &key))) { test("template", err); return 1; }
        RegSetValueExA(key, "v", 0, REG_DWORD, (BYTE *)&data, sizeof(data));
        test("file to load", RegSaveKeyA(key, FILE_NAME, NULL));
        RegCloseKey(key);
        RegDeleteTreeA(HKEY_LOCAL_MACHINE, TEMPLATE_KEY);
        Sleep(1000 * (argc > 2 ? atoi(argv[2]) : 65));

        test("key by its full path", make_by_path());
        test("loaded key", RegLoadKeyA(HKEY_LOCAL_MACHINE, LOADED_KEY, FILE_NAME));
        err = RegCreateKeyA(HKEY_USERS, PARENT_KEY, &key);
        if (!err) err = RegCreateKeyExA(key, "volatile", 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &child, NULL);
        test("volatile key in an empty one", err);
        test("load of a file that does not exist", refused("C:\\registry-paths.none", ERROR_FILE_NOT_FOUND));
        test("load of a file that is no hive", refused(TEXT_NAME, ERROR_NOT_REGISTRY_FILE));
        err = RegLoadKeyA(HKEY_LOCAL_MACHINE, LOADED_KEY, TEXT_NAME);
        test("the same into a key that exists", err == ERROR_NOT_REGISTRY_FILE ? value_of(HKEY_LOCAL_MACHINE, LOADED_KEY, 9) : err ? err : -1);
        printf(failures ? "registry-paths: %d failure(s)\n" : "registry-paths: set\n", failures);
        return failures != 0;
    }
    test("key by its full path", value_of(HKEY_CURRENT_USER, USER_KEY, 7));
    test("loaded key", value_of(HKEY_LOCAL_MACHINE, LOADED_KEY, 9));
    if (!(err = RegOpenKeyExA(HKEY_USERS, PARENT_KEY, 0, KEY_READ, &key)) && !RegOpenKeyExA(key, "volatile", 0, KEY_READ, &child)) err = -1;
    test("key without values that had a volatile one", err);
    test("no key of a file that is no hive", no_key());
    RegDeleteTreeA(HKEY_CURRENT_USER, USER_KEY);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, LOADED_KEY);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, REFUSED_KEY);
    RegDeleteTreeA(HKEY_USERS, PARENT_KEY);
    DeleteFileA(FILE_NAME);
    DeleteFileA(TEXT_NAME);
    printf(failures ? "registry-paths: %d failure(s)\n" : "registry-paths: ok\n", failures);
    return failures != 0;
}
