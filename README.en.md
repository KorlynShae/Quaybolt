<p align="center">
  <img src="packaging/quaybolt.png" width="128" height="128" alt="Quaybolt">
</p>

<h1 align="center">Quaybolt</h1>

<p align="center">
  <strong>An anime game launcher for Linux</strong>
</p>

<p align="center">
  <a href="README.md">简体中文</a> · <strong>English</strong> · <a href="CHANGELOG.md#english">Changelog</a>
  <br>
  <a href="#installation">Install</a> &nbsp;·&nbsp; <a href="#quick-start">Quick&nbsp;start</a> &nbsp;·&nbsp; <a href="#updates-and-repairs">Updates</a>
</p>

Quaybolt supports Genshin Impact and Honkai: Star Rail in both China and Global regions. Download a game or import an existing installation, then manage updates and voice packs separately for each region.

![Honkai: Star Rail game page with Preload, Manage game and Play at the bottom right](docs/images/en/home.png)

> Quaybolt is an independent, unofficial project with no affiliation to the game developers or publishers. Game updates may affect compatibility. Review the games’ terms of use and check the [changelog](CHANGELOG.md#english) for known issues.

## Installation

### Use a prebuilt package

Download the **x86_64** package for your distribution from [GitHub Releases](https://github.com/KorlynShae/Quaybolt/releases) and follow the instructions below. If you have the source code, skip to [Build from source](#build-from-source).

Open a terminal in the folder containing the package and run only the command for your system. These examples use version 0.3.0.

| Distribution | Install command |
| --- | --- |
| Ubuntu 24.04 | `sudo apt install ./quaybolt_0.3.0_ubuntu24.04_amd64.deb` |
| Ubuntu 26.04 | `sudo apt install ./quaybolt_0.3.0_ubuntu26.04_amd64.deb` |
| Debian 13 | `sudo apt install ./quaybolt_0.3.0_debian13_amd64.deb` |
| Arch Linux | `sudo pacman -U ./quaybolt-0.3.0-1-x86_64.pkg.tar.zst` |
| Fedora 44 | `sudo dnf install ./quaybolt-0.3.0-1.fc44.x86_64.rpm` |

After installation, open **Quaybolt** from the application menu or run `quaybolt` in a terminal. For the **AppImage**, run the following commands instead.

```bash
chmod +x Quaybolt-0.3.0-x86_64.AppImage
./Quaybolt-0.3.0-x86_64.AppImage
```

If FUSE is unavailable, run `./Quaybolt-0.3.0-x86_64.AppImage --appimage-extract-and-run`. Neither the native packages nor the AppImage require Docker.

### Build from source

Install the following dependencies on Linux. For libraries, choose your distribution’s development packages, often named with a `-dev` or `-devel` suffix.

| Purpose | Requirements |
| --- | --- |
| Compilation | A C compiler and a C++ compiler with C++20 support |
| Build tools | CMake 3.20 or later, GNU Make, pkg-config |
| Desktop interface | Qt 6.4 or later with Core, Widgets, and Network |
| Downloads and decompression | libcurl, zlib, libzstd, libwebp |

You also need the Qt platform plugin for your desktop session (Wayland or XCB). Quaybolt uses `tar` and `unzip` to install compatibility components.

Extract the source archive, then run these commands from the folder containing `CMakeLists.txt`.

```bash
cmake -S . -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target quaybolt --parallel
./build/quaybolt
```

To start Quaybolt again, run `./build/quaybolt` from the same folder.

## Quick start

### 1. Install compatibility components

Quaybolt uses UMU and DW-Proton to run games. Open **Launcher settings** in the upper-right corner. Under **Compatibility**, select **UMU** and then **DW-Proton**. For each component, click **Install** next to the recommended version. Once both components have a **Current version**, return to the library.

![UMU settings with the Install button beside the recommended version](docs/images/en/components.png)

If you already have these components, choose **Add component → Add existing…**. For UMU, select the `umu-run` executable. For DW-Proton, select the version folder containing `proton`.

### 2. Choose a game and region

Click **Library** at the top. Each cover shows the installation status for China and Global in the lower-left corner. Blue highlights the last region you selected. Click the game card to see the selected region in the top bar. Change it in **Manage game** at the bottom right. Click **Back** or press Esc to return.

![Game library showing the installation status for each region on both covers](docs/images/en/library.png)

### 3. Download or import a game

![Genshin Impact settings showing the install folder and Import game button](docs/images/en/game.png)

- **New installation** — In **Manage game**, keep the default folder or click **Browse…** to choose an empty folder for the game. Return to the game page and click **Download**, then review the voice pack, download size, and disk space before confirming.
- **Existing installation** — Click **Import game** and select the folder that directly contains the game executable.

<details>
<summary>Which executable should I look for?</summary>

| Game | China | Global |
| --- | --- | --- |
| Genshin Impact | `YuanShen.exe` | `GenshinImpact.exe` |
| Honkai: Star Rail | `StarRail.exe` | `StarRail.exe` |

</details>

Quaybolt follows your system language by default and supports Simplified Chinese, English, Japanese, and Korean. A new game download includes the voice pack matching the launcher language. To change the voice language, install the pack under **Manage voices**, then select it in the game.

> [!WARNING]
> Uninstalling a game moves its entire installation folder to the trash, including voice packs, screenshots, and personal files. For imported games, this includes the original folder. Back up anything you want to keep first.

## Updates and repairs

The button at the bottom right of the game page changes with the installation status.

| Button | When to use it |
| --- | --- |
| **Download** | The selected region has no installation. Review and confirm the download plan. |
| **Update** | Once a new version is live, click once to update the game and all installed voice packs. The button shows **Updating…** until verification finishes. |
| **Repair** | Verification found missing or damaged files. Confirm the plan to restore them. |
| **Play** | The selected region is ready. Once the game starts, click **Stop** in the same place to close it. |

- **Download updates early** — When available, click **Preload** to the left of **Manage game** on the game page. You can keep playing during the download. The button changes to **Completed** when it finishes. After release, click **Update** to reuse the downloaded files.
- **Check game files** — Under **Manage game → Installation and version**, choose **Verify files → Verify game files (recommended)**. If Quaybolt finds missing or damaged files, click **Repair**.
- **Play both games** — Start and stop each ready game independently. You can also play one while downloading, updating, repairing or verifying the other. Launch logs follow the selected game and region.

### Download speed and logs

Open **Task** in the top bar to check progress, pause, resume or cancel a download. Downloads are unlimited by default. Turn on **Speed limit**, enter a number and press Enter. The initial limit is 10 MiB/s. You can use decimals.

![Example preload with a 10 MiB/s speed limit in the task panel](docs/images/en/task.png)

Open **Logs** to view download and verification details in **Task log**, or check **Launch log** for the selected game and region. Starting a game leaves the panel open or closed as you set it.

## Reporting issues

Search [GitHub Issues](https://github.com/KorlynShae/Quaybolt/issues) before opening a new report. Include your Linux distribution, Quaybolt version, installation method, and steps to reproduce the problem. Remove usernames, local paths, account details, and tokens from logs and screenshots before posting.

## How Quaybolt is built

Quaybolt is built entirely through **vibe coding**. The developer describes what the launcher should do and tries each change. AI writes the code and automated tests, then fixes issues based on that feedback.

## License

Quaybolt’s source code is licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`). The bundled HDiffPatch code uses the MIT license. Third-party components retain their own licenses. The games and trademarks belong to their respective owners.
