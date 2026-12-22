<p align="center">
  <img src="packaging/quaybolt.png" width="128" height="128" alt="栈跃 · Quaybolt">
</p>

<h1 align="center">栈跃 · Quaybolt</h1>

<p align="center">
  <strong>面向 Linux 的二游启动器</strong>
</p>

<p align="center">
  <strong>简体中文</strong> · <a href="README.en.md">English</a> · <a href="CHANGELOG.md">更新日志</a>
  <br>
  <a href="#安装">安装</a> &nbsp;·&nbsp; <a href="#快速上手">快速上手</a> &nbsp;·&nbsp; <a href="#更新与修复">更新与修复</a>
</p>

栈跃目前支持《原神》和《崩坏：星穹铁道》的国服与国际服。你可以直接下载游戏，或导入已有安装，按区服管理更新和语音包。

![星穹铁道游戏主页，右下角依次是预下载、管理游戏和开始游戏](docs/images/home.png)

> 栈跃是独立开发的非官方项目，与游戏开发商和发行商无隶属关系。游戏更新可能影响兼容性，请先了解游戏的使用条款。已知问题见[更新日志](CHANGELOG.md)。

## 安装

### 使用预编译包

从 [GitHub Releases](https://github.com/KorlynShae/Quaybolt/releases) 下载适合你系统的 **x86_64** 安装包，按下表安装。若只有源码，请跳到[从源码构建](#从源码构建)。

在安装包所在目录打开终端，只执行与你的系统对应的命令。以下文件名以 0.2.1 为例。

| 系统 | 安装命令 |
| --- | --- |
| Ubuntu 24.04 | `sudo apt install ./quaybolt_0.2.1_ubuntu24.04_amd64.deb` |
| Ubuntu 26.04 | `sudo apt install ./quaybolt_0.2.1_ubuntu26.04_amd64.deb` |
| Debian 13 | `sudo apt install ./quaybolt_0.2.1_debian13_amd64.deb` |
| Arch Linux | `sudo pacman -U ./quaybolt-0.2.1-1-x86_64.pkg.tar.zst` |
| Fedora 44 | `sudo dnf install ./quaybolt-0.2.1-1.fc44.x86_64.rpm` |

安装完成后，从应用菜单打开 **栈跃**，或在终端运行 `quaybolt`。如果使用 **AppImage**，直接运行以下命令。

```bash
chmod +x Quaybolt-0.2.1-x86_64.AppImage
./Quaybolt-0.2.1-x86_64.AppImage
```

如果系统缺少 FUSE，可运行 `./Quaybolt-0.2.1-x86_64.AppImage --appimage-extract-and-run`。使用安装包或 AppImage 均无需 Docker。

### 从源码构建

在 Linux 上准备以下依赖。安装开发库时，请选择发行版提供的开发包，通常带有 `-dev` 或 `-devel` 后缀。

| 用途 | 需要安装的工具或库 |
| --- | --- |
| 编译 | C 编译器、支持 C++20 的 C++ 编译器 |
| 构建 | CMake 3.20 或更高版本、GNU Make、pkg-config |
| 桌面界面 | Qt 6.4 或更高版本，包含 Core、Widgets、Network 模块 |
| 下载和解压 | libcurl、zlib、libzstd、libwebp |

运行图形界面需要与桌面环境匹配的 Qt 平台插件（Wayland 或 XCB）。安装兼容组件还会用到 `tar` 和 `unzip`。

解压源码后，在包含 `CMakeLists.txt` 的项目根目录打开终端，运行以下命令。

```bash
cmake -S . -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target quaybolt --parallel
./build/quaybolt
```

以后在同一目录运行 `./build/quaybolt` 即可。

## 快速上手

### 1. 安装兼容组件

栈跃通过 UMU 和 DW-Proton 运行游戏。首次打开栈跃时，点击右上角的 **启动器设置**。在左侧 **兼容组件** 下依次选择 **UMU** 和 **DW-Proton**，分别点击推荐版旁的 **安装**。两个组件都出现在各自的 **当前使用** 区域后，就可以返回游戏库。

![在设置侧栏选择 UMU，点击推荐版本右侧的安装按钮](docs/images/components.png)

如果电脑上已有这两个组件，可以点击 **添加组件 → 添加已有组件…**，分别选择 `umu-run` 可执行文件和包含 `proton` 的版本目录。

### 2. 选择游戏和区服

点击 **游戏库** 中的封面进入游戏主页。每张封面左下角列出两个区服的安装状态，蓝色标记上次选择的区服。

在主页顶栏确认区服。需要切换时，点击右下角的 **管理游戏**，在左上方选择国服或国际服。点击 **返回** 或按 Esc 回到主页。

![游戏库中的原神和星穹铁道封面及区服安装状态](docs/images/library.png)

### 3. 下载或导入游戏

![原神管理页中的安装路径和导入已有安装入口](docs/images/game.png)

- **首次下载**　在 **管理游戏** 中保留默认安装路径，或点击 **浏览…** 选择游戏专用的空目录。返回游戏页，点击 **下载**，核对语音包、下载量和所需空间后确认。
- **已有游戏**　点击 **导入已有安装**，选择直接包含游戏程序的文件夹。

<details>
<summary>如何确认游戏目录？</summary>

| 游戏 | 国服 | 国际服 |
| --- | --- | --- |
| 原神 | `YuanShen.exe` | `GenshinImpact.exe` |
| 崩坏：星穹铁道 | `StarRail.exe` | `StarRail.exe` |

</details>

栈跃默认跟随系统语言，支持简体中文、英语、日语和韩语。首次下载游戏会一并安装与界面语言对应的语音包。想换配音时，先在 **管理语音包** 中安装所需语言，再进入游戏切换。

> [!WARNING]
> 卸载游戏会把整个安装目录移至回收站，包括语音包、截图和其他个人文件。导入的游戏也会移走原目录，请提前备份需要保留的文件。

## 更新与修复

游戏主页右下角的按钮会随安装状态变化。

| 按钮 | 什么时候使用 |
| --- | --- |
| **下载** | 所选区服尚未安装，确认下载计划后开始安装。 |
| **更新** | 新版本正式发布后，点击一次即可同步游戏和已安装的语音包。复核完成前会一直显示 **更新中…**。 |
| **修复** | 校验发现文件缺失或损坏，确认计划后补齐文件。 |
| **开始游戏** | 当前区服已就绪。运行后可在同一位置点击 **停止**。 |

- **提前下载更新**　有适用的预下载资源时，在游戏主页点击 **管理游戏** 左侧的 **预下载**。下载期间仍可游玩，完成后按钮显示 **已完成**。新版本发布后，点击 **更新** 即可复用已下载的资源。
- **检查文件**　在 **管理游戏 → 安装与版本** 中点击 **校验文件**，选择 **校验游戏文件(推荐)**。发现缺失或损坏的文件后，点击 **修复**。
- **同时游玩**　两款游戏都就绪时，可以分别启动和停止。下载、更新、修复或校验一款游戏期间，也可以启动另一款。启动日志随当前游戏和区服切换。

### 下载限速与日志

点击顶栏的 **任务** 查看进度、暂停、继续或取消下载。默认不限速。开启 **总限速** 后输入数字，按回车应用。初始值为 10 MiB/s，支持小数。

![星穹铁道预下载示例，任务面板中开启了 10 MiB/s 总限速](docs/images/task.png)

点击顶栏的 **日志**，在 **任务日志** 中查看下载与校验记录，或在 **启动日志** 中排查当前游戏的运行问题。启动游戏时日志面板保持原来的展开或收起状态。

## 问题反馈

请在 [GitHub Issues](https://github.com/KorlynShae/Quaybolt/issues) 搜索已有问题。提交新问题时，请注明发行版、栈跃版本、安装方式和复现步骤。如果附上日志或截图，请先遮盖用户名、本地路径、账号和令牌等敏感信息。

## 关于开发

栈跃是一个**纯 Vibe Coding 项目**。开发者用自然语言描述需求，试用后提出修改意见。AI 根据这些反馈编写代码、修复问题并补充自动化测试。

## 开源许可

栈跃的项目代码采用 [GNU GPL 第 3 版](LICENSE)（`GPL-3.0-only`）。内置的 HDiffPatch 使用 MIT 许可证。第三方组件保留各自的许可，游戏及其商标归相应权利人所有。
