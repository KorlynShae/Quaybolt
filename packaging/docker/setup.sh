#!/usr/bin/env bash
set -euo pipefail
source /etc/os-release
case "$ID" in
ubuntu|debian)
    if [[ $1 == sources ]]; then
        if [[ -n ${MIRROR:-} ]]; then
            sed -i -E "s@(https?://)(archive.ubuntu.com|security.ubuntu.com|deb.debian.org)/@http://$MIRROR/@g" /etc/apt/sources.list.d/*.sources
        fi
        echo 'Acquire::Retries "3";' >/etc/apt/apt.conf.d/80retry
        exit
    fi
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -o APT::Update::Error-Mode=any
    packages=(ca-certificates)
    if [[ $1 == build ]]; then
        packages+=(build-essential cmake pkg-config qt6-base-dev libcurl4-openssl-dev
            zlib1g-dev libzstd-dev libwebp-dev unzip dbus-daemon squashfs-tools curl qt6-wayland)
    fi
    apt-get install -y --no-install-recommends "${packages[@]}"
    ;;
fedora)
    if [[ $1 == sources ]]; then
        if [[ -n ${MIRROR:-} ]]; then
            sed -i -e 's/^metalink=/#metalink=/' -e "s@^#baseurl=http://download.example/pub/fedora/linux/@baseurl=https://$MIRROR/fedora/@" /etc/yum.repos.d/fedora{,-updates}.repo
        fi
        exit
    fi
    if [[ $1 == build ]]; then
        dnf -y --setopt=install_weak_deps=False install gcc-c++ cmake make pkgconf-pkg-config qt6-qtbase-devel libcurl-devel zlib-devel libzstd-devel libwebp-devel rpm-build tar unzip dbus-daemon
    fi
    ;;
arch)
    if [[ $1 == sources ]]; then
        if [[ -n ${MIRROR:-} ]]; then
            printf 'Server = https://%s/archlinux/$repo/os/$arch\n' "$MIRROR" >/etc/pacman.d/mirrorlist
        fi
        exit
    fi
    if [[ $1 == build ]]; then
        pacman -Syu --needed --noconfirm base-devel cmake qt6-base curl zlib zstd libwebp tar unzip
        useradd -m builder
    fi
    ;;
*) exit 2 ;;
esac
