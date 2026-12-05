// ops.h —— CMS-ng 反制核心逻辑层
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace ops {

struct Result {
    bool  ok      = false;
    bool  changed = false;          // 是否真的改动了什么
    std::wstring text;              // 面向用户的中文结论
};

// ---- 运行时状态探测 ----
struct State {
    bool netFilterLoaded   = false;  // TDNetFilter 驱动在跑
    bool fileFilterLoaded  = false;  // TDFileFilter 驱动在跑
    bool keybdLoaded       = false;  // TDKeybd 驱动在跑
    bool cmsServiceRunning = false;  // 任意 cms-ng / mythware 服务在跑
    bool castWindow        = false;  // 存在屏幕广播窗口
    bool blackScreen       = false;  // 存在黑屏窗口
    bool inputBlocked      = false;  // BlockInput 生效 / 键鼠 hook 存在
    bool studentRunning    = false;
    int  runningProcesses  = 0;
    std::wstring detail;
};
State Detect();

// ---- 网络 ----
Result UnlockNetwork();
Result RelockNetwork();
Result UnlockFirewall();          // 删除 mythware/cmsng 注入的防火墙规则

// ---- 外设 / 文件 ----
Result UnlockUSB();               // FltLib 停 TDFileFilter + USBSTOR 解锁
Result RelockUSB();
Result UnlockPrinterCD();         // 打印机 / 光驱策略
Result CleanPolicyNames();        // 清空 _PolicyService 的 App/Net 策略名单

// ---- 输入 ----
Result UnlockKeyboard();
Result RelockKeyboard();
Result UnlockMouse();
Result RelockMouse();
Result UnlockAllInput();          // BlockInput(FALSE) + 撤 hook + 清 Scancode Map

// ---- 屏幕 / 广播 ----
Result BroadcastWindowed();       // 点“窗口化屏幕”按钮
Result BroadcastMinimize();       // 最小化 + 移出屏幕
Result KillBlackScreen();         // 关黑屏 + 锁屏
Result RestoreBroadcast();

// ---- 进程 ----
Result KillAll(bool addIfeo);     // 结束全部相关进程（可选写 IFEO）
Result RemoveIfeo();
Result BlockResurrection();       // 停服务 + Start=4 + 清计划任务
Result UnblockResurrection();     // 恢复服务启动类型
Result KillProcessByName(const wchar_t* exe, bool addIfeo);

// ---- 冻结 ----
enum class FreezeMode { Suspend, ZeroMemory, Combo };
Result Freeze(FreezeMode mode);
Result Thaw();
bool   IsFrozen();

// ---- 屏幕伪装（监视截图替换 / 假装黑屏）----
bool         FakeScreenActive();
std::wstring FakeScreenImagePath();
Result       FakeScreenImage(const std::wstring& path);  // 铺指定图片
Result       FakeScreenBlack();                          // 全黑
Result       FakeScreenStop();
void         FakeScreenKeepAlive();                      // UI 定时保活

// ---- 按窗口选择：防截屏 / 置顶 ----
Result WindowShieldStart(HWND target, std::wstring& titleOut);  // 注入 WDA_EXCLUDEFROMCAPTURE
Result WindowShieldStopAll();
Result WindowTopmost(HWND target, bool on, std::wstring& titleOut);

// ---- 情报 ----
Result GetUninstallPassword();
Result DumpRegistrySnapshot();

// ---- 一键 ----
Result FixEverything();

// ---- 工具 ----
std::vector<std::wstring> ListTargetProcesses();
std::wstring FormatWin32Error(DWORD err);

} // namespace ops
