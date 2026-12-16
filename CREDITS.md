# 致谢与借鉴说明

本项目与他人的关系遵循一条原则：**借鉴思路、独立实现、明确署名、不把别人的东西说成自己的。**

---

## Ra3-Copilot

- 项目：<https://github.com/probiusofficial/Ra3-Copilot>（红警 3 日冕 Mod 的注入型作战辅助系统）
- 我们借鉴了什么：
  - 它证明了“注入进程 + 调用游戏内部函数/脚本动作 + 读战场对象”这条路线在 RA3 1.12 上是可行的；
  - 它对 `ExecuteAction`、AIUpdate 直调、全图对象枚举、选中管理器的公开文档，帮助我们理解了可以复用的游戏原生能力边界；
  - 它的“AI 接入指南 / MCP”展示了外部智能体操作游戏的接口形态，我们从中确认了“感知→决策→命令”的分层是有意义的。
- 我们**没有**使用：
  - 它的任何源代码、二进制、hook RVA/AOB 表或私有数据结构实现；
  - 它的 MCP/HTTP 服务器、overlay、启动器或配置文件；
  - 它的单位目录、协议目录等派生数据。
- 目标不同：
  - Ra3-Copilot 是通用作战辅助/修改器 + AI 接入桥；
  - 本项目是“原版 AI 指挥官作为玩家副官”的半自动 Mod，优先走游戏原生 AI 与地图/脚本路线，不做通用修改器。
- 引用方式：README / 发布页注明“受 Ra3-Copilot 对 RA3 进程接口与脚本动作可行性的探索启发；本项目代码独立实现，未复用其代码”。

## RA3 地图社区 / 脚本动作资料

- RA3 地图 wiki（脚本动作表、脚本条件表、LuaBridge/EnhancerCorona 文档）：
  - <https://github.com/wu162/ra3mapwiki>
  - <https://wu162.github.io/ra3mapwiki/>
- 我们使用了其中公开记录的脚本动作名称、参数语义和示例（例如 `UNIT_AI_TRANSFER_ALL`、`PLAYER_AI_CHANGE*`、`PLACE_AI_BEACON_*`）。这些是游戏引擎公开给地图脚本的接口事实，不属于某个项目的私有实现。

## RA3 Mod SDK / 游戏数据

- EA 官方 RA3 Mod SDK：XML schema、`SkirmishAI` XML 源、BinaryAssetBuilder 工具链。
- 游戏本体：原版 AI personality、战略/建造状态、微操管理器、CoOp AI 语音事件等。
- 本项目不包含任何游戏素材；所需游戏副本请自行合法获取。

## Lua 社区库

- `RA3-Lua4.0`（Inertia05）：<https://github.com/Inertia05/RA3-Lua4.0>
- 仅作为“日冕 LuaBridge 可以做什么”的公开示例参考（热键、`ExecuteAction`、对象/队伍操作）；未复制其代码进本项目。

## 地图格式与 OpenSAGE

- OpenSAGE（<https://github.com/OpenSAGE/OpenSAGE>）：RA3 `.map`/`CkMp`/SidesList 格式的公开实现参考。
- RefPack 是 EA/SAGE 的公开压缩格式，本项目独立实现了解压/字面量压缩。
- 地图补丁工具只用于 Phase 0 的静态对照组，不随最终工具分发游戏地图数据。

## 第三方组件（计划/已用）

主形态是注入式工具，计划使用以下通用库（均为宽松许可）：

- **Dear ImGui**（MIT）：游戏内 GUI。
- **MinHook**（BSD-2-Clause）或自写 trampoline：函数 hook。
- 如果最终版本包含这些库，会在发布页的 `THIRD_PARTY_NOTICES` 中列出完整许可证文本。

> 我们不会复制 Ra3-Copilot 的 overlay、注入器、hook 表、MCP/HTTP 服务器或派生数据。
> 如果使用了它公开文档中的游戏事实（例如 `ExecuteAction` 的存在、动作名字），
> 会在 README/发布页明确注明“受其探索启发”，并在本项目内独立验证。

---

如果你认为本项目的某处表述/借鉴需要更明确的署名，请指出，我们会修正。
