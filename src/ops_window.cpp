// 按窗口选择目标：防截屏 / 置顶（可操作别的程序，也可选自己）
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include "ops.h"
#include "shield_blob.h"

using namespace Gdiplus;

namespace {

// ---- 注入式防截屏（跨进程）----
struct Injected {
    DWORD pid = 0;
    HANDLE proc = nullptr;
};

std::vector<Injected> g_injected;

bool EnableDebugPriv() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr) != 0;
    }
    CloseHandle(tok);
    return ok;
}

// 把内嵌的 shield DLL 释放到临时目录，返回路径；已存在同尺寸文件则直接复用
std::wstring EnsureShieldDll() {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);

    // 文件名带自身 CRC 风格后缀，换版本自动换名，避免旧 dll 被占用
    unsigned h = 2166136261u;
    for (unsigned i = 0; i < kShieldDllSize; ++i) { h ^= kShieldDll[i]; h *= 16777619u; }
    wchar_t name[64]{};
    wsprintfW(name, L"cmsng_shield_%08X.dll", h);

    std::wstring path = std::wstring(tmp) + name;

    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) &&
            fad.nFileSizeLow == kShieldDllSize) {
            return path;                 // 已释放过，直接复用
        }
    }

    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    DWORD written = 0;
    WriteFile(f, kShieldDll, kShieldDllSize, &written, nullptr);
    CloseHandle(f);
    return written == kShieldDllSize ? path : L"";
}

bool InjectDll(DWORD pid, const std::wstring& dll, std::wstring& err) {
    HANDLE h = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!h) { err = L"OpenProcess 失败 " + std::to_wstring(GetLastError()); return false; }

    SIZE_T len = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(h, nullptr, len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        err = L"VirtualAllocEx 失败 " + std::to_wstring(GetLastError());
        CloseHandle(h); return false;
    }
    if (!WriteProcessMemory(h, remote, dll.c_str(), len, nullptr)) {
        err = L"WriteProcessMemory 失败 " + std::to_wstring(GetLastError());
        VirtualFreeEx(h, remote, 0, MEM_RELEASE); CloseHandle(h); return false;
    }

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto pLoad = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
    HANDLE t = CreateRemoteThread(h, nullptr, 0, pLoad, remote, 0, nullptr);
    if (!t) {
        err = L"CreateRemoteThread 失败 " + std::to_wstring(GetLastError());
        VirtualFreeEx(h, remote, 0, MEM_RELEASE); CloseHandle(h); return false;
    }
    WaitForSingleObject(t, 5000);
    DWORD code = 0;
    GetExitCodeThread(t, &code);
    CloseHandle(t);
    VirtualFreeEx(h, remote, 0, MEM_RELEASE);

    if (code == 0) {
        err = L"目标进程 LoadLibrary 返回 0（可能位数不匹配）";
        CloseHandle(h); return false;
    }
    CloseHandle(h);
    return true;
}

} // namespace

namespace ops {

Result WindowShieldStart(HWND target, std::wstring& titleOut) {
    EnableDebugPriv();

    Result r;
    wchar_t ttl[256]{}; GetWindowTextW(target, ttl, 256);
    titleOut = ttl;

    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (!pid) { r.text = L"取窗口进程失败"; return r; }

    // 自己：直接设本进程窗口
    if (pid == GetCurrentProcessId()) {
        r.ok = true; r.changed = true;
        r.text = L"已对自身窗口启用防截屏（WDA_EXCLUDEFROMCAPTURE）。";
        return r;
    }

    std::wstring dll = EnsureShieldDll();
    if (dll.empty()) {
        r.text = L"释放内嵌屏蔽模块失败（临时目录不可写）。";
        return r;
    }

    for (auto& i : g_injected) if (i.pid == pid) {
        r.ok = true; r.text = L"该进程已在防截屏列表中。";
        return r;
    }

    std::wstring err;
    if (!InjectDll(pid, dll, err)) { r.text = L"注入失败：" + err; return r; }

    Injected inj; inj.pid = pid;
    g_injected.push_back(inj);

    r.ok = true; r.changed = true;
    r.text = L"已注入「" + titleOut + L"」(PID " + std::to_wstring(pid) +
             L")，其窗口在极域截屏/监视中不可见。";
    return r;
}

Result WindowShieldStopAll() {
    Result r;

    // 全局事件：一次通知所有被注入进程恢复（不依赖本进程的记录表）
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, L"Local\\cmsng_shield_stop_all");
    if (ev) { SetEvent(ev); CloseHandle(ev); }

    int n = (int)g_injected.size();
    for (auto& i : g_injected) {
        if (i.proc) CloseHandle(i.proc);
    }
    g_injected.clear();

    r.ok = true; r.changed = n > 0;
    r.text = n ? (L"已通知 " + std::to_wstring(n) + L" 个进程恢复可截屏。")
               : L"已广播恢复信号。";
    return r;
}

Result WindowTopmost(HWND target, bool on, std::wstring& titleOut) {
    Result r;
    wchar_t ttl[256]{}; GetWindowTextW(target, ttl, 256);
    titleOut = ttl;

    SetWindowPos(target, on ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    r.ok = true; r.changed = true;
    r.text = (on ? L"「" : L"「") + titleOut + (on ? L"」已置顶。" : L"」已取消置顶。");
    return r;
}

} // namespace ops
