// fakescreen_cli.cpp — 采集劫持链路的命令行自测：
//   fakescreen_cli.exe black | image <path> | stop | status
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <string>
#include "ops.h"

int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdout), _O_U16TEXT);
    if (argc < 2) { wprintf(L"usage: black|image <path>|stop|status\n"); return 2; }

    std::wstring cmd = argv[1];
    ops::Result r;

    if (cmd == L"black")       r = ops::FakeScreenBlack();
    else if (cmd == L"image" && argc >= 3) r = ops::FakeScreenImage(argv[2]);
    else if (cmd == L"stop")   r = ops::FakeScreenStop();
    else if (cmd == L"status") {
        wprintf(L"active=%d black=%d image=%s\n",
                ops::FakeScreenActive() ? 1 : 0,
                ops::FakeScreenActive() ? 1 : 0,
                ops::FakeScreenImagePath().c_str());
        return 0;
    }
    else { wprintf(L"bad args\n"); return 2; }

    wprintf(L"ok=%d changed=%d\n%s\n", r.ok ? 1 : 0, r.changed ? 1 : 0, r.text.c_str());
    return r.ok ? 0 : 1;
}
