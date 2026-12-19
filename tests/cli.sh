#!/usr/bin/env bash
# 使用本地桩进程，不启动真实游戏。
set -eu
cli=$1
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT
export QUAYBOLT_DATA_HOME="$tmp/data"
export XDG_CACHE_HOME="$tmp/cache dir"
unset __GL_SHADER_DISK_CACHE_PATH __GL_SHADER_DISK_CACHE_SIZE DXVK_SHADER_CACHE_PATH
unset MESA_SHADER_CACHE_DIR MESA_SHADER_CACHE_MAX_SIZE
game="$tmp/game"
mkdir "$game" "$tmp/proton" "$tmp/outside"
ln -s /bin/true "$tmp/proton/proton"
cp "$2" "$game/StarRail.exe"
cat > "$tmp/umu-run" <<'STUB'
#!/bin/sh
case "$MODE" in
    wrapper) sleep 6; exit 7 ;;
    slow) sleep 10 ;;
    abnormal) "$1" 1.5; exit 7 ;;
    normal)
        set -eu
        base="$XDG_CACHE_HOME/quaybolt/shaders/hsr/global"
        test "$__GL_SHADER_DISK_CACHE_PATH" = "$base/nvidia" && test -d "$base/nvidia" || exit 13
        test "$MESA_SHADER_CACHE_DIR" = "$base/mesa" && test -d "$base/mesa" || exit 14
        test "$DXVK_SHADER_CACHE_PATH" = "$base/dxvk" && test -d "$base/dxvk" || exit 15
        test "$__GL_SHADER_DISK_CACHE_SIZE" = 12884901888
        test "$MESA_SHADER_CACHE_MAX_SIZE" = 12G
        "$1" 2 ;;
    fallback)
        test -z "$__GL_SHADER_DISK_CACHE_SIZE$MESA_SHADER_CACHE_DIR$DXVK_SHADER_CACHE_PATH" || exit 16
        "$1" 1.5 ;;
esac
STUB
chmod +x "$tmp/umu-run"
launch_test_game() {
    "$cli" --game hsr --region global --dir "$game" --umu "$tmp/umu-run" --proton "$tmp/proton" "$@"
}
mkdir -p "$QUAYBOLT_DATA_HOME/quaybolt"
echo '{"shaderCacheGiB":12}' > "$QUAYBOLT_DATA_HOME/quaybolt/config.json"
launch_test_game --dry-run > "$tmp/preview"
grep -q 'MESA_SHADER_CACHE_MAX_SIZE=12G' "$tmp/preview"
test ! -e "$XDG_CACHE_HOME/quaybolt/shaders"
touch "$tmp/blocked"
MODE=fallback XDG_CACHE_HOME="$tmp/blocked" launch_test_game --log "$tmp/fallback.log" > "$tmp/fallback"
grep -q '着色器缓存目录不可用' "$tmp/fallback.log"
mkdir "$tmp/bin"
ln -s /bin/true "$tmp/bin/gamescope"
PATH="$tmp/bin:$PATH" launch_test_game --gamescope --dry-run > "$tmp/grab"
grep -Fq "gamescope -f --force-grab-cursor -- $tmp/umu-run $game/StarRail.exe" "$tmp/grab"
export MODE=normal
launch_test_game --log "$tmp/normal.log" >"$tmp/normal" &
pid=$!
for i in {1..80}; do
    if grep -q '已检测到游戏进程' "$tmp/normal.log" 2>/dev/null; then break; fi
    sleep 0.02
done
if "$cli" --clean-parts --dir "$game" --dry-run >"$tmp/lock" 2>&1; then exit 1; fi
grep -q '其他栈跃任务' "$tmp/lock"
wait "$pid"
grep -q '已运行' "$tmp/normal"
if MODE=abnormal launch_test_game >"$tmp/crash"; then exit 1; fi
grep -q '游戏异常退出' "$tmp/crash"
if MODE=wrapper launch_test_game >"$tmp/wrapper"; then exit 1; fi
if grep -q '已运行' "$tmp/wrapper"; then exit 1; fi
grep -q '退出码 7' "$tmp/wrapper"
if MODE=slow QUAYBOLT_STARTUP_TIMEOUT_MS=1000 launch_test_game >"$tmp/slow"; then exit 1; fi
grep -q '启动超时' "$tmp/slow"

printf '{"remoteName":"StarRail.exe","fileSize":%s,"md5":"%s"}\n' \
    "$(stat -c%s "$game/StarRail.exe")" "$(md5sum "$game/StarRail.exe" | cut -d' ' -f1)" > "$game/pkg_version"
if "$cli" --game genshin --region china --dir "$game" --verify > "$tmp/wrong"; then exit 1; fi
grep -q 'YuanShen.exe' "$tmp/wrong"
"$cli" --game hsr --region global --dir "$game" --verify > "$tmp/right"
grep -q '区服未确认' "$tmp/right"

part=".quaybolt-$(printf '%064d' 1).part"
touch "$game/$part" "$tmp/outside/$part" "$game/user.part"
ln -s "$tmp/outside" "$game/link"
"$cli" --clean-parts --dir "$game" --dry-run
test -f "$game/$part"
"$cli" --clean-parts --dir "$game"
test ! -e "$game/$part"
test -f "$game/user.part"
test -f "$tmp/outside/$part"
