// ops_screen.cpp — 采集侧画面替换（不对本机屏幕做任何修改）
//
// 思路：极域/监控端是"采集方"。把 cmsngfake.dll 注入到采集进程里，
//       劫持它的 BitBlt / StretchBlt / PrintWindow，凡是源 DC 是屏幕的，
//       都替换成指定图片或纯黑。
//
// 本机显示 100% 不受影响：我们不创建任何覆盖窗口、不改桌面 DC。
// 只有"被采集出去的那份像素"被换掉，所以教师端看到黑屏/指定图片，
// 而学生本机照常操作。
//
// 配置走 C:\ProgramData\cmsng_fake.cfg（UTF-16LE），DLL 热更新；
// 停止走全局事件 Global\cmsng_fake_stop_all。
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include "ops.h"
#include "fake_blob.h"

namespace {

struct Target {
    DWORD pid = 0;
    HANDLE proc = nullptr;
};

std::vector<Target> g_targets;
bool g_active = false;
bool g_black = true;
std::wstring g_imagePath;

const wchar_t* kCollectors[] = {
    L"student.exe",
    L"screen-pen.exe",
    L"libcastng.dll",
    L"cast-player.exe",
    L"teacher.exe",
    L"teacher-service.exe",
};

bool IsCollector(const wchar_t* name) {
    for (auto* n : kCollectors) {
        if (_wcsicmp(name, n) == 0) return true;
    }

    // 额外目标：环境变量 CMSNG_FAKE_EXTRA=a.exe;b.exe（自测与特殊部署用）
    static std::wstring extra;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        wchar_t buf[1024]{};
        DWORD n = GetEnvironmentVariableW(L"CMSNG_FAKE_EXTRA", buf, 1024);
        if (n && n < 1024) extra = buf;
    }
    if (!extra.empty()) {
        size_t pos = 0;
        while (pos <= extra.size()) {
            size_t sep = extra.find(L';', pos);
            std::wstring one = extra.substr(pos, sep == std::wstring::npos ? std::wstring::npos : sep - pos);
            if (!one.empty() && _wcsicmp(one.c_str(), name) == 0) return true;
            if (sep == std::wstring::npos) break;
            pos = sep + 1;
        }
    }
    return false;
}

std::wstring ConfigPath() {
    wchar_t dir[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"ProgramData", dir, MAX_PATH);
    std::wstring base = (n && n < MAX_PATH) ? std::wstring(dir) : std::wstring(L"C:\\ProgramData");
    if (!base.empty() && base.back() == L'\\') base.pop_back();
    return base + L"\\cmsng_fake.cfg";
}

std::wstring EnsureFakeDll() {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);

    unsigned h = 2166136261u;
    for (unsigned i = 0; i < kFakeDllSize; ++i) { h ^= kFakeDll[i]; h *= 16777619u; }
    wchar_t name[64]{};
    wsprintfW(name, L"cmsng_fake_%08X.dll", h);

    std::wstring path = std::wstring(tmp) + name;

    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) &&
            fad.nFileSizeLow == kFakeDllSize) {
            return path;
        }
    }

    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    DWORD written = 0;
    WriteFile(f, kFakeDll, kFakeDllSize, &written, nullptr);
    CloseHandle(f);
    return written == kFakeDllSize ? path : L"";
}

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

// 写配置（UTF-16LE，第一行模式，第二行图片路径）
bool WriteConfig(bool black, const std::wstring& path) {
    std::wstring body = black ? L"black\r\n" : (L"image\r\n" + path + L"\r\n");

    HANDLE f = CreateFileW(ConfigPath().c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(f, body.data(), (DWORD)(body.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(f);
    return written == body.size() * sizeof(wchar_t);
}

bool InjectDll(DWORD pid, const std::wstring& dll, std::wstring& err) {
    HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!p) {
        err = L"OpenProcess 失败（错误 " + std::to_wstring(GetLastError()) + L"）";
        return false;
    }

    size_t bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(p, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) { err = L"VirtualAllocEx 失败"; CloseHandle(p); return false; }

    if (!WriteProcessMemory(p, remote, dll.c_str(), bytes, nullptr)) {
        err = L"WriteProcessMemory 失败"; VirtualFreeEx(p, remote, 0, MEM_RELEASE); CloseHandle(p);
        return false;
    }

    FARPROC load = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    if (!load) { err = L"取 LoadLibraryW 失败"; VirtualFreeEx(p, remote, 0, MEM_RELEASE); CloseHandle(p); return false; }

    HANDLE th = CreateRemoteThread(p, nullptr, 0, (LPTHREAD_START_ROUTINE)load, remote, 0, nullptr);
    if (!th) {
        err = L"CreateRemoteThread 失败（错误 " + std::to_wstring(GetLastError()) + L"，可能位数不匹配）";
        VirtualFreeEx(p, remote, 0, MEM_RELEASE); CloseHandle(p);
        return false;
    }

    WaitForSingleObject(th, 5000);
    DWORD code = 1;
    GetExitCodeThread(th, &code);
    CloseHandle(th);
    VirtualFreeEx(p, remote, 0, MEM_RELEASE);
    CloseHandle(p);

    if (code == 0) { err = L"LoadLibraryW 返回空（DLL 位数或依赖不匹配）"; return false; }
    return true;
}

// 枚举采集方进程并记录
int InjectAll(std::wstring& err, int& done, int& skipped) {
    std::wstring dll = EnsureFakeDll();
    if (dll.empty()) { err = L"释放内嵌采集劫持模块失败（临时目录不可写）。"; return 0; }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) { err = L"枚举进程失败。"; return 0; }

    PROCESSENTRY32W pe{ sizeof(pe) };
    if (Process32FirstW(snap, &pe)) {
        do {
            if (!IsCollector(pe.szExeFile)) continue;

            bool seen = false;
            for (auto& t : g_targets) if (t.pid == pe.th32ProcessID) { seen = true; break; }
            if (seen) { skipped++; continue; }

            std::wstring e;
            if (InjectDll(pe.th32ProcessID, dll, e)) {
                Target t; t.pid = pe.th32ProcessID;
                g_targets.push_back(t);
                done++;
            } else {
                if (!err.empty()) err += L"；";
                err += std::wstring(pe.szExeFile) + L"：" + e;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return done;
}

} // namespace

namespace ops {

bool FakeScreenActive() { return g_active; }

std::wstring FakeScreenImagePath() { return g_imagePath; }

Result FakeScreenImage(const std::wstring& path) {
    Result r;
    if (path.empty()) { r.text = L"没有选择图片。"; return r; }

    EnableDebugPriv();
    if (!WriteConfig(false, path)) {
        r.text = L"写配置失败（需要管理员权限写 C:\\ProgramData）。";
        return r;
    }

    int done = 0, skipped = 0;
    std::wstring err;
    InjectAll(err, done, skipped);

    g_black = false;
    g_imagePath = path;
    g_active = true;

    r.ok = true; r.changed = true;
    r.text = L"采集端已切换为指定图片（本机画面不受影响）。";
    if (done)    r.text += L" 注入 " + std::to_wstring(done) + L" 个进程。";
    if (skipped) r.text += L" 已在列表中 " + std::to_wstring(skipped) + L" 个。";
    if (!err.empty()) r.text += L" 未注入：" + err;
    if (!done && !skipped) r.text += L" 当前没有找到运行中的采集进程，配置已保存，启动后自动生效。";
    return r;
}

Result FakeScreenBlack() {
    Result r;
    EnableDebugPriv();
    if (!WriteConfig(true, L"")) {
        r.text = L"写配置失败（需要管理员权限写 C:\\ProgramData）。";
        return r;
    }

    int done = 0, skipped = 0;
    std::wstring err;
    InjectAll(err, done, skipped);

    g_black = true;
    g_imagePath.clear();
    g_active = true;

    r.ok = true; r.changed = true;
    r.text = L"采集端已切换为纯黑（本机画面不受影响）。";
    if (done)    r.text += L" 注入 " + std::to_wstring(done) + L" 个进程。";
    if (skipped) r.text += L" 已在列表中 " + std::to_wstring(skipped) + L" 个。";
    if (!err.empty()) r.text += L" 未注入：" + err;
    if (!done && !skipped) r.text += L" 当前没有找到运行中的采集进程，配置已保存，启动后自动生效。";
    return r;
}

Result FakeScreenStop() {
    Result r;

    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, L"Global\\cmsng_fake_stop_all");
    if (ev) { SetEvent(ev); CloseHandle(ev); }

    for (auto& t : g_targets) {
        if (t.proc) CloseHandle(t.proc);
    }
    g_targets.clear();

    DeleteFileW(ConfigPath().c_str());

    bool was = g_active;
    g_active = false;
    g_black = true;
    g_imagePath.clear();

    r.ok = true; r.changed = was;
    r.text = was ? L"已通知采集端恢复真实画面。" : L"当前没有启用伪装。";
    return r;
}

void FakeScreenKeepAlive() {
    if (!g_active) return;

    // 采集进程可能重启（极域有守护），每拍补注入一次
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (now - last < 5000) return;
    last = now;

    EnableDebugPriv();
    int done = 0, skipped = 0;
    std::wstring err;
    InjectAll(err, done, skipped);
}

} // namespace ops
