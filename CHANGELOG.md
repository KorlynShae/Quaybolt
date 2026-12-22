# 更新日志 · Changelog

[简体中文](#简体中文) · [English](#english)

## 简体中文

### 未发布

### 0.3.0（预发布，2026-12-22）

- 支持同时运行两款游戏，后台维护另一款游戏时也可以游玩。启动日志按游戏和区服切换，启动与停止不再覆盖下载进度。
- 预下载按钮移至游戏主页「管理游戏」左侧，下载完成后显示「已完成」。
- 修复预下载开放后反复提示更新的问题。点击更新即可同步本体和已安装的语音包，无需再次确认。
- 下载限速新增开关，默认关闭，开启后可直接输入数值。限速和实时速度统一使用 MiB/s。
- 游戏本体更新、下载和修复期间，主按钮会显示当前操作。
- Wine 前缀统一保存在栈跃数据目录，按游戏和区服隔离。首次启动时从旧前缀复制数据，保留原目录。切换 DW-Proton 版本时继续使用同一前缀。

### 0.2.1（预发布，2026-12-22）

- 修复更改游戏库目录后已有游戏仍显示未安装的问题。启动或保存设置时会重新检查标准目录，保留有效的手动安装路径。

### 0.2.0（预发布，2026-12-21）

- 游戏主页显示官方无文字背景，启动时检查更新，离线时使用本地缓存。
- 游戏管理和启动器设置分开显示。游戏主页左上角可返回游戏库，也可以按 Esc 逐级返回。
- 任务和日志可从顶栏展开，浮层不会挤压游戏页面。启动游戏时不再自动打开日志。
- 启动器设置中显示版本号，也可运行 `quaybolt --version` 查看。

### 0.1.0（预发布，2026-12-19）

首个测试版本，面向 x86_64 Linux 桌面。

#### 游戏与启动

- 在同一个游戏库管理《原神》和《崩坏：星穹铁道》。封面分别显示国服与国际服的安装状态，每款游戏记住上次选择的区服。
- 可安装推荐的 UMU 和 DW-Proton，也可使用已有组件。启动器自动为每款游戏的不同区服分配 Wine 前缀。
- 支持设置着色器缓存上限。安装 Gamescope 后可使用鼠标锁定。

#### 安装与维护

- 支持全新下载、导入已有安装、预下载和差分更新。补丁无法应用时，启动器会下载所需的文件分块。
- 支持在线校验、离线校验和文件修复。游戏页会根据本地状态显示下载、更新、修复或开始游戏。
- 首次安装按界面语言下载语音包，之后可单独安装、修复或删除语音包。
- 卸载时将整个游戏目录移至回收站，包括语音包、截图和其他文件。

#### 界面与发行包

- 界面支持简体中文、英语、日语和韩语，支持浅色、深色和跟随系统。任务日志与启动日志可在窗口底部切换。
- 提供 Ubuntu 24.04、Ubuntu 26.04、Debian 13、Arch Linux 和 Fedora 44 的本地打包脚本，以及通用 AppImage 构建脚本。

#### 已知限制

- 《原神》国际服曾在 DW-Proton 11.0-18 下以代码 5 退出。遇到此问题时可查看启动日志及 Proton 日志中的 HoYoProtect 加载信息。
- 容器测试验证了启动器界面和安装流程，尚未在每个发行版上完成游戏登录和跨版本更新验证。

## English

### Unreleased

### 0.3.0 (Pre-release, 2026-12-22)

- Run both games at once or play one during maintenance on the other. Launch logs follow each game and region independently of download progress.
- Moved Preload to the left of Manage game on the game page and added a Completed state.
- Fixed repeated update prompts during preload periods. One click now updates the game and installed voice packs together.
- Added a download cap toggle, off by default. Both the numeric limit and live speed use MiB/s.
- The primary button now shows when a game update, download or repair is in progress.
- Quaybolt now manages a persistent Wine prefix for each game and server in its own data directory. On first launch it copies an existing legacy prefix without removing the original. Switching DW-Proton versions keeps the same prefix.

### 0.2.1 (Pre-release, 2026-12-22)

- Fixed installed games appearing as missing after a library change. Quaybolt checks standard folders at startup and when saving settings, keeping valid custom paths.

### 0.2.0 (Pre-release, 2026-12-21)

- Game pages load official text-free backgrounds, check for new artwork at startup and reuse cached images offline.
- Game management and launcher settings have separate pages. Use the top-left Back button to return to the library or Esc to go back one level.
- Task and log panels open over the game page from the top bar. Starting a game no longer opens the log panel automatically.
- View the launcher version in settings or run `quaybolt --version`.

### 0.1.0 (Pre-release, 2026-12-19)

First test build for x86_64 Linux desktops.

#### Games and launching

- Manage Genshin Impact and Honkai: Star Rail in one library. Each card shows both China and Global installation states and remembers the last region selected.
- Install the recommended UMU and DW-Proton versions or use existing ones. Quaybolt assigns a separate Wine prefix to each game and region.
- Set a shader cache limit and optionally lock the cursor with Gamescope.

#### Installation and maintenance

- Download games, import existing installations, preload updates, and apply patches. If a patch cannot be applied, Quaybolt downloads the required file chunks.
- Verify files online or offline and repair damaged installations. The main button changes between Download, Update, Repair, and Play.
- New installations include the voice pack matching the interface language. Install, repair, or remove individual voice packs later.
- Uninstalling moves the entire game folder to the trash, including voice packs, screenshots, and personal files.

#### Interface and packages

- Choose Simplified Chinese, English, Japanese, or Korean. Use light mode, dark mode, or the system theme. Switch between task and launch logs at the bottom of the window.
- Build native packages for Ubuntu 24.04, Ubuntu 26.04, Debian 13, Arch Linux, and Fedora 44, or build an AppImage.

#### Known limitations

- Genshin Impact Global has exited with code 5 under DW-Proton 11.0-18. If this happens, check the launch log and look for HoYoProtect messages in the Proton log.
- Container tests cover the launcher interface and installation workflow. Game login and updates between game versions still need testing on each distribution.
