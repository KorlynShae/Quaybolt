#!/usr/bin/env bash
# Executed in a new container, without build dependencies or host configuration.
set -euo pipefail
trap 'echo "Test failed at line $LINENO: $BASH_COMMAND" >&2' ERR
source /etc/os-release
echo "Testing $PRETTY_NAME"
pkg=$1
version=$2
if [[ $pkg == *.AppImage ]]; then
    cmd=("$pkg" --appimage-extract-and-run)
else
    case $ID in
        ubuntu|debian)
            export DEBIAN_FRONTEND=noninteractive
            if [[ -f /etc/dpkg/dpkg.cfg.d/excludes ]]; then sed -i "\|^path-exclude=/usr/share/doc/|d" /etc/dpkg/dpkg.cfg.d/excludes; fi
            [[ $(dpkg-deb -f "$pkg" Version) == "$version-1+$ID$VERSION_ID" ]]
            apt-get install -y --no-install-recommends "$pkg"
            remove=(apt-get purge -y quaybolt) ;;
        arch)
            sed -i "s@ usr/share/doc/\*@@" /etc/pacman.conf
            pacman -Syu --noconfirm
            pacman -U --noconfirm "$pkg"
            [[ $(pacman -Q quaybolt) == "quaybolt $version-1" ]]
            remove=(pacman -R --noconfirm quaybolt) ;;
        fedora)
            sed -i "/^tsflags=nodocs/d" /etc/dnf/dnf.conf
            dnf -y --setopt=install_weak_deps=False install "$pkg"
            [[ $(rpm -q --qf '%{VERSION}' quaybolt) == "$version" ]]
            remove=(dnf -y remove --no-autoremove quaybolt) ;;
        *) exit 2 ;;
    esac
    cmd=(/usr/bin/quaybolt)
    test -s /usr/share/applications/quaybolt.desktop
    test -s /usr/share/icons/hicolor/512x512/apps/quaybolt.png
    test -s /usr/share/doc/Quaybolt/README.en.md
    for doc in LICENSE HDiffPatch-LICENSE CHANGELOG.md; do
        test -s "/usr/share/doc/Quaybolt/$doc"
    done
    ldd /usr/bin/quaybolt >/tmp/libs
    if grep 'not found' /tmp/libs; then exit 1; fi
fi
export LANG=C.UTF-8 HOME=/tmp/guest QT_QPA_PLATFORM=offscreen QUAYBOLT_SMOKE_SKIP_VERIFY=1 QUAYBOLT_OFFLINE_BACKGROUNDS=1
mkdir -p "$HOME"
[[ $(timeout 30 "${cmd[@]}" --version) == "Quaybolt $version" ]]
timeout 65 "${cmd[@]}" --ui-smoke /shots
for page in 01-library 05-game-china 06-version 07-settings; do
    test -s "/shots/$page.png"
done
if [[ $pkg != *.AppImage ]]; then
    "${remove[@]}"
    for path in /usr/bin/quaybolt /usr/share/applications/quaybolt.desktop /usr/share/icons/hicolor/512x512/apps/quaybolt.png /usr/share/doc/Quaybolt/README.md; do
        test ! -e "$path"
    done
fi
echo "PASS $PRETTY_NAME $pkg"
