// cmsngshield.dll — 注入目标进程后，把该进程所有顶层窗口标记为
// WDA_EXCLUDEFROMCAPTURE(0x11)，使极域的 BitBlt(屏幕DC) / DXGI 桌面复制
// 采不到窗口内容。停止事件按 PID 区分：Local\cmsng_shield_stop_<pid>
// 同时把每个窗口的设置结果与回读值写入 %TEMP%\cmsng_shield_<pid>.log 便于验证。
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>

static WCHAR g_stopName[64];
static WCHAR g_logPath[MAX_PATH];
static WCHAR g_pidFile[MAX_PATH];
static DWORD g_mode = 0x00000011;   // WDA_EXCLUDEFROMCAPTURE
static int   g_round = 0;
static bool  g_stop = false;

// 全局停止事件：主机端「撤销窗屏蔽」把它置位，所有被注入进程一起恢复
static const WCHAR* kGlobalStop = L"Local\\cmsng_shield_stop_all";

static void LogLine(const WCHAR* fmt, ...) {
    WCHAR buf[512];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfW(buf, fmt, ap);
    va_end(ap);

    HANDLE f = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(f, buf, (DWORD)(wcslen(buf) * sizeof(WCHAR)), &w, nullptr);
    WriteFile(f, L"\r\n", 2, &w, nullptr);
    CloseHandle(f);
}

static BOOL CALLBACK ApplyOne(HWND h, LPARAM lp) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    if (!IsWindowVisible(h)) return TRUE;

    DWORD want = (DWORD)lp;
    BOOL  setOk = SetWindowDisplayAffinity(h, want);
    DWORD readback = 0xFFFFFFFF;
    GetWindowDisplayAffinity(h, &readback);

    if (g_round == 0) {
        WCHAR cls[128]{}; WCHAR ttl[128]{};
        GetClassNameW(h, cls, 128);
        GetWindowTextW(h, ttl, 128);
        LogLine(L"hwnd=0x%p class=%s title=%s set=%d want=0x%X readback=0x%X %s",
                (void*)h, cls, ttl, setOk ? 1 : 0, want, readback,
                (setOk && readback == want) ? L"OK" : L"MISMATCH");
    }
    return TRUE;
}

static void ApplyAll(DWORD mode) {
    EnumWindows(ApplyOne, (LPARAM)mode);
}

static DWORD WINAPI Worker(LPVOID) {
    LogLine(L"--- shield start pid=%u mode=0x%X ---", (unsigned)GetCurrentProcessId(), g_mode);
    ApplyAll(g_mode);
    g_round++;

    for (;;) {
        // 两个停止信号：全局（一次撤掉所有注入）与按 PID（只撤自己）
        HANDLE ev = OpenEventW(SYNCHRONIZE, FALSE, kGlobalStop);
        if (ev) { CloseHandle(ev); g_stop = true; }
        if (!g_stop) {
            HANDLE ev2 = OpenEventW(SYNCHRONIZE, FALSE, g_stopName);
            if (ev2) { CloseHandle(ev2); g_stop = true; }
        }
        if (g_stop) {
            ApplyAll(0 /*WDA_NONE*/);
            LogLine(L"--- shield stop, restored WDA_NONE ---");
            break;
        }
        Sleep(900);
        ApplyAll(g_mode);      // 窗口可能被重建，持续套用
    }
    FreeLibraryAndExitThread(GetModuleHandleW(nullptr), 0);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        DWORD pid = GetCurrentProcessId();
        wsprintfW(g_stopName, L"Local\\cmsng_shield_stop_%u", (unsigned)pid);

        WCHAR tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        wsprintfW(g_logPath, L"%scmsng_shield_%u.log", tmp, (unsigned)pid);

        HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
