#!/usr/bin/env bash
# 生成 Linux x86_64 发布包：bin/quaybolt + 桌面入口 + 图标 + 文档。
# 运行依赖：Qt 6（Core/Widgets/Network）、libcurl、tar/unzip（组件安装用）。
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
version=$(<"$root/VERSION")
if (( $# > 1 )) || [[ ${1:-$version} != "$version" ]]; then
    echo "Version must match VERSION ($version)" >&2
    exit 2
fi
build="$root/build"
[[ $version =~ ^[0-9]+(\.[0-9]+){2}$ ]] || exit 2
mkdir -p "$build/release"
stage=$(mktemp -d "$build/release/$version.XXXXXXXX")

cmake -S "$root" -B "$build" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --parallel

DESTDIR="$stage" cmake --install "$build" --prefix /usr

out="$root/build/quaybolt-$version-linux-x86_64.tar.gz"
tar --owner=0 --group=0 --numeric-owner -czf "$out" -C "$stage" usr
echo "已生成 $out"
