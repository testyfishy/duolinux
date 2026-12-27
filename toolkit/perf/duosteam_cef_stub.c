/*
 * duosteam_cef_stub.c — Ultra-lightweight (<16 KiB) ToS-Clean Win64 Zero-CEF Stub
 *
 * Purpose:
 *   Suppresses Valve Steam's ~2.1-3.3 GiB Chromium 126 steamwebhelper.exe browser
 *   runtime inside DuoSteam's steam-real-prefix WITHOUT modifying a single byte
 *   of steam.exe, steamwebhelper.exe, or any game binary on disk.
 *
 *   Redirected transparently at runtime inside steam-real-prefix via
 *   libduo_cef_guard.so (LD_PRELOAD open/openat/stat guard scoped strictly to
 *   steamwebhelper.exe read-only opens) and Wine IFEO registry key.
 *
 *   Behavior:
 *     - GUI subsystem PE32+ (zero console window / zero conhost.exe).
 *     - Sets Linux thread comm to "duosteam_cef_st" via SetThreadDescription()
 *       so duosteam-real-ctl accurately counts stubCount=1 / cefCount=0.
 *     - Monitors parent steam.exe exit via OpenProcess(SYNCHRONIZE) +
 *       WaitForSingleObject(INFINITE), consuming 0.0% CPU / <2 MiB RSS, and
 *       exits cleanly on steam -shutdown or wineserver -k.
 *
 * Test / diagnostic flags (parsed from command line):
 *   --probe              Exit 0 immediately (PE load smoke test)
 *   --parent-pid=<N>     Monitor specific Win32 PID instead of parent PID
 *   -steampid=<N>        Valve Steam parent PID argument (auto-recognized)
 *   --timeout-ms=<N>     Cap wait duration to N ms (default: INFINITE)
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>

typedef LONG NTSTATUS;

typedef struct _DUO_PROCESS_BASIC_INFORMATION {
    NTSTATUS ExitStatus;
    void *PebBaseAddress;
    ULONG_PTR AffinityMask;
    LONG BasePriority;
    ULONG_PTR UniqueProcessId;
    ULONG_PTR InheritedFromUniqueProcessId;
} DUO_PROCESS_BASIC_INFORMATION;

_Static_assert(sizeof(DUO_PROCESS_BASIC_INFORMATION) == 48,
               "PROCESS_BASIC_INFORMATION must match Win64 layout");

typedef NTSTATUS (NTAPI *PFN_NtQueryInformationProcess)(
    HANDLE ProcessHandle,
    ULONG ProcessInformationClass,
    PVOID ProcessInformation,
    ULONG ProcessInformationLength,
    PULONG ReturnLength
);

typedef HRESULT (WINAPI *PFN_SetThreadDescription)(
    HANDLE hThread,
    PCWSTR lpThreadDescription
);

static void zero_mem(void *dst, SIZE_T len) {
    volatile unsigned char *p = (volatile unsigned char *)dst;
    while (len--) {
        *p++ = 0;
    }
}

static const char *find_substr_ascii(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) {
        return NULL;
    }
    for (const char *h = hay; *h; ++h) {
        const char *a = h;
        const char *b = needle;
        while (*a && *b && *a == *b) {
            ++a;
            ++b;
        }
        if (*b == '\0') {
            return h;
        }
    }
    return NULL;
}

static int parse_u32_after(const char *cmd, const char *prefix, DWORD *out_val) {
    const char *p = find_substr_ascii(cmd, prefix);
    if (!p) {
        return 0;
    }
    while (*prefix) {
        ++p;
        ++prefix;
    }
    if (*p < '0' || *p > '9') {
        return 0;
    }
    DWORD val = 0;
    while (*p >= '0' && *p <= '9') {
        DWORD digit = (DWORD)(*p - '0');
        if (val > (0xFFFFFFFFu - digit) / 10u) {
            val = 0xFFFFFFFFu;
            break;
        }
        val = val * 10u + digit;
        ++p;
    }
    *out_val = val;
    return 1;
}

static int wide_ieq_ascii(const WCHAR *w, const char *ascii) {
    while (*w && *ascii) {
        WCHAR cw = *w++;
        unsigned char ca = (unsigned char)*ascii++;
        if (cw >= L'A' && cw <= L'Z') {
            cw = (WCHAR)(cw - L'A' + L'a');
        }
        if (ca >= 'A' && ca <= 'Z') {
            ca = (unsigned char)(ca - 'A' + 'a');
        }
        if (cw != (WCHAR)ca) {
            return 0;
        }
    }
    return (*w == 0 && *ascii == 0);
}

static void tag_stub_thread_name(void) {
    /* On Wine 11.x, SetThreadDescription updates Linux /proc/<pid>/comm via PR_SET_NAME. */
    HMODULE hMod = GetModuleHandleA("kernelbase.dll");
    if (!hMod) {
        hMod = GetModuleHandleA("kernel32.dll");
    }
    if (!hMod) {
        return;
    }
    PFN_SetThreadDescription pfnSet =
        (PFN_SetThreadDescription)(void *)GetProcAddress(hMod, "SetThreadDescription");
    if (pfnSet) {
        pfnSet(GetCurrentThread(), L"duosteam_cef_st");
    }
}

static DWORD get_parent_pid_ntdll(void) {
    HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
    if (!hNtdll) {
        return 0;
    }
    PFN_NtQueryInformationProcess pfnQuery =
        (PFN_NtQueryInformationProcess)(void *)GetProcAddress(hNtdll, "NtQueryInformationProcess");
    if (!pfnQuery) {
        return 0;
    }
    DUO_PROCESS_BASIC_INFORMATION pbi;
    zero_mem(&pbi, sizeof(pbi));
    ULONG ret_len = 0;
    NTSTATUS st = pfnQuery(GetCurrentProcess(), 0 /* ProcessBasicInformation */,
                           &pbi, (ULONG)sizeof(pbi), &ret_len);
    if (st != 0) {
        return 0;
    }
    return (DWORD)pbi.InheritedFromUniqueProcessId;
}

static DWORD get_parent_pid_toolhelp(DWORD my_pid) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    PROCESSENTRY32W pe;
    zero_mem(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    DWORD parent_pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == my_pid) {
                parent_pid = pe.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return parent_pid;
}

static DWORD find_steam_exe_pid(DWORD my_pid) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    PROCESSENTRY32W pe;
    zero_mem(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    DWORD found = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID != my_pid && wide_ieq_ascii(pe.szExeFile, "steam.exe")) {
                found = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static int pid_exists_toolhelp(DWORD target_pid) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    PROCESSENTRY32W pe;
    zero_mem(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    int alive = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == target_pid) {
                alive = 1;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return alive;
}

void WinMainCRTStartup(void) {
    const char *cmd = GetCommandLineA();
    if (cmd && (find_substr_ascii(cmd, "--probe") != NULL ||
                find_substr_ascii(cmd, "--exit-immediately") != NULL)) {
        ExitProcess(0);
    }

    tag_stub_thread_name();

    DWORD wait_ms = INFINITE;
    if (cmd) {
        DWORD parsed_timeout = 0;
        if (parse_u32_after(cmd, "--timeout-ms=", &parsed_timeout)) {
            wait_ms = parsed_timeout;
        }
    }

    DWORD my_pid = GetCurrentProcessId();
    DWORD target_pid = 0;
    if (cmd) {
        if (!parse_u32_after(cmd, "--parent-pid=", &target_pid)) {
            parse_u32_after(cmd, "-steampid=", &target_pid);
        }
    }
    if (target_pid == 0 || target_pid == my_pid) {
        target_pid = get_parent_pid_ntdll();
    }
    if (target_pid == 0 || target_pid == my_pid) {
        target_pid = get_parent_pid_toolhelp(my_pid);
    }
    if (target_pid == 0 || target_pid == my_pid) {
        target_pid = find_steam_exe_pid(my_pid);
    }

    if (target_pid != 0 && target_pid != my_pid) {
        HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, target_pid);
        if (hParent != NULL) {
            WaitForSingleObject(hParent, wait_ms);
            CloseHandle(hParent);
            ExitProcess(0);
        }
        if (GetLastError() == ERROR_ACCESS_DENIED) {
            DWORD elapsed = 0;
            while (pid_exists_toolhelp(target_pid)) {
                DWORD step = 2000u;
                if (wait_ms != INFINITE) {
                    if (elapsed >= wait_ms) {
                        break;
                    }
                    if (wait_ms - elapsed < step) {
                        step = wait_ms - elapsed;
                    }
                }
                Sleep(step);
                if (wait_ms != INFINITE) {
                    elapsed += step;
                }
            }
        }
        ExitProcess(0);
    }

    /* No parent or steam.exe found: only sleep if an explicit test timeout was requested. */
    if (wait_ms != INFINITE && wait_ms > 0) {
        Sleep(wait_ms);
    }
    ExitProcess(0);
}
