#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
kind=$1
case "$kind" in
    ubuntu) case "$2" in 24.04|26.04) base=ubuntu:$2 ;; *) exit 2 ;; esac ;;
    debian) base=debian:13 ;;
    fedora) base=fedora:44 ;;
    arch) base=archlinux:base-devel ;;
    appimage) base=ubuntu:24.04 ;;
    *) exit 2 ;;
esac
[[ $(docker info --format '{{.Architecture}}') == x86_64 ]] || { echo "x86_64 Docker host required"; exit 1; }
docker buildx version >/dev/null
tag=${base/:/-}
mkdir -p dist build/packages
work=$(mktemp -d "$root/build/packages/$kind.XXXXXXXX")
mkdir -p "$work/out"
# Only pass release inputs to the compiler, never the repository or local builds.
mkdir "$work/src"
cp -rp VERSION CMakeLists.txt LICENSE CHANGELOG.md README.md README.en.md src assets i18n tests third_party packaging "$work/src/"
mkdir "$work/src/docs"
cp -rp docs/images "$work/src/docs/"
mounts=(-v "$work/src:/src:ro" -v "quaybolt-build-$tag:/build")
build_image() {
    local target=$1 image=$2 name=$3
    docker build --build-arg "BASE=$image" --build-arg "MIRROR=${MIRROR:-}" \
        --target "$target" -t "$name" packaging/docker
}
build_image builder "$base" "quaybolt-build:$tag"
# A native build and AppImage may share the same CMake build tree.
exec 9>"build/packages/$tag.lock"
flock 9
docker run --rm --network none "${mounts[@]}" -e JOBS="${JOBS:-6}" \
    "quaybolt-build:$tag" bash /src/packaging/compile.sh
if [[ $kind == appimage ]]; then
    runtime="$root/build/packages/runtime-x86_64"
    digest=617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46
    if [[ ! -f $runtime ]]; then
        curl -fsSL --retry 3 https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64 -o "$work/runtime"
        echo "$digest  $work/runtime" | sha256sum -c -
        mv "$work/runtime" "$runtime"
    fi
    echo "$digest  $runtime" | sha256sum -c -
    mounts+=(-v "$runtime:/runtime:ro")
fi
docker run --rm --network none "${mounts[@]}" -v "$work/out:/out" \
    "quaybolt-build:$tag" bash /src/packaging/package.sh "$kind"
flock -u 9
files=("$work"/out/*)
[[ ${#files[@]} == 1 && -s ${files[0]} ]]
file=${files[0]##*/}
targets=("$base")
if [[ $kind == arch ]]; then targets=(archlinux:base); fi
if [[ $kind == appimage ]]; then targets=(ubuntu:24.04 ubuntu:26.04 debian:13 archlinux:base fedora:44); fi
for image in "${targets[@]}"; do
    test_tag=${image/:/-}
    build_image tester "$image" "quaybolt-test:$test_tag"
    mkdir -p "$work/$test_tag"
    docker run --rm -v "$work/out:/packages:ro" -v "$work/$test_tag:/shots" \
        -v "$root/packaging/test.sh:/test.sh:ro" "quaybolt-test:$test_tag" bash /test.sh "/packages/$file" "$(<"$work/src/VERSION")"
done
mv "$work/out/$file" dist/
(cd dist && sha256sum "$file" > "$file.sha256")
echo "Verified dist/$file | Screenshots: $work"
