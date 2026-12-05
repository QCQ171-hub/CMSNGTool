// 采集劫持自检：向目标进程注入 cmsngfake.dll，再由被注入进程自己截图，
// 验证它抓到的是黑图而不是真实桌面。
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <cstdio>
#include <string>

static bool Inject(DWORD pid, const std::wstring& dll) {
    HANDLE h = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!h) { wprintf(L"OpenProcess fail %lu\n", GetLastError()); return false; }
    SIZE_T len = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(h, nullptr, len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) { wprintf(L"VirtualAllocEx fail %lu\n", GetLastError()); CloseHandle(h); return false; }
    WriteProcessMemory(h, remote, dll.c_str(), len, nullptr);
    auto pLoad = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HANDLE t = CreateRemoteThread(h, nullptr, 0, pLoad, remote, 0, nullptr);
    if (!t) { wprintf(L"CreateRemoteThread fail %lu\n", GetLastError()); CloseHandle(h); return false; }
    WaitForSingleObject(t, 5000);
    DWORD code = 0; GetExitCodeThread(t, &code);
    wprintf(L"LoadLibraryW -> 0x%p\n", (void*)(ULONG_PTR)code);
    CloseHandle(t);
    VirtualFreeEx(h, remote, 0, MEM_RELEASE);
    CloseHandle(h);
    return code != 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) { wprintf(L"usage: faketest.exe <pid> <dll>\n"); return 2; }
    DWORD pid = (DWORD)_wtoi(argv[1]);
    if (!Inject(pid, argv[2])) return 1;
    wprintf(L"injected into %lu\n", pid);
    return 0;
}
