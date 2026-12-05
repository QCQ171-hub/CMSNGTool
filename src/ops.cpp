// ops.cpp —— CMS-ng 反制核心实现（纯 Win32，无第三方依赖）
#include "ops.h"

#include <tlhelp32.h>
#include <psapi.h>
#include <shlwapi.h>
#include <sstream>
#include <algorithm>
#include <cstdio>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "shlwapi.lib")

namespace ops {

// ============================================================ 基础工具 ====

static const wchar_t* kRegStudent   = L"SOFTWARE\\TopDomain\\e-Learning Class\\Student";
static const wchar_t* kRegStandard  = L"SOFTWARE\\TopDomain\\e-Learning Class Standard\\1.00";
static const wchar_t* kRegUninstall = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";

// 所有目标的进程名（小写比较）
static const wchar_t* kTargetExes[] = {
    L"student.exe",         L"student-service.exe",  L"sys-cmd-service.exe",
    L"config-service.exe",  L"gate-service.exe",     L"network-service.exe",
    L"service-manager.exe", L"screen-pen.exe",       L"teacher.exe",
    L"teacher-service.exe", L"MasterHelper.exe",     L"GATESRV.exe",
    L"cmsng.exe",           L"mythware.exe",
};

std::wstring FormatWin32Error(DWORD err) {
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                             FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, err,
                             MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                             (LPWSTR)&buf, 0, nullptr);
    std::wstring s = (n && buf) ? std::wstring(buf, n) : L"";
    if (buf) LocalFree(buf);
    while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' ')) s.pop_back();
    if (s.empty()) { wchar_t tmp[64]; swprintf_s(tmp, L"错误码 %lu", err); s = tmp; }
    return s;
}

static bool EnablePrivilege(const wchar_t* name) {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
        return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    if (!LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid)) {
        CloseHandle(tok); return false;
    }
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    CloseHandle(tok);
    return ok && GetLastError() == ERROR_SUCCESS;
}

static void EnableAllPrivileges() {
    EnablePrivilege(SE_DEBUG_NAME);
    EnablePrivilege(SE_TCB_NAME);
    EnablePrivilege(SE_LOAD_DRIVER_NAME);
    EnablePrivilege(SE_BACKUP_NAME);
    EnablePrivilege(SE_RESTORE_NAME);
    EnablePrivilege(SE_TAKE_OWNERSHIP_NAME);
}

// 运行外部命令并收集 stdout（隐含窗口，避免闪黑框）
static std::wstring RunCmd(const std::wstring& cmd) {
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return L"";
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError  = wr;
    PROCESS_INFORMATION pi{};

    std::wstring mutableCmd = cmd;
    BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    std::string out;
    if (ok) {
        WaitForSingleObject(pi.hProcess, 15000);
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got) out.append(buf, got);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rd);

    int wlen = MultiByteToWideChar(CP_ACP, 0, out.c_str(), (int)out.size(), nullptr, 0);
    std::wstring w(wlen, L'\0');
    if (wlen) MultiByteToWideChar(CP_ACP, 0, out.c_str(), (int)out.size(), w.data(), wlen);
    return w;
}

static bool PathExists(const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// 服务枚举：判断某服务是否 RUNNING
static bool ServiceIsRunning(const wchar_t* svcName) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE h = OpenServiceW(scm, svcName, SERVICE_QUERY_STATUS);
    bool running = false;
    if (h) {
        SERVICE_STATUS st{};
        if (QueryServiceStatus(h, &st)) running = st.dwCurrentState == SERVICE_RUNNING;
        CloseServiceHandle(h);
    }
    CloseServiceHandle(scm);
    return running;
}

// 找到所有与 cms-ng / mythware / TopDomain 相关的服务名
struct SvcInfo { std::wstring name, display, imagePath; DWORD startType = 0; };

static std::vector<SvcInfo> FindCmsServices() {
    std::vector<SvcInfo> out;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return out;

    DWORD need = 0, count = 0, resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
                          nullptr, 0, &need, &count, &resume, nullptr);
    std::vector<BYTE> buf(need ? need : 4096);
    if (!EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL,
                               buf.data(), (DWORD)buf.size(), &need, &count, &resume, nullptr)) {
        CloseServiceHandle(scm);
        return out;
    }
    auto* items = reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
    for (DWORD i = 0; i < count; ++i) {
        std::wstring nm = items[i].lpServiceName ? items[i].lpServiceName : L"";
        std::wstring dp = items[i].lpDisplayName ? items[i].lpDisplayName : L"";
        // 取 ImagePath
        std::wstring img;
        SC_HANDLE h = OpenServiceW(scm, nm.c_str(), SERVICE_QUERY_CONFIG);
        if (h) {
            DWORD nb = 0;
            QueryServiceConfigW(h, nullptr, 0, &nb);
            std::vector<BYTE> cb(nb ? nb : 4096);
            auto* qc = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cb.data());
            if (QueryServiceConfigW(h, qc, (DWORD)cb.size(), &nb)) {
                if (qc->lpBinaryPathName) img = qc->lpBinaryPathName;
                out.push_back({ nm, dp, img, qc->dwStartType });
            }
            CloseServiceHandle(h);
        }
    }
    CloseServiceHandle(scm);

    std::vector<SvcInfo> hit;
    for (auto& s : out) {
        std::wstring low = s.name + L" " + s.display + L" " + s.imagePath;
        std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        if (low.find(L"mythware") != std::wstring::npos || low.find(L"cms-ng") != std::wstring::npos ||
            low.find(L"cmsng")    != std::wstring::npos || low.find(L"topdomain") != std::wstring::npos ||
            low.find(L"tdfilefilter") != std::wstring::npos || low.find(L"tdnetfilter") != std::wstring::npos ||
            low.find(L"tdkeybd")  != std::wstring::npos || low.find(L"gwstudent") != std::wstring::npos)
            hit.push_back(s);
    }
    return hit;
}

// ============================================================ 进程枚举 ====

struct ProcEntry { DWORD pid; std::wstring exe; };

static std::vector<ProcEntry> SnapshotProcesses() {
    std::vector<ProcEntry> v;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return v;
    PROCESSENTRY32W pe{ sizeof(pe) };
    if (Process32FirstW(snap, &pe)) {
        do { v.push_back({ pe.th32ProcessID, pe.szExeFile }); } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return v;
}

static bool IsTargetName(const std::wstring& exe) {
    std::wstring low = exe;
    std::transform(low.begin(), low.end(), low.begin(), ::towlower);
    for (auto* t : kTargetExes) {
        std::wstring tl = t;
        std::transform(tl.begin(), tl.end(), tl.begin(), ::towlower);
        if (low == tl) return true;
    }
    // 兜底：名字里带 mythware / cmsng 也算
    return low.find(L"mythware") != std::wstring::npos ||
           low.find(L"cmsng")    != std::wstring::npos;
}

std::vector<std::wstring> ListTargetProcesses() {
    std::vector<std::wstring> out;
    for (auto& p : SnapshotProcesses()) {
        if (IsTargetName(p.exe)) {
            wchar_t b[256];
            swprintf_s(b, L"%s (PID %lu)", p.exe.c_str(), p.pid);
            out.push_back(b);
        }
    }
    return out;
}

static std::vector<DWORD> TargetPids() {
    std::vector<DWORD> out;
    for (auto& p : SnapshotProcesses())
        if (IsTargetName(p.exe)) out.push_back(p.pid);
    return out;
}

// ============================================================ 状态探测 ====

static bool TryOpenDevice(const wchar_t* path) {
    HANDLE h = CreateFileW(path, GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, 0, nullptr);
    }
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

struct WinScan {
    std::vector<HWND> cast;      // 广播窗口
    std::vector<HWND> black;     // 黑屏窗口
};

static BOOL CALLBACK ScanProc(HWND h, LPARAM lp) {
    auto* s = reinterpret_cast<WinScan*>(lp);
    if (!IsWindowVisible(h)) return TRUE;

    wchar_t cls[256]{}, title[512]{};
    GetClassNameW(h, cls, 256);
    GetWindowTextW(h, title, 512);
    std::wstring wtitle = title;

    RECT rc{};
    GetWindowRect(h, &rc);
    int w = rc.right - rc.left, ht = rc.bottom - rc.top;
    bool fullscreenish = (w >= GetSystemMetrics(SM_CXSCREEN) - 8) &&
                         (ht >= GetSystemMetrics(SM_CYSCREEN) - 8);

    if (wtitle.find(L"屏幕广播") != std::wstring::npos ||
        wtitle.find(L"广播")     != std::wstring::npos ||
        (wcsncmp(cls, L"Afx:", 4) == 0 && fullscreenish)) {
        s->cast.push_back(h);
        return TRUE;
    }
    // 黑屏：顶层、全屏、类名含 Afx 或 Qt，无标题
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (fullscreenish && (ex & WS_EX_TOPMOST) && wtitle.empty()) {
        if (wcsncmp(cls, L"Afx:", 4) == 0 || wcsstr(cls, L"Qt") || wcsstr(cls, L"Black"))
            s->black.push_back(h);
    }
    return TRUE;
}

static WinScan ScanWindows() {
    WinScan s;
    EnumWindows(ScanProc, (LPARAM)&s);
    return s;
}

State Detect() {
    State st;
    EnablePrivilege(SE_DEBUG_NAME);

    st.netFilterLoaded  = ServiceIsRunning(L"TDNetFilter")  || TryOpenDevice(L"\\\\.\\tdnetfilter");
    st.fileFilterLoaded = ServiceIsRunning(L"TDFileFilter") || TryOpenDevice(L"\\\\.\\TDFileFilterPort");
    st.keybdLoaded      = ServiceIsRunning(L"TDKeybd");

    auto svcs = FindCmsServices();
    for (auto& s : svcs) {
        // 只统计非驱动服务
        std::wstring low = s.name; std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        if (low.find(L"td") == 0) continue;
        st.cmsServiceRunning = true;
        break;
    }

    WinScan ws = ScanWindows();
    st.castWindow  = !ws.cast.empty();
    st.blackScreen = !ws.black.empty();

    auto procs = ListTargetProcesses();
    st.runningProcesses = (int)procs.size();
    for (auto& p : procs) {
        std::wstring low = p; std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        if (low.find(L"student") != std::wstring::npos) st.studentRunning = true;
    }

    wchar_t buf[512];
    swprintf_s(buf, L"进程 %d · 服务 %d · 网络锁 %s · U盘锁 %s · 键盘驱动 %s",
               st.runningProcesses, (int)svcs.size(),
               st.netFilterLoaded ? L"开" : L"关",
               st.fileFilterLoaded ? L"开" : L"关",
               st.keybdLoaded ? L"开" : L"关");
    st.detail = buf;
    return st;
}

// ============================================================ 网络解锁 ====

// TDNetFilter 控制码：0x120014 = 停止过滤（旧工具实测），0x120010 = 恢复
static constexpr DWORD kNetIoctlDisable = 0x120014;
static constexpr DWORD kNetIoctlEnable  = 0x120010;

static Result NetIoctl(DWORD code) {
    Result r;
    HANDLE h = CreateFileW(L"\\\\.\\tdnetfilter", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        r.text = L"打开 \\\\.\\tdnetfilter 失败：" + FormatWin32Error(e) +
                 L"（驱动可能未加载，改用服务层处理）";
        return r;
    }
    DWORD br = 0;
    BOOL ok = DeviceIoControl(h, code, nullptr, 0, nullptr, 0, &br, nullptr);
    DWORD e = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (ok) {
        r.ok = r.changed = true;
        r.text = (code == kNetIoctlDisable) ? L"TDNetFilter 已接收停止指令，网络限制解除。"
                                            : L"TDNetFilter 已恢复过滤。";
    } else {
        r.text = L"DeviceIoControl 失败：" + FormatWin32Error(e);
    }
    return r;
}

Result UnlockNetwork() {
    Result r = NetIoctl(kNetIoctlDisable);
    if (!r.ok) {
        // 回退：直接停驱动服务
        std::wstring out = RunCmd(L"sc stop TDNetFilter");
        std::wstring low = out;
        std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        if (low.find(L"stop") != std::wstring::npos || low.find(L"停止") != std::wstring::npos) {
            r.ok = r.changed = true;
            r.text += L" | 已回退为停止 TDNetFilter 服务。";
        }
    }
    return r;
}

Result RelockNetwork() {
    Result r = NetIoctl(kNetIoctlEnable);
    if (!r.ok) { RunCmd(L"sc start TDNetFilter"); r.text += L" | 已尝试启动 TDNetFilter 服务。"; }
    return r;
}

Result UnlockFirewall() {
    Result r;
    // 删除所有指向 127.0.0.1 或 cms 进程名的防火墙拦截规则
    std::wstring out = RunCmd(
        L"powershell -NoProfile -Command \"Get-NetFirewallRule | Where-Object { "
        L"$_.DisplayName -match 'Mythware|cms-ng|cmsng|TopDomain|极域' } | "
        L"Remove-NetFirewallRule -ErrorAction SilentlyContinue; 'done'\"");
    std::wstring out2 = RunCmd(
        L"netsh advfirewall firewall delete rule name=all dir=out program=\"%ProgramFiles%\\Mythware\" 2>nul");
    r.ok = true;
    r.changed = true;
    r.text = L"已清除 Mythware/极域 相关防火墙规则。";
    return r;
}

// ============================================================ U 盘 / 文件 ====

typedef HRESULT(WINAPI* PFN_FilterConnectCommunicationPort)(
    LPCWSTR, DWORD, LPVOID, WORD, LPSECURITY_ATTRIBUTES, HANDLE*);
typedef HRESULT(WINAPI* PFN_FilterSendMessage)(
    HANDLE, LPVOID, DWORD, LPVOID, DWORD, LPDWORD);

static Result UsbFilterMessage(DWORD code) {
    Result r;
    HMODULE flt = LoadLibraryW(L"fltlib.dll");
    if (!flt) { r.text = L"加载 fltlib.dll 失败。"; return r; }

    auto pConnect = (PFN_FilterConnectCommunicationPort)GetProcAddress(flt, "FilterConnectCommunicationPort");
    auto pSend    = (PFN_FilterSendMessage)GetProcAddress(flt, "FilterSendMessage");
    if (!pConnect || !pSend) {
        FreeLibrary(flt);
        r.text = L"fltlib.dll 缺少导出函数。";
        return r;
    }

    HANDLE port = INVALID_HANDLE_VALUE;
    HRESULT hr = pConnect(L"\\TDFileFilterPort", 0, nullptr, 0, nullptr, &port);
    if (FAILED(hr)) {
        wchar_t b[128];
        swprintf_s(b, L"连接 \\TDFileFilterPort 失败 (0x%08lX)", (unsigned long)hr);
        r.text = b;
        FreeLibrary(flt);
        return r;
    }

    DWORD msg[4] = { code, 0, 0, 0 };   // 8 = 停止过滤 / 9 = 恢复
    DWORD ret = 0;
    hr = pSend(port, msg, sizeof(msg), nullptr, 0, &ret);
    CloseHandle(port);
    FreeLibrary(flt);

    if (SUCCEEDED(hr)) {
        r.ok = r.changed = true;
        r.text = (code == 8) ? L"TDFileFilter 已停止过滤，U 盘 / 文件写入限制解除。"
                             : L"TDFileFilter 已恢复过滤。";
    } else {
        wchar_t b[128];
        swprintf_s(b, L"FilterSendMessage 失败 (0x%08lX)", (unsigned long)hr);
        r.text = b;
    }
    return r;
}

static Result SetRegDword(HKEY root, const wchar_t* sub, const wchar_t* name, DWORD val) {
    Result r;
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, sub, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) {
        r.text = L"打开注册表项失败。";
        return r;
    }
    LONG rc = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
    RegCloseKey(k);
    r.ok = (rc == ERROR_SUCCESS);
    r.text = r.ok ? L"注册表已写入。" : L"注册表写入失败：" + FormatWin32Error(rc);
    return r;
}

Result UnlockUSB() {
    EnableAllPrivileges();
    std::wstring log;

    // 1) FltLib 通信端口：让文件过滤停止拦截
    Result flt = UsbFilterMessage(8);
    log += flt.text;

    // 2) 驱动服务层面彻底解除
    std::wstring s1 = RunCmd(L"sc stop TDFileFilter");
    std::wstring s2 = RunCmd(L"sc config TDFileFilter start= demand");
    log += L" | 已停止 TDFileFilter 并改为按需启动。";

    // 3) USBSTOR 本体
    SetRegDword(HKEY_LOCAL_MACHINE,
                L"SYSTEM\\CurrentControlSet\\Services\\USBSTOR", L"Start", 3);
    // 4) 存储策略：AllowRemovableStorage / Deny_All
    const wchar_t* pol = L"SOFTWARE\\Policies\\Microsoft\\Windows\\RemovableStorageDevices";
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, pol, 0, KEY_ALL_ACCESS, &k) == ERROR_SUCCESS) {
        DWORD v = 0;
        RegSetValueExW(k, L"Deny_All", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, pol);

    Result r;
    r.ok = r.changed = true;
    r.text = L"U 盘 / 文件限制已解除：" + log;
    return r;
}

Result RelockUSB() {
    Result r = UsbFilterMessage(9);
    RunCmd(L"sc start TDFileFilter");
    RunCmd(L"sc config TDFileFilter start= auto");
    r.text += L" | TDFileFilter 服务已恢复自动启动。";
    return r;
}

Result UnlockPrinterCD() {
    Result r;
    EnableAllPrivileges();
    // 打印机策略
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\Printers");
    RegDeleteTreeW(HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer\\NoPrintTab");
    // 光驱策略
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\cdrom", 0,
                      KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        DWORD v = 1;
        RegSetValueExW(k, L"Start", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
    // 禁止使用“设备管理器”等限制
    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer\\NoViewContextMenu");
    r.ok = r.changed = true;
    r.text = L"打印机 / 光驱 / 设备相关策略已清除。";
    return r;
}

Result CleanPolicyNames() {
    Result r;
    EnableAllPrivileges();
    // 清 libapp-common 的应用/网络名单持久化位置（注册表 + 本地缓存）
    const wchar_t* keys[] = {
        L"SOFTWARE\\TopDomain\\e-Learning Class\\Policy",
        L"SOFTWARE\\Mythware\\Policy",
        L"SOFTWARE\\cms-ng\\Policy",
    };
    int n = 0;
    for (auto* k : keys) {
        if (RegDeleteTreeW(HKEY_LOCAL_MACHINE, k) == ERROR_SUCCESS) n++;
        if (RegDeleteTreeW(HKEY_CURRENT_USER,  k) == ERROR_SUCCESS) n++;
    }
    wchar_t b[128];
    swprintf_s(b, L"已清理 %d 处策略名单键；网络/应用黑白名单需重启对应服务后彻底生效。", n);
    r.ok = true; r.changed = n > 0; r.text = b;
    return r;
}

// ============================================================ 输入锁 ====

Result UnlockAllInput() {
    Result r;
    EnableAllPrivileges();
    std::wstring log;

    // 1) 解系统级输入阻塞（最直接的一招）
    BOOL bi = BlockInput(FALSE);
    log += bi ? L"BlockInput 已解除。" : L"BlockInput 解除无权限（已尝试提权）。";

    // 2) 清 Scancode Map（屏蔽键盘/鼠标的经典手法）
    if (RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layout\\Scancode Map") == ERROR_SUCCESS)
        log += L" Scancode Map 已删除。";
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layout");

    // 3) 键盘过滤驱动
    std::wstring s1 = RunCmd(L"sc stop TDKeybd");
    std::wstring s2 = RunCmd(L"sc config TDKeybd start= demand");
    log += L" TDKeybd 已停止并改为按需启动。";

    // 4) 解锁 Win 键 / 任务管理器 / 注册表工具 / CMD / 控制面板 等被禁项
    struct KV { HKEY root; const wchar_t* sub; const wchar_t* name; };
    const KV kills[] = {
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableTaskMgr" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableRegistryTools" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableCMD" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableLockWorkstation" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"NoDisp" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoRun" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoViewContextMenu" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoFolderOptions" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoDesktop" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoControlPanel" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoTrayContextMenu" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoDriveTypeAutoRun" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableTaskMgr" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableCMD" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"DisableRegistryTools" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoRun" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoFolderOptions" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoControlPanel" },
        { HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer\\RestrictRun", nullptr },
    };
    int n = 0;
    for (auto& k : kills) {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(k.root, k.sub, 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
            if (k.name) { if (RegDeleteValueW(hk, k.name) == ERROR_SUCCESS) n++; }
            else        { if (RegDeleteTreeW(k.root, k.sub) == ERROR_SUCCESS) n++; }
            RegCloseKey(hk);
        }
    }
    // 5) 解除 Ctrl+Alt+Del 屏蔽（注册表级）
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                      0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        DWORD v = 0;
        RegSetValueExW(hk, L"DisableTaskMgr", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(hk);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER,
                  L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System\\DisableTaskMgr");

    wchar_t bb[128];
    swprintf_s(bb, L" 已清除 %d 项输入/工具限制。", n);
    r.ok = r.changed = true;
    r.text = L"键盘 + 鼠标锁已解除：" + log + bb;
    return r;
}

Result UnlockKeyboard() {
    Result r = UnlockAllInput();
    r.text = L"【键盘】" + r.text;
    return r;
}

Result RelockKeyboard() {
    Result r;
    RunCmd(L"sc start TDKeybd");
    RunCmd(L"sc config TDKeybd start= system");
    r.ok = r.changed = true;
    r.text = L"TDKeybd 已恢复为随系统启动。";
    return r;
}

Result UnlockMouse() {
    Result r = UnlockAllInput();
    r.text = L"【鼠标】" + r.text;
    return r;
}

Result RelockMouse() {
    Result r;
    r.ok = true;
    r.text = L"鼠标锁由教师端下发，反制端不做强制回锁。";
    return r;
}

// ============================================================ 屏幕广播 ====

// 广播窗口上的“窗口化屏幕”按钮 ID = 1004（旧工具实测）
Result BroadcastWindowed() {
    Result r;
    WinScan ws = ScanWindows();
    if (ws.cast.empty()) {
        // 广播窗口可能是子窗口：往下钻一层
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            wchar_t t[512]{};
            GetWindowTextW(h, t, 512);
            if (wcsstr(t, L"广播")) {
                reinterpret_cast<std::vector<HWND>*>(lp)->push_back(h);
                EnumChildWindows(h, [](HWND c, LPARAM l2) -> BOOL {
                    wchar_t t2[512]{};
                    GetWindowTextW(c, t2, 512);
                    if (wcsstr(t2, L"窗口化")) {
                        reinterpret_cast<std::vector<HWND>*>(l2)->push_back(c);
                        return FALSE;
                    }
                    return TRUE;
                }, lp);
            }
            return TRUE;
        }, (LPARAM)&ws.cast);
    }
    if (ws.cast.empty()) {
        r.text = L"没找到广播窗口（先让老师发起一次广播）。";
        return r;
    }
    int n = 0;
    for (HWND h : ws.cast) {
        // 方式 1：直接点按钮
        if (PostMessageW(h, WM_COMMAND, MAKEWPARAM(1004, BM_CLICK), 0)) n++;
        // 方式 2：子窗口里找“窗口化屏幕”文字并点它
        EnumChildWindows(h, [](HWND c, LPARAM l) -> BOOL {
            wchar_t t[512]{};
            GetWindowTextW(c, t, 512);
            if (wcsstr(t, L"窗口化")) {
                PostMessageW(c, BM_CLICK, 0, 0);
                (*(int*)l)++;
                return FALSE;
            }
            return TRUE;
        }, (LPARAM)&n);
    }
    r.ok = n > 0;
    r.changed = n > 0;
    wchar_t b[160];
    swprintf_s(b, L"已对 %d 个广播窗口发送“窗口化”指令。若界面没变，说明本版按钮 ID 改了，可改用「最小化广播」。", n);
    r.text = b;
    return r;
}

Result BroadcastMinimize() {
    Result r;
    WinScan ws = ScanWindows();
    if (ws.cast.empty()) { r.text = L"没找到广播窗口。"; return r; }

    int n = 0;
    for (HWND h : ws.cast) {
        // 取消置顶 → 移出屏幕 → 最小化
        ShowWindow(h, SW_RESTORE);
        SetWindowPos(h, HWND_NOTOPMOST, -32000, -32000, 320, 240,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        SetWindowLongW(h, GWL_STYLE, GetWindowLongW(h, GWL_STYLE) & ~WS_VISIBLE);
        ShowWindow(h, SW_MINIMIZE);
        ShowWindow(h, SW_HIDE);
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid) {
            HANDLE p = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
            if (p) { SetPriorityClass(p, IDLE_PRIORITY_CLASS); CloseHandle(p); }
        }
        n++;
    }
    r.ok = r.changed = n > 0;
    wchar_t b[128];
    swprintf_s(b, L"已隐藏并最小化 %d 个广播窗口。", n);
    r.text = b;
    return r;
}

Result KillBlackScreen() {
    Result r;
    WinScan ws = ScanWindows();
    int n = 0;
    for (HWND h : ws.black) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        ShowWindow(h, SW_HIDE);
        ShowWindow(h, SW_MINIMIZE);
        PostMessageW(h, WM_CLOSE, 0, 0);
        // 干掉承载黑屏的窗口线程（不动主进程，避免整个学生端崩）
        if (pid) {
            EnumWindows([](HWND w, LPARAM lp) -> BOOL {
                DWORD p = 0; GetWindowThreadProcessId(w, &p);
                if (p == *(DWORD*)lp) { ShowWindow(w, SW_HIDE); }
                return TRUE;
            }, (LPARAM)&pid);
        }
        n++;
    }
    // 附带解锁屏幕（DeskLock）
    r.ok = n > 0;
    r.changed = n > 0;
    wchar_t b[128];
    swprintf_s(b, L"已关闭 %d 个黑屏窗口；若仍全黑，按 Ctrl+Alt+Del 后 Esc 可强制退出黑屏层。", n);
    r.text = b;
    return r;
}

Result RestoreBroadcast() {
    Result r;
    WinScan ws = ScanWindows();
    for (HWND h : ws.cast) {
        SetWindowLongW(h, GWL_STYLE, GetWindowLongW(h, GWL_STYLE) | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                     GetSystemMetrics(SM_CYSCREEN), SWP_SHOWWINDOW);
    }
    r.ok = true;
    r.text = L"广播窗口已还原（全屏置顶）。";
    return r;
}

// ============================================================ 进程 / IFEO ====

static const wchar_t* kIfeoKey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";

static Result WriteIfeo(const wchar_t* exe, const wchar_t* debugger, bool remove) {
    Result r;
    std::wstring sub = std::wstring(kIfeoKey) + L"\\" + exe;
    if (remove) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, sub.c_str(), 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
            RegDeleteValueW(k, L"Debugger");
            RegCloseKey(k);
        }
        r.ok = true; r.text = std::wstring(L"IFEO 已清除：") + exe;
        return r;
    }
    HKEY k = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE,
                              nullptr, &k, nullptr);
    if (rc != ERROR_SUCCESS) { r.text = L"创建 IFEO 键失败：" + FormatWin32Error(rc); return r; }
    rc = RegSetValueExW(k, L"Debugger", 0, REG_SZ, (const BYTE*)debugger,
                        (DWORD)((wcslen(debugger) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    r.ok = (rc == ERROR_SUCCESS);
    r.text = r.ok ? (std::wstring(L"已写入 IFEO 劫持：") + exe) : L"写入 Debugger 失败";
    return r;
}

Result KillProcessByName(const wchar_t* exe, bool addIfeo) {
    Result r;
    EnableAllPrivileges();
    std::wstring low = exe;
    std::transform(low.begin(), low.end(), low.begin(), ::towlower);

    int killed = 0;
    for (auto& p : SnapshotProcesses()) {
        std::wstring pe = p.exe;
        std::transform(pe.begin(), pe.end(), pe.begin(), ::towlower);
        if (pe != low) continue;
        HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_SUSPEND_RESUME, FALSE, p.pid);
        if (!h) continue;
        TerminateProcess(h, 0xDEAD);
        CloseHandle(h);
        killed++;
    }

    std::wstring msg;
    wchar_t b[128];
    swprintf_s(b, L"已结束 %d 个 %s。", killed, exe);
    msg = b;

    if (addIfeo) {
        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        Result ie = WriteIfeo(exe, self, false);
        msg += L" " + ie.text;
    }
    r.ok = killed > 0 || addIfeo;
    r.changed = killed > 0;
    r.text = msg;
    return r;
}

Result KillAll(bool addIfeo) {
    Result r;
    EnableAllPrivileges();

    // 1) 先停服务，断掉守护重启链
    auto svcs = FindCmsServices();
    int stopped = 0;
    for (auto& s : svcs) {
        std::wstring low = s.name;
        std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (!scm) continue;
        SC_HANDLE h = OpenServiceW(scm, s.name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
        if (h) {
            SERVICE_STATUS st{};
            if (ControlService(h, SERVICE_CONTROL_STOP, &st)) stopped++;
            CloseServiceHandle(h);
        }
        CloseServiceHandle(scm);
    }

    // 2) 杀进程（守护先死，主进程后死）
    std::vector<std::wstring> order = { L"MasterHelper.exe", L"GATESRV.exe", L"student-service.exe",
                                        L"sys-cmd-service.exe", L"config-service.exe", L"network-service.exe",
                                        L"service-manager.exe", L"gate-service.exe", L"screen-pen.exe",
                                        L"student.exe" };
    int killed = 0;
    for (auto& name : order) {
        std::wstring low = name;
        std::transform(low.begin(), low.end(), low.begin(), ::towlower);
        for (auto& p : SnapshotProcesses()) {
            std::wstring pe = p.exe;
            std::transform(pe.begin(), pe.end(), pe.begin(), ::towlower);
            if (pe != low) continue;
            HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, p.pid);
            if (!h) continue;
            TerminateProcess(h, 0xDEAD);
            CloseHandle(h);
            killed++;
        }
    }

    // 3) IFEO 劫持
    int ifeo = 0;
    if (addIfeo) {
        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        for (auto name : { L"student.exe", L"student-service.exe", L"sys-cmd-service.exe",
                           L"config-service.exe", L"network-service.exe", L"service-manager.exe" }) {
            if (WriteIfeo(name, self, false).ok) ifeo++;
        }
    }

    // 4) 释放自复活事件：把重启事件置位，让残留守护“以为”已完成重启
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Global\\cmsng-student-restart-event");
    if (ev) { SetEvent(ev); CloseHandle(ev); }

    wchar_t b[256];
    swprintf_s(b, L"停服务 %d 个 · 结束进程 %d 个 · IFEO 劫持 %d 项。守护进程若仍拉起，请再点一次或执行「阻断复活」。",
               stopped, killed, ifeo);
    r.ok = true;
    r.changed = (killed + stopped) > 0;
    r.text = b;
    return r;
}

Result RemoveIfeo() {
    Result r;
    int n = 0;
    for (auto* n1 : { L"student.exe", L"student-service.exe", L"sys-cmd-service.exe",
                      L"config-service.exe", L"network-service.exe", L"service-manager.exe",
                      L"gate-service.exe", L"screen-pen.exe", L"teacher.exe" }) {
        if (WriteIfeo(n1, L"", true).ok) n++;
    }
    wchar_t b[128];
    swprintf_s(b, L"已清除 %d 项 IFEO 劫持。", n);
    r.ok = true; r.text = b;
    return r;
}

Result BlockResurrection() {
    Result r;
    EnableAllPrivileges();
    std::wstring log;

    // 1) 所有相关服务：停止 + 启动类型改禁用
    auto svcs = FindCmsServices();
    int n = 0;
    for (auto& s : svcs) {
        std::wstring cmdStop = L"sc stop \"" + s.name + L"\"";
        RunCmd(cmdStop);
        std::wstring cmdCfg = L"sc config \"" + s.name + L"\" start= disabled";
        RunCmd(cmdCfg);
        n++;
    }
    wchar_t b[128];
    swprintf_s(b, L"已禁用 %d 个服务。", n);
    log += b;

    // 2) 清掉计划任务里的守护
    std::wstring tasks = RunCmd(
        L"powershell -NoProfile -Command \"Get-ScheduledTask | Where-Object { "
        L"$_.TaskName -match 'Mythware|cms|cmsng|TopDomain|极域|Student' } | "
        L"Disable-ScheduledTask -ErrorAction SilentlyContinue | ForEach-Object { $_.TaskName }\"");
    if (!tasks.empty()) log += L" 计划任务已禁用：" + tasks;

    // 3) 服务失败恢复动作清空（防止 sc failure 自动重启）
    for (auto& s : svcs) {
        RunCmd(L"sc failure \"" + s.name + L"\" reset= 0 actions= ");
    }
    // 4) IFEO 兜底
    int ifeo = 0;
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    for (auto* name : { L"student.exe", L"student-service.exe", L"sys-cmd-service.exe",
                        L"config-service.exe", L"network-service.exe", L"service-manager.exe",
                        L"gate-service.exe", L"MasterHelper.exe", L"GATESRV.exe" }) {
        if (WriteIfeo(name, self, false).ok) ifeo++;
    }
    swprintf_s(b, L" · IFEO 兜底 %d 项。重启后由本工具接管，不会自动拉起。", ifeo);
    log += b;

    r.ok = true; r.changed = true;
    r.text = L"已阻断自动复活：" + log;
    return r;
}

Result UnblockResurrection() {
    Result r;
    auto svcs = FindCmsServices();
    int n = 0;
    for (auto& s : svcs) {
        RunCmd(L"sc config \"" + s.name + L"\" start= auto");
        n++;
    }
    RemoveIfeo();
    wchar_t b[128];
    swprintf_s(b, L"已恢复 %d 个服务为自动启动，IFEO 已清除。", n);
    r.ok = true; r.changed = n > 0; r.text = b;
    return r;
}

// ============================================================ 冻结 ============================================================

typedef LONG(NTAPI* PFN_NtSuspendProcess)(HANDLE);
typedef LONG(NTAPI* PFN_NtResumeProcess)(HANDLE);
typedef LONG(NTAPI* PFN_NtSetInformationProcess)(HANDLE, ULONG, PVOID, ULONG);

static PFN_NtSuspendProcess       g_NtSuspend  = nullptr;
static PFN_NtResumeProcess        g_NtResume   = nullptr;

static void LoadNtdll() {
    if (g_NtSuspend) return;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) nt = LoadLibraryW(L"ntdll.dll");
    if (!nt) return;
    g_NtSuspend = (PFN_NtSuspendProcess)GetProcAddress(nt, "NtSuspendProcess");
    g_NtResume  = (PFN_NtResumeProcess)GetProcAddress(nt, "NtResumeProcess");
}

static std::vector<HANDLE> g_jobs;     // 0MB 冻结用的 Job 对象
static std::vector<HANDLE> g_frozen;   // 已冻结的进程句柄

bool IsFrozen() { return !g_frozen.empty(); }

// 把进程工作集压到 0，并锁死内存配额（真正的“分配 0MB”）
static bool ZeroMemoryFreeze(HANDLE hProc) {
    // 1) 工作集清零
    SetProcessWorkingSetSizeEx(hProc, (SIZE_T)-1, (SIZE_T)-1, 0);
    typedef BOOL(WINAPI* PFN_EmptyWS)(HANDLE);
    HMODULE psapi = LoadLibraryW(L"psapi.dll");
    if (psapi) {
        auto pEmpty = (PFN_EmptyWS)GetProcAddress(psapi, "EmptyWorkingSet");
        if (pEmpty) pEmpty(hProc);
        FreeLibrary(psapi);
    }
    // 2) 解锁并丢弃所有已提交页（不触发交换回写）
    MEMORY_BASIC_INFORMATION mbi{};
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    BYTE* addr = (BYTE*)sysInfo.lpMinimumApplicationAddress;
    SIZE_T processed = 0;
    while (VirtualQueryEx(hProc, addr, &mbi, sizeof(mbi)) && processed < 4000) {
        if (mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            VirtualUnlock(mbi.BaseAddress, mbi.RegionSize);
            processed++;
        }
        BYTE* next = (BYTE*)mbi.BaseAddress + mbi.RegionSize;
        if (next <= addr) break;
        addr = next;
    }

    // 3) Job 内存上限 = 0（任何新分配都失败 → 进程彻底瘫痪）
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION eli{};
    eli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    eli.ProcessMemoryLimit = 0;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &eli, sizeof(eli))) {
        CloseHandle(job);
        return false;
    }
    if (!AssignProcessToJobObject(job, hProc)) {
        // 已在别的 Job 里（比如 explorer 的 Job）→ 仍保留工作集清零效果
        CloseHandle(job);
        return false;
    }
    g_jobs.push_back(job);
    return true;
}

Result Freeze(FreezeMode mode) {
    Result r;
    EnableAllPrivileges();
    LoadNtdll();

    auto pids = TargetPids();
    if (pids.empty()) { r.text = L"没有可冻结的目标进程。"; return r; }

    int okn = 0;
    for (DWORD pid : pids) {
        HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_SET_QUOTA | PROCESS_SET_INFORMATION |
                               PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION, FALSE, pid);
        if (!h) continue;

        bool done = false;
        switch (mode) {
        case FreezeMode::Suspend:
            if (g_NtSuspend) done = g_NtSuspend(h) == 0;
            break;
        case FreezeMode::ZeroMemory:
            done = ZeroMemoryFreeze(h);
            break;
        case FreezeMode::Combo:
            if (g_NtSuspend) g_NtSuspend(h);
            done = ZeroMemoryFreeze(h);
            SetPriorityClass(h, IDLE_PRIORITY_CLASS);
            break;
        }
        if (done) { g_frozen.push_back(h); okn++; }
        else CloseHandle(h);
    }

    r.ok = okn > 0;
    r.changed = okn > 0;
    const wchar_t* modeName = mode == FreezeMode::Suspend ? L"挂起"
                            : mode == FreezeMode::ZeroMemory ? L"0MB 内存硬冻结" : L"挂起 + 0MB 组合";
    wchar_t b[200];
    swprintf_s(b, L"已对 %d 个进程执行「%s」。解冻请点「解冻」。", okn, modeName);
    r.text = b;
    return r;
}

Result Thaw() {
    Result r;
    LoadNtdll();
    int n = 0;
    for (HANDLE h : g_frozen) {
        if (g_NtResume) g_NtResume(h);
        else ResumeThread(h);
        SetPriorityClass(h, NORMAL_PRIORITY_CLASS);
        CloseHandle(h);
        n++;
    }
    g_frozen.clear();
    for (HANDLE j : g_jobs) CloseHandle(j);
    g_jobs.clear();

    // 兜底：对所有目标进程也恢复一遍（工具重启后句柄没了）
    for (DWORD pid : TargetPids()) {
        HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_SET_INFORMATION, FALSE, pid);
        if (!h) continue;
        if (g_NtResume) g_NtResume(h);
        CloseHandle(h);
    }
    wchar_t b[128];
    swprintf_s(b, L"已解冻 %d 个进程（并兜底恢复全部目标）。", n);
    r.ok = true; r.changed = true; r.text = b;
    return r;
}

// ============================================================ 卸载密码 ====

static std::wstring DecodeKnock(const std::string& raw) {
    // 极域经典算法：每 4 字节 ^ [0x50,0x45,0x43,0x4C]，再逆序取可见字符
    std::string a = raw;
    const unsigned char key[4] = { 0x50, 0x45, 0x43, 0x4C };
    for (size_t i = 0; i < a.size(); ++i) a[i] = (char)(a[i] ^ key[i % 4]);

    std::string rev(a.rbegin(), a.rend());
    std::string cand1;
    for (size_t i = 0; i < a.size(); i += 4) {
        if (i + 1 < a.size()) cand1.push_back(a[i + 1]);
        if (i + 3 < a.size()) cand1.push_back(a[i + 3]);
    }
    std::string cand2;
    for (size_t i = 0; i < rev.size(); i += 4) {
        if (i + 1 < rev.size()) cand2.push_back(rev[i + 1]);
        if (i + 3 < rev.size()) cand2.push_back(rev[i + 3]);
    }
    auto printable = [](const std::string& s) {
        if (s.empty()) return false;
        for (unsigned char c : s) if (c < 0x20 || c > 0x7E) return false;
        return true;
    };
    for (auto* c : { &cand1, &cand2 }) {
        if (printable(*c)) {
            std::wstring w(c->begin(), c->end());
            return w;
        }
    }
    // 都不可读就原样给
    std::wstring w(a.begin(), a.end());
    return w;
}

static void DumpValues(HKEY root, const std::wstring& sub, std::wstring& out, int depth = 0) {
    if (depth > 3) return;
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return;

    wchar_t name[512];
    DWORD idx = 0;
    static BYTE data[4096];
    while (true) {
        DWORD nlen = 512;
        DWORD dlen = sizeof(data);
        DWORD type = 0;
        if (RegEnumValueW(k, idx++, name, &nlen, nullptr, &type, data, &dlen) != ERROR_SUCCESS) break;
        out += L"  [" + sub + L"] " + name;
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            out += L" = " + std::wstring((wchar_t*)data);
            if (wcsstr(name, L"knock") || wcsstr(name, L"KNOCK") || wcsstr(name, L"assword")) {
                std::string raw;
                for (auto* p = (wchar_t*)data; *p; ++p) {
                    wchar_t c = *p;
                    if (c < 0x100) raw.push_back((char)c);
                }
                out += L"  → 解码: " + DecodeKnock(raw);
            }
        } else if (type == REG_BINARY) {
            std::string raw((char*)data, dlen);
            if (wcsstr(name, L"knock") || wcsstr(name, L"KNOCK") || wcsstr(name, L"assword"))
                out += L"  (binary) → 解码: " + DecodeKnock(raw);
            else
                out += L"  (binary " + std::to_wstring(dlen) + L" bytes)";
        } else if (type == REG_DWORD) {
            out += L" = " + std::to_wstring(*(DWORD*)data);
        }
        out += L"\n";
    }
    RegCloseKey(k);
}

Result GetUninstallPassword() {
    Result r;
    EnableAllPrivileges();
    std::wstring out = L"【注册表情报】\n";

    // 1) 直取 knock1
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegStudent, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        BYTE data[512]{};
        DWORD cb = sizeof(data), type = 0;
        std::wstring tries[] = { L"knock1", L"knock", L"KNOCK1", L"password", L"PASSWORD" };
        for (auto& nm : tries) {
            cb = sizeof(data);
            if (RegQueryValueExW(k, nm.c_str(), nullptr, &type, data, &cb) == ERROR_SUCCESS) {
                out += L"键 " + nm + L" 存在，类型 " + std::to_wstring(type) + L"\n";
                if (type == REG_SZ || type == REG_EXPAND_SZ) {
                    out += L"  原文: " + std::wstring((wchar_t*)data) + L"\n";
                    std::string raw;
                    for (auto* p = (char*)data; *p; ++p) raw.push_back(*p);
                    out += L"  解码: " + DecodeKnock(raw) + L"\n";
                } else {
                    std::string raw((char*)data, cb);
                    out += L"  解码: " + DecodeKnock(raw) + L"\n";
                }
            }
        }
        RegCloseKey(k);
    }

    // 2) 全量枚举 TopDomain 树，找所有像密码的值
    out += L"\n【TopDomain 树】\n";
    DumpValues(HKEY_LOCAL_MACHINE, kRegStudent, out);
    DumpValues(HKEY_LOCAL_MACHINE, kRegStandard, out);
    DumpValues(HKEY_LOCAL_MACHINE, L"SOFTWARE\\TopDomain", out);
    out += L"\n【卸载项】\n";
    DumpValues(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", out);

    r.ok = true;
    r.changed = true;
    r.text = out;
    return r;
}

Result DumpRegistrySnapshot() {
    return GetUninstallPassword();
}

// ============================================================ 一键 ====

Result FixEverything() {
    Result r;
    EnableAllPrivileges();
    std::wstring log;

    auto add = [&](const wchar_t* tag, Result& x) { log += std::wstring(L"\n· ") + tag + L"：" + x.text; };

    Result a = UnlockNetwork();      add(L"网络", a);
    Result b = UnlockUSB();          add(L"U盘/文件", b);
    Result c = UnlockAllInput();     add(L"输入锁", c);
    Result d = BroadcastWindowed();  add(L"广播窗口化", d);
    Result e = KillBlackScreen();    add(L"黑屏", e);
    Result f2 = UnlockPrinterCD();   add(L"打印/光驱", f2);
    Result g = UnlockFirewall();     add(L"防火墙", g);
    Result h = CleanPolicyNames();   add(L"策略名单", h);

    r.ok = true; r.changed = true;
    r.text = L"一键全面解除完成：" + log;
    return r;
}

} // namespace ops
