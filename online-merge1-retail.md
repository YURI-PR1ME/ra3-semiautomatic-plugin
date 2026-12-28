# 联机合并 1.1 · 零售 1.12 支持对照

本页记录给合并 1.1 增加零售 1.12 房间聊天支持时使用的地址和证据。合并 2 已继承这些零售地址；五按钮整合版的实机验证另见 [online-merge2.md](online-merge2.md)。

## 行为范围

- 只扩展准备房聊天所用的 APT 发送、房间检测和锁解析；
- Steam 1.12 路径保持不变；
- AI 运行时地址本来就由 `build_profile.h` 按 Steam/零售编译；
- 房间协议、AI 配置表和建队前创建逻辑不变；
- 构建仍同时内嵌 Steam 和零售 DLL。

## 地址对照

| 项目 | Steam 1.12 | 零售 1.12 |
|---|---|---|
| 生产路径标记 RVA | `0x0084D3A8` | `0x008462C0` |
| APT 功能调用入口 RVA | `0x005FA050` | `0x0065C3D0` |
| APT 锁全局地址 RVA | `0x008F0EE4` | `0x008EBD54` |
| 本机运行时的 APT 入口 VA | `0x009FA050`（基址 `0x00400000`） | `0x00A5C3D0` |
| 锁全局 VA | `0x00CF0EE4` | `0x00CEBD54` |
| 锁对象偏移 | `+0x238` | `+0x238` |

生产标记字符串：

```text
Steam:  E:\Projects\Ra3\Production\code\SageEngine\source\GameEngine\GameLogic/Object/Contain/OpenContain.h:144
零售:   3_QABUILD_EALA-BUILD20\RA3\code\SageEngine\source\GameEngine\GameLogic/Object/Contain/OpenContain.h:144
```

## 核对依据

- 零售 `ra3_1.12.game`：大小 `9,306,112`，SHA-256 `BBB20686222678209DD16F11FBD8F2025072FE3F2D851EECEFD83639C5AEC0FD`；
- 零售文件在 RVA `0x0065C3D0` 的 17 字节 APT 入口签名与 Steam 相同；
- 零售文件在 RVA `0x008462C0` 的生产标记与上面列出的零售字符串完全匹配；
- `NativeDll.dll` / `RA3LuaBridge.dll` 的游戏地址解析表同时包含 Steam 与零售地址；`0x02CFA556` 对应的地址对为 `0x00CF0EE4` / `0x00CEBD54`，已知的 players、gameLogic 等地址对使用同样的 Steam/零售选择关系；
- 据此可以确定零售锁全局是 `0x00CEBD54`，而 APT 入口 pair 是 `0x009FA050` / `0x00A5C3D0`。

## 验证结果

- Steam 与零售两种 DLL 配置的完整构建和离线测试均通过；
- 零售 APT 入口签名、生产标记以及 Steam/零售地址对的静态核对通过；
- 单端：2026-12-28 04:55 UTC，零售 `retail-2009` 的 `TARGET`、`LOCK ok`、昵称取得、进房和 `SENT kind=H/C` 均成功；单端没有对端，因此没有 `RX`；
- 双端：2026-12-28 05:09 UTC，两台零售 `retail-2009` 客户端进入同一私人房：
  - 本机 PID 23492 在槽 3，`code=112`、`version=6`、identity `VQOLGk1nwhI`；
  - 对端 PID 16284 在槽 2，`code=103`、`version=9`、identity `YehJY2_BhAQ`；
  - 两端均确认 `tag=-ogSeGPXnYE`、`rows=2`、`confirmed=1`，随后 `ROOM consume ... players=2 closed=1 result=ok`；
  - 两端游戏日志都记录 `merge-commit stage=pre-team frame=0 tag=-ogSeGPXnYE`，槽 2 创建 `difficulty=3`、槽 3 创建 `difficulty=2`；
  - 两端 `team-check` 在帧 1、30、300、600、900、1200 的两个槽均为 `ok`；没有 `create-fail`、`config-abort`、`merge-skip` 或接收错误。
- Steam 与零售两份游戏日志、接收日志中大小写敏感的 `ERROR`、`RX-REJECT`、`create-fail`、`config-abort`、`merge-skip` 扫描均为 0 命中。

本次验证使用 `2.9.0-online-merge1.1`、控制版本 48 的构建；版本标识未改变。

## 复测步骤

1. 先用 RA3BattleNet 启动零售 1.12，保持游戏进程运行；再运行新启动器加载插件（启动器只注入，不启动游戏）。启动器日志应先出现 `detect: pid=...`，再进入私人准备房，暂不开始对局。
2. `online_receiver.log` 应出现：

```text
BEGIN merge=1.1 wire=ADJ2 ... build=retail-2009
TARGET game_base=0x00400000 target=0x00A5C3D0
LOCK ok global=0x00CEBD54 object=... cs=...
ROOM enter ...
ROOM table ... rows=2 ... confirmed=1 error=none
ROOM consume ... players=2 closed=1 result=ok
```

3. 双端进房后再确认 `RX-ACCEPT`、双方名单/校验码一致、开局队伍检查通过和副官创建成功。
4. 若失败，优先检查 `unsupported game build marker`、`APT target signature mismatch`、`LOCK wait global=0x00CEBD54` 或 `ROOM receive-only`。

以上步骤保留用于复测；本次双端验证已在 2026-12-28 完成。
