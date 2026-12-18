# 第三方版权与许可

EchoMusicNext 采用 GPL-3.0-only。第三方代码、库和资源保留各自版权与许可；本声明不替代各目录中的 LICENSE、COPYING、SPDX 和来源记录。

| 组件或资源 | 使用与来源 | 许可材料 |
| --- | --- | --- |
| EchoMusic / hoowhoami | 原生核心、主题与调色算法、均衡器曲线、等级星球插画、应用与托盘图标、验证加载环及刷新图形；各原生模块来源见 `crates/*/SOURCE.json` | Copyright (c) 2026 hoowhoami；GPL-3.0-only，见[项目许可](../LICENSE) |
| liquidglass / shayann07 | 从 [Qt Quick 移植](https://github.com/shayann07/liquidglass/tree/9effb52bcb9d36e8048666b935f9d4ac46b99b47/ports/qt) 引入 GlassEffect.qml、material.js 和顶点与片段着色器。片段着色器适配共享纹理坐标、预乘透明度、局部取色和长边折射。透明及弹性控件单独移植同源折射曲线、取色和光照 | Copyright 2026 Shayan，[Apache-2.0](licenses/liquidglass/LICENSE)、[NOTICE](licenses/liquidglass/NOTICE) |
| MyGo / egoist | 参考 [plugins/glass](https://github.com/egoist/mygo/tree/main/plugins/glass) 的相邻曲面融合和按压参数，以 Qt Quick 与 GLSL 实现 | Copyright (c) 2026 MyGo contributors，见 [MIT 原文](licenses/mygo-MIT.txt) |
| PeriTray / oneday5799 | 任务栏子窗口挂载顺序（先改 WS_CHILD 再 SetParent）、SetParent 返回值双判、UIA 占用区与空闲区布局的判据参考；来源 revision `aee4ea69a1019431138bc312f447222fd82d6a5e` 的 `src-tauri/src/taskbar_layout.rs`、`src-tauri/src/taskbar_widget.rs`，本项目在 Qt/C++ 中重写并保留来源注释 | Copyright (c) 2026 oneday5799；GPL-3.0-only，见[上游许可](https://github.com/oneday5799/PeriTray/blob/main/LICENSE) |
| KugouMusicApi / MakcRe、Lines 等 | 请求地址、参数、协议常量、签名和加密协议参考 | Copyright (c) 2023 MakcRe；[MIT 原文](licenses/kugou-music-api-MIT.txt) |
| Qt 6.12.1 / The Qt Company Ltd. 及贡献者 | 实际链接的 Core、Gui、Widgets、Qml、Quick、QuickShapes、QuickEffects、QuickControls2、QuickDialogs2、Multimedia、Svg、Sql、Network、WebSockets 等模块；Test 用于测试，ShaderTools 用于构建 | 各模块自带版权、GPL/LGPL 和第三方许可；[Qt 许可说明](https://doc.qt.io/qt-6/licensing.html) |
| ICU4C 78.x / Unicode, Inc. 及贡献者 | 可选的原生后台词语分段，兼容 Unicode 17；通过 ICU 公开 C API 使用真实字典规则 | [ICU 与第三方完整许可](licenses/icu4c-78-LICENSE.txt)、[集成与构建说明](plugin-text.md)；分发须附实际链接库与对应许可 |
| Qt RectangularShadow shader | `Controls/shaders/action-shadow.vert` / `.frag` 基于 Qt 6.11.2 `qtdeclarative/src/effects/data/shaders/rectangularshadow`，增加阴影内部剔除并保留 uniform 布局 | Copyright (C) 2024 The Qt Company Ltd.；保留原 SPDX：LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only；本项目选 GPL-3.0-only 分支 |
| Tabler Icons / Paweł Kuna | `Controls/icons` 中的 Tabler SVG，以及内联的主题插图路径；来源 `@iconify/icons-tabler` 1.2.95、图标集 2.40.0 | Copyright (c) 2020-2023 Paweł Kuna；[MIT 原文](licenses/tabler-icons-MIT.txt)、[上游版本](https://github.com/tabler/tabler-icons/tree/v2.40.0)；各资源保留来源注释 |
| FFmpeg / SoundTouch / CPAL 及音频依赖 | `echo-audio/vendor` 中实际构建的音频库；Qt Multimedia 后端另使用其部署的 FFmpeg 库 | 各目录的 LICENSE / COPYING 及对应构建配置；发布时附实际部署版本材料 |
| rupnp / airplay2-rs | `echo-upnp/vendor` 中的设备发现与 AirPlay 协议代码 | 各 vendor 目录的 LICENSE 和上游 manifest；airplay2-rs 为 GPL-3.0-or-later；AirPlay 只使用 ALAC 编码，vendor 副本已移除 AAC 编码器，不包含或链接 FDK AAC |
| OpenCC / BYVoid 及贡献者 | `echo-opencc/dicts` 的字词典，来源 revision `8cf737a4e193db27d675b2ce9867d84aace33745`；反向字典按上游规则生成，词语字典未修改 | [Apache-2.0 原文](licenses/opencc-Apache-2.0.txt)、[字典来源说明](../crates/echo-opencc/dicts/README.md) |
| libcurl / Daniel Stenberg 及贡献者 | Windows 构建固定 SHA-256 的 curl 8.23.0，应用[原生 HTTP Digest 选择补丁](../cmake/patches/curl-8.23.0-native-http-digest.patch)，保留 Schannel / SSPI；macOS 和 Linux 使用系统动态库，最低版本和特性见[构建指南](build.md) | [版权许可](licenses/curl-LICENSE.txt)、[THANKS](licenses/curl-THANKS.txt)；系统库以实际部署版本材料为准 |
| Linux GLib / GIO | 系统动态链接 `gio-2.0`，使用 GSettings 和 GAppInfo | 相关公开头及库的 LGPL-2.1-or-later，含 Codethink Limited 等原作者版权；按实际部署版本保留许可和源码提供材料 |
| Linux libproxy | 系统动态链接公开 `libproxy-1.0` C API 和桌面配置插件 | LGPL-2.1-or-later，含 Nathaniel McCallum 等原作者版权；各插件保留自己的许可 |
| Chromium / Mozilla PAC helpers | `services/network/vendor/pac_js_library.h`，未修改的标准辅助函数 | 文件中的 Mozilla 三许可分支与 Chromium BSD 通知；固定来源及哈希见 [vendor 记录](../services/network/vendor/README.md) |
| zip 8.6.0 | Rust 插件 ZIP 解包，仅启用所需压缩特性 | [MIT 原文](licenses/zip-8-MIT.txt) |
| Crashpad / Chromium / Sentry 维护者 | 三端原生崩溃 minidump；使用固定 revision `176efcdecd4275a672d9b45d92ae98f26ad288d8` 的 [CMake 集成](https://github.com/getsentry/crashpad)，子依赖及 SHA-256 见 `cmake/Crashpad.cmake`；报告只保存在本机 | [Apache-2.0](licenses/crashpad/Crashpad-Apache-2.0.txt)；[mini_chromium BSD](licenses/crashpad/mini_chromium-BSD.txt)、[Linux syscall support](licenses/crashpad/linux-syscall-support-BSD.txt)、[MPack MIT](licenses/crashpad/mpack-MIT.txt)、[getopt 公有领域](licenses/crashpad/getopt-public-domain.txt)、[cpp-httplib MIT](licenses/crashpad/cpp-httplib-MIT.txt)、[XNU 头文件许可](licenses/crashpad/xnu-APSL-2.0.txt)；Windows 静态构建的 [zlib](licenses/crashpad/chromium-zlib.txt)，Unix 使用系统 zlib |
| serde_path_to_error 0.1.20 | JSON 字段路径诊断 | MIT OR Apache-2.0，保留对应 crate 的 LICENSE-MIT / LICENSE-APACHE |
| 其它 Rust 依赖 | 直接与间接依赖由 `Cargo.lock` 固定 | 收集实际版本的版权、许可与源码提供材料 |
| aqtinstall 3.3.0 | 开发用 Qt SDK 安装工具，依赖固定在 `tools/qt/requirements.txt` | MIT；不随应用运行时部署 |

EchoMusic 派生资源包括 `Profile.vue` 等级星球插画、平台应用图标、`build/icons` 托盘资产、验证加载环，以及 `components/ui/RefreshIcon.vue` 刷新图形。`crates/echo-log` 的日志桥来源为 `native/echo-native-log/src/lib.rs`；其它原生模块的文件与哈希记录保存在各自 `SOURCE.json`。这些资源与代码保留 GPL-3.0-only 来源，不能按通用图标许可重新标注。

播放页照片墙的聚焦、漫游、循环排布和交互参考了 [folia-style 的 Wall 模式](https://github.com/EchoMusic-org/folia-style/tree/95f99ce544a296769af7fa2f5ce57b3c09368a67/folia/modes/wall)，早期拼贴布局参考了 [Folia](https://github.com/chthollyphile/folia-major)。使用 Qt Quick 独立实现，无需安装插件。

[applemusic-like-lyrics](https://github.com/amll-dev/applemusic-like-lyrics)（参考 revision `86200dead453bb067e554e989110cbadca8d4756`）用于歌词行为与视觉研究。未复制其源码、样式或资产，未安装或链接其 AGPL-3.0 运行时。离线对照数据不包含该项目实现；原生歌词实现使用 Qt 文本、布局与场景图能力。

任务栏歌词条（`services/platform/WindowsTaskbarLyric.*`、`modules/EchoMusic/Shell/TaskbarLyricController.*`、`TaskbarLyricGeometry.*`、`TaskbarLyricWindow.qml`、`TaskbarLyricLine.qml`）的挂载判据、空闲区布局与行渲染参考 EchoMusic revision `2267607d9ddd09eb8d4613a7d892c94768315dc3`（`src/shared/taskbar.ts`、`native/echo-platform-adaptor/src/windows/taskbar/*`、`src/renderer/taskbarPlayer/*`、`docs/taskbar-child-window-pitfalls.md`、`docs/taskbar-explorer-investigation.md`）与 PeriTray revision `aee4ea69a1019431138bc312f447222fd82d6a5e`，在 Qt/C++ 与 QML 中重写，来源保留在各文件注释中。这些来源与项目同为 GPL-3.0，不引入新的许可义务。

验证码 SDK 由系统浏览器从官方地址动态加载，不随应用打包。产品不包含 Qt WebEngine。开发安装与格式工具不进入应用运行时。

macOS 菜单栏歌词的原生状态栏布局与悬停交互参考 [echo-menu-lyrics](https://github.com/whuyfk/echo-menu-lyrics)，revision `acfdff13c25b216857e8e1056ad8abf53ea54290`，在进程内 Qt / Objective-C++ 中实现。保留其 [MIT 版权与许可](licenses/echo-menu-lyrics-MIT.txt)；不包含该项目的插件、通信桥或 WebKit 设置界面。

发布包须按实际目标、链接方式和构建选项附带第三方许可、版权以及适用的源码提供材料。完整依赖清单、SBOM 和部署许可核查仍需在分发前完成。

歌词 KRC 解压使用 zlib：Windows 复用上述固定 revision 的 Chromium zlib 静态依赖与[许可](licenses/crashpad/chromium-zlib.txt)，macOS/Linux 使用系统 zlib；不新增另一份下载或运行库。

发行安装包的 Qt 详细材料见随包 `licenses/deployment/Qt/NOTICE.txt`、模块 SPDX、源码版权通知和完整标准许可文本（各平台许可证目录根略有差异）；`modules.json` 保留 SPDX 中的构建 revision、上游源码链接及官方同版本源码包地址。部分 SDK 构建 revision 可能未公开，发行源码包单独标明版本，不声称与该构建 revision 相同。实际部署库和原生插件须通过模块许可材料覆盖检查，包含 Qt WebSockets。Qt 自定义许可证正文保留在对应 SPDX 文档的 extracted licensing info 中，原组件版权与许可不因本项目采用 GPL-3.0-only 而被替换。

QtQml 使用 Qt 6.12.1 官方模块；独立 GC 回归改编自上游 `7d5e24963a82dd6dc7419fc2f943042db2598bde` 与 `9eca4322acef46f67405e891d9a61661a4fc26ee` 的 `tst_qv4mm.cpp`，保留 basysKom GmbH. 与 The Qt Company Ltd. 的版权及原 SPDX 许可表达式。回归运行方式见[构建指南](build.md)。

## StdUtils for the Windows installer

The Windows installer and uninstaller use the unmodified Unicode StdUtils NSIS plug-in (file version 1.1.4.0), copyright (C) 2004–2018 LoRd_MuldeR, under LGPL-2.1-or-later. The plug-in is build-time downloaded from the pinned electron-builder `nsis-resources-3.4.1` bundle; it is not a player dependency.

- [Upstream source and build instructions](https://github.com/lordmulder/stdutils)
- [Distributed binary bundle](https://github.com/electron-userland/electron-builder-binaries/releases/tag/nsis-resources-3.4.1)
- [LGPL license](licenses/StdUtils-LGPL-2.1.txt) and [upstream clarification](licenses/StdUtils-LGPL-clarification.txt)

The installer source is available in `tools/release/installer.nsi` and `installer-mode.nsh`. To use a modified plug-in, rebuild the installer with NSIS and point the `NSIS_PLUGINS` define at its Unicode plug-in directory. Release builds verify the original bundle and plug-in checksums.

## WinShell for the Windows installer

The Windows installer uses the unmodified Unicode WinShell NSIS plug-in (version 20121005), copyright (C) Anders. WinShell is distributed as freeware and is used only at install time to stamp `PKEY_AppUserModel_ID` onto the Start Menu and desktop shortcuts. It is build-time downloaded from the pinned electron-builder `nsis-resources-3.4.1` bundle; it is not a player dependency.

- [Upstream plug-in page](https://nsis.sourceforge.io/WinShell_plug-in)
- [Distributed binary bundle](https://github.com/electron-userland/electron-builder-binaries/releases/tag/nsis-resources-3.4.1)

Release builds verify the original bundle and both plug-in checksums.
