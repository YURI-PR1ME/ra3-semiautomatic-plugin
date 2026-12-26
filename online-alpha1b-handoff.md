# 联机副官 alpha-1b 交接报告

**日期：** 2026-12-26  
**分支：** `online-test`  
**功能提交：** `38d5db7`（alpha-1b 最终构建）  
**版本：** `2.8.0-online-alpha1b`，控制通道 41  
**状态：** alpha-1b 双人实机测试通过；beta1 尚未开始。

alpha-1b 测试包位于 `build\online-alpha1b\`，外部包为
`C:\Users\Cartan\Documents\ra3aicp\RA3-2.8.0-online-alpha1b-test.zip`。

启动器 SHA-256：
`CAF8F08941A4AC610B44840A2573EFA5BF70B53175701CC2B6316191BB22EDA7`。

## 1. 当前结论

- alpha-1b 本轮没有崩溃、没有不同步，用户反馈各项操作符合之前的全局托管设计。
- 修复后的生产归属继承在真实对局生效：槽位 2 的 30 个单位全部触发
  `online: born` 并成功换队。
- 两端日志在 `targets`、`ready`、`skip-nonplayer`、`create`、`dispatch`、
  `event`、`apply`、`control`、`ai`、`fill`、`born`、`born-settled`、
  `transfer` 类别上完全一致。
- 本局 `post Commentator` 观察者槽位仍被正确跳过；两个真人槽位都创建了副官。
- alpha-1b 仍未包含：五战术按钮/任务系统、指定托管模式、启动器的模式/难度/启停
  设置、启动器暂停按钮。beta1 尚未开始。

## 2. alpha-1b 实机测试

### 环境

- 两端：Steam 1.12 + 日冕 3.259 + RA3BattleNet 2.0.0.4，alpha-1b 版本 41。
- 地图：`[corona]holiday_island`。
- 本机日志：`build\online-alpha1b\adjutant.log`，槽位 2。
- 对端日志：`C:\Users\Cartan\Documents\xwechat_files\wxid_wopuyuhkxzat22_c0cf\msg\file\2026-12\adjutant(12).log`，槽位 3。
- 对局最长记录逻辑帧：6001。

### 数据统计

| 项目 | 结果 |
| --- | --- |
| `targets` / `ready` | 均为 `slots=[2,3] count=2` |
| `skip-nonplayer` | 槽位 4，`post Commentator` |
| `create` | 槽位 2、3 均创建成功 |
| `dispatch/event/apply` | 各 8 条，逐帧一致 |
| `control` | 38 条，逐条一致 |
| `born` | 30 条，全部为槽位 2；生产建筑 688、765 |
| `born-settled` | 30 条，全部成功 |
| `transfer` | 27 条，`ok=1` |
| `born-miss` / `born-overflow` / `born-failed` / `settle-drop` | 0 |
| `ai` / `fill` | 每槽各 256 条，共 512 条，两端一致 |
| `fog` | 21 条，每 300 帧采样 |
| Crash | 无 |
| Desync | 用户测试期间无；两端日志与比较脚本核对通过 |

### 本轮实际执行的操作

- 槽位 2：
  - 第 218 帧 `Z+A` 收回生产建筑 688；
  - 第 366 帧 `Z+S` 交还 3 个单位；
  - 第 412 帧 `Z+S` 交还生产建筑 688；
  - 第 436 帧再次 `Z+A` 收回 688；
  - 第 1468 帧 `Z+A` 收回生产建筑 765；
  - 第 1848、1861 帧两次 `Z+S` 交还单位集合。
- 槽位 3：
  - 第 5303 帧 `Z+A` 收回 21 个单位。
- 本轮没有执行 `X+S`（组 82）或 `X+A`（组 83）；没有进入指定托管模式。

### 生产继承验证

- 槽位 2 在 688、765 两座生产建筑上产出的 30 个单位全部先记录 `online: born`，
  再记录 `online: born-settled`，并进入控制名单。`born` 与 `born-settled`
  数量一一对应。
- 槽位 3 本轮没有收回生产建筑，因此没有 `born` 记录；这不表示槽位 3 的路径
  失效。
- `born-probe` / `born-ctx` 显示回调均运行在游戏线程，`ctx` 值不是 Player
  指针（例如槽位 2：`ctx=08895810`、`player=032B2610`），与下面的静态结论
  一致。
- 无 `born-miss`，说明托管生产者的槽位匹配没有再遗漏。

### 日志抽样上限

- `ai`：槽位 2 第 722 帧、槽位 3 第 865 帧达到 256 条上限。
- `fill`：槽位 3 第 2665 帧、槽位 2 第 5322 帧达到 256 条上限。
- 因此 `ai`/`fill` 的跨端比较只覆盖到各自上限；`control`、`born`、
  `born-settled`、`transfer` 等未达上限，继续记录到第 5303 帧的远端事件。
- 本轮没有到 `born`（128 条/槽）或 `transfer`（256 条/槽）的上限。

### 迷雾诊断

本局所有 `online: fog` 采样显示：

- 本机玩家 `type=1`、AI/管理者存在、`flag106=0`、`flag107=0`、`view=0`；
- 玩家模板标志 `tplFlag=1`，AI vtable 为 `00C61048`，虚函数为 `00742EF0`；
- `logic170=0`、`logic15c=0`；
- 直到第 5701 帧本机 `flag123c` 仍为 0；第 6001 帧（对局末尾）本机
  `flag123c=1`，而对端本机仍为 0，符合本机被击败/进入出局观察状态。

本轮换用了 `[corona]holiday_island`，用户没有再提出迷雾问题；日志中没有直接的
“是否显示迷雾”字段，不能仅凭本报告断言迷雾的视觉效果。上一轮出现全图可见的
地图是 `[corona]blood_resort_akira`，其迷雾相关日志字段同样正常。

## 3. 探索与根因

### 3.1 alpha-1 的 teamSetup 崩溃

- 两个崩溃转储 EIP 均为 `0x530CEC83`，栈顶为 teamSetup 返回地址。
- 原因：自定义 teamSetup stub 尾部写了 `jmp dword ptr [trampoline]`，把
  trampoline 开头字节 `83 EC 0C 53` 当成跳转地址。
- 修复：改用共享的 `buildEntryHook()`，其尾部为 `push forward; ret`。
- 新增 `entry_hook_test`，在进程内实际执行普通入口、已有 E9 链和 dispatch
  栈参数路径。

### 3.2 `post Commentator` 虚拟观察者

- RA3 对局会自动加入名为 `post Commentator` 的虚拟观察者 Player；
  RA3BattleNet 也会过滤这个虚拟玩家。
- 该槽位没有 CreateAI 需要的 AI 管理者映射。alpha-1 把它当普通人类槽位创建
  AI，导致 `Player+0x8C` 被写入但 manager 为空，随后 `create-fail`。
- alpha-1a 之后先用与 CreateAI 相同的 `Player+0x24` → AI 管理者映射只读预检，
  无映射的槽位直接跳过。

### 3.3 生产归属继承未触发

- alpha-1a 两端日志完全没有 `online: born`，单位的默认控制权仍是 AI。
- 反汇编结论：
  - Steam 生产完成调用点 `0x007F96FB`，目标 `0x007B0420`；
    零售对应 `0x007BB3AB` / `0x00771F40`。
  - 目标函数从栈上读取两个对象：生产建筑、新单位；不读取 ECX。
  - 调用点前 `mov ecx, ebp` 的 ECX 是生产建筑上的 **ProductionUpdate**
    对象，不是拥有者 Player。原 `selection-notes` 中“ECX 为拥有者玩家”的
    描述是错误的，已修正。
  - 拥有者 Player 实际来自生产建筑 `+0x418`，在较早的 `0x88B4A0` 通知中
    使用，随后在调用 `0x7C7E60` 前被覆盖。
- alpha-1a 用 ECX 去匹配槽位玩家，永远匹配不到。
- alpha-1b 修复：遍历活动槽位，按“生产建筑是否在该槽位控制名单中”以及
  “新单位的归属玩家”匹配；不再依赖 ECX。`online_policy_test` 增加两槽位
  顺序/归属回归测试。
- 本轮 30 次 `born` 已验证修复有效。

### 3.4 迷雾/全图可见

- 静态分析未发现“给人类玩家创建 AI”会关闭迷雾的路径：
  - `fogDecideFunc`（Steam `0x87CE40`）先要求玩家模板
    `[[Player+0x10]]+4 == 1`；
  - 有 AI 时调用 AI vtable `+0x2C`。`AIPlayer` 和 `AISkirmishPlayer` 的
    该项都是 `0x742EF0`（`mov al,1; ret`），结果与无 AI 玩家相同；
  - `CreateAI` 和管理者构造不写观察者标记，也不写 `PlayerList+0x80`；
  - `Player+0x2C=1` 只在 AI 虚函数返回 0 时作为后备分支使用，本路径不会
    走到。
- 引擎选择“本机迷雾玩家”的逻辑：
  - `Player+0x106`、`Player+0x123C` 任一非零时，`0x877580` 才改用
    `PlayerList+0x80` 的观察玩家；
  - `0x877600` 对 `PlayerList+0x80` 的唯一调用点不在 AI 路径；
  - 因此 `post Commentator` 不会仅因存在就改变真人玩家的迷雾，除非本机玩家
    自己已被标记为 observer/out。
- 另外发现游戏注册了地图脚本动作 `SET_LOGIC_FOG_STATE`，地图/脚本可以关闭
  全局迷雾；`GameLogic+0x170` 是迷雾更新提前退出的候选字段。
- 之前出现问题的地图是自定义 `[corona]blood_resort_akira`；本轮换到
  `[corona]holiday_island` 后没有再报告迷雾问题。现有证据更倾向于上一轮是
  地图/脚本配置，但未能直接读取该地图的内部脚本，不能最终证实。
- 迷雾逻辑没有改动。alpha-1b 只增加了只读 `online: fog` 诊断。

## 4. 已实施修改

### 提交

| 提交 | 内容 |
| --- | --- |
| `c415c53` | alpha-1 初始多槽位联机副官（已被后续修复替代） |
| `1cfae4d` | 修复 teamSetup hook 崩溃；跳过 `post Commentator` 等观察者槽位 |
| `608f4aa` | 修复生产归属继承槽位匹配；加入 born/fog 诊断；alpha-1b |
| `f0c119c` | 扩展出生回调探针、born 失败诊断和雾相关字段 |
| `38d5db7` | 最终 fog 字段、地图/观察者分析、文档和 alpha-1b 包 |

### 主要文件

- [src/online_adjutant.cpp](src/online_adjutant.cpp)：入口 hook、观察者预检、
  多槽位控制、生产继承诊断、fog 诊断。
- [src/online_policy.h](src/online_policy.h)：`inheritFirst` 多槽位继承匹配。
- [src/build_profile.h](src/build_profile.h)：AI 管理者映射地址。
- [tests/entry_hook_test.cpp](tests/entry_hook_test.cpp)：入口 hook 实机式
  回归测试。
- [tests/online_policy_test.cpp](tests/online_policy_test.cpp)：双槽位顺序和
  生产归属测试。
- [selection-notes.md](selection-notes.md)：修正生产回调 ECX 语义。
- [online-alpha1.md](online-alpha1.md)：alpha-1b 使用说明、诊断字段和实机
  步骤。

### 构建/验证

- Steam 1.12 与零售 1.12 两个配置各 12 个离线测试，全部通过。
- alpha-1b 测试包和 `SHA256SUMS.txt` 已生成。
- 本轮实机只覆盖 Steam 1.12 + 日冕 3.259；零售、原版、观察者、回放、断线
  重连仍未实机验证。

## 5. 下一阶段：beta1

用户已提出的 beta1 要求（尚未开始）：

> 除五个战术操作暂不实现外，把正式 2.7.1 的其他功能做进联机版。

按现有正式版功能，五个暂不实现的操作应为：计划进攻、立刻进攻、打击目标、
驻守地点、自主指挥。这一点在开始前值得再和用户确认一次；当前 alpha 没有
战术按钮/任务系统。

### beta1 需要纳入的内容（待开始）

- 启动器恢复：下局启用/停用、模式（全局/指定托管）、难度、暂停按钮及相关
  状态显示。
- 指定托管模式：每槽独立 allow-list；Z+A/Z+S/X+S 的不同语义；生产继承的
  指定托管分支；AI 指令 allow-list 过滤。
- 启动器/面板状态：模式、难度、暂停、控制名单计数等。
- 保留联机两端确定性，不破坏现有 born 归属、多槽位事件同步和日志核对。

### 开始 beta1 前必须解决的设计问题

**设置如何跨端一致。** 当前每个客户端都会为所有真人槽位创建并运行一份 AI。
模式、难度、启用/停用如果两端不同，AI 行为和过滤结果会分歧，可能直接导致
不同步。

- 难度和启用/停用必须在 `CreateAI` 时确定，不能等对局开始后再可靠地同步。
  当前插件没有跨端设置通道。
- 最直接可行的方案是：**所有槽位采用一套全局设置，要求两端启动器设置相同**；
  暂停仍可按槽位通过现有隐藏编队事件同步。这需要用户确认是否接受。
- 若要求“每个玩家只管自己槽位的模式/难度/启用”，需要单独设计开局前同步
  协议；这会显著增加复杂度和不确定性。

### 其他遗留风险

- `online: fog` 只能证明观察者标记和部分全局字段；上一轮全图可见的地图/
  脚本因素还没最终确认。
- `ai`/`fill` 每槽 256 条上限已经在本轮被触及，之后只能靠 event/control/
  born 日志和游戏自身表现判断确定性。
- 本轮未验证 `X+S`、`X+A` 和指定托管。
- 启动器设置控件当前被 alpha 构建隐藏；恢复时要同步修改 UI、文档和测试。

## 6. 交接检查清单

- 当前工作区功能提交为 `38d5db7`；后续不要误用 `build\online-alpha1a` 或
  更早包。
- 改动前先读本报告和 [online-alpha1.md](online-alpha1.md)。
- 不要删除或改写生产回调 ECX=ProductionUpdate 的结论；它会影响所有后续
  槽位匹配逻辑。
- 测试日志保留在 `build\online-alpha1b\adjutant.log` 和
  `build\online-alpha1b\adjutant_launcher.log`（未纳入版本控制）。
- beta1 开始后先完成设置同步语义确认，再改启动器/模式/难度/指定托管。
