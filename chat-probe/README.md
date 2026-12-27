# RA3 房间聊天独立测试端 0.4

这是独立测试工具的源代码，不属于副官构建，也不会被副官启动器加载。0.4 已完成双机实机测试；完整结果、异常和后续协议结论见 [online-beta4-chat-probe.md](../online-beta4-chat-probe.md)。

## 用途

由物理 F8 触发，通过 APT 调用当前房间的 `ChatComponent` 发送 5 个 `RA3CHAT-XXXXXXXX` 测试码，并在随后 20 秒扫描游戏进程内存。接收仍是诊断用途的内存扫描，不能作为正式同步中“当前房间可见聊天”的读取方式。

## 文件

- `src/chat_probe.cpp`：注入 DLL，负责游戏目标和 APT 锁校验、等待 F8、经 `ChatComponent` 发送测试码、内存扫描。
- `src/chat_probe_injector.cpp`：查找 `ra3_1.12.game` 进程并注入 DLL。
- `src/build.ps1`：32 位 MinGW 构建脚本。

## 构建

在仓库根目录用 32 位 MinGW：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\chat-probe\src\build.ps1 `
  -CompilerDir '<32 位 MinGW 的 bin 目录>'
```

输出为 `chat-probe\build\chat_probe.dll` 和 `chat-probe\build\chat_probe_injector.exe`。将两者放在同一目录，运行注入器，并在游戏启动后进入房间按 F8。测试步骤和日志字段说明见根目录的 [online-beta4-chat-probe.md](../online-beta4-chat-probe.md)；带预编译文件和 SHA-256 的发布包不在本仓库内。
