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

这些是未签名的本地测试包。项目代码采用 GPL-3.0-only，内置的 HDiffPatch 保留 MIT 许可。DEB 和 Arch 使用维护者的 GitHub 隐私邮箱。公开分发前应确认维护者、许可、第三方依赖及美术资源的授权。离屏测试不覆盖显卡驱动、桌面集成或游戏登录。

## 版本与发布

仓库根目录的 `VERSION` 是唯一的版本号来源，格式为 `主版本.次版本.修订号`。修改后 CMake 会在下一次构建时重新读取。启动器设置左侧和 `quaybolt --version` 都会显示编译时版本。日常开发直接构建即可，无需修改版本或创建标签。

维护者在 `CHANGELOG.md` 的「未发布」和「Unreleased」下分别用 `- ` 添加中文和英文条目。发版前确认目标分支，提交代码和日志。另需 Git、Python 3.9+ 和已登录的 GitHub CLI，`origin` 应指向目标 GitHub 仓库。脚本会核对本地标签、远端标签及 GitHub Releases，包含预发布和当前账号可见的草稿。联网检查失败时停止。

| 在项目根目录运行 | 作用 |
| --- | --- |
| `./release.sh minor --dry-run` | 预览版本和中英文发布说明，允许有未提交修改，不执行构建 |
| `./release.sh patch` | 准备修复版，递增修订号 |
| `./release.sh minor` | 准备功能版，递增次版本号并清零修订号 |
| `./release.sh major --stable` | 准备新的正式主版本，其余两位清零 |
| `./release.sh 0.5.0` | 指定更高的版本号 |
| `./release.sh --publish` | 再次核验本地版本，输入完整标签确认后推送当前分支和标签，创建 GitHub Release |

选择一种准备命令即可。省略版本参数时会交互询问。默认生成预发布版，在准备阶段加 `--stable` 可选正式版。两种模式共用版本序列，已经发布的编号不能复用。脚本不会自动切换或合并到 main。

准备阶段使用临时 Git 工作树更新 VERSION、两份 README 的安装示例和中英文更新日志，然后执行全量打包。构建或测试失败时原分支和标签保持不变。全部成功后当前分支会增加一个版本提交和本地注解标签。六个包、SHA256SUMS 和双语 NOTES.md 保存在 `dist/vX.Y.Z/`，校验清单与发布说明的摘要记录在标签里。发布时只上传校验过的六个包和总清单。

如果推送成功但创建 Release 失败，可以在远程标签仍与本地完全一致且没有同版本 Release 的情况下再次运行 `./release.sh --publish`。如果已经生成草稿，请先在 GitHub 查看已上传的附件。不要重新递增版本。

运行 `python3 tests/release.py -v` 可在临时仓库中离线验证发布流程。该测试使用模拟的 GitHub CLI 和打包产物。
