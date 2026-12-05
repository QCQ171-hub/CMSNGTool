// 功能自检：不依赖界面点击，直接调 ops 层验证注入式防截屏
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <string>
#include "ops.h"

static bool HasModule(DWORD pid, const wchar_t* needle) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{ sizeof(me) };
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (wcsstr(me.szModule, needle)) { found = true; break; }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) { wprintf(L"usage: selftest.exe <exe-name-without-.exe>\n"); return 2; }
    std::wstring want = argv[1];

    struct Ctx { const std::wstring* want; HWND hw; } ctx{ &want, nullptr };
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = (Ctx*)lp;
        if (!IsWindowVisible(h)) return TRUE;
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        wchar_t buf[MAX_PATH]{};
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!p) return TRUE;
        DWORD sz = MAX_PATH;
        QueryFullProcessImageNameW(p, 0, buf, &sz);
        CloseHandle(p);
        std::wstring path(buf, sz);
        size_t slash = path.find_last_of(L"\\/");
        std::wstring base = slash == std::wstring::npos ? path : path.substr(slash + 1);
        if (base.size() > 4) base = base.substr(0, base.size() - 4);
        if (_wcsicmp(base.c_str(), c->want->c_str()) == 0) { c->hw = h; return FALSE; }
        return TRUE;
    }, (LPARAM)&ctx);

    if (!ctx.hw) { wprintf(L"[FAIL] 没找到 %s 的可见窗口\n", want.c_str()); return 3; }

    DWORD pid = 0;
    GetWindowThreadProcessId(ctx.hw, &pid);
    wprintf(L"[info] 目标窗口 0x%p pid=%u\n", (void*)ctx.hw, pid);
    wprintf(L"[info] 注入前模块存在? %s\n", HasModule(pid, L"cmsng_shield") ? L"yes" : L"no");

    std::wstring title;
    ops::Result r = ops::WindowShieldStart(ctx.hw, title);
    wprintf(L"[%s] %s\n", r.ok ? L"OK" : L"FAIL", r.text.c_str());

    Sleep(1500);
    bool loaded = HasModule(pid, L"cmsng_shield");
    wprintf(L"[check] 注入后模块存在? %s\n", loaded ? L"yes" : L"no");

    DWORD aff = 0;
    // 跨进程读不到 WDA，只能靠模块加载 + 目标进程内部逻辑推断
    wprintf(L"[note] WDA 状态只能在目标进程内查询，本测试以模块加载为准\n");

    if (argc > 2 && wcscmp(argv[2], L"--stop") == 0) {
        ops::Result s = ops::WindowShieldStopAll();
        wprintf(L"[stop] %s\n", s.text.c_str());
        Sleep(1500);
        wprintf(L"[check] 停止后模块仍在? %s（DLL 不会卸载，但 WDA 已置 0）\n",
                HasModule(pid, L"cmsng_shield") ? L"yes" : L"no");
    }

    return loaded ? 0 : 1;
}
