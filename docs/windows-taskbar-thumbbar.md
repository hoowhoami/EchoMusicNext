# Windows 任务栏缩略图工具栏（thumbbar）

本文档记录主窗口任务栏预览下方的播放控制工具栏（上一曲 / 播放暂停 / 下一曲 /
收藏）：Explorer 与宿主窗口之间的契约、Qt 6.12.1 的相关行为、2026-12-13 的
Win10 点击失效修复与诊断方法。实现在
`services/platform/WindowsTaskbarThumbar.cpp`（Win32 适配器）、
`services/platform/TaskbarThumbarState.h/.cpp`（纯逻辑）与
`modules/EchoMusic/Shell/TaskbarButtonController.cpp`（按钮内容与动作映射）。

## 分工

- `TaskbarButtonController`：决定四个按钮的图标、提示与启用状态，把按钮 id
  （0xec00–0xec03）映射到播放动作。平台层只校验 id 范围。
- `WindowsTaskbarThumbar`：子类化宿主窗口，持有 `ITaskbarList3`，把按钮集合交给
  Explorer，并把点击转成 `buttonClicked` 信号（排队投递，不在消息分发过程中执行
  播放操作）。
- `TaskbarThumbarState`：不依赖 Windows SDK 的两部分纯逻辑——点击消息的解码，以及
  "Explorer 当前持有哪一组按钮"的登记状态。由
  `tests/qt/TaskbarThumbarStateTest.cpp` 覆盖；适配器用 `static_assert` 把其中的
  协议常量与 SDK 的 `WM_COMMAND`、`THBN_CLICKED` 对齐。

## Explorer 的契约

引文出自 Microsoft Learn 的 `ITaskbarList3`、`ThumbBarAddButtons` 与
`ThumbBarUpdateButtons` 页面（2026-12-13 查阅）。

### 点击

点击预览中的按钮时，Explorer 向宿主窗口发送 `WM_COMMAND`：`HIWORD(wParam)` 为
`THBN_CLICKED`（0x1800），`LOWORD(wParam)` 为按钮 id。文档没有规定 `lParam`，各
版本 Explorer 的取值不同（见"点击消息的实测"），所以判定只看消息号与 `wParam`。

`taskbarThumbarClickId()` 要求消息为 `WM_COMMAND`、通知码为 `THBN_CLICKED`、id
落在 `[0xec00, 0xec20)`；三者缺一即视为窗口自己的命令，原样放行。

### 工具栏随任务栏按钮存在

- "窗口显示后由系统创建它的任务栏按钮；按钮就位后，任务栏向窗口发送
  `TaskbarButtonCreated`……应用必须先收到这条消息，才能调用任何
  `ITaskbarList3` 方法。"
- `ThumbBarAddButtons` 对"未关联任务栏按钮的窗口"返回 `E_INVALIDARG`（文档的
  说法；本机 Win11 实测返回 `S_OK`，见"Win11 实测"）。
- "工具栏加入缩略图后，只能通过 `ThumbBarUpdateButtons` 修改按钮。"
- 一个工具栏最多 7 个按钮；工具栏一旦添加，不重建窗口无法移除。

由此得出固定的登记顺序：窗口显示前只缓存按钮 → 收到 `TaskbarButtonCreated` 后
`AddButtons` 一次 → 之后每次状态变化用 `UpdateButtons` 原地修改。

**迟挂接。** 宿主在窗口已经显示之后才挂接时，那条消息早已过去。适配器安装子类时
若窗口可见（`IsWindowVisible`），按"任务栏按钮已在"处理并立即添加。正常启动不走
这条路：Qt 先发 `visibleChanged`，再创建并显示原生窗口（见下节）；而
`MainWindowHost::reconcile` 先 `m_controller.attach(created)`，后
`m_controller.showWindow()`，`Main.qml` 在 Windows 上创建时也不可见
（`visible: Qt.platform.os !== "windows"`），所以安装子类时窗口还没有显示。

**添加被拒后的回退。** 文档规定工具栏加入后只能通过 `ThumbBarUpdateButtons`
修改，所以 `ThumbBarAddButtons` 失败时改用它再试一次。两次都失败才记录
warning；登记状态回到"未持有"，下一次推送从添加重新开始。本机 Win11 上这条
回退不会触发，见"Win11 实测"。

### 消息转发

- `TaskbarButtonCreated` 原样交给 `DefSubclassProc`。Qt 6.12.1 自己也读这条消息
  （`QWindowsContext::windowsProc` 用它刷新应用角标），吞掉它会让角标不更新。
  应用目前没有设置角标，所以这一条现在看不出差别；转发是为了不破坏 Qt 自己的
  约定。
- 落在工具栏 id 范围内的 `WM_COMMAND` 由子类消费并返回 0。其余 `WM_COMMAND` 到
  Qt 那里是菜单命令（`QtWindows::MenuCommandEvent`，按 `LOWORD(wParam)` 查菜单
  项）。Qt 的原生菜单命令 id 从 1 递增，工具栏 id 从 0xec00 起，两者不会相撞。

## Qt 6.12.1 的相关行为

- `QWindowPrivate::setVisible` 先置位 `visible` 并发出 `visibleChanged`，之后才
  创建原生窗口并显示（`src/gui/kernel/qwindow.cpp`）。所以"窗口可见"不等于
  "任务栏按钮已存在"：添加按钮要等 Explorer 的消息，不能在 `visibleChanged` 里做。
- 交给 Qt 而未被消费的消息仍到达 `DefWindowProc`（`qWindowsWndProc`）。
- 原生菜单命令 id 由 `qwindowsmenu.cpp` 中的计数器分配，从 1 起递增。

## 2026-12-13：Win10 上四个按钮点击无效

**现象。** Win10 机器上，任务栏预览下方的四个按钮点击没有任何反应；Win11 正常。

**根因。** 子类回调原先用 `message == WM_COMMAND && lparam == 0` 判定点击。Win11
投递的 `lParam` 是空指针，判定成立；Win10 投递的是工具栏控件的窗口句柄（非零），
点击全部被丢弃，随后交给 `DefSubclassProc`，无人处理。该判定自首次提交
（251cc36，2026-11-04）起未变过，此前没有文档与测试覆盖。

**改动。**

1. 点击判定抽成 `taskbarThumbarClickId()`（见"点击"），`lParam` 不参与。
2. 首次 `AddButtons` 改为等到 `TaskbarButtonCreated`。原先在 `visibleChanged` 时
   就添加，早于任务栏按钮存在；文档把这种情况列为 `E_INVALIDARG`（本机 Win11
   实测返回 `S_OK`，见"Win11 实测"）。登记状态由 `TaskbarThumbarRegistration`
   维护（`Wait` / `Add` / `Update`）。
3. `AddButtons` 被拒绝时改用 `UpdateButtons` 再试一次（见"添加被拒后的回退"）。
   添加一旦被拒，原先的按钮计数会一直停在 0，之后每次推送都重复失败的添加。
4. 推送失败记录 HRESULT（warning）；添加被拒、由随后的更新补救时，在诊断开关下
   记录一行 info。
5. `TaskbarButtonCreated` 不再被吞掉（见"消息转发"）。
6. 修正一处注释：Qt 的原生菜单命令 id 从 1 递增，并非从 0x8000 起。

**验证。** 2026-12-13 在 Win10 实机上实测，四个按钮点击可用。系统的具体版本没有
记录。

## 点击消息的实测（静态反汇编，勿再重复验证）

2026-12-13 取证。Win10 样本按 Winbindex 索引从微软符号服务器下载，签名均为
`CN=Microsoft Windows` 且校验有效；只做静态反汇编，未执行。方法：自写的只读 PE
解析加 capstone，按 `.pdata` 枚举函数，找以 `edx = 0x111` 调用 `PostMessageW` 的
位置。

| 系统 | 模块 | 文件版本 | 投递函数 | `lParam` |
| --- | --- | --- | --- | --- |
| Win10 22H2 | `explorer.exe` | 10.0.19041.7940 | `0x2df360`–`0x2df633` | `[this+0x78]`：工具栏控件 |
| Win10 1909 | `explorer.exe` | 10.0.18362.2274 | `0x1db2f0`–`0x1db5cf` | `[this+0x78]` |
| Win10 1507 | `explorer.exe` | 10.0.10240.21072 | `0x198140`–`0x198385` | `[this+0x78]` |
| Win11（开发机 26300） | `Taskbar.dll` | 10.0.10011.16384 | `0x18381c`–`0x1839a6` | 0 |

四个版本组装 `wParam` 的方式一致：`0x18000000 | 命令 id`。Win11 在调用前执行
`xor r9d, r9d`，`lParam` 为空。

三个 Win10 版本的投递函数是同一个模式：

```
hot = SendMessageW(this->[0x78], TB_GETHOTITEM, 0, 0)
SendMessageW(this->[0x78], TB_GETBUTTON, hot, &tbb)
PostMessageW(宿主窗口, WM_COMMAND, 0x18000000 | tbb.idCommand, this->[0x78])
```

`TB_GETHOTITEM`（0x447）、`TB_GETBUTTON`（0x417）与 `TBBUTTON` 的布局按 Windows
SDK 的 `CommCtrl.h` 核对。22H2 上追到了这个字段的来源：相邻的创建函数
（`0x2de9a0`–`0x2decff`）把 `CreateWindowExW(..., L"ToolbarWindow32", ...)` 的
返回值写入 `[this+0x78]`。所以 Win10 的 `lParam` 是工具栏控件本身的窗口句柄。
1909 与 1507 没有追踪创建函数。

| 样本 | 大小（字节） | SHA-256 |
| --- | ---: | --- |
| `explorer.exe` 10.0.19041.7940 | 6155664 | `d448ce87a4b3ac86967d4cd96185752fa0daed396b33e25abf4100ea655c7e0d` |
| `explorer.exe` 10.0.18362.2274 | 4759472 | `59ed4ad51a002b4648e5d1083d1217919541584e031126b64654ee054620c222` |
| `explorer.exe` 10.0.10240.21072 | 4533952 | `774b02e34b02fc81b7fae82518e17ca14dc5253c3718b22a507b735f7c2e366f` |
| `Taskbar.dll` 10.0.10011.16384 | 3293776 | `49d9f43e7bdbf3b1ee27f09c03317e6057ddcd8787749f945fd2d63816988a27` |

## Win11 实测（探针程序）

2026-12-13，开发机（26300，`Taskbar.dll` 同上表）。方法是仓库外的一个独立程序：
链接 `echo_platform`，直接驱动 `WindowsTaskbarThumbar`，窗口显示在屏幕之外且不
激活。消息只投递给探针自己的窗口，没有在桌面上合成任何点击。

- 添加早于任务栏按钮：对从未显示的窗口调用 `ThumbBarAddButtons`，返回 `S_OK`。
- 注册消息：窗口以 `SW_SHOWNA` 显示后 23 ms 收到 `TaskbarButtonCreated`，子类
  把它原样传给了链上下方的观察者。
- 添加与更新：先挂接后显示、先显示后挂接、同一窗口重新挂接、隐藏后再显示，
  四种情况下适配器都没有记录 warning。
- 托盘路径的前提：`SW_HIDE` 之后 `SW_SHOWNA`，Explorer 再次发送了
  `TaskbarButtonCreated`，适配器随之重新添加（没有 warning），之后的点击照常
  送达。应用走的是 Qt 的 `hide()` / `show()`，没有单独实测。
- 点击解码：`lParam` 为 0 与非 0 两种形态都解码成功；通知码为 1（加速键）的消息，
  以及 `THBN_CLICKED` 但 id 在范围外的消息，都没有被当成点击。
- 结果码不区分状态：对已存在与不存在的 id 调用 `ThumbBarUpdateButtons`、对已
  持有按钮集的窗口再次 `ThumbBarAddButtons`、`hIcon` 为空的更新，都返回 `S_OK`；
  只有 `cButtons` 为 0 时返回 `E_INVALIDARG`。

没有观察到的：工具栏是否真的显示出来。那需要把鼠标悬停到任务栏预览上，探针
没有做。

## 诊断

日志类别 `echo.taskbar.thumbar`。默认日志级别（info）下 warning 直接写入日志文件
`%LOCALAPPDATA%\hoowhoami\EchoMusicNext\logs\echomusicnext-<启动时间>-<pid>.log`。

设置环境变量 `ECHO_TASKBAR_DIAGNOSTICS=1` 后启动（同缩略图适配器），另有两类
info 行：

- 宿主窗口收到的每条 `WM_COMMAND`，例如在 Win11 上点"上一曲"：
  `WM_COMMAND wParam=0x1800ec00 lParam=0x0 button=60416`。`wParam` 的高半字是
  通知码（0x1800 即工具栏点击），低半字是按钮 id；`lParam` 就是"点击消息的实测"
  里的差异（Win10 为工具栏控件句柄，Win11 为 0）；`button` 是解码结果，-1 表示不是
  工具栏的命令。
- 被拒绝的添加由随后的更新补救：
  `ThumbBarAddButtons refused 0x80070057; updated the set in place`。

工具栏始终不出现时，找
`Thumbnail toolbar push failed <调用> <HRESULT> buttons <n>`。添加被拒时同时给出
`ThumbBarAddButtons` 与补救的 `ThumbBarUpdateButtons` 的结果。

## 已知边界与未验证项

- Win10 实机：修复后四个按钮点击可用（2026-12-13 实测），与静态反汇编的结论
  一致。系统的具体版本没有记录。
- 工具栏的显示只在 Win10 实机上确认过（按钮可以点击），开发机（Win11）上没有
  把鼠标悬停到预览上看过（见"Win11 实测"）。资源管理器重启后是否恢复也没有
  验证：适配器的 `ITaskbarList3` 只获取一次，这是修复前就有的行为。
- 托盘路径的前提只在探针里验证过（`SW_HIDE` / `SW_SHOWNA`），Win10 上托盘
  隐藏再显示没有单独验证。登记状态的"就绪"一旦置位，不会因窗口隐藏而清除：
  托盘恢复时先按原地更新推送一次，随后收到消息再重新添加，与修复前的行为
  相同。托盘恢复后工具栏不出现时，从这里查起。
- 添加被拒后的回退与失败日志只在单元测试里覆盖过。本机 Win11 对这些调用一律
  返回 `S_OK`，回退不会触发。Win10 上是否走过回退未知，两种情况下点击都应
  可用。

## 升级 Qt 后复核

以下行为在 Qt 6.12.1 源码上核对，升级后逐条复核：

1. `QWindowPrivate::setVisible` 仍先发 `visibleChanged`，再创建并显示原生窗口。
   顺序反过来时迟挂接兜底会接管，登记顺序不变。
2. `QWindowsContext::windowsProc` 仍把 `TaskbarButtonCreated` 留给
   `DefWindowProc`。它改为自行消费也不影响子类：子类先于 Qt 执行。
3. `WM_COMMAND` 仍归为 `QtWindows::MenuCommandEvent`，原生菜单命令 id 仍从 1
   递增。Qt 改用更大的 id 空间时，核对与 0xec00 起的 32 个 id 是否相撞。
