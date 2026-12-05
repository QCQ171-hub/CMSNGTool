// CMS-NG 反制工具箱 — 手写 Win32 + GDI+ 扁平界面
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <objbase.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <functional>
#include <cstdio>
#include "ops.h"

using namespace Gdiplus;

// ============================================================ 配色 ====
namespace col {
    const Color bg      (255, 0x0B, 0x0D, 0x11);
    const Color title   (255, 0x0E, 0x10, 0x15);
    const Color panel   (255, 0x11, 0x14, 0x19);
    const Color card    (255, 0x15, 0x18, 0x1E);
    const Color cardHov (255, 0x1C, 0x20, 0x28);
    const Color cardPrs (255, 0x24, 0x29, 0x33);
    const Color line    (255, 0x22, 0x27, 0x30);
    const Color lineHov (255, 0x3A, 0x42, 0x51);
    const Color accent  (255, 0xF2, 0x87, 0x42);
    const Color accentD (255, 0x8A, 0x4C, 0x24);
    const Color text    (255, 0xE8, 0xEB, 0xF0);
    const Color textDim (255, 0x8A, 0x91, 0xA0);
    const Color textMute(255, 0x59, 0x60, 0x70);
    const Color ok      (255, 0x4F, 0xC0, 0x8D);
    const Color warn    (255, 0xE5, 0xA9, 0x3D);
    const Color bad     (255, 0xE0, 0x5B, 0x5B);
    const Color logBg   (255, 0x0D, 0x0F, 0x14);
}

// ============================================================ DPI ====
static float g_scale = 1.0f;
static inline float S(float v)  { return v * g_scale; }
static inline int   SI(float v) { return (int)(v * g_scale + 0.5f); }

static const float kTitleH  = 50.0f;
static const float kSideW   = 232.0f;
static const float kLogH    = 118.0f;
static const float kCardH   = 52.0f;
static const float kCardGap = 5.0f;
static const float kGroupGap= 8.0f;
static const float kGroupHdH= 18.0f;
static const float kColGap  = 14.0f;
static const int   kPerRow  = 2;

struct Btn {
    RECT  rc{};
    int   id = 0;
    const wchar_t* badge = L"";
    const wchar_t* title = L"";
    const wchar_t* sub   = L"";
    bool  danger = false;
};

struct Group { const wchar_t* name; std::vector<int> ids; };

struct BtnDef {
    int id;
    const wchar_t* badge;
    const wchar_t* title;
    const wchar_t* sub;
    bool danger;
    std::function<ops::Result()> fn;
};

static std::vector<BtnDef> g_defs;
static std::vector<Group>  g_groups;

static ops::Result PickFakeImage();
static ops::Result ToggleTopmost();
static ops::Result ToggleAntiCapture();
static ops::Result PickWindowForShield();
static ops::Result PickWindowForTopmost();
static ops::Result WindowShieldOff();
static void BuildDefs() {
    using namespace ops;
    auto freeze = [](FreezeMode m) { return [m] { return Freeze(m); }; };

    g_defs = {
        { 1, L"全", L"一键全解",     L"能解的按序全解一遍",  false, []{ return FixEverything(); } },
        { 2, L"网", L"解网络限制",   L"停 TDNetFilter",      false, []{ return UnlockNetwork(); } },
        { 3, L"盘", L"解 U 盘限制",  L"停文件过滤 + USBSTOR",false, []{ return UnlockUSB(); } },
        { 4, L"键", L"解键盘锁",     L"BlockInput + 撤驱动", false, []{ return UnlockKeyboard(); } },
        { 5, L"鼠", L"解鼠标锁",     L"撤销键鼠拦截",        false, []{ return UnlockMouse(); } },
        { 6, L"印", L"解打印/光驱",  L"清打印机与光驱策略",  false, []{ return UnlockPrinterCD(); } },
        { 7, L"墙", L"清防火墙规则", L"删 Mythware 拦截项",  false, []{ return UnlockFirewall(); } },
        { 8, L"单", L"清策略名单",   L"应用/网络黑白名单",   false, []{ return CleanPolicyNames(); } },

        { 20, L"窗", L"窗口化广播",  L"点广播窗窗口化按钮", false, []{ return BroadcastWindowed(); } },
        { 21, L"缩", L"最小化广播",  L"移出屏幕 + 降优先级", false, []{ return BroadcastMinimize(); } },
        { 22, L"黑", L"灭黑屏/锁屏", L"关闭黑屏窗口",        false, []{ return KillBlackScreen(); } },
        { 23, L"还", L"还原广播",    L"恢复全屏置顶",        false, []{ return RestoreBroadcast(); } },

        { 24, L"伪", L"伪装截图",    L"监视/截屏返指定图片", false, []{ return PickFakeImage(); } },
        { 25, L"假", L"假装黑屏",    L"采集端全黑本地可操作", false, []{ return ops::FakeScreenBlack(); } },
        { 26, L"停", L"关闭伪装",    L"恢复真实画面",        false, []{ return ops::FakeScreenStop(); } },
        { 27, L"顶", L"窗口置顶",    L"F9 老板键隐藏/显示",  false, []{ return ToggleTopmost(); } },
        { 28, L"遮", L"防截屏遮盖",  L"本窗口对采集不可见", false, []{ return ToggleAntiCapture(); } },
        { 29, L"选", L"选窗防截屏",  L"点任意窗口注入屏蔽", false, []{ return PickWindowForShield(); } },
        { 30, L"顶", L"选窗置顶",    L"点任意窗口切换置顶", false, []{ return PickWindowForTopmost(); } },
        { 31, L"撤", L"撤销窗屏蔽",  L"恢复被注入的窗口",   false, []{ return WindowShieldOff(); } },

        { 40, L"杀", L"强制结束进程", L"停服务后全量击杀",   false, []{ return KillAll(false); } },
        { 41, L"劫", L"结束 + IFEO", L"杀完写映像劫持",      true,  []{ return KillAll(true); } },
        { 42, L"撤", L"清除 IFEO",   L"移除全部 Debugger",   false, []{ return RemoveIfeo(); } },
        { 43, L"阻", L"阻断复活",    L"禁服务 + 清计划任务", true,  []{ return BlockResurrection(); } },
        { 44, L"复", L"恢复服务",    L"改回自动启动",        false, []{ return UnblockResurrection(); } },

        { 60, L"冻", L"冻结 · 挂起", L"NtSuspendProcess",   false, freeze(FreezeMode::Suspend) },
        { 61, L"零", L"冻结 · 0MB",  L"工作集清零 + 配额 0", true,  freeze(FreezeMode::ZeroMemory) },
        { 62, L"极", L"冻结 · 组合", L"挂起 + 0MB + 低优先", true,  freeze(FreezeMode::Combo) },
        { 63, L"解", L"解冻",        L"恢复全部目标进程",    false, []{ return Thaw(); } },

        { 80, L"密", L"取卸载密码",  L"knock1 / 注册表全量", false, []{ return GetUninstallPassword(); } },
        { 81, L"报", L"注册表快照",  L"导出 TopDomain 键值", false, []{ return DumpRegistrySnapshot(); } },
    };

    g_groups = {
        { L"限制解除",   { 1, 2, 3, 4, 5, 6, 7, 8 } },
        { L"屏幕伪装",   { 24, 25, 26, 27, 28 } },
        { L"窗口屏蔽",   { 29, 30, 31 } },
        { L"广播控制",   { 20, 21, 22, 23 } },
        { L"进程控制",   { 40, 41, 42, 43, 44 } },
        { L"冻结",       { 60, 61, 62, 63 } },
        { L"情报",       { 80, 81 } },
    };
}

// ============================================================ 全局 ====
static HWND      g_hwnd  = nullptr;
static HINSTANCE g_hinst = nullptr;

static std::vector<std::wstring> g_log;
static int  g_scroll = 0, g_maxScroll = 0;
static int  g_hover = -1, g_press = -1, g_pending = 0;
static bool g_admin = false;

static HDC     g_memDC = nullptr;
static HBITMAP g_memBM = nullptr;
static int     g_memW = 0, g_memH = 0;

static ops::State g_state;
static ULONGLONG  g_lastRefresh = 0;

static FontFamily* g_famUI   = nullptr;
static FontFamily* g_famMono = nullptr;

static std::vector<Btn> g_painted;
static RECT g_rcRefresh{}, g_rcClearLog{};
static RECT g_rcClose{}, g_rcMin{};

static bool g_topmost   = false;
static bool g_bossHidden = false;

// ============================================================ 工具 ====
static void LogLine(const std::wstring& s) {
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L'\n') { if (!cur.empty()) g_log.push_back(cur); cur.clear(); }
        else if (c != L'\r') cur.push_back(c);
    }
    if (!cur.empty()) g_log.push_back(cur);
    if (g_log.size() > 400) g_log.erase(g_log.begin(), g_log.begin() + (g_log.size() - 400));
}

static std::wstring NowStamp() {
    SYSTEMTIME st{}; GetLocalTime(&st);
    wchar_t buf[16];
    swprintf_s(buf, L"%02d:%02d:%02d ", st.wHour, st.wMinute, st.wSecond);
    return buf;
}

// 直角/圆角矩形：纯色填充 + 1px 描边
static void FlatBox(Graphics& g, const RectF& rc, float radius, const Color& fill, const Color& border) {
    if (radius <= 0.5f) {
        SolidBrush b(fill);
        g.FillRectangle(&b, rc);
        if (border.GetA() > 0) {
            Pen p(border, 1.0f);
            g.DrawRectangle(&p, RectF(rc.X + 0.5f, rc.Y + 0.5f, rc.Width - 1.0f, rc.Height - 1.0f));
        }
        return;
    }
    GraphicsPath path;
    float d = radius * 2.0f;
    if (d > rc.Height) d = rc.Height;
    if (d > rc.Width)  d = rc.Width;
    path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rc.GetRight() - d, rc.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rc.GetRight() - d, rc.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(rc.X, rc.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    SolidBrush b(fill);
    g.FillPath(&b, &path);
    if (border.GetA() > 0) {
        Pen p(border, 1.0f);
        g.DrawPath(&p, &path);
    }
}

static void FillBox(Graphics& g, const Color& c, float x, float y, float w, float h) {
    SolidBrush b(c);
    g.FillRectangle(&b, RectF(x, y, w, h));
}

// 文本：字族/像素字号/字重/颜色/矩形/对齐
static void Txt(Graphics& g, const std::wstring& s, FontFamily* fam, float px, INT st, const Color& c,
                const RectF& rc,
                StringAlignment ha = StringAlignmentNear,
                StringAlignment va = StringAlignmentCenter, bool ellipsis = true) {
    Font f(fam, px, st, UnitPixel);
    SolidBrush br(c);
    StringFormat sf;
    sf.SetAlignment(ha);
    sf.SetLineAlignment(va);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    if (ellipsis) sf.SetTrimming(StringTrimmingEllipsisCharacter);
    g.DrawString(s.c_str(), (INT)s.size(), &f, rc, &sf, &br);
}

// ============================================================ 绘制 ====
static void EnsureBuffer(HDC dc, int w, int h) {
    if (g_memDC && g_memW == w && g_memH == h) return;
    if (g_memBM) { DeleteObject(g_memBM); g_memBM = nullptr; }
    if (g_memDC) { DeleteDC(g_memDC); g_memDC = nullptr; }
    g_memDC = CreateCompatibleDC(dc);
    g_memBM = CreateCompatibleBitmap(dc, w, h);
    SelectObject(g_memDC, g_memBM);
    g_memW = w; g_memH = h;
}

static void PaintCard(Graphics& g, const Btn& b, bool hover, bool press) {
    RectF rc((REAL)b.rc.left, (REAL)b.rc.top,
             (REAL)(b.rc.right - b.rc.left), (REAL)(b.rc.bottom - b.rc.top));

    Color fill   = press ? col::cardPrs : (hover ? col::cardHov : col::card);
    Color border = hover ? col::lineHov : col::line;
    FlatBox(g, rc, S(5.0f), fill, border);

    Color barC = b.danger ? col::bad : col::accent;
    SolidBrush sb(hover ? barC : Color(140, barC.GetR(), barC.GetG(), barC.GetB()));
    g.FillRectangle(&sb, RectF(rc.X, rc.Y + S(13.0f), S(2.0f), rc.Height - S(26.0f)));

    float bs = S(26.0f);
    RectF badge(rc.X + S(12.0f), rc.Y + (rc.Height - bs) / 2.0f, bs, bs);
    FlatBox(g, badge, S(4.0f),
            b.danger ? Color(26, 0xE0, 0x5B, 0x5B) : Color(24, 0xF2, 0x87, 0x42),
            Color(hover ? 110 : 48, barC.GetR(), barC.GetG(), barC.GetB()));
    Txt(g, b.badge, g_famUI, S(12.5f), FontStyleBold, barC,
        RectF(badge.X, badge.Y, badge.Width, badge.Height),
        StringAlignmentCenter, StringAlignmentCenter, false);

    float tx = badge.GetRight() + S(9.0f);
    float tw = rc.GetRight() - tx - S(8.0f);
    Txt(g, b.title, g_famUI, S(12.0f), FontStyleBold,
        hover ? col::text : Color(255, 0xD9, 0xDD, 0xE4),
        RectF(tx, rc.Y + S(8.0f), tw, S(16.0f)));
    Txt(g, b.sub, g_famUI, S(9.5f), FontStyleRegular,
        hover ? col::textDim : col::textMute,
        RectF(tx, rc.Y + S(26.0f), tw, S(14.0f)));
}

static void Paint(HWND hwnd) {
    RECT cr{}; GetClientRect(hwnd, &cr);
    int W = cr.right, H = cr.bottom;
    if (W <= 0 || H <= 0) return;

    HDC dc = GetDC(hwnd);
    EnsureBuffer(dc, W, H);

    Graphics g(g_memDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);

    FillBox(g, col::bg, 0, 0, (REAL)W, (REAL)H);

    POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);

    // ---------- 标题栏 ----------
    {
        FillBox(g, col::title, 0, 0, (REAL)W, S(kTitleH));

        FillBox(g, col::accent, S(18), S(19), S(3), S(14));
        Txt(g, L"CMS-NG 反制工具箱", g_famUI, S(15.0f), FontStyleBold, col::text,
            RectF(S(29), 0, S(260), S(kTitleH)));
        Txt(g, L"极域 v3.4.6178", g_famUI, S(10.5f), FontStyleRegular, col::textMute,
            RectF(S(196), S(1), S(150), S(kTitleH)));

        std::wstring adm = g_admin ? L"ADMIN" : L"NO-ADMIN";
        Color admC = g_admin ? col::ok : col::bad;
        RectF chip(W - S(190.0f), S(16.0f), S(70.0f), S(18.0f));
        FlatBox(g, chip, S(3.0f), Color(0, 0, 0, 0), Color(100, admC.GetR(), admC.GetG(), admC.GetB()));
        Txt(g, adm, g_famUI, S(9.5f), FontStyleBold, admC,
            chip, StringAlignmentCenter, StringAlignmentCenter, false);

        g_rcMin   = { (LONG)(W - S(80.0f)), 0, (LONG)(W - S(46.0f)), SI(kTitleH) };
        g_rcClose = { (LONG)(W - S(44.0f)), 0, (LONG)(W - S(6.0f)),  SI(kTitleH) };

        bool hMin = PtInRect(&g_rcMin, pt) != 0, hClose = PtInRect(&g_rcClose, pt) != 0;
        if (hMin)   FillBox(g, col::cardHov, (REAL)g_rcMin.left, 0.0f,
                            (REAL)(g_rcMin.right - g_rcMin.left), S(kTitleH));
        if (hClose) FillBox(g, Color(255, 0xB8, 0x40, 0x40), (REAL)g_rcClose.left, 0.0f,
                            (REAL)(g_rcClose.right - g_rcClose.left), S(kTitleH));

        Color gMin = hMin ? col::text : col::textMute;
        Color gCls = hClose ? Color(255, 0xFF, 0xFF, 0xFF) : col::textMute;
        float mcy = S(kTitleH) / 2.0f;
        {
            Pen p1(gMin, S(1.4f));
            float mcx = (g_rcMin.left + g_rcMin.right) / 2.0f;
            g.DrawLine(&p1, mcx - S(4.5f), mcy, mcx + S(4.5f), mcy);
            Pen p2(gCls, S(1.4f));
            float ccx = (g_rcClose.left + g_rcClose.right) / 2.0f;
            g.DrawLine(&p2, ccx - S(4.5f), mcy - S(4.5f), ccx + S(4.5f), mcy + S(4.5f));
            g.DrawLine(&p2, ccx + S(4.5f), mcy - S(4.5f), ccx - S(4.5f), mcy + S(4.5f));
        }
        FillBox(g, col::line, 0, S(kTitleH) - 1.0f, (REAL)W, 1.0f);
    }

    float viewTop = S(kTitleH) + S(14);
    float viewBot = (float)H - S(kLogH) - S(14);

    // ---------- 侧栏 ----------
    {
        RectF side(S(16), viewTop, S(kSideW), viewBot - viewTop);
        FlatBox(g, side, S(6.0f), col::panel, col::line);

        float y = side.Y + S(14);
        FillBox(g, col::accent, side.X + S(15), y + S(4), S(2), S(9));
        Txt(g, L"运行状态", g_famUI, S(11.0f), FontStyleBold, col::textDim,
            RectF(side.X + S(23), y, S(150), S(17)));
        y += S(24);

        struct Row { const wchar_t* k; std::wstring v; Color c; };
        std::vector<Row> rows = {
            { L"目标进程",    std::to_wstring(g_state.runningProcesses) + L" 个",
              g_state.runningProcesses ? col::warn : col::ok },
            { L"CMS 服务",    g_state.cmsServiceRunning ? L"运行" : L"停止",
              g_state.cmsServiceRunning ? col::bad : col::ok },
            { L"TDNetFilter", g_state.netFilterLoaded  ? L"拦截中" : L"已解除",
              g_state.netFilterLoaded  ? col::bad : col::ok },
            { L"TDFileFilter", g_state.fileFilterLoaded ? L"拦截中" : L"已解除",
              g_state.fileFilterLoaded ? col::bad : col::ok },
            { L"TDKeybd",     g_state.keybdLoaded      ? L"已加载" : L"已停止",
              g_state.keybdLoaded      ? col::bad : col::ok },
            { L"广播窗口",    g_state.castWindow       ? L"存在" : L"无",
              g_state.castWindow       ? col::warn : col::ok },
            { L"黑屏锁屏",    g_state.blackScreen      ? L"存在" : L"无",
              g_state.blackScreen      ? col::bad : col::ok },
            { L"冻结",        ops::IsFrozen()          ? L"已冻结" : L"未冻结",
              ops::IsFrozen()          ? col::accent : col::ok },
        };

        for (auto& r : rows) {
            FillBox(g, r.c, side.X + S(16), y + S(6.5f), S(5), S(5));
            Txt(g, r.k, g_famUI, S(11.0f), FontStyleRegular, col::textDim,
                RectF(side.X + S(28), y, S(130), S(18)));
            Txt(g, r.v, g_famUI, S(10.5f), FontStyleBold, r.c,
                RectF(side.GetRight() - S(80), y, S(64), S(18)), StringAlignmentFar);
            y += S(21);
        }

        y += S(10);
        g_rcRefresh = { (LONG)(side.X + S(15)), (LONG)y,
                        (LONG)(side.GetRight() - S(15)), (LONG)(y + S(26)) };
        bool hv = PtInRect(&g_rcRefresh, pt) != 0;
        FlatBox(g, RectF((REAL)g_rcRefresh.left, (REAL)g_rcRefresh.top,
                         (REAL)(g_rcRefresh.right - g_rcRefresh.left),
                         (REAL)(g_rcRefresh.bottom - g_rcRefresh.top)),
                S(4.0f), hv ? col::cardHov : Color(0, 0, 0, 0), hv ? col::lineHov : col::line);
        Txt(g, L"刷新状态", g_famUI, S(11.0f), FontStyleBold, hv ? col::text : col::textDim,
            RectF((REAL)g_rcRefresh.left, (REAL)g_rcRefresh.top,
                  (REAL)(g_rcRefresh.right - g_rcRefresh.left), S(26)),
            StringAlignmentCenter);

        // ---- 伪装状态 ----
        y = g_rcRefresh.bottom + S(16);
        FillBox(g, col::line, side.X + S(15), y - S(9), side.Width - S(30), 1);
        FillBox(g, col::accent, side.X + S(15), y + S(4), S(2), S(9));
        Txt(g, L"伪装与置顶", g_famUI, S(11.0f), FontStyleBold, col::textDim,
            RectF(side.X + S(23), y, S(150), S(17)));
        y += S(24);

        bool fa = ops::FakeScreenActive();
        std::wstring fakeVal;
        Color fakeCol = col::ok;
        if (!fa) {
            fakeVal = L"关闭";
        } else if (ops::FakeScreenImagePath().empty()) {
            fakeVal = L"黑屏"; fakeCol = col::accent;
        } else {
            fakeVal = L"图片"; fakeCol = col::accent;
        }
        struct Row2 { const wchar_t* k; std::wstring v; Color c; };
        std::vector<Row2> rows2 = {
            { L"屏幕伪装", fakeVal, fakeCol },
            { L"窗口置顶", g_topmost ? L"开" : L"关", g_topmost ? col::accent : col::textMute },
            { L"老板键",   L"F9 隐藏", col::textDim },
        };
        for (auto& r : rows2) {
            FillBox(g, r.c, side.X + S(16), y + S(6.5f), S(5), S(5));
            Txt(g, r.k, g_famUI, S(11.0f), FontStyleRegular, col::textDim,
                RectF(side.X + S(28), y, S(130), S(18)));
            Txt(g, r.v, g_famUI, S(10.0f), FontStyleBold, r.c,
                RectF(side.GetRight() - S(90), y, S(74), S(18)), StringAlignmentFar);
            y += S(21);
        }

        // ---- 底部说明 ----
        if (!g_state.detail.empty()) {
            float dh = S(52);
            FlatBox(g, RectF(side.X + S(12), side.GetBottom() - dh - S(10),
                             side.Width - S(24), dh),
                    S(4.0f), Color(255, 0x0D, 0x0F, 0x14), Color(0, 0, 0, 0));
            Txt(g, g_state.detail, g_famUI, S(9.5f), FontStyleRegular, col::textMute,
                RectF(side.X + S(20), side.GetBottom() - dh - S(6),
                      side.Width - S(40), dh - S(6)),
                StringAlignmentNear, StringAlignmentNear, true);
        }
    }

    // ---------- 按钮区（双栏瀑布流，2 卡/行）----------
    g_painted.clear();
    float contentX = S(16 + kSideW + 14);
    float contentW = (float)W - contentX - S(18);
    float colW     = (contentW - S(kColGap)) / 2.0f;
    float cardW    = (colW - S(kCardGap) * (kPerRow - 1)) / kPerRow;

    g.SetClip(RectF(contentX - 2, viewTop, contentW + 4, viewBot - viewTop));

    float colY[2] = { viewTop - (float)g_scroll, viewTop - (float)g_scroll };
    float bottomY[2] = { viewTop - (float)g_scroll, viewTop - (float)g_scroll };

    for (auto& grp : g_groups) {
        int c = (colY[0] <= colY[1]) ? 0 : 1;
        float gy = colY[c];
        float gx = contentX + c * (colW + S(kColGap));

        // 组标题
        FillBox(g, col::accent, gx, gy + S(7), S(2), S(10));
        Txt(g, grp.name, g_famUI, S(11.0f), FontStyleBold, col::textDim,
            RectF(gx + S(10), gy, colW - S(10), S(22)));

        float cy0 = gy + S(kGroupHdH);

        int i = 0;
        for (int id : grp.ids) {
            const BtnDef* def = nullptr;
            for (auto& d : g_defs) if (d.id == id) { def = &d; break; }
            if (!def) continue;

            float cx = gx + (i % kPerRow) * (cardW + S(kCardGap));
            float cy = cy0 + (i / kPerRow) * (S(kCardH) + S(kCardGap));

            Btn b;
            b.rc = { (LONG)cx, (LONG)cy, (LONG)(cx + cardW), (LONG)(cy + S(kCardH)) };
            b.id = def->id; b.badge = def->badge; b.title = def->title;
            b.sub = def->sub; b.danger = def->danger;
            g_painted.push_back(b);

            if (cy + S(kCardH) > viewTop - 40 && cy < viewBot + 40) {
                bool hov = PtInRect(&b.rc, pt) != 0;
                PaintCard(g, b, hov, (g_press == b.id && hov));
            }
            i++;
        }

        int rows = ((int)grp.ids.size() + kPerRow - 1) / kPerRow;
        float blockH = S(kGroupHdH) + rows * S(kCardH) + (rows - 1) * S(kCardGap) + S(kGroupGap);
        colY[c] = gy + blockH;
        bottomY[c] = colY[c] - S(kGroupGap);
    }

    float contentBottom = (bottomY[0] > bottomY[1] ? bottomY[0] : bottomY[1]);
    float totalH = contentBottom + (float)g_scroll - viewTop + S(6);
    g.ResetClip();

    int range = (int)(totalH - (viewBot - viewTop));
    g_maxScroll = range > 0 ? range : 0;
    if (g_scroll > g_maxScroll) g_scroll = g_maxScroll;
    if (g_scroll < 0) g_scroll = 0;

    // 滚动条只在需要时出现，且留出右边距
    if (g_maxScroll > 0) {
        float trackW = S(3.0f);
        float trackX = (float)W - S(7.0f);
        float trackH = viewBot - viewTop;
        float thumbH = trackH * (viewBot - viewTop) / totalH;
        if (thumbH < S(34)) thumbH = S(34);
        float thumbY = viewTop + (trackH - thumbH) * (float)g_scroll / (float)g_maxScroll;
        FillBox(g, Color(255, 0x1E, 0x22, 0x2A), trackX, viewTop, trackW, trackH);
        FillBox(g, col::accentD, trackX, thumbY, trackW, thumbH);
    }

    // ---------- 日志 ----------
    {
        RectF lg(S(16), (float)H - S(kLogH), (float)(W - SI(32)), S(kLogH) - S(6));
        FlatBox(g, lg, S(6.0f), col::logBg, col::line);

        FillBox(g, col::accent, lg.X + S(14), lg.Y + S(11), S(2), S(9));
        Txt(g, L"执行日志", g_famUI, S(10.5f), FontStyleBold, col::textDim,
            RectF(lg.X + S(22), lg.Y + S(6), S(120), S(18)));

        g_rcClearLog = { (LONG)(lg.GetRight() - S(58)), (LONG)lg.Y + SI(6),
                         (LONG)(lg.GetRight() - S(12)), (LONG)lg.Y + SI(24) };
        bool hc = PtInRect(&g_rcClearLog, pt) != 0;
        Txt(g, L"清空", g_famUI, S(10.0f), FontStyleBold, hc ? col::accent : col::textMute,
            RectF((REAL)g_rcClearLog.left, (REAL)g_rcClearLog.top,
                  (REAL)(g_rcClearLog.right - g_rcClearLog.left), S(18)), StringAlignmentFar);

        g.SetClip(RectF(lg.X + S(14), lg.Y + S(28), lg.Width - S(28), lg.Height - S(36)));
        float lineH = S(15.5f);
        int maxLines = (int)((lg.Height - S(38)) / lineH);
        int start = (int)g_log.size() - maxLines;
        if (start < 0) start = 0;
        float ly = lg.Y + S(28);
        for (size_t i = start; i < g_log.size() && ly < lg.GetBottom() - S(8); ++i, ly += lineH) {
            const std::wstring& s = g_log[i];
            Color c = col::textDim;
            if (!s.empty() && s[0] == L'\u2714') c = col::ok;
            if (!s.empty() && s[0] == L'\u2716') c = col::bad;
            if (!s.empty() && s[0] == L'\u00B7') c = col::text;
            Txt(g, s, g_famMono, S(10.5f), FontStyleRegular, c,
                RectF(lg.X + S(16), ly, lg.Width - S(32), lineH),
                StringAlignmentNear, StringAlignmentNear, true);
        }
        g.ResetClip();
    }

    // 窗口 1px 边框
    {
        SolidBrush ob(Color(255, 0x1A, 0x1E, 0x26));
        Pen obp(&ob, 1.0f);
        g.DrawRectangle(&obp, 0.5f, 0.5f, (REAL)W - 1, (REAL)H - 1);
    }

    BitBlt(dc, 0, 0, W, H, g_memDC, 0, 0, SRCCOPY);
    ReleaseDC(hwnd, dc);
}

// ============================================================ 交互 ====
static void RefreshState(bool force = false) {
    ULONGLONG now = GetTickCount64();
    if (!force && now - g_lastRefresh < 1200) return;
    g_lastRefresh = now;
    g_state = ops::Detect();
}

static void RunAction(int id) {
    const BtnDef* def = nullptr;
    for (auto& d : g_defs) if (d.id == id) { def = &d; break; }
    if (!def) return;

    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    LogLine(NowStamp() + L"\u00B7 " + def->title + L" …");
    UpdateWindow(g_hwnd);

    ops::Result r = def->fn();

    LogLine(NowStamp() + (r.ok ? L"\u2714 " : L"\u2716 ") + r.text);
    LogLine(L"");

    RefreshState(true);
    SetCursor(old);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void SetAdminFlag() {
    HANDLE tok = nullptr;
    g_admin = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        TOKEN_ELEVATION te{};
        DWORD sz = sizeof(te);
        if (GetTokenInformation(tok, TokenElevation, &te, sz, &sz)) g_admin = te.TokenIsElevated != 0;
        CloseHandle(tok);
    }
}

static bool TryElevate() {
    if (g_admin) return false;
    wchar_t self[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    SHELLEXECUTEINFOW sei{ sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = self;
    sei.nShow  = SW_SHOWNORMAL;
    sei.fMask  = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    if (ShellExecuteExW(&sei)) {
        if (sei.hProcess) CloseHandle(sei.hProcess);
        return true;
    }
    return false;
}

// ============================================================ 窗口置顶 / 老板键 ====
static ops::Result ToggleTopmost() {
    g_topmost = !g_topmost;
    SetWindowPos(g_hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    // 置顶时把自己排除在采集之外；取消置顶时恢复可采集
    SetWindowDisplayAffinity(g_hwnd, g_topmost ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);

    ops::Result r;
    r.ok = true; r.changed = true;
    r.text = g_topmost ? L"窗口已置顶，且已从教师端截屏/录屏中隐藏（WDA_EXCLUDEFROMCAPTURE）。"
                       : L"窗口取消置顶，恢复可被采集。";
    return r;
}

static void BossHide(bool hide) {
    if (hide == g_bossHidden) return;
    g_bossHidden = hide;
    if (hide) {
        ShowWindow(g_hwnd, SW_HIDE);
        // 隐藏时降到普通层级，避免留下可探测的 topmost 空窗
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        ShowWindow(g_hwnd, SW_SHOW);
        if (g_topmost) SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetForegroundWindow(g_hwnd);
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

// ============================================================ 防截屏 ====
// 自身防截屏：只给本窗口打 WDA_EXCLUDEFROMCAPTURE，本地照常看到界面，
// 采集端（BitBlt 屏幕 DC / DXGI 桌面复制 / PrintWindow）看到的是窗口位置上的
// 底层画面，即"这个工具不存在"。不再盖任何色块，避免自己也看不见自己。
static bool  g_shieldOn = false;

static void ShieldSync() {
    if (!g_shieldOn || !IsWindow(g_hwnd)) return;
    // WDA 可能被某些外壳/主题重置，定时重打一次，代价极低
    SetWindowDisplayAffinity(g_hwnd, WDA_EXCLUDEFROMCAPTURE);
}

static ops::Result ToggleAntiCapture() {
    g_shieldOn = !g_shieldOn;
    SetWindowDisplayAffinity(g_hwnd, g_shieldOn ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);

    ops::Result r;
    r.ok = true; r.changed = true;
    r.text = g_shieldOn
        ? L"防截屏已开启：教师端截屏/监视看不到本窗口，本地显示与操作完全不受影响。"
        : L"防截屏已关闭，本窗口重新可被采集。";
    return r;
}

// ============================================================ 选窗口 ============================================================
// 用 WH_MOUSE_LL 挂全局鼠标钩：点哪都算，不用切前台、不抢焦点。
enum class PickMode { None, Shield, Topmost };
static PickMode   g_pickMode = PickMode::None;
static HHOOK      g_pickHook = nullptr;
static HHOOK      g_pickKb   = nullptr;
static HWND       g_lastPicked = nullptr;

static void EndPick() {
    if (g_pickHook) { UnhookWindowsHookEx(g_pickHook); g_pickHook = nullptr; }
    if (g_pickKb)   { UnhookWindowsHookEx(g_pickKb);   g_pickKb   = nullptr; }
    g_pickMode = PickMode::None;
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}

// 选窗口期间：Esc 取消
static LRESULT CALLBACK PickKbProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && g_pickMode != PickMode::None) {
        auto* kb = (KBDLLHOOKSTRUCT*)lp;
        if ((wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) && kb->vkCode == VK_ESCAPE) {
            EndPick();
            PostMessageW(g_hwnd, WM_APP + 2, 0, 0);
            return 1;
        }
    }
    return CallNextHookEx(g_pickKb, code, wp, lp);
}

static LRESULT CALLBACK PickProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && g_pickMode != PickMode::None) {
        if (wp == WM_LBUTTONDOWN) {
            auto* ms = (MSLLHOOKSTRUCT*)lp;
            POINT pt = ms->pt;
            HWND hit = WindowFromPoint(pt);
            HWND root = hit ? GetAncestor(hit, GA_ROOT) : nullptr;

            bool mine = (root == g_hwnd);
            if (root && !mine) {
                PickMode mode = g_pickMode;
                EndPick();

                // 钩子回调里不能做重活：丢给窗口消息去执行
                static HWND s_target;
                static PickMode s_mode;
                s_target = root; s_mode = mode;
                PostMessageW(g_hwnd, WM_APP + 1, (WPARAM)s_mode, (LPARAM)s_target);
            }
            return 1;   // 吞掉这次点击，避免点穿到目标窗口
        }
    }
    return CallNextHookEx(g_pickHook, code, wp, lp);
}

static void StartPick(PickMode mode) {
    EndPick();
    g_pickMode = mode;
    g_pickHook = SetWindowsHookExW(WH_MOUSE_LL, PickProc, nullptr, 0);
    g_pickKb   = SetWindowsHookExW(WH_KEYBOARD_LL, PickKbProc, nullptr, 0);
    if (!g_pickHook) {
        g_pickMode = PickMode::None;
        LogLine(NowStamp() + L"\u2716 挂鼠标钩失败，无法进入选窗口模式");
        return;
    }
    SetCursor(LoadCursorW(nullptr, IDC_CROSS));
    LogLine(NowStamp() + L"\u00B7 请点击要" +
            std::wstring(mode == PickMode::Shield ? L"防截屏" : L"置顶") +
            L"的窗口（可点别的程序；按 Esc 取消）");
}

static ops::Result PickWindowForShield();
static ops::Result PickWindowForTopmost();
static ops::Result WindowShieldOff();

static ops::Result PickWindowForShield() {
    StartPick(PickMode::Shield);
    ops::Result r;
    r.ok = true;
    r.text = L"已进入选窗口模式：点击目标窗口即可对它启用防截屏。";
    return r;
}

static ops::Result PickWindowForTopmost() {
    StartPick(PickMode::Topmost);
    ops::Result r;
    r.ok = true;
    r.text = L"已进入选窗口模式：点击目标窗口即可置顶/取消置顶。";
    return r;
}

static ops::Result WindowShieldOff() {
    return ops::WindowShieldStopAll();
}

// ============================================================ 伪装图片选择 ====
static ops::Result PickFakeImage() {
    wchar_t file[MAX_PATH] = L"";

    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner   = g_hwnd;
    ofn.lpstrFilter = L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件\0*.*\0";
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = L"选择监视/截屏时要返回的图片";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) {
        ops::Result r; r.ok = true; r.text = L"已取消选择图片。"; return r;
    }
    return ops::FakeScreenImage(file);
}

// ============================================================ 窗口过程 ====
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        HMODULE dw = LoadLibraryW(L"dwmapi.dll");
        if (dw) {
            typedef HRESULT(WINAPI* PFDwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
            auto pfn = (PFDwmSetWindowAttribute)GetProcAddress(dw, "DwmSetWindowAttribute");
            if (pfn) {
                int pref = 2;                       // DWMWCP_ROUND
                pfn(hwnd, 33, &pref, sizeof(pref));
                COLORREF bc = RGB(0x1A, 0x1E, 0x26);
                pfn(hwnd, 34, &bc, sizeof(bc));
                BOOL dark = TRUE;
                pfn(hwnd, 20, &dark, sizeof(dark));
            }
        }
        SetTimer(hwnd, 1, 1600, nullptr);
        RegisterHotKey(hwnd, 1, MOD_NOREPEAT, VK_F9);   // 老板键
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        Paint(hwnd);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;

    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int newHover = -1;
        for (auto& b : g_painted) if (PtInRect(&b.rc, pt)) { newHover = b.id; break; }
        bool need = (newHover != g_hover);
        g_hover = newHover;
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        bool hand = g_hover >= 0 || PtInRect(&g_rcRefresh, pt) || PtInRect(&g_rcClearLog, pt);
        SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
        if (need) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_hover = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&g_rcClose, pt)) { DestroyWindow(hwnd); return 0; }
        if (PtInRect(&g_rcMin, pt))   { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
        if (pt.y < SI(kTitleH)) {
            ReleaseCapture();
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        if (PtInRect(&g_rcRefresh, pt)) { RefreshState(true); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (PtInRect(&g_rcClearLog, pt)) { g_log.clear(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }

        for (auto& b : g_painted) {
            if (PtInRect(&b.rc, pt)) {
                g_press = b.id;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int id = g_press;
        g_press = -1;
        ReleaseCapture();
        if (id > 0) {
            for (auto& b : g_painted) {
                if (b.id == id && PtInRect(&b.rc, pt)) {
                    g_pending = id;
                    SetTimer(hwnd, 2, 1, nullptr);   // 先画一帧按压态再执行
                    break;
                }
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) {
            ops::FakeScreenKeepAlive();          // 覆盖层保活：始终最上
            ShieldSync();                        // 防截屏遮盖跟随窗口
            ops::State s = ops::Detect();
            bool diff = s.runningProcesses  != g_state.runningProcesses ||
                        s.netFilterLoaded   != g_state.netFilterLoaded  ||
                        s.fileFilterLoaded  != g_state.fileFilterLoaded ||
                        s.keybdLoaded       != g_state.keybdLoaded      ||
                        s.castWindow        != g_state.castWindow       ||
                        s.blackScreen       != g_state.blackScreen      ||
                        s.cmsServiceRunning != g_state.cmsServiceRunning ||
                        s.detail            != g_state.detail;
            g_state = s;
            if (diff) InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == 2) {
            KillTimer(hwnd, 2);
            if (g_pending) { int id = g_pending; g_pending = 0; RunAction(id); }
            return 0;
        }
        return 0;

    case WM_HOTKEY:
        if (wp == 1) { BossHide(!g_bossHidden); return 0; }
        return 0;

    case WM_APP + 2:                        // Esc 取消选窗口
        LogLine(NowStamp() + L"\u00B7 已取消选窗口");
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_APP + 1: {                      // 选窗口回调
        PickMode mode = (PickMode)wp;
        HWND target = (HWND)lp;
        std::wstring title;
        ops::Result r;
        if (mode == PickMode::Shield) {
            r = ops::WindowShieldStart(target, title);
        } else {
            bool isTop = (GetWindowLongPtrW(target, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
            r = ops::WindowTopmost(target, !isTop, title);   // 再点一次即取消
        }

        LogLine(NowStamp() + (r.ok ? L"\u2714 " : L"\u2716 ") + r.text);
        LogLine(L"");
        RefreshState(true);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (g_maxScroll <= 0) return 0;
        short d = GET_WHEEL_DELTA_WPARAM(wp);
        g_scroll -= (d / WHEEL_DELTA) * SI(56);
        if (g_scroll < 0) g_scroll = 0;
        if (g_scroll > g_maxScroll) g_scroll = g_maxScroll;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_GETMINMAXINFO: {
        auto* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = SI(1060);
        mmi->ptMinTrackSize.y = SI(660);
        return 0;
    }
    case WM_SIZE:
        ShieldSync();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_MOVE:
        ShieldSync();
        return 0;

    case WM_NCHITTEST: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &pt);
        RECT cr{}; GetClientRect(hwnd, &cr);
        int B = SI(6);
        bool L = pt.x < B, R = pt.x > cr.right - B, T = pt.y < B, Bo = pt.y > cr.bottom - B;
        if (T && L) return HTTOPLEFT;
        if (T && R) return HTTOPRIGHT;
        if (Bo && L) return HTBOTTOMLEFT;
        if (Bo && R) return HTBOTTOMRIGHT;
        if (T) return HTTOP;
        if (Bo) return HTBOTTOM;
        if (L) return HTLEFT;
        if (R) return HTRIGHT;
        return HTCLIENT;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt{}; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            for (auto& b : g_painted) if (PtInRect(&b.rc, pt)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
            if (PtInRect(&g_rcRefresh, pt) || PtInRect(&g_rcClearLog, pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE;
            }
        }
        break;

    case WM_DESTROY:
        KillTimer(hwnd, 1);
        UnregisterHotKey(hwnd, 1);
        ops::FakeScreenStop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================ 入口 ====
static void UpdateScale(HWND hwnd) {
    typedef UINT(WINAPI* PFN_GetDpi)(HWND);
    HMODULE u32 = LoadLibraryW(L"user32.dll");
    UINT dpi = 96;
    if (u32) {
        auto p = (PFN_GetDpi)GetProcAddress(u32, "GetDpiForWindow");
        if (p) dpi = p(hwnd);
    }
    g_scale = dpi / 96.0f;
    if (g_scale < 1.0f) g_scale = 1.0f;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    g_hinst = hInst;

    typedef BOOL(WINAPI* PFN_SetCtx)(HANDLE);
    HMODULE u32 = LoadLibraryW(L"user32.dll");
    if (u32) {
        auto pfn = (PFN_SetCtx)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (pfn) pfn((HANDLE)-4);   // PER_MONITOR_AWARE_V2
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput gi{};
    ULONG_PTR gdip = 0;
    GdiplusStartup(&gdip, &gi, nullptr);

    g_famUI = new FontFamily(L"Microsoft YaHei UI");
    if (!g_famUI->IsAvailable()) { delete g_famUI; g_famUI = new FontFamily(L"Microsoft YaHei"); }
    if (!g_famUI->IsAvailable()) { delete g_famUI; g_famUI = new FontFamily(L"Segoe UI"); }
    g_famMono = new FontFamily(L"Consolas");
    if (!g_famMono->IsAvailable()) { delete g_famMono; g_famMono = new FontFamily(L"Courier New"); }

    SetAdminFlag();
    BuildDefs();

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"CMSNG_REVERSER";
    wc.hIcon         = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm       = wc.hIcon;
    RegisterClassExW(&wc);

    int W = SI(1240), H = SI(840);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - W) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"CMS-NG 反制工具箱",
                             WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX,
                             sx > 0 ? sx : 0, sy > 0 ? sy : 0, W, H,
                             nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) return 0;

    UpdateScale(g_hwnd);
    g_state = ops::Detect();

    LogLine(L"\u00B7 CMS-NG 反制工具箱就绪 · 目标 极域 v3.4.6178 学生端");
    LogLine(L"\u00B7 驱动层 TDNetFilter / TDFileFilter / TDKeybd · 控制面 本地 gRPC");
    LogLine(L"");

    // 启动即要求管理员：未提权就静默以管理员身份重开自己
    if (!g_admin) {
        wchar_t flag[8]{};
        bool skip = GetEnvironmentVariableW(L"CMSNG_NOELEVATE", flag, 8) > 0;
        if (!skip && TryElevate()) return 0;   // 提权实例接管，本实例退出
        if (!skip) LogLine(L"\u2716 提权被拒绝，以下功能将以受限权限运行");
    }

    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    GdiplusShutdown(gdip);
    return 0;
}
