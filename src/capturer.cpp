// 模拟极域采集端：每秒 BitBlt(GetDC(NULL)) 存一张 PNG，持续 N 秒。
// 中途注入 cmsngfake.dll，之后抓到的应该是黑图/指定图。
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <gdiplus.h>
#include <cstdio>
#include <string>

using namespace Gdiplus;

static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    auto* info = (ImageCodecInfo*)malloc(size);
    GetImageEncoders(num, size, info);
    int found = -1;
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(info[i].MimeType, format) == 0) { *pClsid = info[i].Clsid; found = (int)i; break; }
    }
    free(info);
    return found;
}

int wmain(int argc, wchar_t** argv) {
    const wchar_t* prefix = argc > 1 ? argv[1] : L"cap";
    int seconds = argc > 2 ? _wtoi(argv[2]) : 15;

    GdiplusStartupInput gi{};
    ULONG_PTR tok = 0;
    GdiplusStartup(&tok, &gi, nullptr);

    CLSID png{};
    GetEncoderClsid(L"image/png", &png);

    int W = GetSystemMetrics(SM_CXSCREEN);
    int H = GetSystemMetrics(SM_CYSCREEN);
    wprintf(L"pid=%lu  %dx%d  %d frames\n", GetCurrentProcessId(), W, H, seconds);
    fflush(stdout);

    for (int i = 0; i < seconds; ++i) {
        HDC screen = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, W, H);
        HGDIOBJ old = SelectObject(mem, bmp);

        BOOL ok = BitBlt(mem, 0, 0, W, H, screen, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        (void)ok;

        Bitmap b(bmp, nullptr);
        wchar_t name[MAX_PATH]{};
        wsprintfW(name, L"%s_%02d.png", prefix, i);
        b.Save(name, &png, nullptr);

        DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);

        wprintf(L"frame %d ok=%d\n", i, ok);
        fflush(stdout);
        Sleep(1000);
    }

    GdiplusShutdown(tok);
    return 0;
}
