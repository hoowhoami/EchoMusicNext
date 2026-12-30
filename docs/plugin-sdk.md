# 插件 SDK

插件作者 SDK、构建工具、文档与官方插件由 [EchoMusicNextPlugins](https://github.com/hoowhoami/EchoMusicNextPlugins) 仓库维护。开发包为 `@echomusicnext/plugin-sdk`，类型声明维护在该仓库的 `packages/sdk/index.d.ts`；参见[SDK 文档](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sdk.md)及[开发指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/plugin-development.md)。

宿主提供 `EchoMusic.PluginSdk 1.0` QML 模块、`echo:plugin-sdk` 适配器及运行时生命周期管理。应用独立构建，不要求同级插件仓库存在。SDK 协议版本为 1.0.0，与应用版本和 QML 导入版本分别管理；安装包见[插件包与依赖](plugin-packages.md)。

## 契约导出

可执行文件的 `--export-plugin-sdk` 从 Qt 静态元对象导出公开类型、属性、信号、方法、枚举及宿主/SDK 版本、feature、capability 和 context 清单。导出在业务初始化之前退出，不加载插件或读取账号。

在插件仓库运行 `npm run sdk:check -- --host /absolute/executable` 检查作者绑定；`sdk:sync` 验证后更新宿主快照。宿主普通构建不会修改插件仓库。

## 本次是否由系统自启动

插件可在 `activate(ctx)` 读取只读布尔值 `ctx.autoStarted`。依赖此字段时，在 `requires.features` 声明 `app.autoStarted`。Windows 和 Linux 的登录项传入 `--autostart`，macOS 使用登录项启动事件。显式传入该参数也会得到 `true`。

这个值只描述当前进程。切换自启动设置、显示主窗、再次打开应用或重载插件都不会改写它。无启动标记时返回 `false`，包括普通启动和应用内重启。插件不能据此判断用户当前是否在使用应用。

## 信任与生命周期

插件是可信的进程内 QML / JS 扩展，不是安全沙盒。插件应仅通过声明的宿主接口访问业务能力，不持有另一份可写播放器或账号状态。

注册、订阅、任务和界面实例由插件 scope 管理；停用、重载、更新和退出时撤销并排空。异步结果受取消及账号世代约束，旧会话结果不能继续更新当前状态。原生 DSP 另受平台、架构和 C ABI 兼容性检查。

命令回调参数、`EchoPluginOperation.result` 与 `awaitOperation()` 交付的 JSON 数组在 JS/QML 中均为原生 Array，包含顶层、嵌套和空数组，可直接使用 `Array.isArray()`、`map()` 等标准方法。结果首次读取时转换，同一操作复用该快照；SDK 文件、窗口、数据库等资源句柄保留类型、身份及方法。私有 KV 的缺失键返回 `undefined`，已存 `null` 保持 `null`；读取失败进入 Failed，`awaitOperation()` 拒绝并提供 `error.code`，不能把失败当作缺失键覆盖已存数据。

`ctx.registerCommand()` 注册的内部命令只在本插件的激活上下文内执行；设置页和对话框的 `plugin.executeCommand()` 路由到所属插件。不同插件可以使用相同内部命令名，跨插件调用仍使用显式公开目录与依赖契约。

排查命令路由时开启宿主 Debug 日志，`echo.plugins.commands` 的 `dispatch` 记录操作 ID、插件 ID、安装身份、作用域、激活代次与命令名；不记录命令参数或结果。可据 `command=play` 等记录确认实际执行者。

在 `requires.features` 中声明 `storage.removeOnUninstall` 可让卸载确认框默认勾选“同时删除插件私有数据”。省略时默认保留。用户可独立改选私有数据和音效引擎，确认卸载后才执行。授权目录中的文件始终保留。详见[清单示例](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sdk.md#卸载时删除私有数据)。

## 歌单分享与局部背景

歌单解析器可在 `target.query` 传入创建者 `userid` 和公开歌单 `specialid`，两者均为正整数的十进制字符串。宿主查询正式集合 ID 后打开详情。直接查询支持 `kugou.playlistSpecialId`，详见[分享指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sharing-clipboard.md)。

主窗口挂载组件声明 `graphics.liquidGlass` 功能、`graphics` 和 `backdropRead` 能力并获授权后，可直接用 `LiquidGlass { anchors.fill: parent; graphics: view.plugin.graphics }` 作背景。宿主提供折射、色散、指针高光和缺少纹理时的主题色回退。按钮组在整行下方放一个 `LiquidGlass`，设 `buttonGroup: true`，即可使用两端半圆、上下平直的共用玻璃面。从 0.1.15 起，安装并启用「液态玻璃」插件后，可在「个性主题 → 静态」预览和选用。插件主题声明 `appearance.liquidGlass` 与 `material.style = "liquidGlass"` 即可复用宿主绘制的按钮和播放栏，不获得原始画面，与「弹出层毛玻璃」和插件背景读取授权相互独立。详见[共享主题材质](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/appearance.md)。

自定义效果可通过 `graphics.backdropTexture` 和独立的 `backdropRead` 授权，用 `BackdropTexture.texture` 绑定 ShaderEffect 或导入 GPU 画布。浮层可采主场景，场景内挂载采主题背景层，未开放的场景返回空。详见[纹理源与回退](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/gpu-texture-sources.md)。

## 界面与频谱

现有接口支持页面、设置、标题栏及播放栏贡献，以及播放命令、私有存储、网络、任务、依赖和插件间服务。公开区域的局部样式/结构扩展、主题中心候选与完整播放页皮肤使用不同的注册协议；文件、网络和其它扩展的可用性以宿主导出契约为准。

播放器快照中的 `quality` 是播放栏与设置页共享的持久音质偏好。播放栏的音质操作会同步 `defaultQuality`，选择云盘文件仅影响当前歌曲。设备上限、权益或音源导致的自动降档不会改写该偏好。`resolvedQuality` 与 `effectiveQuality` 表示引擎已确认采用的实际音源。取到候选地址尚不更新这两个值；同曲切换失败时保留旧音源的结果。Automatic 兜底无法确认返回文件的档位时，后两者使用 `unknown`；呈现时不要把它替换成首选音质。该值仅用于报告结果，不是可选择的音质。

主窗口进入后台后可以完整释放并在返回时重建。插件激活、音源和后台服务继续运行；挂载于主窗口的呈现实例会退休，重新显示时按需创建。不要长期持有旧主窗的区域引用或把播放编排放在可销毁的呈现组件里。独立插件窗口及用户开启的桌面歌词、Mini 沿各自生命周期运行。

`ctx.ui.setState` 发布最多 1 MiB 的 JSON 对象，供同一插件的设置和绘制组件共享只读界面状态。`registerSurface(id, target, packageRelativeQml)` 支持 `playerbar.background`、`mini.background` 和 `lyrics.aboveControls`。宿主隐藏、最小化或插件停用时销毁挂载实例，恢复显示时按需创建。

声明 `audio.dsp.install` feature 和 `dspInstall` capability 的插件可在激活后调用 `ctx.audio.installDspEngine(path, sha256)` 安装包内原生音效引擎。首次使用按插件内容、文件路径和摘要授权，校验通过后才在播放器进程加载原生代码并检查 ABI。操作返回引擎的 `id`、`name` 和 `version`。用户在音效面板选择引擎，在设置中移除。停用插件保留已安装引擎。卸载时用户可选择删除该插件独占的引擎。额外声明 `audio.dsp.removeOnUninstall` 可让此选项默认勾选。手动导入和其他插件仍在使用的引擎会保留。详见[作者指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sdk.md#安装音效引擎)。

声明 `audio.spectrum` feature 和 `audioSpectrum` capability 后，可订阅播放器实际输出的 PCM 频谱。订阅提供帧、状态及暂停/释放操作；`dispose` 后句柄失效。多个订阅共享分析，暂停或没有可见订阅时停止采集与 FFT 请求。

需要逐帧数据时声明 `audio.spectrum.frames`，在 `frameChanged` 读取 `currentFrame`。标量和预声明的线性频段均值可直接读取。调用 `copyBins()`、`copyWaveform()` 可保留独立的 Float64Array；没有样本时返回零长度数组，可直接传给标准 TypedArray 方法。

支持 fps 0（不额外限帧）或 1–60、binCount 8–512、fftSize 256–8192 的指定二次幂、smoothing 0–0.95、log / linear / mel 频率映射及可选波形。帧包含 source、state、时间、采样率、FFT 大小、频段、peak / rms 等资料。Rust FFT 数组由 Qt 借用，原生帧携带曲目与配置世代。高级 GPU 绘图使用 `ctx.graphics` 和 `EchoGpuSurface`，支持纹理、缓冲、渲染/计算管线和局部 HDR 输入的 SDR 映射；默认 SDR，不修改宿主窗口。当前没有局部 HDR 实屏输出后端。硬件状态与接口 feature 分开查询，详见[绘图指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/graphics.md)。

原生点图元使用通用 `PointMesh` 和 `graphics.pointMesh`，顶点数量/数据有界，几何归场景图；输入布局、错误及平台边界见[点网格说明](plugin-point-mesh.md)。

## 依赖与协作

通过 `ctx.plugins` 查询依赖、注册服务，使用 `pluginService<Contract>()` 调用服务。对应的能力声明为 `plugins.dependencies` 和 `plugins.services`。

快捷开关通过 `plugins.management` 使用 `ctx.pluginManagement`。声明并获准 `pluginsRead` 后，`list()` 返回已安装插件快照，`observe(id, callback)` 首次推送快照并合并后续变化。启停另需 `pluginsControl`。使用 `setEnabled(installationId, enabled)` 保存开关，实际激活以订阅中的 `state` 为准。自身和会影响自身运行的依赖由用户在宿主管理页操作。详见[已安装插件与快捷开关](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/plugin-cooperation.md#已安装插件与快捷开关)。

## 共享弹窗触发

插件 QML 可以 `import EchoMusic.Controls`，直接使用 `EchoPopupLoader` 与 `EchoAnchoredPopup`。按钮调用 `owner.toggle()`；浮层设置 `anchorItem`，默认将其作为触发区，Qt 在点击该区域时保留浮层，随后点击切换负责收起。定位与触发区不同时指定 `triggerItem`。`toggle({kind: value, anchorItem: trigger})` 对同一组目标属性切换开关，对不同目标切换内容；程序化展示、悬停和编辑输入继续使用 `open()`。可点击的非模态 `EchoDialog` 指定 `triggerItem` 后使用相同约定；模态对话框保留遮罩。

原生 `EchoMenu` 的按钮入口使用 `togglePopup(trigger, x, y)`，共享所有者自动应用触发区排除及 Escape 关闭；右键上下文菜单继续使用 `popup()`。关闭后共享所有者释放整个实例；重开后重新取得可空的 `owner.item`，不要缓存旧实例或自行用 `visible` 判断同次按下/点击。此能力属于共享 QML 控件，`ctx.ui.showDialog()` 保留原创建及句柄契约。完整示例见作者仓库 `docs/appearance.md` 的共享弹窗触发章节。

## 公开界面区域与样式

`ctx.ui.parts`提供类型化区域引用的`query/queryAll/observeChanges/mount`；`ctx.ui.styles.registerRule(id, selector, values, priority)`注册逐属性视觉规则，返回可更新、调整优先级及撤销的句柄。manifest以`ui.parts`、`ui.styles`协商能力，SDK版本保持1.0.0。

动态贡献在目标及其祖先构造完成后才匹配；异步加载途中或已经取消的控件不发布给插件。

区域以稳定address、scope/ancestor/resourceKey、role/key/surface/window或具体实例id选择，不向插件暴露宿主对象指针。原生 Qt Quick 树在扩展使用期间按需发现，Row/Column/Grid/Flow 与 Layout 共用布局适配；现有按钮的 before/after 插入不需要逐入口补插槽。`parentOf` 可锚定当前按钮组，`properties/insertionPositions/layoutEngine/composable` 描述真实能力。`EchoUiPartPalette` 使用目标呈现色板。样式在原有绑定中解析，较高priority优先，同级按插件ID与规则ID确定；停用、失败、重载和卸载恢复下一层或宿主当前基础值。精确实例规则随实例失效撤销。布局/业务状态不属于样式字段。

当前公开目录：

只选择显式语义角色的扩展可直接使用声明索引，无需为无关原生子项建立整树索引。通用/原生角色、关系选择器和检查器仍支持完整原生发现；读取引用的 `parentId` 时也会按需保留原生父节点发现。虚拟委托的池化、复用和模型代际保护在两种路径中保持一致，作者无需修改已有选择器或启用新的 feature。

| role | 区域 | 主要视觉属性 |
| --- | --- | --- |
| control.button / control.iconButton | 共享图文、图标按钮 | foreground、background、radius、borderColor/borderWidth；图文按钮另含完整字体及字号/字重/字距 |
| control.tag / control.badge | 共享身份/状态标签及计数 | foreground、background、radius、borderColor/borderWidth、完整字体及字号/字重/字距 |
| control.textField | 文本输入框默认背景 | background、radius、borderColor/borderWidth |
| control.select | 共享选择器 | foreground、background、radius、borderColor/borderWidth、字体 |
| control.slider / control.switch / control.checkbox | 滑杆、开关及复选框 | foreground、background、accent、radius、borderColor/borderWidth（以实例properties为准） |
| panel.floating | 共享浮层材质 | background、radius |
| shell.titlebar / shell.sidebar / shell.playerbar | 主壳区域 | background、radius、borderColor/borderWidth、opacity |
| background.window | 主窗口主题底色 | background |
| page.content | 活动路由页 | background、radius、borderColor/borderWidth、opacity；可replace正文 |
| song.row | 共享歌曲行 | foreground、secondaryForeground、background、radius、边框及字体；公开原播放/详情/收藏/专辑动作 |
| lyrics.line | 当前封面歌词页原生行 | foreground、secondaryForeground及完整字体/字号/字重/字距，原seek动作 |
| playback.page | 完整播放页正文 | background、opacity；可replace全部页面视觉，公开关闭/设置/换肤动作 |
| mini.panel | Mini完整卡片正文 | background、radius、borderColor/borderWidth、opacity；可replace并保留原播放及窗口命令 |

`EchoUiPartRef`只有公开描述、几何/视觉快照与明确动作，不返回宿主Item。委托key变化、池化/离页、账号或窗口世代变化使旧引用失效。挂载支持append/prepend/before/after/replace及background/foreground；插入位置使用Qt原生子项/布局语义。替换仲裁保留业务命令，只有成功构造的组件才隐藏原正文。隐藏、最小化或完全离开窗口/祖先裁剪区域时释放完整组件树，恢复按需创建；失效/停用后不接受晚到组件。

部件属性按实例和变化组通知。`ui.parts.changes` 提供 `observeChanges`、分类信号与本地逻辑尺寸 `localSize`。共享歌曲行通过 `modelContext.values.song` 提供本行展示资料。`playback.currentTrack` 提供与 `snapshot.track` 一致的当前歌曲，播放源版本或资料变化时通知。`playback.properties` 为页面有效性、音量、模式、收藏、电台及封面色提供独立信号。`ui.parts.scrollPosition` 为滚动容器提供 `scrollPosition` 和 `scrollAtBottom`。旧的 `onPlayerChanged`、`player.changed/eventOccurred`、`page.changed`、`part.changed` 和 `ui.parts.observe` 已移除。按事件订阅使用 `player.on`，完整快照仍可按需读取。详见[公共 SDK 迁移指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/plugin-change-notifications.md)。

完整作者签名及用法见[作者仓库ui.parts文档](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/ui-parts.md)。主题中心候选与完整播放页皮肤/Mini统一主题还具有独立选择及配置协议，不能把本节的局部扩展基础当作这些产品能力的完成证明。

## 主题外观与设置继承

在清单中声明 `theme` 能力，按需把 `appearance.themes`、`appearance.themeControls` 和 `appearance.settingsInheritance` 加进 `requires.features`，让旧宿主识别缺少的功能。内置预设由宿主提供，无需在 `dependencies` 中安装主题插件。

```ts
ctx.theme.registerTheme({
  id: 'night',
  title: '夜色',
  extends: 'echo',
  material: { windowFrosted: true },
  colorMode: 'dark',
  settingsSections: [
    { id: 'transparency', default: 45, min: 15, max: 80 },
    'accent',
    'panelOpacity',
    'floatingFrost',
  ],
  settingsOrder: 'hostFirst',
  settingsComponent: 'Settings.qml',
  defaults: { sparkles: true },
  validate: (values) => typeof values.sparkles === 'boolean',
});
```

示例固定开启窗口毛玻璃，用户可以调透明度、强调色、播放栏遮罩和弹出层毛玻璃。要让用户也能开关窗口毛玻璃，去掉 `material.windowFrosted`，在 `settingsSections` 中加入 `{ id: 'windowFrost', default: true }`。固定值会覆盖同名设置。

所有主题都提供「背景遮罩」。宿主将 `backgroundShade` 放在播放栏遮罩之前，没有播放栏遮罩时放在末尾。可在 `settingsSections` 中显式指定位置和默认值，如 `{ id: 'backgroundShade', default: 30 }`。宿主统一默认 0%，与主题类型和深浅色模式无关。插件可通过 `defaults.backgroundShade` 为每个主题单独指定初始值和重置值。调节范围为 0–85%，浅色模式使用白色遮罩，深色模式使用黑色遮罩。切换深浅色保留用户设置。此项不改变窗口透明度，也不作用于播放页皮肤。

通过 `settingsSections: ['transparency', 'windowFrost']` 可额外提供窗口透明度、窗口毛玻璃。可省略 `settingsComponent`、`defaults` 和 `validate`，只用标准设置。要加自己的开关，包内的 `Settings.qml` 可以这样写。

```qml
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.PluginSdk
import EchoMusic.Theme

Item {
    id: form
    required property EchoPluginContext plugin
    required property EchoPluginViewContext page
    required property AppearanceConfiguration configuration
    implicitHeight: toggle.implicitHeight
    Switch {
        id: toggle
        text: "显示星光"
        checked: form.configuration.values.sparkles
        onToggled: form.configuration.patch({ sparkles: checked })
    }
}
```

背景组件从同一份 `configuration.values.sparkles` 读取开关。自定义区域作为一整块显示，默认 `pluginFirst`，也可用 `hostFirst` 将它放在标准设置下方。宿主负责滚动、分隔线、错误提示和恢复默认。每个插件主题独立保存，校验顺序是宿主字段校验、插件 `validate`、异步原子写入。拖动滑杆时可连续提交修改。控件可用性绑定 `configuration.active`，避免每次写入期间因 `busy` 变化而闪烁。

- `extends` 可选 `echo` 或 `solid`，只继承默认行为，不读取用户档案。自定义壁纸和其他插件不作为父主题。
- 省略 `settingsSections` 使用预设的全部标准块，显式列表按顺序替换，空列表只保留背景遮罩。也可单独声明列表。未知或重复块会被拒绝。对象的 `default` 改写首个配置键，插件 `defaults` 优先。`transparency`、`panelOpacity` 可在 0 到 100 内指定整数 `min` 和 `max`，`backgroundShade` 的上限为 85。
- 设置块与配置键分别为 `colorMode` → `colorMode`，`solidColor` → `seedColor`，`accent` → `accentSource/customAccent`，`atmosphere` → `coverAtmosphere/atmosphereHeight/atmosphereStrength`，`backgroundShade`、`panelOpacity` 和 `transparency` 使用同名键，`windowFrost` → `windowFrosted`，`floatingFrost` → `floatingFrosted`。
- 软件模式 `hostMode` 仅有 `system`、`light`、`dark`，对应 `appearance.mode` 的 0、1、2。当主题声明 `defaultMode` 为 `light` 或 `dark` 时，标准设置 `colorMode` 显示「主题默认」（`default`），首次使用和恢复默认时选中该项。其余主题初始跟随软件设置（`inherit`），不显示「主题默认」。用户手动选择后按主题保存。也可直接选择 `system`、`light`、`dark`。主题选择不会改写软件模式。`resolve({dark,systemDark,hostMode,coverColor,supportsWindowFrost,settings})` 改变明暗时最多重算一次。
- 宿主依次合并继承设置、公共 `material`、明暗分支、`resolve()` 和获授权的 `setOverride()` 所提供的外观字段。覆盖使用 `ctx.appearance.setOverride(id, { colorMode, light, dark }, priority)`。分支和解析结果支持 `material.transparency/panelOpacity`（0 到 100）、`accent.source`（`theme`、`cover`、`custom`）、不透明的 `accent.color` 和 `atmosphere.enabled/height/strength`（布尔值、20 到 100、20 到 200）。
- `ctx.appearance.snapshot` 可读取 `backgroundShade`、`panelOpacity`、`accentSource`、`coverAtmosphere`、`atmosphereHeight`、`atmosphereStrength`、`supportsWindowFrost`、`windowAppearanceError`、`colorModeOverridden` 和 `effectiveColorMode`。调用 `useTheme(id)` 可选择 `echo`、`solid`、`custom`，`custom` 需要已有图片。
- 通过宿主偏好接口修改外观时，只能写当前内置主题支持的调整项。三个内置主题各自保存 `transparency`、`windowFrosted` 和 `floatingFrosted`。插件主题可通过自己的 `material` 或 `windowFrost` 设置块控制它。

## 主题、完整皮肤与浮窗上下文

启用动态歌词壁纸并选择跟随播放页时，每个启用的显示器独立创建皮肤实例。通过 `page.surface === "wallpaper"` 识别壁纸。该窗口不接收输入，建议隐藏按钮和拖动区域。歌词与播放快照仍可读取，通过该实例的播放器或页面发起播放控制、定位命令会返回 `ReadOnly`。

`ctx.theme.registerTheme`与`ctx.ui.lyricsPage.registerSkin`将候选加入正式主题中心和换肤抽屉，注册不会自动选中。主题支持分类、默认显示模式、深浅配色、独立浮层/Mini配色、包内背景媒体和QML装饰、区域透明度、强调色渐变及页面过渡；整页皮肤可分别关闭宿主标题栏和歌词工具，完整接管正文与播放控制布局。Mini跟随同一主题，可使用专属背景或完整组件。

皮肤可在 `ctx.ui.lyricsPage.registerSkin({ id: 'wide', title: '宽屏', component: 'Page.qml', keepsHostBackground: true })` 中选择保留宿主背景。使用透明根项，让宿主在正文下方绘制用户选择的背景，保留材质透明度、换曲淡化、律动和开合动画。原生正文和底部控制仍由皮肤替换，标题栏和歌词工具独立配置。跟随播放页的动态歌词壁纸也遵循此选项。省略或传 `false` 时，加载成功后仍由皮肤自绘背景。

依赖该行为的皮肤应在清单的 `requires.features` 中加入 `ui.lyricsPage.hostBackground`，以便旧宿主提示不兼容。布尔选项属于单个皮肤的注册参数，无需额外授权。宿主不向插件传递播放器服务、背景对象或可读纹理。

注入组件的`plugin/page/configuration`均有明确作用域。可见实例独立撤销注册、样式、订阅、任务和异步命令；共享`ui.state`与宿主唯一的播放器、歌词、ThemeStore。隐藏、最小化、替换或账号变化释放呈现树。配置代理共用安装私有数据中的单一持久化队列，验证整个JSON后原子写入，更新/停用先排空已接受写入。

`ui.presentationClosing` 提供无载荷的 `page.aboutToClose` 同步通知：普通外观关闭、隐藏、替换时，先允许当前有效呈现提交拖动草稿，再沿用原撤销和排空。回调不能等待异步任务；停用、账号变化或 scope 已失效时不触发，组件销毁之后不恢复权限。通知仅公开 typed view 信号，不向插件交付宿主 QObject 或窗口句柄。

`ui.presentationVisibility` 提供 author-owned `PresentationScope` QQuickItem 容器。只读 `presented` 随祖先裁剪、几何、透明度、显隐、Item rotation/scale、自定义原生 transform 和窗口隐藏/最小化更新，可作为内部预览 Loader 的按需创建条件；不暴露宿主对象、不轮询、不判断遮挡。它不授予操作权限，需结合当前呈现 active 状态。

`player.snapshot/lyricsInfo/lyricSnapshot/on/control`提供曲目、模式、质量、音效、收藏、FM和歌词时间上下文；`appearance.snapshot/fonts`提供语义外观和完整字体链。`windows.snapshot/command`调用现有浮窗控制器；共享`EchoPluginPlaybackControls/EchoPluginProgress/EchoPluginLyricsView`可用于整页皮肤及Mini。作者签名与例子见[外观文档](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/appearance.md)，执行证据与平台边界见[本轮记录](internal/verification/2026-10-21-plugin-p0.md)。

自绘进度条可声明 `playback.lyrics.snap`，通过 `page.player.lyrics` 或 `ctx.lyrics.model` 查询与宿主相同的落点。`snapIndexAt(Math.round(ms), durationMs)` 返回从 0 开始的行号，未命中返回 -1。命中后用 `singingStartAt(row)` 取得原始起唱毫秒，逐字歌词取首字，无需再加显示偏移。查询不读取开关、不执行跳转。键盘定位保留原值。

播放页皮肤可在 `requires.features` 中声明 `playback.dynamicCover`，在已有的皮肤根组件内使用下列组件。传入宿主提供的 `page`，无需申请业务接口或媒体读取权限。

```qml
EchoPluginDynamicCover {
    anchors.fill: parent
    view: page
    radius: 16
}
```

组件先显示当前歌曲封面。开启动效和「动态专辑封面」且正在播放时，首个有效视频帧到达后 `ready` 变为真，视频静音循环。暂停、无视频或备用地址耗尽时显示静态封面。多个视图共享查询，各自按需解码。隐藏组件、最小化窗口、退出皮肤或切换账号会释放对应资源。全屏封面背景的动态开关独立生效。

已有 `kugou.api` 和 `kugouApi` 的插件也可调用 `plugin.kugou.request("albumDynamicCover", { albumAudioId: track.songId, albumId: track.albumId })`，其中 `track` 取自 `page.player.snapshot.track`。无视频时操作成功，`result === null`。其他可空业务结果遵守相同约定，损坏的 JSON 仍返回 `InvalidResponse`。

声明 `playback.abLoop` 后，可通过 `player.abLoop` 或 `player.snapshot.abLoop` 读取当前歌曲的 `available/enabled/startMs/endMs`。时间使用原曲整数毫秒，未设置为 `-1`。通过 `player.setAbLoop({ startMs: 72000, endMs: 88000, enabled: true, revision: player.revision })` 一次提交区间和开关，也可调用 `player.control("abLoop", range)` 或皮肤的 `view.command("abLoop", range)`。开启时要求 `0 <= startMs < endMs <= durationMs`。传原区间并关闭以保留打点，两点传 `-1` 并关闭以清空。当前歌曲、账号或呈现失效会取消待执行操作，壁纸只读。通过 `abLoopChanged` 或 `player.on(id, "abloopchange", callback)` 订阅，切歌清空。开启时从 A 点开始，暂停状态保持不变。循环期间暂停跨曲过渡，关闭后沿用用户的歌曲过渡设置。设置时间不做二次吸附，自绘进度条可复用 `playback.lyrics.snap` 的句首查询。

`playback.climax` feature提供只读`player.climax`模型，`count`与`row(i)`直接读取宿主进度条使用的高潮标记。每行`start/end`为0–1比例，二者相等表示单点；无数据时count为0，越界row返回空对象。异步到达、真实时长变化导致重新归一化、切歌/账号/MV音源清空时，模型`changed`和`player.on(id, "climaxchange", callback, immediate)`通知更新；回调可读取模型和快照`durationMs`。模型转发原生增量通知，内容变化即使数量相同也通知；标记未变不重复通知。读取不需要`kugouApi`，不追加网络请求；事件租约随dispose/停用/账号作用域退休。

共享`EchoPluginLyricsView.secondaryColor`默认读取全局歌词副行颜色；`player.lyricsInfo.secondaryColor`为空表示沿用视图默认，`secondaryFollowCoverColor`为true时使用当前封面取色。作者可显式绑定`secondaryColor`自定义共享视图的译文/音译颜色，主歌词`playedColor/unplayedColor`保持独立。

插件可以通过 `ctx.lyrics.registerCandidateProvider(id, { source, list, load })` 向「选择歌词」添加多个版本。声明 `lyrics` capability 和 `lyrics.candidates` feature，在 main 激活上下文注册。默认只提供候选，不改变智能推荐。打开列表时 `list({ track, request })` 返回带稳定 `id` 和显示标题 `title` 的数组。选中时 `load({ track, candidateId, request })` 返回歌词文档。用户应用后，宿主按曲目、插件、提供方和版本 ID 记住选择，恢复智能推荐即可解除。

例如在线播放时，插件可在用户授权的本地目录中匹配「歌手 - 歌名.lrc」和同名逐字歌词，预览时才读文件。文件访问另需 `localFiles` 和对应文件功能。注册时显式设置 `automatic: true` 才会让首个版本参与自动匹配。自动提供方同时读取，各自的 `list` 和 `load` 合计限时 2500 ms。宿主按优先级采用首份有效结果并取消其余在途读取。预览和恢复已选版本仍按每次回调 2500 ms 计时。原有 `registerResolver` 仍用于直接返回单份歌词，`write` 仅作临时覆盖。参见[多版本歌词与本地目录示例](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/lyrics.md)。

`lyrics.snapshot`、`player.lyricSnapshot()`与`lyrics.onSnapshot`在同一歌词文档内复用只读的`lines`及嵌套数据，换行只更新当前行等轻量信息；内容、过滤或偏移变化后使用新行数组。需要改写数据时先复制，避免每次读取/回调都深度遍历整首歌词。直接读取缓存归scope，订阅缓存归各自租约，停用/dispose分别释放宿主引用；调用者显式保留的旧快照保持原值。字段及作者TS调用方式不变，Qt返回原生JS值的元对象契约已通过真实宿主导出同步。

歌词行新增 `romanizationWords`，复用宿主 Ruby 呈现分组及原文字时间，不宣称音译音节有独立测量的时间或精确语义对齐。没有真实字时间或可分组音译时为空数组；翻译继续只提供整行文本。`startMs`已包含`offsetMs`，`words/romanizationWords`的`start_ms`均未包含该偏移，桥接外部时间轴时只叠加一次。

HLS 音频源沿用同一音源解析器返回 HTTP(S) 清单 URL，由宿主负责刷新、分片、解码和播放控制。直播暂停后停止接收，恢复接入当前直播位置；无需插件自带播放器。普通 HLS 音频与加密/DRM 的兼容范围分别验收。

音源解析/转换（playback.audioSource）、自定义曲目收藏（playback.favorites）与多队列（playback.queues）已接入正常播放、预加载及宿主队列目录。作者用法见[音源与队列](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/audio-sources-and-queues.md)。

HTTP Icecast 广播复用同一音源接口，由宿主根据实际 ICY 响应声明报告直播能力并剥离交错元数据；无需插件根据 URL 或零时长改写状态。

自定义曲目的 `sourceId` 由宿主添加插件所有者限定：例如本插件入队 `local:folder:song`，音源/歌词回调接收 `<插件ID>/local:folder:song`。匹配和解析须处理该限定身份；需要解析内部格式时只剥离自身插件前缀，不能把其它插件的来源当成本插件曲目。

曲库歌曲的队列 `id` 可用稳定的自定义字符串。已知酷狗歌曲版本号时，在曲目顶层用十进制字符串传入 `songId`（MixSongID）。本机播放次数和收听时长按版本累计，即使入口的 `id` 或音频 hash 不同。同一 `id` 和 hash 对应多个版本时，各版本单独记账。最近播放按同一版本号合并和移除本机与云端记录。本地文件和私有音源不参与曲库版本归并。不要把插件私有编号放入 `songId`。

`ctx.playlist.replace/append` 的每批曲目最多10000条、紧凑 JSON 总量4MiB；单曲 `cover` 最多16384个 UTF-16 字符，`title/artist/album` 各最多1024。输入校验失败返回 `InvalidArgument`，曲目错误包含从0开始的索引和字段，例如 `tracks[4].cover length 808887 exceeds limit 16384`；整次命令不修改队列，不跳过歌曲或调整播放索引。队列应保存较短的图片地址，避免把大幅 Base64 内嵌图直接写进 cover。界面的空/失败封面可使用已有 `ctx.cover.setFallback` 返回至多1MiB字符的图片地址或 data:image URL；这是共享封面控件的呈现兜底，不会把图片写回队列 cover。

`ctx.lyrics`支持LRC/KRC/YRC resolver、来源预览、类型化快照与临时写入。手动来源优先，切歌/账号取消，停用撤回写入与来源结果；作者用法见[歌词接口](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/lyrics.md)。

## 文件、媒体与网络

`ctx.player.readMedia({revision?, maxBytes?, timeoutMs?})`需要`mediaRead`声明与用户授权，feature为`playback.media.read`。它在后台读取当前实际选中的本地文件或HTTP(S)音源，返回`{data: ArrayBuffer, byteLength, mimeType, revision, track}`；曲目信息与音频绑定调用时的同一版本，不公开媒体路径、签名URL或宿主凭证。切歌、音源替换、账号、撤权、取消和停用终止读取。默认上限32MiB，可显式传正安全整数并按实际字节检查；默认30秒总正文超时，可传1–86400000ms。结果为有界完整源文件，仍占用相应内存；不是PCM、播放缓冲或DSP输出，网络源会重新请求。直播与HLS/DASH清单不支持整文件读取，未解析/停止状态返回Unavailable；不承诺DRM解密或HTTP音源之外的专用协议。

`ctx.files`接入原生选择、持久/临时授权及worker文件读写；插件管理页授权入口可重新授权、撤销和移除记录。文件引用绑定安装与授权revision；`openMedia`提供支持Range的可撤销本地HTTP租约，曲目/账号/scope结束时回收。

`ctx.downloads`提供流式下载、任务中心进度/取消、暂停续传、SHA-256及冲突提交、历史与重新附着。撤销授权或停用关闭传输，不发布半截目标文件。

普通HTTP统一为`ctx.net.request(options)`，不保留受限网络接口或get/post别名；支持方法、头部、正文、响应解码及TLS选项，沿用宿主代理并随操作实际取消。`ctx.io`保留私有存储职责。作者签名、预算与生命周期见[文件、媒体与网络](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/files-and-network.md)。

`maxRequestBytes`和`maxResponseBytes`可显式指定请求与响应的字节上限，均须为正安全整数；省略时分别沿用8MiB和32MiB默认值。宿主按实际编码或接收的字节检查，不按声明上限预分配内存或累计预留额度，文本、JSON和二进制共用这一规则。

## 业务、入口、任务与歌词动效

`ctx.kugou`公开99个固定类型化业务命令与验证（含 `userHistory` 听歌历史与 `bp` 分页游标；游标上限 4096 UTF-8 字节，空游标表示从最新记录开始）；调用宿主同一ApiClient/VerificationService，账号由宿主绑定，业务ID使用十进制字符串。插件取消只撤销本请求的验证等待，宿主验证界面的取消仍关闭当前共享验证；账号切换或停用取消请求，登录确认不跨账号续跑插件操作。登录仍由宿主账号入口管理。

歌手写真通过 `ctx.kugou.request('audioImages', {resources: [{hash, audioId?, albumAudioId?, filename?}], count?})` 获取按歌曲分组的歌手与分类图片；完整类型、选图用法和加载生命周期见[业务接口](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/ecosystem.md)。

`userHistory` 返回 `HistoryPage {user_id, cursor, finished, has_more, items}`；歌曲 ID 使用十进制字符串，`duration_ms` 为毫秒、`last_played_at` 为 Unix 秒。`finished` / `has_more` / `play_count` 在上游未提供有效值时为 `null`；仅 `finished === true` 表示已结束，不能把未知当作末页或播放 0 次。不要自动重试未知分页状态或重复游标。合法空页仍返回 `items: []`；成功响应的必要数据解码失败明确返回 `decode`，不伪造成功空页。游标超过 4096 UTF-8 字节时在插件参数层返回 `InvalidArgument`。

`ui.registerSidebarItem/registerShortcutCard/registerSongMenuItem`接入侧栏、常用候选和共享歌曲菜单。侧栏插件分组复用底部“编辑侧栏布局”中的组内面板，已选与可选同屏，组内排序/加减及组级布局归用户偏好；标题不另放编辑按钮，编辑中的分组撤下后回布局页；无需新增插件协议，visible/disabled与scope注销仍沿原生命周期。`shortcuts`复用本地/系统快捷键冲突、输入焦点和录制门控；`toast`使用原通知视口；`scroll`只提供活动原生页面的公开引用/快照/滚动动作。`tasks`接入原任务中心的完整状态、图标/优先级patch、动作/明细和保留策略，代际替换、账号切换与停用均回收。
插件侧栏分组由菜单定义自动建立，不另提供空分组注册接口。通过 `ctx.ui.registerSidebarItem(id, definition)` 注册至少一项后，宿主按 `section` 合并分组；省略时归入 `plugins`（标题“插件”）。

| 字段 | 行为 |
| --- | --- |
| `section` / `sectionTitle` | 分组标识和显示名称；同一标识的菜单归同组，一个插件可以使用多个标识 |
| `sectionOrder` / `collapsible` | 分组默认顺序（默认100）和是否允许折叠（默认true） |
| `order` | 菜单默认顺序（默认0）；用户保存的组/菜单顺序优先 |
| `before` / `after` | 同组内相对其它实际注册键的位置，适用于尚无用户排序的入口 |
| `pageId` / `onClick` | 导航到本插件已注册页面，或执行回调；必须至少提供其一，同时提供时回调优先 |
| `visible` / `disabled` | 布尔值或同步返回布尔值的函数；ui.state、账号和播放状态更新时重算 |

菜单注册键由宿主按插件隔离；`section` 按原值全局匹配，不自动加插件前缀。独立分组建议使用“插件ID.tools”等稳定标识；多个插件使用相同section会合并。分组标题、默认顺序和折叠配置由组内排序靠前的注册项提供，同组定义应保持一致。

布局编辑器的“分组布局”管理整组顺序/显隐，分组页管理本组已添加/可添加入口及排序。用户移除入口不注销插件贡献，可从“可添加”恢复；插件停用或注册句柄dispose后撤下贡献，最后一项注销后该组移除。布局编辑器不改插件业务，也不卸载插件。常用候选沿独立的registerShortcutCard入口，不因注册侧栏菜单自动固定到常用。

例如在插件主激活上下文注册页面与独立分组：

```ts
ctx.ui.registerPage('toolbox', 'Toolbox.qml');
const menu = ctx.ui.registerSidebarItem('toolbox-entry', {
  title: '工具箱',
  icon: 'puzzle',
  pageId: 'toolbox',
  section: 'com.example.myplugin.tools',
  sectionTitle: '我的工具',
  sectionOrder: 100,
  collapsible: true,
  order: 10,
});
// 动态撤下这项菜单：menu?.dispose();
```


`lyricEffects`对页面和桌面歌词提供样式、包内QML装饰和自动滚动接管，公开视口/行/run快照及Qt实际字形簇几何。逐属性样式与自动滚动优先级确定，用户浏览让权，减少动态效果保持原语义。装饰挂载拥有独立呈现scope；隐藏/裁剪、切账号或停用时撤销组件内的请求、定时器和注册。

签名、预算、时间轴及用法见[作者扩展接口](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/ecosystem.md)，执行证据与尚未覆盖范围见[本轮验证](internal/verification/2026-10-22-plugin-ecosystem-p0.md)。

插件结构化数据使用 `ctx.sqlite`，声明 `storage.sqlite` / `sqlite`；完整参数、迁移和事务见作者仓库 [SQLite 指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sqlite.md)。

`ctx.backups` 提供创建、检查、宿主确认恢复及存储提供者注册，接入设置中的备份位置。详见作者仓库[备份指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/backups.md)。

歌词格式解析共用宿主的 C++ 服务；在线、内嵌与插件 resolver/写入使用相同实现，作者文档及公开 normalized DTO 不变。

头像接口分为 `uploadUserAvatar({ image })`（仅上传，返回 `file_name`）与 `updateUserAvatar({ fileName })`（仅提交头像引用）。图片选择、处理、两步协调及账号状态更新由调用方负责，失败或取消不自动重放写入。歌单更新 `update.kind` 可为 `owned` 或 `collected`，目标始终使用当前账号目录中的 `id`。

### 自定义窗口、TCP 与本地服务

`ctx.windows.list/get/show` 管理 manifest 中声明的 QML 窗口，窗口组件接收 `plugin: EchoPluginContext` 与 `window: EchoPluginWindow`。插件管理卡片提供窗口入口，隐藏或关闭销毁组件和展示作用域；支持几何、置顶声明、输入穿透、前置及系统/指针拖动缩放。Wayland 对绝对定位的限制通过错误与能力状态反馈。

`ctx.net.webSocket.connect(url, options?)` 主动建立 `ws://` / `wss://` 长连接，声明独立的 `webSocket` capability 与 `net.webSocket.client` feature，经用户授权后使用；不需要本地监听权限。结果为 `EchoPluginWebSocketConnection`，提供 `sendText/sendBytes/ping/close`、`message/error/closed/pong`，以及 `readyState/closeCode/closeReason/protocol`。TLS 始终校验证书及主机名，远端连接沿用宿主代理路由（回环目标保留Qt socket原生直连例外）；握手失败、TLS失败与超时分别为 NetworkError/TlsError/Timeout。取消、撤权、换账号及scope退休同步撤销句柄、取消握手并排空后台连接，丢弃旧实例消息。每scope最多16连接；`maxMessageBytes`与`maxBufferedBytes`按连接显式配置消息及各阶段累计载荷字节，默认分别为1MiB与max(4MiB, maxMessageBytes)，不加额外业务封顶、不按声明预分配。配置须为正安全整数、缓冲至少容纳一条消息，并满足Qt原生可表示范围。文本按UTF-8字节计量，异步收发继续有界；发送成功仅表示交给传输缓冲。选项、额度和用法见作者仓库 `docs/windows-network.md`。现有 `net.webSocket` feature 和 `ctx.webServer.onConnection` 继续表示入站连接。

`ctx.net.tcp.connect` 返回类型化连接，提供可取消的二进制 `read/write/end` 和 `close`；end 排空写入并发送 FIN，保留读取。TCP直接连接，不套用HTTP代理或TLS；域名遵循宿主网络设置的系统DNS/DoH策略，DNS查询沿宿主代理。取消、停用和账号切换会撤回尚未完成的解析，连接超时包含解析时间。

`ctx.webServer` 提供 loopback 同端口 HTTP/WebSocket 服务：`onRequest/onUpgrade/onConnection` 注册、`listen/status/close` 生命周期，异步请求/升级决策、二进制消息、ping/pong、Origin/Host 检查及消息/连接/缓冲限额。

三类资源分别声明 `windows/tcp/webServer` capability，首次使用由宿主确认授权，绑定安装和当前包内容。插件管理“插件授权”可撤销；取消、账号变化、窗口作用域退出或停用关闭资源并丢弃迟到结果。详细签名与窗口配方见作者 SDK 的 `docs/windows-network.md`。

同一插件在同一轮事件处理中发起的多个首次授权请求合并为一个清单，权限与用途分别列出；可用 `Promise.all` 并发请求相互独立的权限。授权仍按安装、包内容和具体资源分别保存、撤销。不同插件的提示排队；清单显示后新请求的权限进入下一次确认，避免旧确认授予未展示的权限。


### 投放设备与包内程序

声明 `playback.remoteOutput` 和能力 `remoteOutput` 后，在主上下文激活完成后调用 `ctx.player.setRemoteDevices(rows)` 更新投放菜单和设置页的统一设备列表。设备可提供简短的 `sourceLabel` 和 `sourceColor`（`#RRGGBB`），缺省使用插件名和主题强调色。标签只用于显示。通过 `remoteCommand` 接收设备指令，`reportRemoteEvent` 原样回传 session 与 generation。队列与曲终推进由宿主处理。传空数组可撤下全部设备。可用 `maxQuality` 声明设备的在线曲库音质上限，0 至 6 依次对应标准、高品质、无损、Hi-Res、蝰蛇母带、蝰蛇超清和蝰蛇全景声，省略表示不额外限制。仅已连接的当前设备生效。重新发布同一设备只调整上限时，已打开的播放音质菜单立即更新，当前音源保持播放，下一次取源按新上限处理。上限不会改写用户偏好，断开投放后解除。可选的 `audioFormats` 声明当前设备支持的在线曲库文件扩展名，例如 `["mp3", "flac"]`。填 1 至 32 项，每项 1 至 16 位英文字母或数字，不带点，忽略大小写和首尾空白。省略时保持原行为。宿主按地址路径匹配，跳过未知或不兼容格式，先用同档可用的主备地址，再逐档降低音质。更新声明在下次取源时生效，不打断播放或修改用户偏好。播放时定期回报音箱的实际位置，宿主在回报之间平滑显示进度，最长推算 5 秒。局域网地址限指定设备访问，公网链接另需 `remoteDirect` 授权。

`direct: true` 让接收设备优先使用宿主解析的酷狗在线歌曲原始 HTTP 或 HTTPS 地址。只允许酷狗子域、协议默认端口和无用户信息的地址，沿用主备顺序，不改写签名。HTTP 未加密，直链发出后不能立即撤回。若同时提供 `address`，本地文件、插件替换的地址等不能直投的音源会使用局域网中转。此时 `seek: "relay"` 仅在实际中转时启用，无地址的直链设备使用 `none` 或 `native`。

[按系统和架构分包](plugin-packages.md#支持平台)的辅助程序使用平台目录时，在 `requires.features` 声明 `process.platformSpecific`。调用 `ctx.process.launch({executable: "helper", platformSpecific: true})`，宿主按自身构建架构选择 `bin/<系统>-<架构>/helper`。系统为 windows、macos、linux，架构为 x64、arm64。Windows 自动补 `.exe`。程序名限 1 至 128 位 ASCII 字母、数字、点、下划线或连字符，以字母或数字开头且不含 `.exe` 后缀。没有匹配程序时启动失败，授权仍按实际文件及其摘要确认。省略该选项时继续按包内相对路径启动。

可选的 `process.messages` 通过 `launch({executable, messages: true})` 开启。用 `ctx.process.send(id, object)` 和 `ctx.process.message` 按进程收发逐行 JSON 对象，单条最多 256 KiB。包内程序读到 EOF 应停止设备并退出。详见[投放设备与命令说明](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/remote-output.md)。

包内程序用 `ctx.process.launch/terminate`，声明 `process`；首次启动按可执行内容授权，进程随 scope、账号和停用清理。`ctx.server.intercept` 声明 `serverIntercept`，支持签名前参数和 Wire 转换前原始传输两个阶段、优先级与一次性转发。管理页“插件授权”支持撤销；类型与使用边界见[作者 SDK](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sdk.md#包内程序与宿主请求)。

## 宿主导航、偏好、操作与封面

声明 `ui.navigation` 和 `navigation` 后，先用 `ctx.ui.navigation.available().includes("song-comments")` 检查支持情况。歌曲评论页使用 `ctx.ui.navigation.navigate({ name: "song-comments", resourceId: songId, query: { type: "music", mixSongId: songId, hash } })`，其中 `songId` 为十进制 MixSongID 字符串，未知的 `hash` 可省略。歌曲资料页使用 `song-detail`。

`navigate` 成功时返回实际到达的页面，重复打开当前目标也成功。`home` 返回用户配置的首页及其资源 ID。打开 `settings` 返回 `name: "settings"`、空的 `resourceId` 和传入的 `query`。设置弹窗不写入页面历史，前进、后退状态仍属底层页面，`read()` 和 `observe()` 也继续反映该页面。目标不可用或未到达时操作以 `Unavailable` 失败。

`song-detail` 和 `song-comments` 的 `query.type` 支持 `music`、`album` 和 `playlist`。省略、空字符串或其他字符串均按歌曲处理。所有查询值仍须为字符串。

`ctx.ui.navigation` 接入真实 RouteController 的内置页面、当前首页、设置入口、参数、历史与观察；原 `ui.navigate` 保留本插件注册页语义。`ctx.settings` 提供 playback/shell/appearance/lyrics/mini/desktop/network 和歌词皮肤样式的有限目录、分域类型化读写及合并快照订阅，调用原状态所有者保存，不访问任意 QSettings 或凭证。 `playback.compatibilityMode` 固定为 `true`，目录标记为只读；更新只读项会以 `InvalidArgument` 拒绝整个补丁。`volumeFadeMs` 接受 0–3000 毫秒；`defaultMvQuality` 为 `fhd/hd/qhd/sd/ld`，分别对应1080P/720P/540P/432P/270P，默认1080P。

声明 `settings.host`、`settings.lyricStyle` 并取得 `hostSettings` 授权后，可用 `ctx.settings` 读写和订阅六款内置皮肤的歌词样式。设置域为 `lyrics.cover`、`lyrics.fullCover`、`lyrics.simple`、`lyrics.portrait`、`lyrics.photoWall`、`lyrics.ktv`。字号 `fontScale` 为 0.7–1.4，字重 `fontWeight` 为 100–900 的整百值，句间距 `lineSpacingScale` 为 0.5–2，主副歌词间距 `secondarySpacingScale` 为 0–2。仅使用排版字段时可继续声明 `settings.lyricTypography`。原 `lyrics` 域的排版、皮肤字色和动画控制普通封面，全局颜色仍作为各皮肤的回退。编辑任意皮肤不切换播放页。见[按皮肤调整歌词排版](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/host-access.md#按皮肤调整歌词排版)。

六款皮肤分别提供已播、未播和副行颜色（`textColor`、`unplayedTextColor`、`secondaryTextColor`）、对应的封面取色开关（`useCoverColor`、`unplayedUseCoverColor`、`secondaryUseCoverColor`）、高刷新率动画 `highRefreshRate` 和逐字渐变宽度 `wordFadeWidth`（0.05–1）。使用自选色时关闭对应开关，跟随封面时将颜色置空，空串且开关关闭时沿用全局设置。除 KTV 外，滚动歌词还提供 `enableSpring`、`enableBlur`、`enableScale`、`alignPosition`（0–1）和 `hidePassedLines`。

使用 `settings.host`、`settings.lyricControls` 和 `hostSettings` 授权后，`ctx.settings.read("lyrics")` 和 `observe(id, "lyrics", callback)` 提供两个只读布尔值。`snapToLyric` 控制指针定位时的句首吸附，`playerBarLyrics` 控制播放栏动态歌词。含任一字段的更新整份拒绝。见[自绘进度条示例](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/host-access.md#歌词开关与自绘进度条)。

工具栏 definition 注册返回可 patch/refresh/invoke/cancel/dispose 的句柄，动态显隐/禁用/徽标、tooltip、默认位置/order、hover 及 Promise 忙态进入实际标题栏、播放栏和更多菜单；用户布局偏好仍优先。旧四参数注册共用此实现。

`ctx.cover` 生成原生 SVG 主题图标封面，`ctx.ui.cover.setFallback` 接入共享 EchoCover 的空值/错误处理。多贡献按优先级及稳定键仲裁，加载失败继续下一层，撤下恢复下一贡献或当前宿主占位；保留原解码密度、裁切、过渡及池化资源释放。SVG 自定义图形限制为静态、自包含图形。

feature 为 `ui.navigation/settings.host/settings.lyricControls/settings.lyricSpacing/settings.lyricTypography/settings.lyricStyle/settings.network/ui.actions/cover.themed/ui.cover`；涉及读取与改变宿主的操作分别需要 navigation/hostSettings/cover 声明和首次授权，管理页可撤销。账号变化及 scope 退役撤销观察、动作与封面注册并取消在途交付；已完成的用户设置持久保留。完整签名及用法见[作者指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/host-access.md)。

`appearance.metadata` 为 `appearance.snapshot.themeMetadata` 增加当前实际生效主题的
`{ key, title, description }`；预览期间返回预览主题，内置颜色返回 `null`。字段只读，
沿用外观 `changed` 通知，持久化选择键不充当显示标题。
`appearance.lyricIcons` 允许主题注册时提供 `lyricsIcons`，并在同一元数据中公开名称列表。
最多 64 个非空字符串，每项最多 128 个 UTF-16 单元；宿主不将名称解析成路径，
不指定图标库。歌词皮肤负责解析及未知名称的呈现，主题撤销后不保留其列表。
`playback.lyrics.metadata` 增加来源明确提供的歌词身份、段落、声部、备用文本和
TTML 来源信息，时间与预算见[TTML 文档](lyrics-ttml.md)。两项均为通用只读数据，
不提供额外播放器或独立时钟。

`plugins.catalog`、`plugins.commands`提供依赖可见的公开目录、服务方法发现、变化订阅与显式公开命令；context内部命令保持私有。使用与取消语义见[插件协作](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/plugin-cooperation.md)。

`playback.clock` 公开 PlaybackService 的统一采样锚点与单调投影；`appearance.overrides` 通过授权的临时配方参与 ThemeStore 逐属性优先级解析；`app.icons` 接入实际窗口、托盘及平台快捷方式，使用可撤销租约；`files.audioMetadata` 在文件 worker 中返回完整音频标签。账号代际、授权撤销、呈现销毁和停用沿用作用域取消及资源排空。正常退出保留最后请求的桌面/固定任务栏图标并排空已接受写入；退出时的插件清理不再重写快捷方式。原图标字段通过设备本地恢复记录跨启动保留，后续主动撤销仍尊重用户修改；运行中窗口与托盘资源照常释放。作者用法见 EchoMusicNextPlugins 的 `docs/presentation-services.md`。

`graphics.resources` / `graphics.submissions` 补充有界一次性命令、资源快照和 GPU 完成 operation；支持区域上传、GPU 缓冲/纹理复制、mipmap、区域/mip 回读、uniform 范围和 viewport/scissor/base vertex/instance。非 uniform 更新使用 GPU 暂存，缓冲回读经过独立 GPU 快照和实际完成确认，不在 GUI 等待。普通窗口和 HDR 输出边界不变。

歌词设置域 `lyrics` 的播放页背景字段为 `backgroundStyle`（solid、mesh、soft、flow、sand、aurora、water、galaxy、dunes）、`backgroundFps`、`freezeOnPause` 和 `bassPulse`。 `backgroundFps` 为整数，默认 60，支持 30、60、0。0 表示按 Qt 帧回调更新。播放页歌词刷新率和壁纸各屏帧率均独立设置。

`ctx.appearance.useSkin(id)` 支持内置播放页皮肤 ID：`cover`（封面）、`fullCover`（全屏封面）、`portrait`（写真）和 `lyric`（简洁歌词）；皮肤目录及当前选择使用同一宿主状态。主题目录、内置选择、调用者拥有的预览、Mini 配色和模式快照已公开；material、浮层/对话框透明和 Bezier 过渡复用现有宿主实现。浮层背景与主界面 elevated 独立。浮窗统一走可撤销 windows 授权，提供合并快照订阅、原生状态和窗口控制；全局偏好动作与插件窗口资源生命周期分开。

作者契约见 EchoMusicNextPlugins 的 `docs/gpu-submissions.md` 与 `docs/presentation-services.md`。已接入 MRT、逐附件混合、mip 视图、二维纹理数组的分层传输/渲染/读回，立方体/三维纹理的面与切片，以及 GPU 参数间接绘制。同插件/账号的跨画布资源分享、多顶点流与实例属性已接入，包含实际GPU对象复用和代际回收。共享限同RHI设备/线程，跨不兼容设备互操作和真正局部HDR仍未提供；平台验收另行记录。

Qt组件纹理可通过EchoGpuSurface.importTextureSource借用到RHI采样：限当前插件/窗口的显式layer或完整provider，默认只读、按scope回收，色彩与alpha由来源约定。它不导出字形图集，不替代字体排版、GlyphRun绘制或编码文件捕获；作者用法见插件仓库docs/gpu-texture-sources.md。


字形图集使用 `GlyphRun` 与 `EchoGpuSurface.importGlyphAtlas`：原生字体准备、回退/连字/RTL 和默认绘制继续保留；租约提供实际 GPU ink 页、UTF-16 安全范围、UV/局部几何、原生指标及代际。`atlasOnly` 允许客户端拥有完整绘制。按插件/账号隔离，隐藏/暂停/停用回收，设备恢复整体发布；作者说明见[字形图集指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/gpu-glyph-atlases.md)。

### 会话快照、主窗口弹窗与剪贴板

`ctx.kugou.authSnapshot()` 需要声明 `kugouAuth` 并由用户明确授权，返回 `{ Authorization, revision }`。Authorization 与 `server.intercept` API 阶段的同名头一致：token、userid、t1、dfid、KUGOU_API_MID、uuid、KUGOU_API_GUID、KUGOU_API_DEV、KUGOU_API_MAC；空值省略。它只读当前内存会话，不发请求、不等流量。订阅 `ctx.kugou.accountChanged` 后重新读取，处理取消与拒绝；不要记录或持久化该结果。普通 `kugouApi` 不允许此读取。

`ctx.ui.showDialog({ component: 'Panel.qml', width: 400, modal: true, closeOnMask: true })` 返回 operation，正文准备完成后得到 `EchoPluginDialog` 句柄；`close()` 关闭，`active`/`closed` 通知生命周期。可选 `title` 默认插件名，width 为160..2048逻辑px并受主窗口约束。QML 根必须是 Item，声明 `required property EchoPluginContext plugin` 和 `required property EchoPluginDialog dialog`，通过 `dialog.close()` 关闭。默认模态、Escape关闭及点击遮罩关闭，使用共享主题、应用缩放和浮层；不离开路由、不创建OS窗口。取消打开operation、账号变化、调用者退休或宿主隐藏会清理，最小化保留实例。最多同时8个弹窗，正文自行提供自然高度及必要滚动。

弹窗立即整体入场，正文异步构造期间使用宿主默认转圈与文案，再原位替换正文，不重放入场。声明 `ui.dialogs.loading` 后可传 `loading`、`loadingText`（默认“正在加载…”，最多256字符）和 `loadingComponent`（包内QML Item，与正文同样必需plugin/dialog属性，自然高度）；自定义组件整体接管加载区域，按需读取 `dialog.loadingText`，不额外叠加文字，构造期间/失败回退默认。句柄的可写 `loading` 控制业务等待，读取包含正文构造；`loadingText` 可动态修改。`errorMessage` 非空显示错误反馈（最多2048字符），清空恢复当前状态；正文结构失败返回ComponentError并保留可关闭错误界面。只读 `contentReady` 表示实例完成且无加载/错误，不代表数据/图片/渲染帧已完成。operation交付不等待业务loading，正文和加载组件通过同一呈现scope回收。完整用法见[作者SDK](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sdk.md)。

`ctx.clipboard.write(text)` / `ctx.clipboard.writeImage(bytes)` 返回可等待的operation，分别写系统文本剪贴板（上限1MiB UTF-8）与编码图片（PNG/JPEG 等，上限8MiB；工作线程解码，单边≤4096、总像素≤16M，GUI 只做剪贴板交付）；`writeImage` 的参数必须是编码字节的 ArrayBuffer（`Uint8Array` 会被按空字节处理，base64 字符串不会自动解码），空输入返回 `InvalidArgument`。写入不授予剪贴板读取权限，不需要焦点。账号变化/停用会取消尚未执行的写入。三项能力可分别通过 `kugou.authSnapshot`、`ui.dialogs`、`clipboard.write` feature 声明；`clipboard.write` 同时覆盖文本与图片写入。

`ctx.clipboard.writeImageCapture(lease)`（feature `clipboard.writeImageCapture`）直接接受就绪的 `ImageCaptureLease`，后台从其不可变文件解码并交付剪贴板；不要再经过 Canvas、PNG 重编码、data URL 或 ArrayBuffer。接受后在途任务持有文件，调用者可立即 `lease.dispose()`；未就绪/已释放租约报 `InvalidArgument`。两种图片写入共用全局两个在途名额，包含排队、取消后仍在运行的 worker 及待交付结果；超限报 `LimitExceeded`，沿用 8MiB/4096边/16M像素上限，账号/停用取消交付。

`ctx.clipboard.read()` 在独立 `clipboardRead` 授权后返回完整系统文本（上限1MiB UTF-8，超限报错）；先授权再 `onChanged(id, callback, immediate?)` 注册原生变化通知，回调中按需读取。通知合并且不轮询，返回租约可dispose，换账号/撤权/停用退休；分别声明 `clipboard.read` / `clipboard.changed`。

`ctx.sharing` 需要 `sharing` 授权，提供 `registerResolver`、`registerHandler` 及 `resolve/open/share/copy`。解析器接收 `{text,source,request}`，可异步返回六类原生分享目标或null；处理器接收类型化目标、标题、公开资料及宿主生成的文案/链接，可异步返回boolean。原生链接优先；优先级降序/稳定键仲裁，失败沿链回退到默认复制，取消不重放；`copy`显式绕过处理器。`request.context` 只用于本轮I/O，随完成/超时/取消退休；需持续的UI用主激活context。剪贴板候选交给已授权解析器，识别后仍经“打开”确认。声明 `sharing.resolvers` / `sharing.handlers` / `sharing.operations`。完整用法见[分享与剪贴板指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sharing-clipboard.md)。

插件设置与 `ui.showDialog` 的正文显式使用 `Theme.floating`：文字、卡片和共享控件的 `colors` 保持同一浮层配色，不能混用随壁纸变化的 `Theme.text`。宿主不会自动重写插件正文的颜色绑定，内部控件也不会自动继承外层 `colors`。页面与弹窗共用正文时以 `ThemeColors` 参数传入 `Theme.colors` 或 `Theme.floating`。外框跟随“弹出层毛玻璃”，自绘浮层复用 `EchoPopupSurface` 默认材质绑定，不写死 `frostedEnabled: true`；正文不重复绘制整窗背景。完整示例见[作者配色指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/appearance.md#页面与弹出层配色)。

### Windows 精确式触控板

在 `capabilities` 声明 `nativeTouchpad`，在 `requires.features` 声明 `input.touchpad`。`ctx.input.touchpad.getStatus()` 提供 `declared / supported / devicePresent / available / reading / reason`，无可用设备时保留 Qt 滚轮和捏合。

- `subscribeGesture(callback, { onError })` 提供双指 `{ phase, dx, dy, scale }`。阶段为 `begin / update / end / cancel`。位移是相邻两帧中心点的变化，以触控板宽、高为单位，向右、向下为正。缩放是两指距离的增量比值。两个方向独立保留，无合成惯性。
- `subscribe(callback, { onError })` 提供 Windows Raw Input 的完整触点帧 `{ contacts: [{ id, x, y, tip, confident }], widthMm?, heightMm? }`。坐标归一化到 0..1。按 ID 识别触点，无按下触点时结束。
- 两种订阅仅向所属焦点窗口交付，失焦、隐藏、设备中断或停用时结束活动输入，分别发送 `cancel` 或空触点帧。不可用时返回 `null` 并经 `onError` 说明。手动 `dispose()` 后不再回调，账号切换或停用回收租约。照片墙和插件共用一个读取服务，最后一个使用者退出后释放。插件需自行避免重复处理同次 Qt 事件，见[作者 SDK 示例](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/sdk.md)。

### 页面切换动画

普通页面默认在恢复就绪后立即接管并启用交互，同时播放220ms新页淡入；旧页立即卸载，不等待动画结束才响应导航。主题的light/dark配置及`ctx.theme.setOverride`都可通过已有`pageTransition`配方覆盖时长、四点Bezier曲线、进入/退出透明度、X/Y位移、缩放及`parallel`/`out-in`/`in-out`顺序；无需CSS或DOM。`enabled:false`明确关闭，`appear:false`仅跳过首次呈现，后续导航仍播放。先出后进/先进后出等待实际动画完成，不以固定延迟猜测页面加载；快速导航取消旧等待。隐藏/最小化、减少动效及贡献替换/撤销结束当前动画，撤销最后一个贡献恢复仅新页淡入，不修改用户持久主题配置。

```ts
const lease = await awaitOperation(ctx.theme.setOverride('page-motion', {
  light: { pageTransition: {
    enabled: true, appear: true, mode: 'parallel', durationMs: 240,
    easing: [0.2, 0, 0, 1], enterOpacity: 0, leaveOpacity: 0,
    enterX: 16, enterY: 0, leaveX: -8, leaveY: 0,
    enterScale: 0.98, leaveScale: 1,
  } },
  dark: { pageTransition: { enabled: true, durationMs: 220, enterOpacity: 0 } },
}, 10));
// 与其它临时外观贡献共用appearance授权、优先级及scope回收。
lease.dispose();
```

完整类型仍唯一维护于作者仓库`PageTransitionDefinition`；宿主不执行旧Vue/CSS动画，执行证据及平台边界见[动画验证](internal/verification/2026-11-05-motion-parity.md)。

## 日志与问题排查

插件诊断复用应用运行日志，同时写入终端与日志文件。默认 `info` 记录插件发现、启停、依赖阻塞、安装及事务结果；SDK operation 失败、生命周期和回调异常、市场请求失败默认记录警告。

在“设置 → 实验室 → 临时诊断日志”点击“10 分钟”，或把日志级别设为 `debug`，可查看 operation 创建/终态、私有命令分发，以及市场请求、HTTP 状态、耗时与原站回退。启动问题可使用同处的“诊断并重启/开启启动诊断”。日志目录由“查看运行日志”打开。

日志分类使用 `echo.plugins.runtime`、`echo.plugins.operations`、`echo.plugins.commands` 和 `echo.plugins.marketplace`。SDK operation 记录关联 `plugin`、`installation`、`scope`、`activation`、`operation` 和原生 SDK `action`；命令分发另带 `command`。市场回退的两次尝试共用 `request` 编号，使用 `attempt` 区分。

宿主不记录命令参数、operation 返回值、请求/响应正文或网络请求的查询串；错误字段经统一脱敏并限制长度，超限标记 `[truncated]`。普通成功和取消的 operation 明细只在 debug 可见。插件自行通过 JS/QML `console` 输出内容时也会进入现有日志出口，作者应避免输出凭证或完整业务数据。


2026-11-07界面P0：地址按原逻辑归属范围建立，空名/重名/未知业务资源只使用实例地址；queryUnique拒绝零匹配及歧义。原生List/Grid/Table复用和模型代际同步退休整棵语义子树。所有插件呈现入口登记所属插件/区域；普通Item的before/after经共享原生锚点组布局，保留源父项、anchors及输入padding绑定，装饰层不参与排位。作者定义、类型与用法统一见作者仓库`docs/ui-parts.md`；本机验收边界见[五项P0验证](internal/verification/2026-11-07-ui-extension-p0.md)。

### 原生状态、模型与成组提交

公开区域提供 `stateSchema/actionSchema`、原生属性通知、状态选择器、坐标转换和逐字段 `visualSources`。公开状态中的原生矩形规范为 `{x,y,width,height}` JSON对象，包含歌词字形的 `rect/inkRect`，可直接读取与序列化。共享 Qt 控件的内容、背景及指示器可按需借入组合；编辑内容和密码不会加入状态快照。设置/选择/滚动/焦点动作沿原生 Qt 路径执行，撤下后恢复原绑定与焦点关系。

`ui.models` 对应 `parts.contributeModel`：原生 List/Grid/Table 与数值、列表、JS 数组模型保留源数据，扩展行列通过源索引映射；实际歌曲列表与表头共用复合列协议，支持列宽及表头命令。`position/anchor` 支持相对定位，`operation/target` 支持受管隐藏、移动和替换；`native:<key>` 定位原条目，`native:#<index>` 使用本次源索引，插件条目用 `<owner>:<contribution>:<key>`。菜单支持组与子菜单；Tab/设置目录保留原业务索引及正文入口。

新包按需声明 ui.models.context（上下文/provider）、ui.models.placement（定位/结构）、ui.models.columns（复合列）和 ui.models.transactions（模型修订/批次），由实际宿主能力校验；应用和 SDK 版本不变。

模型可传第四参数 provider，接收公开 `modelContext`（资源、路由、调用处提供的值、有界原生选择）；返回条目、部分定义、null 或 Promise。上下文变化、关闭菜单、账号退休和停用取消旧 provider，超时为15秒。已接受的菜单点击保留捕获的上下文，正常收起菜单不吞掉该点击；资源或账号变化仍撤销尚未执行的旧命令。单元同资源字段变化保持编辑和焦点，复用/隐藏/停用回收；修订准备失败保留旧定义与投影，错误通过句柄和检查器可见。

`applyBatch` 同时接收 `model`、`definition` 和 `style` 条目，模型沿用普通修订的准备和提交路径。`preflight` 可检查视觉定义、模型定义或 `{style}`；`preflightBatch` 检查整组当前目标，均不执行 provider 或创建插件界面，也不预留未来资源。检查器显示模型预算、条目来源、选择桥、错误及公开上下文。

`ui.transactions` 对应 `parts.applyBatch(id, entries)`：对当前目标快照准备并提交多条样式及结构贡献，返回可更新/取消/撤销的组句柄；失败的更新保留当前组。可见组件先在隐藏作用域中完成创建，提交前检查目标与资源预算，提交中验证布局容量。未来页面实例仍使用持续匹配的 `contribute`。完整参数、边界和用法统一见作者仓库 `docs/ui-parts.md`；本段描述实现契约，当前执行进度见本轮验证记录。

## 网络偏好

`settings.network` 提供 `ctx.settings.read/update/observe('network', ...)`，字段为 `githubProxyUrl`、`apiTimeoutSeconds`、`playerTimeoutSeconds`、`playerUserAgent`，沿现有 `hostSettings` 授权。由应用注入唯一 `NetworkPreferences`，调用原保存方法并返回真实错误；不暴露代理凭证或任意存储。GitHub 插件可在激活完成后后台检测并应用地址，通过现有 parts 贡献显示接管提示；撤权/停用恢复输入，已保存设置保留。参数范围、示例和生命周期见[网络设置指南](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/host-access.md#网络设置)。

插件可用manifest的`requires.hostVersion`声明宿主版本范围。兼容检查与SDK导出的`hostVersion`共用由VERSION派生的构建数值版本；同时声明所需features。GitHub加速插件1.0.1要求宿主>=0.1.3及settings.network。


## 平台要求

`requires.platforms` 可声明支持的系统列表或带架构的目标列表，省略时支持全部平台；同时要求 `manifest.platforms` feature。宿主统一接入在线列表、本地安装、更新、启动和依赖检查，详见[插件包与依赖](plugin-packages.md#支持平台)。

### 共享Dialog与Drawer加载

宿主及插件QML共用EchoDialog/EchoDrawer的loading、loadingText、loadingComponent（QML Component）与errorMessage。默认只有宿主转圈与文案，不增加取消按钮；自定义整体替换，文案按需引用。Drawer通过headerContent/body/footerContent分区，标题和关闭始终保留；通过body提供正文，不覆盖整个contentItem。加载切换保留正文实例及草稿。已有业务骨架、分页/补资料反馈不重复套加载层。[共享QML示例](https://github.com/hoowhoami/EchoMusicNextPlugins/blob/main/docs/appearance.md#弹窗和抽屉的加载界面)。
