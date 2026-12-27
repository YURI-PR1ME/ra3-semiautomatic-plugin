# RA3 Chat Probe 0.8 · 单机回显与 data 字段测试

## 你只需要测一台机器

1. 完全退出使用过 0.7 的游戏。将同一包的 chat_probe_injector.exe、chat_probe.dll、echo_panel.exe 解压到新的可写目录。
2. 游戏停在主菜单时运行 chat_probe_injector.exe，选择「是」用 102 全局困难即可。面板自动打开，建议游戏用窗口或无边框模式。
3. 独自建私人准备房，保持游戏前台、输入框空白、右侧聊天区无遮挡。等 25 秒，不用按键。房内会出现含本机测试标识和配置的 ADJ1 消息。约 3 秒后若还未原生匹配，会再发短数字对照码。请勿进入公开房或开局。
4. 记录「第 0 列」和「data 读取」两行。若想复测，在游戏前台按一次 F8 换新轮次，或退出房间等 5 秒后重进。结束时退出游戏，保留本目录 chat_probe.log。关闭面板不会结束游戏内测试端。

## 面板

- 绿色说明当前新增行匹配了本轮原生配置或数字码。面板会区分这两种消息并显示匹配来源。
- 蓝色表示仅 Windows 本地 OCR 在两帧画面中读到本轮完整数字码，原生没有通过。只在数字码已提交且列表新增行、游戏位于前台时，短暂采样客户区右侧。不会保存截图或普通聊天识别结果。
- 「行号正确 · 返回占位符」表明第 0 列返回了与该行索引一致的 $CHAT_TEXT_LOCAL 标记，尚未取得渲染文字。「仅对象 · 无界面扩展」表示 getData() 已返回对象字符串，界面没有提供配套的临时对象字段访问方法，不能判断字段是否为空。
- 本版不加载 AI、不改地图、战网或游戏资源。测试仅验证本机回显，无法确认双端同步或发送者身份。

## 日志判读

本次启动应记录 BEGIN chat_probe=0.8 build=data1。ECHO-PROBE 是原生返回类型和长度。行号从 0 开始，面板中「第几行」从 1 开始。

| 字段 | 含义 |
|---|---|
| model | getElementData(0, 行号)，去掉尾部颜色。indexed 是本行的 LOCAL 标记，token 是其他显示标记 |
| zero / reverse | (0,0) 和旧顺序 (行号,0) 的对照结果，仅记录类型，绝不触发成功 |
| record | 单元格 getData() 转为字符串后的类型。object/15 是 [object Object] |
| property / arrayProp | 直接尝试读取单元格自身的 data 属性，分别走控件路径及数组路径 |
| text / slice | 读取 getData 赋给 data 的来源 textClip.text。返回途径与临时记录字段分开记 |
| helper | 可选界面扩展的状态。absent 表示未获得扩展响应，empty 表示扩展能运行但没有数据 |
| ECHO-MATCH | 本轮完整内容匹配。source=data 专指扩展实际取得的 record.data |
| PANEL8 ocr=matched | 只有画面识别验证，不能当作原生读取 |
 
## 源码包

- 默认使用 32 位 MinGW 和 Windows .NET Framework 4.x，通过 src/build.ps1 -CompilerDir <编译器 bin 路径> 生成三个程序文件。-Legacy06 保留旧的双机模式。
- 常规测试包使用现有游戏界面。当前字符串接口不能从 [object Object] 恢复临时对象。ui/echo_data.as 供自有房间 UI 在聊天控件初始化后调用 bindEcho08(chatComponent)，在 AS2 内执行 cell.getData() 再取 record.data。此脚本未编入游戏资源，复制 .as 到运行目录不会让游戏加载它。请勿替换战网文件。
- tests/echo_trial_test.cpp 模拟含非零行、错列、旧消息、占位符、控件属性和界面扩展的多种情况。node ui/test_echo_data.cjs 单独验证 AS2 源码在模拟控件下的行为。panel/build.ps1 -OutDir <绝对路径> -Test 可运行面板解析和合成图 OCR 测试。上述均为离线测试，实机结果以本轮日志为准。
