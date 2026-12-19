# 在 Linux 上构建 Quaybolt 安装包

在 x86_64 主机准备 Docker Engine、Buildx、Bash、curl、flock 和 GNU coreutils。支持 Rootless Docker。先用 `docker info` 确认当前用户可以访问引擎。以下命令在项目根目录运行。

| 命令 | 目标 |
| --- | --- |
| `./packaging/ubuntu.sh` | Ubuntu 24.04、26.04 的两个 DEB，可加参数指定其中一个版本 |
| `./packaging/debian.sh` | Debian 13 DEB |
| `./packaging/arch.sh` | Arch Linux 滚动版，使用 makepkg 生成 pkg.tar.zst |
| `./packaging/fedora.sh` | Fedora 44 RPM |
| `./packaging/appimage.sh` | 基于 Ubuntu 24.04 的 AppImage，分别在以上五个环境验证 |
| `./packaging/build.sh all` | 顺序构建全部目标并汇总 SHA256SUMS |

## 构建与复用

默认使用发行版的软件源。可通过 `MIRROR` 指定同时提供各发行版目录的镜像站域名。例如，以下命令复用本次测试所用的软件源和镜像缓存。

```bash
env MIRROR=mirrors.ustc.edu.cn JOBS=6 ./packaging/build.sh all
```

Docker 拉取基础镜像时使用引擎的网络设置。容器需要能访问软件源。构建镜像名以 `quaybolt-build:` 开头，安装测试镜像以 `quaybolt-test:` 开头。构建目录使用每个目标独立的 Docker 卷。Ubuntu 24.04 与 AppImage 共用编译缓存，脚本会串行访问该卷。切换工具链或回退源码时，可先删除相应的构建卷，再全新构建。

AppImage 使用 [Type 2 runtime](https://github.com/AppImage/type2-runtime)，首次构建下载并校验 SHA256。上游 continuous 文件会变化，校验不符时请核对上游发布摘要和版本，再更新 `run.sh` 中的摘要。已校验文件缓存于 `build/packages/runtime-x86_64`。

## 测试与产物

每个入口都会先运行 CTest。原生包在独立容器中通过包管理器安装，检查运行库、桌面入口、图标、文档与离屏界面，随后卸载并检查残留。测试时会允许精简镜像安装文档。AppImage 在容器内通过 `--appimage-extract-and-run` 启动，无需授权容器使用 FUSE。截图位于脚本最后输出的 `build/packages/` 子目录。

单个目标完成全部验证后才会覆盖 `dist/` 中的同名文件，并生成对应的 `.sha256`。失败时旧文件仍会保留。单独重建后用 `cd dist && sha256sum -c ./*.sha256` 复核。完整构建还会生成总清单。发布前请核对目录中是否有旧版本。

这些是未签名的本地测试包。项目代码采用 GPL-3.0-only，内置的 HDiffPatch 保留 MIT 许可。DEB 和 Arch 使用不可投递的示例邮箱。公开分发前应确认维护者、许可、第三方依赖及美术资源的授权。离屏测试不覆盖显卡驱动、桌面集成或游戏登录。
