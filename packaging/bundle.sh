#!/usr/bin/env bash
set -euo pipefail
cd /stage
cp usr/share/applications/quaybolt.desktop .
cp usr/share/icons/hicolor/512x512/apps/quaybolt.png .
ln -s quaybolt.png .DirIcon
mkdir -p usr/lib usr/plugins
plugins=/usr/lib/x86_64-linux-gnu/qt6/plugins
for group in platforms platforminputcontexts imageformats tls wayland-* xcbglintegrations; do
    for sub in "$plugins"/$group; do
        if [[ -d $sub ]]; then cp -r "$sub" usr/plugins/; fi
    done
done
# Bundle transitive Qt and curl dependencies. Keep the host glibc and loader.
ldd usr/bin/quaybolt $(find usr/plugins -name '*.so') >/tmp/libs
if grep 'not found' /tmp/libs; then exit 1; fi
awk '$2=="=>" && $3 ~ /^\// {print $3}' /tmp/libs | sort -u | while read -r lib; do
    case ${lib##*/} in
        libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*|libresolv.so.*|libutil.so.*) continue ;;
    esac
    cp -L "$lib" usr/lib/
done
printf '[Paths]\nPrefix=..\nPlugins=plugins\n' >usr/bin/qt.conf
# Keep distribution copyright notices for the bundled shared libraries.
mkdir -p usr/share/doc/bundled
cp /src/packaging/AppImage-runtime-LICENSE usr/share/doc/bundled/
cp -r /usr/share/common-licenses usr/share/doc/bundled/
for file in usr/lib/* $(find usr/plugins -name '*.so'); do
    basename "$file"
done | sort -u >/tmp/library-names
awk -F/ 'NR==FNR {want[$0]; next} $NF in want {print FILENAME; nextfile}' /tmp/library-names /var/lib/dpkg/info/*.list |
while read -r list; do
    pkg=${list##*/}
    pkg=${pkg%.list}
    name=${pkg%%:*}
    notice=/usr/share/doc/$name/copyright
    if [[ -f $notice ]]; then cp -L "$notice" "usr/share/doc/bundled/$name.copyright"; fi
done
cat >usr/fonts.conf <<'FONT'
<fontconfig>
  <dir>/usr/share/fonts</dir>
  <dir>/usr/local/share/fonts</dir>
  <dir prefix="xdg">fonts</dir>
  <cachedir prefix="xdg">fontconfig</cachedir>
</fontconfig>
FONT
# Prefer the fontconfig matching the host's configuration syntax.
mkdir usr/font-fallback
mv usr/lib/libfontconfig.so.1 usr/font-fallback/
cat >AppRun <<'RUN'
#!/bin/sh
fallback="$APPDIR/usr/font-fallback"
for dir in /usr/lib /usr/lib64 /usr/lib/x86_64-linux-gnu; do
    if [ -r "$dir/libfontconfig.so.1" ]; then fallback=; break; fi
done
if [ ! -f /etc/fonts/fonts.conf ]; then export FONTCONFIG_FILE="$APPDIR/usr/fonts.conf"; fi
export QUAYBOLT_APPIMAGE_LD="${LD_LIBRARY_PATH:-}"
export LD_LIBRARY_PATH="$APPDIR/usr/lib${fallback:+:$fallback}${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

exec "$APPDIR/usr/bin/quaybolt" "$@"
RUN
chmod +x AppRun
out="/out/Quaybolt-$1-x86_64.AppImage"
mksquashfs . /tmp/filesystem -noappend -all-root -comp zstd -no-progress
cat /runtime /tmp/filesystem >"$out"
chmod 755 "$out"
