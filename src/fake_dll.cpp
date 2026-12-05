// cmsngfake.dll — 注入到「采集方」进程（student.exe / screen-pen.exe / 等）后，
// 劫持其 GDI 采集调用：BitBlt / StretchBlt / PrintWindow。
// 屏幕 DC 作为源时，改写目标 DC 的内容为指定图片或纯黑。
//
// 关键点：本机显示完全不受影响（我们不画任何覆盖窗口），
//         只有"被采集出去"的那份像素被替换。
//
// 配置：%TEMP%\cmsng_fake.cfg（UTF-16LE）
//   第一行 black | image
//   第二行为图片绝对路径
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <gdiplus.h>
#include <tlhelp32.h>
#include <string>
#include <vector>

using namespace Gdiplus;

namespace {

typedef BOOL(WINAPI* PFN_BitBlt)(HDC, int, int, int, int, HDC, int, int, DWORD);
typedef BOOL(WINAPI* PFN_StretchBlt)(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
typedef BOOL(WINAPI* PFN_PrintWindow)(HWND, HDC, UINT);

PFN_BitBlt      g_realBitBlt = nullptr;
PFN_StretchBlt  g_realStretch = nullptr;
PFN_PrintWindow g_realPrint = nullptr;

bool g_verbose = false;          // 诊断日志开关（环境变量 CMSNG_FAKE_VERBOSE=1）

bool          g_black = true;
bool          g_ready = true;    // 默认就生效：无配置时按黑屏处理，绝不泄露真实画面
HBITMAP       g_bmp   = nullptr;
int           g_bw = 0, g_bh = 0;
HDC           g_memDC = nullptr;
HBRUSH        g_blackBrush = nullptr;

// ---------- 配置 ----------
std::wstring TempFile(const wchar_t* name) {
    // 用 ProgramData：SYSTEM 会话与服务进程也能读到同一份配置
    wchar_t dir[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"ProgramData", dir, MAX_PATH);
    std::wstring base = (n && n < MAX_PATH) ? std::wstring(dir) : std::wstring(L"C:\\ProgramData");
    if (!base.empty() && (base.back() == L'\\')) base.pop_back();
    return base + L"\\" + name;
}

void LoadConfig() {
    // 释放上一份资源，避免热更新反复换图时泄漏 GDI 对象
    if (g_memDC) { DeleteDC(g_memDC); g_memDC = nullptr; }
    if (g_bmp)   { DeleteObject(g_bmp); g_bmp = nullptr; }
    g_bw = g_bh = 0;
    g_black = true;
    g_ready = true;

    std::wstring cfg = TempFile(L"cmsng_fake.cfg");
    HANDLE f = CreateFileW(cfg.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;   // 没有配置：默认黑屏，不泄露真实画面

    DWORD size = GetFileSize(f, nullptr);
    if (size == 0 || size > 8192) { CloseHandle(f); return; }

    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1);
    DWORD got = 0;
    ReadFile(f, buf.data(), size, &got, nullptr);
    CloseHandle(f);
    buf[got / sizeof(wchar_t)] = 0;

    std::wstring all(buf.data());
    size_t nl = all.find(L'\n');
    std::wstring head = (nl == std::wstring::npos) ? all : all.substr(0, nl);
    std::wstring path = (nl == std::wstring::npos) ? L"" : all.substr(nl + 1);

    while (!head.empty() && (head.back() == L'\r' || head.back() == L' ')) head.pop_back();
    while (!path.empty() && (path.back() == L'\r' || path.back() == L'\n' || path.back() == L' ')) path.pop_back();

    if (head == L"black") { return; }

    if (head == L"image" && !path.empty()) {
        Bitmap src(path.c_str());
        if (src.GetLastStatus() == Ok) {
            HBITMAP hb = nullptr;
            src.GetHBITMAP(Color(255, 0, 0, 0), &hb);
            if (hb) {
                BITMAP bm{};
                GetObjectW(hb, sizeof(bm), &bm);
                HDC ref = GetDC(nullptr);
                HDC mem = CreateCompatibleDC(ref);
                ReleaseDC(nullptr, ref);
                if (mem) {
                    SelectObject(mem, hb);
                    g_bmp = hb; g_memDC = mem;
                    g_bw = bm.bmWidth; g_bh = bm.bmHeight;
                    g_black = false;
                    return;
                }
                DeleteObject(hb);
            }
        }
    }
    // 配置无效时退回纯黑，至少不泄露真实画面
}

// ---------- 诊断日志 ----------
static WCHAR g_logPath[MAX_PATH];

static void FLog(const WCHAR* fmt, ...) {
    if (!g_logPath[0]) return;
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

// ---------- 判断"源 DC 是不是屏幕" ----------
// 判据要点（踩过的坑）：
//  * GetDC(NULL) 的屏幕 DC，WindowFromDC 返回**桌面窗口**句柄，不是 NULL；
//  * 内存 DC（CreateCompatibleDC）WindowFromDC 返回 NULL —— 必须判否，
//    否则 DrawFake 里的 StretchBlt 会再次命中钩子，无限递归把进程搞崩。
bool IsScreenDC(HDC dc) {
    if (!dc) return false;

    // 屏幕 DC 一定挂着桌面窗口；窗口 DC 挂着那个窗口；内存 DC 是 NULL
    HWND owner = WindowFromDC(dc);
    if (!owner) return false;

    int tech = GetDeviceCaps(dc, TECHNOLOGY);
    if (tech != DT_RASDISPLAY) return false;

    int w = GetDeviceCaps(dc, HORZRES);
    int h = GetDeviceCaps(dc, VERTRES);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);

    bool fullscreen = (w >= sw - 8 && h >= sh - 8);
    bool ok = (owner == GetDesktopWindow()) || fullscreen;

    if (g_verbose) {
        FLog(L"IsScreenDC tech=%d dev=%dx%d sys=%dx%d owner=%p -> %d",
             tech, w, h, sw, sh, (void*)owner, ok ? 1 : 0);
    }
    return ok;
}

// ---------- 把假画面画进目标 DC ----------
// 注意：这里必须走 g_realStretch（原始 StretchBlt 地址）。
// 直接调用 StretchBlt 会命中我们自己的 IAT 补丁 → 无限递归 → 进程崩溃。
void DrawFake(HDC dc, int x, int y, int cx, int cy) {
    if (!dc || cx <= 0 || cy <= 0) return;

    if (!g_blackBrush) g_blackBrush = CreateSolidBrush(RGB(0, 0, 0));

    if (g_black || !g_memDC || !g_bw || !g_bh) {
        RECT rc{ x, y, x + cx, y + cy };
        FillRect(dc, &rc, g_blackBrush);
        return;
    }

    // cover 裁切：等比放大后居中，超出部分裁掉
    double s = (double)cx / g_bw;
    double s2 = (double)cy / g_bh;
    if (s2 > s) s = s2;
    int dw = (int)(g_bw * s + 0.5);
    int dh = (int)(g_bh * s + 0.5);
    int ox = x + (cx - dw) / 2;
    int oy = y + (cy - dh) / 2;

    // 先把整块涂黑，避免图片比例与屏幕不一致时露出真实内容
    RECT full{ x, y, x + cx, y + cy };
    FillRect(dc, &full, g_blackBrush);

    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);

    if (g_realStretch) {
        g_realStretch(dc, ox, oy, dw, dh, g_memDC, 0, 0, g_bw, g_bh, SRCCOPY);
    }
}

// ---------- 三个被劫持的函数 ----------
BOOL WINAPI HookBitBlt(HDC dst, int x, int y, int cx, int cy,
                       HDC src, int sx, int sy, DWORD rop) {
    if (!g_realBitBlt) g_realBitBlt = (PFN_BitBlt)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "BitBlt");
    if (g_ready && IsScreenDC(src)) {
        if (g_verbose) FLog(L"HOOK BitBlt hit dst=%p src=%p %dx%d", (void*)dst, (void*)src, cx, cy);
        DrawFake(dst, x, y, cx, cy);
        return TRUE;
    }
    return g_realBitBlt ? g_realBitBlt(dst, x, y, cx, cy, src, sx, sy, rop) : FALSE;
}

BOOL WINAPI HookStretchBlt(HDC dst, int x, int y, int cx, int cy,
                           HDC src, int sx, int sy, int sw, int sh, DWORD rop) {
    if (g_ready && IsScreenDC(src)) {
        DrawFake(dst, x, y, cx, cy);
        return TRUE;
    }
    if (!g_realStretch) g_realStretch = (PFN_StretchBlt)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "StretchBlt");
    return g_realStretch ? g_realStretch(dst, x, y, cx, cy, src, sx, sy, sw, sh, rop) : FALSE;
}

BOOL WINAPI HookPrintWindow(HWND hwnd, HDC dc, UINT flags) {
    if (g_ready) {
        int w = GetDeviceCaps(dc, HORZRES);
        int h = GetDeviceCaps(dc, VERTRES);
        if (w <= 0 || h <= 0) {
            RECT rc{}; GetClientRect(hwnd, &rc);
            w = rc.right; h = rc.bottom;
        }
        DrawFake(dc, 0, 0, w, h);
        return TRUE;
    }
    if (!g_realPrint) g_realPrint = (PFN_PrintWindow)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PrintWindow");
    return g_realPrint ? g_realPrint(hwnd, dc, flags) : FALSE;
}

// ---------- IAT 修补 ----------
struct Patch { const char* dll; const char* fn; void* mine; void* real; };

void PatchModuleIat(HMODULE mod, Patch* list, int n, const wchar_t* modName) {
    auto* base = (BYTE*)mod;
    auto* dos  = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    DWORD impRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!impRva) return;

    auto* desc = (IMAGE_IMPORT_DESCRIPTOR*)(base + impRva);
    for (; desc->Name; ++desc) {
        const char* dllName = (const char*)(base + desc->Name);
        bool match = false;
        for (int i = 0; i < n; ++i) {
            if (_stricmp(dllName, list[i].dll) == 0) { match = true; break; }
        }
        if (!match) continue;
        FLog(L"patch %s : import %S", modName, dllName);

        auto* thunk = (IMAGE_THUNK_DATA*)(base + desc->FirstThunk);
        for (; thunk->u1.Function; ++thunk) {
            void** slot = (void**)&thunk->u1.Function;
            for (int i = 0; i < n; ++i) {
                if (*slot == list[i].real && list[i].real) {
                    DWORD old = 0;
                    VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old);
                    *slot = list[i].mine;
                    VirtualProtect(slot, sizeof(void*), old, &old);
                    FLog(L"  patched %S", list[i].fn);
                    break;
                }
            }
        }
    }
}

void PatchAll(Patch* list, int n, bool verbose) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) { FLog(L"snapshot failed %lu", GetLastError()); return; }
    MODULEENTRY32W me{ sizeof(me) };
    if (Module32FirstW(snap, &me)) {
        do {
            if (!me.hModule) continue;
            if (verbose) FLog(L"module %s", me.szModule);
            PatchModuleIat(me.hModule, list, n, me.szModule);
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
}

DWORD WINAPI Worker(LPVOID) {
    WCHAR tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    wsprintfW(g_logPath, L"%scmsng_fake_%u.log", tmp, (unsigned)GetCurrentProcessId());
    FLog(L"=== fake dll loaded pid=%u ===", (unsigned)GetCurrentProcessId());
    { wchar_t v[8]{}; if (GetEnvironmentVariableW(L"CMSNG_FAKE_VERBOSE", v, 8) && v[0] == L'1') g_verbose = true; }

    LoadConfig();
    FLog(L"config: black=%d ready=%d bmp=%p %dx%d", g_black ? 1 : 0, g_ready ? 1 : 0, (void*)g_bmp, g_bw, g_bh);

    g_realBitBlt  = (PFN_BitBlt)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "BitBlt");
    g_realStretch = (PFN_StretchBlt)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "StretchBlt");
    g_realPrint   = (PFN_PrintWindow)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PrintWindow");
    FLog(L"reals: BitBlt=%p Stretch=%p PrintWindow=%p",
         (void*)g_realBitBlt, (void*)g_realStretch, (void*)g_realPrint);

    Patch list[] = {
        { "GDI32.dll", "BitBlt",     (void*)&HookBitBlt,    (void*)g_realBitBlt  },
        { "GDI32.dll", "StretchBlt", (void*)&HookStretchBlt,   (void*)g_realStretch },
        { "USER32.dll","PrintWindow",(void*)&HookPrintWindow,(void*)g_realPrint  },
    };

    static int round = 0;
    static FILETIME cfgTime{};
    for (;;) {
        PatchAll(list, 3, round == 0);              // 反复打，兼容运行期新加载的模块
        round++;

        // 配置热更新：图片/黑屏随时可换，无需重启被注入的进程
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        std::wstring cfg = TempFile(L"cmsng_fake.cfg");
        if (GetFileAttributesExW(cfg.c_str(), GetFileExInfoStandard, &fad)) {
            if (CompareFileTime(&fad.ftLastWriteTime, &cfgTime) != 0) {
                cfgTime = fad.ftLastWriteTime;
                if (round > 1) { LoadConfig(); FLog(L"reload: black=%d bmp=%p %dx%d", g_black ? 1 : 0, (void*)g_bmp, g_bw, g_bh); }
            }
        }

        HANDLE stop = OpenEventW(SYNCHRONIZE, FALSE, L"Global\\cmsng_fake_stop_all");
        if (stop) { CloseHandle(stop); break; }
        Sleep(700);
    }

    // 恢复
    Patch restore[] = {
        { "GDI32.dll", "BitBlt",     (void*)g_realBitBlt,  (void*)&HookBitBlt    },
        { "GDI32.dll", "StretchBlt", (void*)g_realStretch, (void*)&HookStretchBlt   },
        { "USER32.dll","PrintWindow",(void*)g_realPrint,   (void*)&HookPrintWindow },
    };
    PatchAll(restore, 3, false);
    FreeLibraryAndExitThread(GetModuleHandleW(nullptr), 0);
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
