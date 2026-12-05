// 抓窗口截图：PrintWindow + BitBlt 兜底，保存 BMP
#define WINVER 0x0A00
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <string>
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")

static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    auto* pInfo = (Gdiplus::ImageCodecInfo*)malloc(size);
    Gdiplus::GetImageEncoders(num, size, pInfo);
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(pInfo[i].MimeType, format) == 0) { *pClsid = pInfo[i].Clsid; free(pInfo); return i; }
    }
    free(pInfo);
    return -1;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) { wprintf(L"usage: shot <hwnd-hex|pid> <out.bmp>\n"); return 1; }
    HWND hwnd = nullptr;
    std::wstring a = argv[1];
    if (a.find(L"0x") == 0 || a.find(L"0X") == 0) hwnd = (HWND)wcstoull(a.c_str(), nullptr, 16);
    else {
        DWORD pid = (DWORD)_wtoi64(a.c_str());
        struct Ctx { DWORD pid; HWND h; } ctx{ pid, nullptr };
        EnumWindows([](HWND h, LPARAM lp) -> BOOL {
            Ctx* c = (Ctx*)lp; DWORD p = 0; GetWindowThreadProcessId(h, &p);
            if (p == c->pid && IsWindowVisible(h) && GetWindow(h, GW_OWNER) == nullptr) {
                wchar_t t[256]; GetWindowTextW(h, t, 256);
                if (wcslen(t) > 0) { c->h = h; return FALSE; }
            }
            return TRUE;
        }, (LPARAM)&ctx);
        hwnd = ctx.h;
    }
    if (!hwnd) { wprintf(L"window not found\n"); return 2; }
    RECT rc; GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    wprintf(L"hwnd=%p size=%dx%d\n", hwnd, w, h);
    HDC sdc = GetWindowDC(hwnd);
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, w, h);
    HGDIOBJ old = SelectObject(mdc, bmp);
    BOOL ok = PrintWindow(hwnd, mdc, 2 /*PW_RENDERFULLCONTENT*/);
    if (!ok) BitBlt(mdc, 0, 0, w, h, sdc, 0, 0, SRCCOPY);
    SelectObject(mdc, old);
    DeleteDC(mdc); ReleaseDC(hwnd, sdc);

    Gdiplus::GdiplusStartupInput si; ULONG_PTR tok;
    Gdiplus::GdiplusStartup(&tok, &si, nullptr);
    {
        Gdiplus::Bitmap gb(bmp, nullptr);
        CLSID clsid;
        GetEncoderClsid(L"image/png", &clsid);
        gb.Save(argv[2], &clsid, nullptr);
    }
    Gdiplus::GdiplusShutdown(tok);
    DeleteObject(bmp);
    wprintf(L"saved %s\n", argv[2]);
    return 0;
}
