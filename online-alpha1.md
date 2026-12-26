# 联机副官 alpha-1a

**版本：** `2.8.0-online-alpha1a`  
**分支：** `online-test`  
**控制通道版本：** 40  
**日期：** 2026-12-26

启动器 SHA-256 见同目录 `SHA256SUMS.txt`。

本包是联机多槽位副官第一版测试包的修复构建，替换 alpha-1。它保留正式 2.7.1
单机的全部离线测试，并新增 `online_policy_test` 和 `entry_hook_test`。
**本构建尚未在真实游戏内做过注入或双人联机测试。**
下面的“尚待实机验证”列出了需要重点确认的行为。

**构建验证（2026-12-26）：** Steam 1.12 与零售 1.12 两个配置各跑完 12 个离线
测试（正式 10 个加 `online_policy_test`、`entry_hook_test`），全部通过。
启动器为有效的 32 位 PE。

## alpha-1a 修复

- 修复 teamSetup hook 从 trampoline 返回时的跳转错误。alpha-1 写了
  `jmp dword ptr [trampoline]`，实际读取了 trampoline 开头四个字节
  `83 EC 0C 53`，把 `0x530CEC83` 当成跳转地址；两端的崩溃转储 EIP 都是
  `0x530cec83`。现在 teamSetup 与 dispatch/tick 入口共用同一套带
  `push imm32; ret` 跳转的 hook builder。
- 新增 `entry_hook_test`：在进程内分配可执行代码，实际验证普通入口跳转、
  已有 E9 detour 的链式跳转，以及 dispatch 入口第一个栈参数的读取位置。
- 增加 CreateAI 前置映射检查。崩溃日志和 `Last Replay.RA3Replay` 显示该局
  第三个玩家槽位是游戏生成的 **`post Commentator`**（观察者/评论者）。
  `CreateAI` 对这类槽位会写入 `Player+0x8C`，但 `Player+0x90` 仍为空，
  使 alpha-1 的创建流程停在 `create-fail`。alpha-1a 先使用与 `CreateAI`
  相同的 `Player+0x24` → AI 管理者映射做只读预检，没有映射的观察者/非参赛
  槽位直接跳过，正常参赛玩家槽位仍全部创建。
- 控制通道版本从 39 升到 40，版本标识为 alpha1a；新旧启动器和 DLL 不可混用。

## 本版范围

- 开局 team setup 时按槽位顺序枚举槽位 2..19 中类型为人类、模板已就绪且尚无
  AI/管理器的所有玩家，并对每个候选做 CreateAI 的 AI 管理者映射预检。
  有映射的参赛玩家（包括本机）创建副官；没有映射的 Commentator/观察者槽位跳过。
- 所有槽位固定为**全局托管 + 困难**。启动器中的启用/停用、模式、难度和暂停
  按钮在本版隐藏或禁用；不读取下一局设置。
- 每个槽位有独立的 AI 私有选组、全局控制名单和暂停状态。
- 保留生产归属继承：玩家托管的生产建筑生产出的单位会进入该槽位控制名单，并在
  下一逻辑帧延迟换到该槽位的手控队。托管建筑本身仍留在 AI 队，其生产和出售
  指令由插件拒绝。
- 不提供战术按钮。0-9 号编队保持游戏原用途。

## 操作与同步方式

热键只在本机检测；本机构造一条原生 `saveTeam`（保存编队）命令，送入游戏 UI 的
待发命令队列。发送端不在按键时改状态。所有客户端在该命令的分发帧执行同一事件，
因此不依赖发送端提前生效。

| 热键 | 隐藏编队 | 动作 |
| --- | --- | --- |
| `Z+A` | 80 | 收回当前选中的己方单位/建筑到本槽手控 |
| `Z+S` | 81 | 将当前选中的控制名单对象交还本槽 AI |
| `X+S` | 82 | 交还本槽控制名单中的全部对象 |
| `X+A` | 83 | 暂停/恢复本槽 AI 的新指令 |

补充：

- 编队号 80-83 是隐藏槽，不占用 0-9 号可见编队。探针第六版已验证编队 81 带
  对象 ID 的 UI 队列路径；本版所有事件都走该路径。
- 暂停和全部交还事件也附带一个本机玩家对象的 ID，使保存编队命令保持非空载荷。
  这个 ID 只是传输载荷，状态变更不依赖它；全部交还只在本机控制名单非空时发送。
  如果暂停时连一个可用玩家对象 ID 都找不到，才会退回空载荷路径。
- 每个逻辑帧最多注入一条事件；本机待发队列最多 4 条，溢出会写入
  `online: input-drop`。
- 热键的原生 `S`/`X` 副作用没有屏蔽。按 `Z+S`/`X+S` 时，游戏原本的停止/散开
  命令也会同步执行；这一点和正式版的区别会在日志之外的实际操作中被看到。

## 尚待实机验证

以下行为是本版新增且尚未在真实对局中验证的，应优先测试：

1. 多个槽位同时创建副官，尤其是**远端玩家**的副官创建和 team setup。
2. 隐藏编队 80、82、83 经 UI 待发队列的跨端分发。探针只实测了编队 81；
   编队 80 的 UI 队列路径、编队 82/83 及暂停/全部交还的附加载荷都是新路径。
3. `X+A` 暂停/恢复与 `X+S` 全部交还的远端效果。
4. 超过 4 个对象 ID 的保存编队命令；本版消息可携带最多 512 个，但探针只测过
   最多 4 个。
5. 同一逻辑帧多条命令；本版主动限制为每帧最多一条注入，但事件从 UI 队列分发
   时仍可能与原生命令同帧。
6. 隐藏槽 80-83 作为原生玩家编队槽被保存编队处理器的写入副作用，以及是否与
   AI 内部使用的编队槽冲突。探针已确认 80/81 是合法隐藏槽，未验证 AI 侧占用。
7. 长时间对局中 AI 私有选组、暂停、生产继承和日志抽样上限之外的确定性。
8. 零售 1.12、原版无日冕、观察者、重连、回放和多局连续运行。

## 推荐测试步骤

建议先用与探针第六版相同的环境做第一轮：两端都为 Steam 1.12 + 日冕 3.259 +
RA3BattleNet 2.0.0.4，两名真人玩家，两张端都从**全新游戏进程**开始。

1. 完全退出两端游戏和旧启动器。
2. 两端使用**同一个** `adjutant_launcher.exe`（版本 2.8.0-online-alpha1a），
   不要让正式 2.7.1 启动器或旧 DLL 混入。
3. Steam 原版会自动加载；日冕需要进入主菜单后点“加载副官”。等启动器显示
   “副官已创建”后再开局。
4. 开局属于同一局后，检查两端 `online: ready` 的 `slots=[...]` 一致，并确认
   每个槽位都有 `online: create`。两端建议都从重启游戏后的第一局开始，便于
   用相同的 `seq` 对照。
5. 用 1-2 个己方单位依次测试 `Z+A`、`Z+S`、`X+S`、`X+A`。每次看两端日志
   是否出现相同的 `online: dispatch`、`online: event`、`online: apply` 和
   `online: control`。
6. 选一个己方工厂/基地按 `Z+A`，生产一个单位。两端应有相同的
   `online: born`、`online: born-settled` 和后续 `online: control`，单位最终
   回到手控名单。
7. 按原生 `Ctrl+1` / `1` 等检查 0-9 号编队仍按游戏原逻辑工作；这些命令不应
   产生 `online: dispatch` 事件。
8. 保留两端启动器目录的 `adjutant.log`。若日志不在启动器目录，检查
   `%TEMP%\ra3_adjutant.log`。
9. 用比较脚本先跳过 AI 明细，再全量比较：

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\Compare-OnlineAlpha.ps1 `
     -Left <A的adjutant.log> -Right <B的adjutant.log> -SkipAi
   powershell -ExecutionPolicy Bypass -File .\Compare-OnlineAlpha.ps1 `
     -Left <A的adjutant.log> -Right <B的adjutant.log>
   ```

   如果两端本局序号不同，且各自日志都只保留本局，可加 `-IgnoreSeq`；如果日志
   含多局，先只截取本局，或重启两端游戏后重测。脚本会比较时序敏感事件、
   控制名单、AI/接收组抽样、生产归属和换队记录；指针地址会先归一化。

## 日志字段

- `online: targets` / `online: ready`：本机槽位和副官槽位列表。两端的
  `local` 可以不同，`slots` 应相同。
- `online: create`：按槽位顺序创建副官，`difficulty=2`（困难）。
- `online: player-lookup` / `online: skip-nonplayer`：候选玩家能否创建 AI
  管理者，以及跳过的观察者槽位。
- `online: inject`：本机注入，**只出现在发送端**，不用于跨端比较。
- `online: dispatch`：两端的分发帧、槽位、编队号和参数。
- `online: event` / `online: apply`：事件应用结果。
- `online: control`：排序后的控制名单、数量、建筑数量和校验和，便于比较
  实际名单而不只是数量。
- `online: ai`：每个槽位前 256 条 AI 消息抽样。`allow=0` 表示被暂停或托管
  建筑过滤；`allow=1` 表示转发给原 AI 消费者；`allow=2` 表示插件消费的
  AI 私有选组消息。
- `online: fill`：AI 命令最终交给游戏命令组的对象 ID 抽样。
- `online: born` / `online: born-settled` / `online: transfer`：生产归属继承
  和延迟换队；`ok=1` 才表示换队后读回目标队成功。
- `online: born-overflow` / `born-failed` / `settle-drop` / `born-cancel`：
  生产队列或换队异常，需要在测试中特别留意。

日志中的 `player/ai/mgr`、`team`、`before/target/actual` 游戏地址在两台电脑上
不同，比较脚本会删除这些字段；人工比较时应忽略它们。

## 使用注意

- 本版没有版本握手。两端必须使用相同版本、相同游戏构建和相同日冕/战网环境。
  一端创建失败时，另一端可能仍显示“对局就绪”；请先比较两端 `online: ready`。
- 观察者/评论者槽位（例如游戏生成的 `post Commentator`）不会创建副官，
  因为它们没有 CreateAI 需要的 AI 管理者映射。请确认测试目标确实是实际参赛玩家。
- 本版只支持全局托管；启动器不再使用“指定托管”、下一局模式/难度和
  “暂停 AI”按钮。暂停/恢复请用 `X+A`。
- 热键在聊天或输入框中也按物理按键检测；测试时避免在聊天框里按组合键。
- 未实现战术按钮、观察者/回放/断线重连支持。
- `online: ai`、`online: fill` 每个槽位只记录前 256 条，`born-settled`
  共用的生产日志只记录前 128 条；更晚的确定性要直接看对局表现。
- 对局结束后到下一局开始前，面板可能保留上一局的最后快照；下一局 team setup
  会重置。

## 构建

```powershell
powershell -ExecutionPolicy Bypass -File .\src\build_win32.ps1 `
  -CompilerDir <mingw32 bin> -OnlineAlpha
```

产物在 `build\online-alpha1a\adjutant_launcher.exe`；正式 `dist` 不会被本开关
覆盖。构建会运行正式 10 个离线测试、两个构建配置和新增的
`online_policy_test`、`entry_hook_test`。
