# 免责声明

本工具可能扰乱课堂秩序，请谨慎使用，任何违规使用与本工具无关

# CMS-NG 反制工具箱

针对 **极域电子教室 V7.0 2026 旗舰版（cms-ng，student 端 v3.4.6178 / 3.4.6178.r1172）** 的本地反制工具。
纯 C++20 + 手写 Win32 + GDI+，无 Qt、无第三方运行时，单个 exe 交付。

> 本工具在**受控测试机**上开发与验证：所有驱动、服务、注册表项均来自对 `cms-ng/` 安装目录的静态逆向
> 与本地行为观测。不要在未授权的机器上运行。

---

## 一、它对抗的是什么

极域这一版的限制不是单一进程完成的，而是**三层**叠加：

| 层 | 组件 | 作用 |
|---|---|---|
| 内核 | `TDNetFilter.sys` | 网络过滤，`\\.\TDNetFilter` |
| 内核 | `TDFileFilter.sys` | 文件/USB 过滤，FltLib 通信端口 `\TDFileFilterPort` |
| 内核 | `TDKeybd.sys` | 键盘过滤（含 Ctrl+Alt+Del 屏蔽） |
| 服务 | `sys-cmd-service.exe` | 策略执行器，把教师端指令翻译成上面三个驱动的 IOCTL |
| 服务 | `config-service.exe` | 配置读写（`remote-student-password` 等键） |
| 用户态 | `student.exe` / `screen-pen.exe` | 屏幕广播、黑屏锁屏、屏幕采集 |
| 守护 | `GateSrv` 类服务 + `Global\cmsng-student-restart-event` | 进程被杀后自动复活 |

所以「解网」「解 U 盘」这类功能必须直接打驱动，光杀进程没用——进程会复活，策略会重新下发。

---

## 二、功能与实现依据

### 限制解除

| 功能 | 实现 | 依据 |
|---|---|---|
| 解网络限制 | `CreateFile("\\.\TDNetFilter")` + `DeviceIoControl(h, 0x120014)` | 驱动控制码，0x120010 为恢复 |
| 解 U 盘 / 文件过滤 | `FilterConnectCommunicationPort("\TDFileFilterPort")` + `FilterSendMessage(msg, code=8)` | 8=停止过滤，9=恢复；失败回退 `sc stop TDFileFilter` |
| 解键盘锁 | `BlockInput(FALSE)` + 删 `Scancode Map` + `sc stop TDKeybd` | `libapp-common.dll` 的 `WinLockKeyboardMouse` |
| 解鼠标锁 | 删 `CursorBaseSize`/`MouseSpeed` 劫持 + `BlockInput(FALSE)` | `LockInput.cpp` 的鼠标分支 |
| 解打印/光驱 | 清 `CDDriverPolicy`/`PrinterPolicy` 注册表 + 恢复服务 | `SetPrinterPolicy`/`SetCDDriverPolicy` |
| 清防火墙规则 | 删 `FirewallRules` 里含 Mythware 的项 | `FirewallAddTeacherIP` |
| 清策略名单 | 清 `AppPath`/`NetPolicy` 黑白名单 | `AddAppPolicyNames` 等 |
| 一键全解 | 以上串联 | — |

### 屏幕与广播

| 功能 | 实现 | 依据 |
|---|---|---|
| 窗口化广播 | `PostMessage(broadcastWnd, WM_COMMAND, MAKEWPARAM(1004, BM_CLICK))` | 广播窗口自带「窗口化屏幕」按钮 |
| 最小化广播 | `SetWindowPos(HWND_NOTOPMOST, -32000, -32000)` + `SW_HIDE` + 降优先级 | — |
| 灭黑屏/锁屏 | 隐藏黑屏窗口 → `SW_MINIMIZE` → 模拟 ESC → 杀进程 | `ExitBlackScreen` 四级递进 |
| 还原广播 | 恢复 `HWND_TOPMOST` + 全屏 | — |

### 屏幕伪装（核心）

**思路**：极域是「采集方」。把 `cmsngfake.dll` 注入采集进程，劫持它的
`BitBlt` / `StretchBlt` / `PrintWindow`；凡源 DC 是**屏幕**的，把目标 DC 的像素替换成
指定图片或纯黑。

**关键性质：本机显示 100% 不受影响。** 不创建任何覆盖窗口、不改桌面 DC，只有
「被采集出去的那份像素」被换掉。教师端看到黑屏/指定图片，学生本机照常操作。

- 配置：`C:\ProgramData\cmsng_fake.cfg`（UTF-16LE，首行 `black`|`image`，次行图片路径）
- 热更新：DLL 每 700ms 比对文件时间戳，换图不用重启被注入进程
- 停止：全局事件 `Global\cmsng_fake_stop_all`
- 目标进程：`student.exe`、`screen-pen.exe`、`teacher.exe` 等（可用环境变量
  `CMSNG_FAKE_EXTRA=a.exe;b.exe` 追加）
- 补注入：界面每 5 秒重扫一次，应对极域守护导致的重启

**已验证**：`capturer.exe`（每秒 `BitBlt(GetDC(NULL))` 存 PNG）注入后，
第 3 帧起抓到的就是目标图片，且与源文件字节数一致；本机屏幕无任何变化。

### 窗口屏蔽（WDA）

`SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)` 只能由窗口所属进程设置，
所以同样走注入：`cmsngshield.dll` 注入后对该进程所有可见顶层窗口套用 0x11，
并每 900ms 复查（窗口可能被重建）。停止走全局事件 `Local\cmsng_shield_stop_all`。

**注意**：WDA 挡得住 `PrintWindow` / 部分 DXGI 路径，但**挡不住**对屏幕 DC 的
`BitBlt`（那会把 WDA 窗口一起抓走）。要挡 BitBlt 用「屏幕伪装」，两者互补。

### 进程控制

| 功能 | 实现 |
|---|---|
| 强制结束进程 | 先 `sc stop` 相关服务，再按目标表全量击杀 |
| 结束 + IFEO | 追加写 `Image File Execution Options\<exe>\Debugger` |
| 清除 IFEO | 删上述 `Debugger` 值 |
| 阻断复活 | 禁服务 + 清失败恢复动作 + 禁用计划任务 + IFEO 兜底 + 置位 `Global\cmsng-student-restart-event` |
| 恢复服务 | 改回 `auto` 启动 |

### 冻结

| 模式 | 实现 |
|---|---|
| 冻结 · 挂起 | `NtSuspendProcess`（动态取址） |
| 冻结 · 0MB | `SetProcessWorkingSetSizeEx(h,-1,-1)` → `EmptyWorkingSet` → 全地址空间 `VirtualUnlock` → Job Object `JOB_OBJECT_LIMIT_PROCESS_MEMORY=0` + `ProcessMemoryLimit=0` |
| 冻结 · 组合 | 挂起 + 0MB + `IDLE_PRIORITY_CLASS` |
| 解冻 | `NtResumeProcess` + 恢复 `NORMAL_PRIORITY_CLASS` + 关 Job |

0MB 模式的原理：把工作集压到 0 并用 Job 限制进程内存上限为 0，进程任何一次缺页
都会拿不到物理页而挂起等待——表现为「冻住」，且不消耗 CPU。

### 情报

| 功能 | 实现 |
|---|---|
| 取卸载密码 | 读 `HKLM\SOFTWARE\TopDomain\e-Learning Class\Student` 的 `knock1`，每 4 字节 XOR `{0x50,0x45,0x43,0x4C}` 后取奇数位 |
| 注册表快照 | 全量导出 TopDomain 树 + Uninstall 树 |

### 其它

- **老板键 F9**：隐藏/显示本窗口（`RegisterHotKey` + `MOD_NOREPEAT`）
- **窗口置顶**：切换 `HWND_TOPMOST`，同时同步 WDA 状态
- **选窗防截屏 / 选窗置顶**：低级鼠标钩子取 `WindowFromPoint` → `GetAncestor(GA_ROOT)`，
  跳过自身；选完自动退出钩子。置顶按钮再点一次即取消
- **自动提权**：启动时未提权则 `ShellExecuteExW("runas")` 重启自己
  （调试可设 `CMSNG_NOELEVATE=1` 跳过）

---

## 三、构建

### CMake（推荐）

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
# 产物：build/out/CMSNGTool.exe
```

两个注入 DLL 会被自动编译 → 转成字节数组 → 内嵌进 exe（`work/embed.py`），
所以**交付物只有一个 exe**，运行时自己释放到 `%TEMP%`。

### 手工编译（MinGW-w64）

```bash
cd src
# 注入模块
g++ -std=c++20 -O2 -static -shared -o ../out/cmsngshield.dll shield_dll.cpp
g++ -std=c++20 -O2 -static -shared -o ../out/cmsngfake.dll  fake_dll.cpp -lgdiplus -lgdi32 -luser32 -lole32 -luuid
# 内嵌
python ../work/embed.py ../out/cmsngshield.dll shield_blob.h ShieldDll
python ../work/embed.py ../out/cmsngfake.dll   fake_blob.h   FakeDll
# 主程序
g++ -std=c++20 -municode -O2 -static -o ../out/CMSNGTool.exe \
    ops.cpp ops_screen.cpp ops_window.cpp main.cpp \
    -lgdiplus -lshlwapi -lpsapi -ladvapi32 -lshell32 -lole32 -luuid -lcomdlg32 -mwindows
```

需要管理员权限运行（驱动 IOCTL、写 HKLM、注入系统进程都必须提权）。

---

## 四、自测工具

```bash
# 模拟极域采集端：每秒 BitBlt(GetDC(NULL)) 存 PNG
capturer.exe cap 10

# 端到端验证伪装（另开窗口）
set CMSNG_FAKE_EXTRA=capturer.exe
fakescreen_cli.exe black
fakescreen_cli.exe image E:\path\to\fake.png
fakescreen_cli.exe stop
```

看到的 `cap_XX.png` 从第 3 帧起应变成纯黑或指定图片，而本机屏幕不动。

---

## 五、已知边界

- **gRPC 本地端口未定位**：端口在运行时从配置键读取（`fd-port`、`svccfg` 等），
  字符串里没有硬编码端口号。本工具因此**不依赖 gRPC**，全部走驱动 IOCTL + 注册表。
- **`etc/*.cmscfg` 是 GOST 加密**（`config-service.exe` 里有 `decryptGostFile`），未解。
- **卸载密码**：只覆盖 `knock1` 这一种已知编码；若版本改了算法会解不出。
- **DXGI 桌面复制**：伪装只拦 GDI 路径（BitBlt/StretchBlt/PrintWindow）。
  若对方改用 `IDXGIOutputDuplication`，需要额外挂 `d3d11.dll`。
- **WDA 与 BitBlt**：见上。

---

## 六、文件结构

```
src/
  main.cpp          界面（双栏瀑布、扁平、GDI+ 自绘）
  ops.h             接口
  ops.cpp           驱动 IOCTL / 注册表 / 进程 / 冻结
  ops_screen.cpp    采集侧画面替换（注入调度 + 配置写入）
  ops_window.cpp    按窗口注入（WDA 防截屏 / 置顶）
  shield_dll.cpp    WDA 注入模块
  fake_dll.cpp      采集劫持模块（BitBlt/StretchBlt/PrintWindow）
work/
  embed.py          DLL → 字节数组头文件
  shot.exe          窗口截图（PrintWindow）
```

---

## 七、免责

仅用于本地受控环境的对抗性研究与教学演示。使用者需自行确保对目标机器拥有
合法操作授权。
