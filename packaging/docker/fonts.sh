#!/usr/bin/env bash
# Minimal images often have no fonts, which breaks Qt text measurement.
set -eu
source /etc/os-release
case $ID in
    ubuntu|debian) DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends fonts-dejavu-core ;;
    arch) pacman -Syu --needed --noconfirm ttf-dejavu ;;
    fedora) dnf -y --setopt=install_weak_deps=False install dejavu-sans-fonts ;;
esac
