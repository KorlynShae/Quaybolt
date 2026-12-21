#!/usr/bin/env bash
# Runs in a disposable builder, after CTest.
set -euo pipefail
cd /tmp
DESTDIR=/stage cmake --install /build --strip
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' /build/CMakeCache.txt)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
[[ $version == "$(< /src/VERSION)" ]]
dir=/src/packaging
maintainer='KorlynShae <326976793+KorlynShae@users.noreply.github.com>'
case "$1" in
ubuntu|debian)
    source /etc/os-release
    mkdir debian /stage/DEBIAN
    echo 'Source: quaybolt' >debian/control
    deps=$(dpkg-shlibdeps -O /stage/usr/bin/quaybolt)
    plugins=qt6-qpa-plugins
    if dpkg-query -W qt6-wayland >/dev/null 2>&1; then plugins+=", qt6-wayland"; fi
    cat >/stage/DEBIAN/control <<CONTROL
Package: quaybolt
Version: $version-1+$ID$VERSION_ID
Architecture: amd64
Section: games
Priority: optional
Maintainer: $maintainer
Depends: ${deps#shlibs:Depends=}, $plugins, ca-certificates, tar, unzip
Description: Linux game launcher for Genshin Impact and Honkai: Star Rail
 Manage installations, updates and voice packs on Linux.
CONTROL
    dpkg-deb --root-owner-group --build /stage "/out/quaybolt_${version}_$ID${VERSION_ID}_amd64.deb"
    ;;
arch)
    install -d -o builder /tmp/pkgb
    cd /tmp/pkgb
    sed "s/@VERSION@/$version/" "$dir/PKGBUILD" >PKGBUILD
    runuser -u builder -- env PACKAGER="$maintainer" makepkg --noconfirm
    cp *.pkg.tar.zst /out/
    ;;
fedora)
    sed "s/@VERSION@/$version/" "$dir/quaybolt.spec" >quaybolt.spec
    rpmbuild -bb --define "packager $maintainer" --define '_buildhost localhost' --define '_topdir /tmp/rpm' quaybolt.spec
    cp rpm/RPMS/x86_64/quaybolt-*.rpm /out/
    ;;
appimage) bash "$dir/bundle.sh" "$version" ;;
*) exit 2 ;;
esac
