#!/usr/bin/env bash
# Build all targets, or select one family (e.g. ubuntu 24.04).
set -euo pipefail
cd "$(dirname "$0")/.."
case ${1:-all} in
    all)
        for target in ubuntu debian arch fedora appimage; do
            "./packaging/$target.sh"
        done
        version=$(<VERSION)
        cd dist
        sums=(quaybolt_"${version}"_*.deb.sha256 quaybolt-"$version"-*.{rpm,pkg.tar.zst}.sha256 Quaybolt-"$version"-*.AppImage.sha256)
        sha256sum -c "${sums[@]}"
        cat "${sums[@]}" > SHA256SUMS
        ;;
    ubuntu|debian|arch|fedora|appimage)
        target=$1
        shift
        exec "./packaging/$target.sh" "$@"
        ;;
    *) echo 'Usage: build.sh [all|ubuntu [24.04|26.04]|debian|arch|fedora|appimage]' >&2; exit 2 ;;
esac
