# 构建指南

## 开发环境

- Qt 6.12.1，C++20，CMake 3.28+，Ninja。
- Rust 1.99.0，工具链由 `rust-toolchain.toml` 固定，依赖由 `Cargo.lock` 固定。
- Python 3.12+；格式工具另需 Node.js / npm。
- Windows：MSVC 2022 开发环境；macOS：Xcode Command Line Tools。
- Linux：编译器、OpenGL/EGL、X11/XCB、Wayland、字体、音频和桌面集成开发库，完整软件包列表见 [共享依赖清单](../tools/qt/linux-packages.txt)。

目标系统基线为 Windows 10 1809+ x64 / Windows 11 x64、ARM64，macOS 14.4+ Intel、Apple Silicon，以及 Linux x64 的 Ubuntu 22.04+ / glibc 2.35+、Linux ARM64 的 Ubuntu 24.04+ / glibc 2.39+（X11 / Wayland）。这些是构建与适配目标，不代表全部组合已完成实机验证。

官方六平台构建均包含 ICU 78.3 的词语分段能力。先按[插件文本构建说明](plugin-text.md)运行 `python3.12 scripts/install-icu.py`，再运行 `python3.12 scripts/build.py --preset release --icu-root build/icu4c-78.3`；Windows 在目标架构的 MSVC 开发环境中使用 `python`。该前缀仅保留分词数据及所需库：macOS/Linux 静态链接，Windows 部署三个 ICU DLL。正式发布配置缺少兼容 ICU 时直接失败；普通开发构建仍可省略，但不能运行必需 `text.segmentation` 的插件。

## 安装 Qt SDK

在仓库根目录执行：

```sh
python3.12 scripts/install-qt.py
python3.12 scripts/install-qt.py --check
```

Windows 使用对应版本的 `python`。桌面平台以官方 Qt 6.12.1 预编译 SDK 为基础，包括原版 QtQml。Windows x64/ARM64 例外回移两个官方 DXGI 修复：安装脚本在对应架构的 MSVC 2022 开发环境中构建 QtGui、qwindows 及必要的 QtBase 依赖，只替换受影响组件与配套开发文件；Core/Gui 功能配置须与官方 SDK 一致。其余模块及 macOS/Linux 保持官方二进制。补丁、工具链和 SDK 回执未变时直接复用缓存，普通应用构建不会隐式编译 Qt。Linux x64 使用 `linux_gcc_64` / `gcc_64`，ARM64 使用 `linux_gcc_arm64` / `gcc_arm64`；ARM64 官方包的 glibc 基线为 2.39。安装工具及其依赖固定在 `tools/qt/requirements.txt`，仅用于开发。

默认 SDK 位于 `build/qt-official/6.12.1/<kit>`，显式源码 SDK 位于 `build/qt-sdk/6.12.1`。也可通过 Qt 官方安装器安装相同版本和所需模块，随后传入 `--qt-prefix /path/to/Qt/6.12.1/kit`。脚本会检查 SDK 版本及 Core、Gui、Widgets、Qml、Quick、QuickControls2、QuickDialogs2、Multimedia、Svg、Sql、Network、WebSockets、ShaderTools、LinguistTools 等所需模块。

基础 SDK 下载失败不会自动回退到整套源码编译。需要源码 SDK 时显式运行 `python3.12 scripts/install-qt.py --source`。日常构建和启动不会下载或重新构建 Qt。

### QV4 generator GC 回归

Qt 6.12.1 已包含 generator 栈帧标记、挂起写屏障及空函数指针修复（QTBUG-151273、QTBUG-151511）。使用同版本完整 SDK，不混用 Qt 模块；无需本地 QtQml 补丁或补丁回执。

独立回归不依赖主应用的构建树：

```sh
cmake -S tests/qt/qv4-gc -B build/qt-qv4-gc/probe -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/kit
cmake --build build/qt-qv4-gc/probe
ctest --test-dir build/qt-qv4-gc/probe --output-on-failure
```

该回归包括 generator 挂起/执行中的增量 GC、默认派生构造函数以及 QtQuick 组件加载。发布 CI 只构建和打包，不运行此测试。

Windows 组件的补丁、基线提交和校验和见 [Qt DXGI 补丁清单](../tools/qt/windows-vsync/README.md)。`install-qt.py --check`、应用配置和打包均拒绝缺失/过期回执或被改写的 QtGui/qwindows；打包还比较配置时的 SDK 快照和实际部署 DLL，并附上原始补丁与来源材料。更新 SDK 前请关闭使用该 SDK 的程序，安装脚本不会强行结束应用。对通过 `--qt-prefix` 使用的官方自定义目录，可先在目标 MSVC 环境运行 `python scripts/qt_windows_patch.py --prefix /path/to/kit`；Debug 加 `--configuration Debug`。

默认只准备 Release。确有 Debug 需求时，在 Windows 目标架构的开发环境中显式执行：

```powershell
python scripts/install-qt.py --debug
python scripts/install-qt.py --check --debug
python scripts/build.py --preset debug
```

Debug 配置缺少对应补丁组件时会失败，不会静默使用未经修补的 Debug DLL。

## 构建和启动

```sh
python3.12 scripts/build.py
python3.12 scripts/start.py
python3.12 scripts/start.py --no-build
python3.12 scripts/start.py --no-build --log-level debug
```

macOS 的系统 `python3` 可能仍是 3.9；`python3 --version` 与 `python3.12 --version` 可确认实际解释器。启动、构建和 SDK 检查要求 3.12+，IDE 运行配置也应选择该解释器。Windows 可用 `py -3.12 scripts/start.py`。

默认构建 Release；切换 SDK 时脚本会刷新 CMake 中的 Qt 路径。日志默认写入 `build/logs/echomusicnext-yyyy-MM-dd_HH-mm-ss-SSS-PID.log`，可通过 `--log-dir` 指定目录。直接打开应用时使用标准应用数据目录下的 `logs`。

`start.py` 只构建 `echomusicnext` 及其依赖，不编译测试程序，也不关闭已配置的测试目标。`build.py` 和未指定目标的 `cmake --build --preset release` 保留完整构建行为，供需要编译测试的开发检查使用。

仅在需要 Debug 调试或断言时显式执行 `python3.12 scripts/build.py --preset debug`。平时只保留 Release；Debug 任务结束后保留必要日志与测试结果，确认没有进程使用，再清理 `build/debug/`。`--log-level debug` 只调整日志级别，不要求 Debug 构建。

Windows、macOS 和 Linux 均通过 Crashpad 在独立进程采集原生崩溃，现场写入同一日志目录的 `crashes/database`。报告仅在本机保存，上传关闭且未配置接收地址；未接入 Sentry 服务。`qFatal` 的脱敏原因另行同步写入会话 `.jsonl`，避免异步日志队列在退出前来不及排空。再次启动会将新 dump 的异常码、线程、故障地址、模块及偏移、构建标识写入运行日志，并生成 `.summary.json`。崩溃定位请保留整个 `logs` 目录；dump 包含线程栈和进程内存片段，分享前应检查其中的私人数据。

Release 使用优化配置，应用 C/C++ 不额外注入 `-g`、`/Z7` 或 `/DEBUG:FULL`；Rust Release 为 `debug=0`、`strip="debuginfo"`。发布 CI 不生成或上传 `symbols-*` 工件。Windows 文件版本和日志仍包含真实产品版本、构建时间、源 revision 和工作树状态标识；Crashpad 保留原始 dump 和模块定位信息。维护者如需源码级崩溃定位，应另外准备诊断构建和对应的匹配符号；已有发行符号仍需按对应版本保留。

配置阶段通过 SHA-256 固定的归档获取 Crashpad 及子依赖，需要联网或预先填充 CMake FetchContent 缓存。`crashpad_handler` 必须随三端应用部署，Windows 还需 `crashpad_wer.dll`；macOS 位于应用包的 `Contents/Helpers`，其余平台与主程序同目录。正常运行不初始化第二个 Qt 界面。系统强杀、断电、内核/OOM 终止或损坏严重到无法采集的情形不能保证生成 dump；下次启动仍通过会话记录标记未正常退出，不将其误判为已定位的崩溃。

也可直接使用 CMake：

```sh
cmake --preset release -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12.1/kit
cmake --build --preset release
ctest --preset release
```

应用目标为 `echomusicnext`。Release 产物分别为：

- macOS：`build/release/app/EchoMusicNext.app`。
- Windows：`build/release/app/EchoMusicNext.exe`。
- Linux：`build/release/app/EchoMusicNext`。

Windows 的 MSVC / Ninja 构建默认通过 Python 3.12+ 的链接启动器拆分超长响应文件行，保留带空格路径和参数引用，避免特定 MSVC 版本截断链接输入。启动器仅用于构建，不进入安装包；可用 `-DECHO_MSVC_LINK_RESPONSE_WORKAROUND=OFF` 关闭，其它平台和生成器保持原链接方式。

Cargo 默认复用仓库根 `target/`，可通过 `ECHO_CARGO_DIR` 显式指定其它缓存。共享缓存的构建、链接及依赖动态库的测试必须串行；不要在应用仍映射旧库时覆盖或清理它。CMake 默认复用 `build/release`，只有确有需要时才建立临时隔离树。同一构建目录一次只运行一路配置/构建；多个 Ninja 同时写入会导致生成依赖反复变新并循环重新配置。启动脚本会先构建，运行它时不要再从另一个终端或工具启动同目录构建。

### 开发产物管理

日常保留 Release 主程序及其实际依赖、已安装的 SDK 和仍在使用的开发工具环境。Debug 和测试程序按需构建；测试结束且无其他活动任务依赖后，保留必要结果与复现命令，清理测试可执行文件、测试专用对象/库及临时部署副本。测试源码和 CMake/CTest 配置保留，需要重跑时只构建相应测试目标；`start.py` 不会自动补建测试程序。Debug 任务结束后清理其完整编译树。已有故障现场及匹配符号继续保留。

一次性采样、诊断和验证脚本用完及时移除，优先放在任务工作目录；仍用的构建、安装、审计、公共辅助和通用检查工具继续保留。删除前核对调用、导入、测试、手动入口与当前用途；被 Git 忽略或没有静态引用不代表无用。唯一逻辑或来源先提取必要资料，或保存并校验小体积源码存档。

需要隔离构建时，源码副本排除所有层级的构建目录、`target`、`node_modules`、`.git`、SDK 和运行数据；隔离验证可设置 `CARGO_INCREMENTAL=0`。任务结束后保留必要日志、结果与配置，清理已闲置的编译树和部署副本；仍需暂留的产物记明用途与清理时机。可重建程序与缓存不另存整套归档。

根 `target/`、隔离目录中的 Cargo/CMake 产物、弃用 SDK 的源码构建和下载缓存均可重建。清理前确认没有构建、链接或运行进程使用它们，并核对活动 CMake 配置引用的 Qt 与 Rust 路径。不要直接删除整个 `build/`：其中也可能包含 SDK、工具环境、崩溃现场、发行符号和唯一源码快照。匹配发行版本的符号及崩溃现场按诊断需要另行保留，不能用重新构建的二进制替代。

大构建前检查磁盘可用空间，交付前检查目录占用及本次产物是否已清理。旧缓存按实际配置、依赖和复用需要筛选；保留仍在使用的工具、运行依赖和唯一资料。清理后复核受保护文件与 Git 状态，不为验证清理结果触发全量重编。

## 平台依赖

HTTP 代理认证使用 libcurl：macOS 链接系统库，Linux 需要 `libcurl4-openssl-dev`（最低 7.81，需 NTLM 支持），Windows 由 `cmake/Curl.cmake` 下载固定哈希的 curl 8.23.0 并构建静态库，使用 Schannel / SSPI。Windows 构建需要 Git 来应用 `cmake/patches/curl-8.23.0-native-http-digest.patch`：HTTP Digest 使用 curl 原生实现，保留完整显式用户名（包括 `DOMAIN\user` 和 `DOMAIN/user`）及代理挑战的 realm，支持 MD5 / SHA-256；Schannel TLS 和 NTLM 仍使用 SSPI。该补丁不启用系统身份自动认证。

Linux 还需要 `libproxy-dev` 和 `libglib2.0-dev`。系统代理与 PAC 功能依赖桌面环境提供的 libproxy 配置和 JavaScript 插件，CI 的安装列表包含所需软件包。源码 Qt Multimedia SDK 需要 FFmpeg 及相应音频开发库。

DEB 声明 PipeWire、OpenGL/EGL、Wayland 和 X11 运行库，兼容 libproxy 0.4 的独立 GSettings/PAC 插件与 libproxy 0.5 的集成功能，ALSA 优先选择 `libasound2t64` 并兼容旧版 `libasound2`，更新提权依赖 `pkexec`。发布流水线在 Ubuntu 22.04/24.04/26.04 x64 与 Ubuntu 24.04/26.04 ARM64 容器中安装生成的 DEB 并检查主程序、Layer Shell、X11 和 Wayland 平台插件的动态链接。通过后才允许发布。此检查不启动桌面应用。

Wayland 背景模糊适配还需要 Wayland 客户端开发库和 `wayland-scanner`，对应依赖已包含在 CI 共享清单中。运行时按合成器的 `ext-background-effect-v1` 与 BLUR 能力启用；Hyprland 保留 `hyprctl` 回退，其他不支持该协议的环境继续使用原有透明效果。

Rust 音频后端同时编译 ALSA、PipeWire/SPA 和 PulseAudio。Ubuntu 需要 `pkg-config`、`libasound2-dev`、`libpipewire-0.3-dev`、`libspa-0.2-dev`、`libpulse-dev`，绑定生成还需要 `clang` 和 `libclang-dev`；这些依赖已包含在共享清单中，须在 Rust 检查前安装。可用 `pkg-config --modversion libpipewire-0.3 libspa-0.2 alsa libpulse` 确认当前构建环境可以发现开发库。

按需使用符号归档工具时，Windows/Linux 同时搜索 CMake 构建目录和 `CMakeCache.txt` 中实际配置的 `ECHO_CARGO_DIR`，支持 Cargo 输出位于构建树之外；Windows DLL/PDB 的 GUID 与 age、Linux ELF 的 build ID 仍须匹配。

验证码使用系统默认浏览器，应用不部署 Qt WebEngine。正式部署仍需包含实际使用的 Qt 插件、Multimedia 后端和第三方库，并附带相应许可材料。

## 检查

```sh
python3.12 scripts/format.py --install
python3.12 scripts/format.py --check
python3.12 -m unittest discover -s tests/tooling -v
node tools/release/rust-check.mjs lint
node tools/release/rust-check.mjs test
python3.12 tools/verification/check-architecture.py
cargo run --locked -p ffi-header -- --check
ctest --preset release
cmake --build build/release --target all_qmllint
```

格式规则见[代码格式与检查](formatting.md)。ABI 修改后使用 `cargo run --locked -p ffi-header -- --write` 生成头文件，再检查差异并重新构建。普通构建只校验生成头，不修改源码。

发布 CI 的六个平台仅准备工具链、构建、部署和打包，不运行 Rust Clippy、FFI 头检查、QML lint、单元测试或应用启动测试。发布配置使用 `--no-tests --no-ffi-check`，CMake 内部也跳过 FFI 头工具，只编译 Release 原生库。本地普通构建默认保留 FFI 校验；上面的 lint/test 命令仍供本地按需执行，已有手动质量工作流保持独立。安装包继续检查版本、架构、依赖、签名及许可材料。

Cargo 依赖缓存按 runner、架构、工具链、依赖清单与原生包清单隔离，失败的构建也保存已完成的依赖编译；默认不归档宿主 crate 或增量编译产物。首次运行或缓存失效仍需要编译依赖，缓存效果以实际 CI 命中和步骤耗时为准。

运行日志在终端和文件中统一为 UTF-8 单行文本，时间使用本地 `yyyy-MM-dd HH:mm:ss.SSS`。文件名为 `echomusicnext-yyyy-MM-dd_HH-mm-ss-SSS-PID.log`；启动默认清理超过7天未写的运行日志和轮转文件，活跃会话与独立崩溃现场保留。标准 info 不逐条记录正常 API 成功/取消，可用 `--log-level debug` 查看请求诊断。

设置的“实验性功能”提供“用户信息”与“重置设备身份”。用户信息可查看当前账号和设备字段（含完整 token、t1），并主动复制与原版一致的鉴权头以调试接口；这些凭证不会进入日志或备份。重置需要确认，会退出当前账号并清除本机设备标识，重启后重新生成、注册设备；其他已保存账号与应用设置保留。发行构建沿正常退出流程自动重启，开发启动提示手动重启。

默认自动检查离线运行；显式在线测试依赖网络和服务状态。自动检查通过不替代原生窗口、音频设备、最低系统及安装包验证。

QML lint 复用已配置的 Release 树，无需额外 Debug 配置。`lint` 预设是按需使用的 Debug 入口，使用后仍需清理其完整编译树。

## 分发构建

Linux 分发构建先用应用的 Qt 6.12.1 SDK 编译 LayerShellQt 6.8.4。以下命令从仓库根目录运行，CI 对 x64 和 ARM64 执行同一步骤。

```sh
QT_PREFIX="$(python3.12 -c 'from scripts.qt_sdk import preferred_prefix; print(preferred_prefix())')"
cmake -S tools/qt/layer-shell -B build/layer-shell-qt -G Ninja -DCMAKE_PREFIX_PATH="$QT_PREFIX"
cmake --build build/layer-shell-qt
```

构建脚本校验 KDE 源码哈希，安装到独立前缀。Linux 安装包自带接口库、Wayland 插件和对应授权材料。原生 Wayland 的动态歌词壁纸需要桌面支持 `zwlr_layer_shell_v1`。普通开发构建可选用与当前 Qt 兼容的 LayerShellQt 6.5+，X11 使用 XCB。

各平台随后执行以下命令。

```sh
python3.12 scripts/build.py --preset release --distribution --icu-root build/icu4c-78.3
```

此选项启用 `ECHO_DISTRIBUTION_BUILD`，包括诊断重启与应用内安装更新。Release 优化级别本身不启用分发模式。

完成构建后，准备部署材料并打包：

```sh
node tools/release/prepare.mjs
node tools/release/package.mjs --qt=/path/to/Qt/6.12.1/kit
```

默认打包只检查文件与部署依赖，不自动启动 GUI。需要本地启动验证时，在打包命令末尾显式添加 `--smoke-test`；该检查保留应用内部 30 秒期限及外层 50 秒启动/排空预算，失败仍会停止打包。它不属于发布 CI 的自动步骤。

macOS/Linux 的部署工具使用独立的插件目录视图，只包含 SQLite 驱动；原 Qt SDK 的驱动与 CMake 配置保持完整，可继续开发构建。

打包校验实际链接的固定 ICU 库和分词数据回执，并包含 ICU 许可证；Windows 额外复制并检查目标架构的 `icuuc78.dll`、`icuin78.dll`、`icudt78.dll`。缺失、摘要或架构不匹配会中止打包。

输出位于 `build/packages/`。使用其它构建目录时可传 `--build=build/your-build`；输出目录可用 `--out=build/your-packages` 指定。目录均需位于项目 `build/` 下。Node.js 仅用于开发、打包与检查，不随应用运行。

- macOS：部署前从所选 Qt SDK 仅保留 SQLite SQL 驱动，避免引入无用数据库客户端。`macdeployqt -no-codesign` 完成 Qt 及辅助程序依赖部署后，按 `--arch=arm64` 或 `--arch=x64` 用 Apple `lipo` 仅保留目标架构，再统一签名并验证，生成单架构 DMG 和 ZIP。裁剪只修改部署副本，不修改 Qt SDK；检查覆盖主程序、辅助程序、Qt Framework、FFmpeg、原生/QML 插件等所有 Mach-O，缺目标架构、裁剪失败或仍含其它架构均停止打包。Qt 6.12 的 `macdeployqt` 没有架构筛选参数，构建架构设置不会裁剪预编译依赖。当前没有 Developer ID 签名和公证。
- Windows：需要 7-Zip 解压经过校验的插件包，使用 NSIS 3.11 编译安装程序，默认读取 `Program Files (x86)/NSIS/makensis.exe`，也可传 `--nsis=...`；通过 `windeployqt` 部署后生成支持“仅当前用户 / 所有用户”的安装程序；当前用户默认安装到 `%LOCALAPPDATA%\Programs\EchoMusicNext`，所有用户默认安装到 Program Files，并按需请求管理员授权。快捷方式、卸载项、协议与 `.echomod` 关联跟随安装范围；播放器保持普通用户权限。缺少运行库时单独请求授权安装已验证 Microsoft 签名的官方 VC14 Redistributable。准备阶段下载并校验安装器使用的 StdUtils、WinShell Unicode 插件，构建机需提供支持 7z 解包的系统 `tar`。
- Linux：x64 在 Ubuntu 22.04、ARM64 在 Ubuntu 24.04 构建。需要 Ruby/FPM 1.17.0、rpm、zstd、libarchive-tools、libfuse2；准备步骤下载并校验锁定的 linuxdeploy / Qt 插件。部署 Qt 6.12 的 `libqwayland.so`、offscreen 平台插件及 Wayland 客户端配套插件，保留 X11 支持。打包前会从所选 SDK 的 SQL 驱动目录移除非 SQLite 驱动；Qt Multimedia 后端保留，系统依赖清单包含 GStreamer Base、Play/Photography 和 GL 库。传 `--linuxdeploy=build/release-tools/linuxdeploy-x86_64.AppImage`（ARM64 使用 `aarch64`）生成 AppImage、DEB、RPM、Arch 包和 tar.gz。tar.gz 解压后运行 `echomusicnext/AppRun`。

Linux 辅助程序与 `package-type` 标记通过 `services/platform/ExecutablePath.h` 从解析符号链接后的真实可执行文件目录定位。[Qt 6.12 的 Linux 实现](https://github.com/qt/qtbase/blob/v6.12.1/src/corelib/kernel/qcoreapplication.cpp#L2262-L2275)优先读取绝对路径形式的 `AT_EXECFN`，可能保留 `AppRun.wrapped` 这样的符号链接路径；未取得该路径时再读取 `/proc/self/exe`，操作系统查询失败后才回退到 `argv[0]`。因此不能直接把 `applicationDirPath()` 当作 AppDir 内的 `usr/bin`。

Windows 发布准备须在匹配架构的 MSVC 开发环境中运行。`prepare.mjs` 使用 `cl.exe` 临时编译静态 CRT 的原生验签工具，通过 Windows WinTrust 检查官方 VC14 Redistributable 的 Authenticode 签名、可信签名链和 `Microsoft Corporation` 签名者，再读取文件版本；验证失败则停止打包。此步骤不启动 PowerShell/.NET，临时工具与对象文件在完成或失败后清理，不进入安装包。可在 Windows 开发终端设置 `ECHO_TEST_REDIST` 为官方安装器的本地路径，执行 `node --test tools/release/windows-redist.test.mjs`，检查真实验签、签名者拒绝及篡改拒绝路径。

安装包保留项目许可、第三方许可、Qt SPDX 或源码通知，以及锁定的 Rust 依赖清单。应用运行时不部署 Node.js、Python 或 Qt WebEngine。

### CI 缓存

桌面 CI 优先复用 runner 的 Rust 1.99.0 工具链；安装失败时仅卸载该版本并重装一次，随后确认 rustc 和 Cargo 可用。发布任务显式选择 `RUSTUP_TOOLCHAIN=1.99.0`，只安装 minimal 编译组件；开发用的 rustfmt/Clippy 不在发布任务中自动补装。重装仍失败则停止，不清理 Cargo 依赖或 Qt 缓存。

Qt SDK 按 runner、架构、安装脚本、原生依赖和许可材料脚本生成缓存键。缓存官方基础 SDK、补丁版 QtQml 及原件恢复材料，使用独立的 `qt-prebuilt-qv4-6.12.1` 缓存键前缀；键包括补丁源码和构建脚本哈希。恢复后仍校验版本与模块，首次安装验证通过后立即保存；后续应用编译或打包失败不会丢掉已保存的 SDK。不缓存 Qt 源码或其编译树。

应用 C/C++ 编译通过固定版本的 sccache 使用 GitHub Actions 缓存，按 runner/架构隔离，并由 sccache 校验编译器、选项、源码和头文件。仅应用配置启用 compiler launcher，Qt 源码构建不占用此缓存。应用 Release 不额外生成调试符号，Windows 的 C/C++ 与汇编均不注入 `/Z7`，链接不强制 `/DEBUG:FULL`。sccache 的 post 步骤报告命中与未缓存原因；缓存服务不可用时允许调用实际编译器继续，编译错误仍令任务失败。

缓存随正常构建恢复和保存，不额外触发六平台预热。手动选择`main`构建时可恢复并保存默认分支缓存；发布工作流中的各平台沿用相同缓存配置。命中情况和实际提速以CI统计与步骤耗时为准。

工具链/SDK 缓存键变化或缓存被清理后需要冷构建；命中缓存仍会执行必要的配置、生成、链接及发布检查。实际提速以 CI 的缓存命中统计和步骤耗时为准。

### CI 与版本发布

[桌面工作流](../.github/workflows/build.yml) 保留手动运行和`v*`标签推送入口，普通代码推送（包括修改`VERSION`和`CHANGELOG.md`）不自动构建。手动运行默认只上传保留7天的构建产物；勾选`publish`才发版。分享页面使用独立的手动工作流。

发版只需维护两个文件：

1. 修改根目录`VERSION`，填写一行完整SemVer（例如`0.2.0`或`0.2.0-beta.1`），不加`v`前缀。
2. 在`CHANGELOG.md`补齐对应版本章节和更新说明，提交并推送。
3. 在Actions中手动运行桌面工作流，选择`main`并勾选`publish`。无需手动创建tag。

流程先检查版本、日志及已有tag，六个平台全部构建打包成功且产物统一校验通过后，自动在本次构建提交上创建`v<VERSION>`，上传到草稿Release，全部文件确认完整后才公开。构建/产物/日志校验失败不创建新tag；上传失败保留草稿，可对同一提交重新运行发布。已有tag指向其它提交时拒绝发布，绝不移动或覆盖；已发布版本必须提升`VERSION`。手动仅构建可以选择其它分支；发布只允许`main`或匹配的版本tag。原有手动推送tag的发布方式继续有效，但tag必须与该提交的`VERSION`一致。

macOS CI 使用 `macos-26`（ARM64）和 `macos-26-intel`（x64）。构建机器的系统版本与最低运行版本分别设置；C++ 和 Rust 的 deployment target 仍为 macOS 14.4，不因 runner 升级而提高。

主程序版本唯一来源是根目录`VERSION`。CMake、关于页面、安装包、更新清单和发布工具使用同一完整SemVer；系统数字版本从主/次/补丁号派生，预发布后缀决定GitHub prerelease。`Cargo.toml`只管理Rust crate版本，插件则使用各自manifest，均不需要随主程序同步改号。`CHANGELOG.md`标题和正文继续手动维护。

本地构建、普通分支和不带Git元数据的源码包均读取同一个`VERSION`，不再从HEAD标签推断版本或缺省为`0.1.0-dev`。修改`VERSION`后现有构建目录会自动重新配置。`RELEASE_VERSION`、`-DECHO_RELEASE_VERSION`和标签只能校验一致性，不能覆盖文件；遇到早期缓存的覆盖值时用`cmake -U ECHO_RELEASE_VERSION -S . -B build/release`清除。打包仍检查实际构建版本，旧构建不能标成新版本。

本地 Rust 检查只覆盖项目自有 workspace 包，不整理 vendor；correctness / suspicious 类 Clippy 诊断返回失败，发布 CI 不调用该检查。离线 API 回归不包含本地接口样本。

### 当前版本更新说明

`CHANGELOG.md` 保留手动维护的版本标题和内容。发行构建只提取`VERSION`对应章节：优先使用完整版本（例如 `## 0.2.0-beta.1`），没有时沿用同一基础版本章节（`## 0.2.0`）；不会用“未发布”草稿或其它版本内容代替。缺少对应章节、内容为空或版本章节重复时阻止发布，不自动生成正文、标题或改写源码日志。

CI 在准备阶段生成 `build/release-notes/CHANGELOG.md`，六个平台和发布步骤使用同一份文件。安装包的内置日志及随包文件只含选中的当前版本章节，GitHub Release 正文也只取该章节内容。当前版本中的“新增 / 优化 / 修复”等三级标题保留，源码中的历史记录不变。

安装包工具要求使用 `--distribution` 配置并重新构建，避免把含完整源码日志的开发程序打包。本地发行构建自动生成同样的当前版本文件；也可先执行 `node tools/release/changelog.mjs prepare` 预览，命令只写入 `build/release-notes/`。可用 `ECHO_CHANGELOG_FILE` 指定已准备的说明输入；CMake 仍在自己的构建目录提取当前章节。普通开发构建继续读取源码日志。应用内在线更新弹窗读取 GitHub Release 的当前版本正文。

### 发布通知

Release 发布成功后，工作流可向 Telegram 和 QQ 群发送当前版本摘要及下载链接。在仓库 Actions secrets 中配置：Telegram 使用 `TELEGRAM_BOT_TOKEN`、`TELEGRAM_CHAT_ID`，可选 `TELEGRAM_TOPIC_ID`；QQ 官方机器人使用 `QQ_BOT_APP_ID`、`QQ_BOT_APP_SECRET`、`QQ_GROUP_OPENID`。某渠道全部未配置时跳过该渠道，部分配置缺失或发送失败会令对应通知任务失败。通知读取发布版本及已准备的当前版本 changelog，不自动重试发送。

### 应用内更新

应用从本仓库 GitHub Release 检查版本，使用完整 SemVer 比较并遵守预发布开关。每个目标的 `update-{platform}-{arch}.json` 与安装包一起发布；下载按设置使用 GitHub 加速，网络失败回源。下载写入临时文件，大小与 SHA-512 校验通过后才能安装。关闭更新窗口仍可从设置或任务中心恢复进度；取消和失败不会安装残缺文件。

Windows 使用 NSIS 更新，静默选项控制安装向导；`/S /D=安装目录` 自动保留该目录记录的安装范围，首次命令行安装可显式传 `/currentuser` 或 `/allusers`，`/D=` 必须是最后一个参数且不加引号。所有用户安装的升级和卸载按需请求管理员授权；AppImage 在应用退出后替换并重新启动，无法创建新进程时恢复原文件；DEB/RPM/Arch 包经系统授权交给相应包管理器。独立安装助手等待原进程正常退出，不强制终止播放与存储服务。系统拒绝授权或安装失败时保留原安装并提示重新检查更新。macOS 的临时签名发行版与 tar.gz 使用手动下载替换。

本机检查不代表 Windows、Linux、最低系统或全部架构已验收；发行验证应使用对应平台的真实安装、更新与卸载流程。

## 架构、安全与质量报告

`architecture.yml` 在 PR 上运行无 SDK 的依赖方向、设置键、Rust 元数据与违规注入回归；发布构建的标签/手动触发策略保持独立。CMake 源图检查保守合并平台分支，不代替实际配置和链接。

`protocol-security.yml` 在 PR/手动运行属性回归和两个 ASan fuzz 目标。本地复现：

```sh
CARGO_INCREMENTAL=0 cargo test --locked -p echo-api --test response_properties
CARGO_INCREMENTAL=0 CARGO_TARGET_DIR=target/fuzz cargo +nightly-2026-10-20 fuzz run protocol_decoders --sanitizer address -- -runs=10000
CARGO_INCREMENTAL=0 CARGO_TARGET_DIR=target/fuzz cargo +nightly-2026-10-20 fuzz run ffi_request_decode --sanitizer address -- -runs=10000
```

需先安装对应 nightly 与 cargo-fuzz 0.13.2。fuzz 只调用生产解码器，不随机解引用原生指针；FFI 指针所有权另由 FFI 测试验证。公开回归不包含本地私有报文。

`quality-reports.yml` 手动运行 Linux C++ ASan/UBSan 和 services/modules 覆盖率，以及 echo-api 的 LLVM 覆盖率。CMake 选项 `ECHO_ENABLE_SANITIZERS`、`ECHO_ENABLE_COVERAGE` 默认关闭；echo-api 公开回归排除本地 src/bin 调试探针后，以实测 20.82% 行覆盖率建立 20% 初始下限；services/modules 先采集报告，再以对应平台的实际基线设置门槛。只检查启动/排空协调器时可开启 `ECHO_BUILD_LIFECYCLE_SANITIZER_TEST`，无需重编整个依赖栈。

翻译目录为 `translations/echomusicnext_zh_CN.ts`，使用 `echomusicnext_lupdate` 更新，普通构建编译并嵌入 QM，启动按系统区域加载。当前只交付中文；增加其它语言须提供经过审核的目录。测试用英文目录只用于验证加载和释放。

磁盘审计默认只读：`python3.12 tools/verification/development-disk.py`。清理需明确指定允许的缓存路径和已保留证据目录，先检查 Git、符号链接、打开文件与活动进程。

分发材料额外包含锁定 Cargo 图的 CycloneDX 1.6 SBOM 和 vendor 来源/归档 SHA-256 清单。它包括开发、构建和平台条件依赖，Qt SPDX 单独附带；清单不表示全部依赖在当前平台加载，也不代替许可证人工审查。

Qt 许可材料随包位于 `licenses/deployment/Qt/`（具体安装根见对应平台布局），包含 Qt GPL/LGPL 原文、SPDX 中引用的标准许可证/例外文本、模块 SPDX 或源码版权通知、`NOTICE.txt` 和 `modules.json` 中的上游仓库及版本/提交链接。准备材料时可显式指定 SDK：`node tools/release/prepare.mjs --qt=/path/to/Qt/6.12.1/kit`；CI 使用已配置的 SDK。下载使用 SPDX 官方标准许可文本并核对标识，Qt 自定义许可文本保留在对应 SPDX 文档中。

Qt 许可收集包含 `qtwebsockets`。Qt 部署结束后检查实际库和原生插件的许可覆盖；模块缺材料、SDK SPDX 无效、所引用许可文本缺失或新 Qt 库没有已审计归属时停止打包，不以一个空目录视为齐全。应用源码继续通过对应 GitHub 发行标签提供，Qt 模块另列各自的上游位置；修改后的 QtQml 另附精确基础源码 URL、两项上游提交、本地补丁和 SDK 二进制哈希。原始 SPDX 描述基础 SDK，`runtimePatch` 补充实际 QtQml 修改。安装包不附加完整源码归档。这些指引与材料检查不替代对实际依赖及对应源码可获取性的维护。
