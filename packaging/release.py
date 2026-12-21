"""Prepare a verified local release, then publish it only on explicit request."""
import argparse
import datetime
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

VERSION = r"(?:0|[1-9][0-9]*)[.](?:0|[1-9][0-9]*)[.](?:0|[1-9][0-9]*)"
FILES = ("VERSION", "README.md", "README.en.md", "CHANGELOG.md")
SECTIONS = ("未发布", "Unreleased")


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def git(*args):
    return output("git", *args)


def number(version):
    if not re.fullmatch(VERSION, version):
        raise ValueError(f"版本号格式错误 {version!r}，请使用 X.Y.Z")
    return tuple(map(int, version.split(".")))


def bump(current, request):
    parts = list(number(current))
    increments = ("major", "minor", "patch")
    if request in increments:
        index = increments.index(request)
        parts[index] += 1
        parts[index+1:] = [0] * (2-index)
        request = ".".join(map(str, parts))
    if number(request) <= number(current):
        raise ValueError(f"新版本必须高于 {current}")
    return request


def repository():
    origin = git("remote", "get-url", "origin")
    match = re.fullmatch(r"(?:git@github.com:|https://github.com/|ssh://git@github.com/)([\w.-]+/[\w.-]+?)(?:\.git)?/?", origin)
    if not match or git("remote", "get-url", "--push", "origin") != origin:
        raise ValueError("请确认 origin 指向同一个 GitHub 仓库")
    return match[1]


def remote_check(repo, target, publishing=False):
    tags = set(git("tag", "--list").splitlines())
    if publishing:
        tags.discard("v" + target)
    for endpoint, field in (("tags", "name"), ("releases", "tag_name")):
        names = output("gh", "api", "--paginate", f"repos/{repo}/{endpoint}?per_page=100",
                       "--jq", f".[].{field}")
        remote = set(names.splitlines())
        # A previous attempt may have pushed our exact tag before gh failed.
        if publishing and endpoint == "tags" and "v" + target in remote:
            ref = "refs/tags/v" + target
            if git("ls-remote", "--refs", "origin", ref) == git("rev-parse", ref) + "\t" + ref:
                remote.remove("v" + target)
        tags.update(remote)
    versions = [tag.removeprefix("v") for tag in tags if re.fullmatch("v?" + VERSION, tag)]
    if versions and number(target) <= max(map(number, versions)):
        raise ValueError(f"{target} 已存在或低于已有版本 {max(versions, key=number)}")


def prepare_files(root, current, target, stable):
    updates = {"VERSION": target + "\n"}
    for name in FILES[1:3]:
        text = (root / name).read_text()
        start = text.index("\n### ")
        end = text.index("\n### ", start + 1)
        examples = text[start:end]
        versions = re.findall(r"(?<![0-9.])" + VERSION + r"(?![0-9]|[.][0-9])", examples)
        if len(versions) < 6 or set(versions) != {current}:
            raise ValueError(f"{name} 安装示例与 VERSION 不一致")
        updates[name] = text[:start] + examples.replace(current, target) + text[end:]
    log = (root / "CHANGELOG.md").read_text()
    date = datetime.date.today().isoformat()
    notes = []
    for section in SECTIONS:
        heading = "### " + section
        match = re.search(r"^" + heading + r"\n(.*?)(?=^#{2,3} |\Z)", log, re.M | re.S)
        if not match or not re.search(r"^- \S", match[1], re.M):
            raise ValueError(f"请先在 CHANGELOG.md 的 {heading} 下填写更新条目（以 - 开头）")
        if re.search(r"^### " + re.escape(target) + r"(?![0-9.])", log, re.M):
            raise ValueError(f"更新日志已包含 {target}")
        notes.append(match[1].strip())
    titles = (f"{target}（{'' if stable else '预发布，'}{date}）",
              f"{target} ({'' if stable else 'Pre-release, '}{date})")
    for section, title in zip(SECTIONS, titles):
        log = log.replace("### " + section + "\n", f"### {section}\n\n### {title}\n", 1)
    updates["CHANGELOG.md"] = log
    for name, text in updates.items():
        (root / name).write_text(text)
    return "## 简体中文\n\n" + notes[0] + "\n\n## English\n\n" + notes[1] + "\n"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify(directory, version):
    names = [f"quaybolt_{version}_{system}_amd64.deb" for system in ("ubuntu24.04", "ubuntu26.04", "debian13")]
    names += [f"quaybolt-{version}-1.fc44.x86_64.rpm", f"quaybolt-{version}-1-x86_64.pkg.tar.zst",
              f"Quaybolt-{version}-x86_64.AppImage"]
    sums = directory / "SHA256SUMS"
    expected = set()
    for name in names:
        path = directory / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"缺少安装包 {name}")
        expected.add(f"{digest(path)}  {name}")
    lines = sums.read_text().splitlines()
    if len(lines) != len(names) or set(lines) != expected:
        raise ValueError("SHA256SUMS 校验失败或混入其他版本的文件")
    return [directory / name for name in names] + [sums]


def clean():
    if git("status", "--porcelain", "--untracked-files=normal"):
        raise ValueError("工作区有未提交的修改，请先提交或暂存到 stash")
    return git("symbolic-ref", "--short", "HEAD"), git("rev-parse", "HEAD")


def prepare(current, target, stable, dry_run):
    repo = repository()
    remote_check(repo, target)
    print(f"{repo}  {current} → {target}", flush=True)
    if dry_run:
        with tempfile.TemporaryDirectory() as temp:
            for name in FILES:
                shutil.copy(name, temp)
            print(prepare_files(Path(temp), current, target, stable))
        return
    before = clean()
    tag = "v" + target
    destination = Path("dist") / tag
    if destination.exists():
        raise ValueError(f"{destination} 已存在，请先核对文件")
    Path("build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="build") as temp:
        stage = Path(temp).resolve() / "src"
        git("worktree", "add", "--detach", str(stage), before[1])
        try:
            notes = prepare_files(stage, current, target, stable)
            runtime = Path("build/packages/runtime-x86_64")
            if runtime.is_file():
                (stage / runtime.parent).mkdir(parents=True)
                shutil.copy(runtime, stage / runtime)
            subprocess.run(["./packaging/build.sh", "all"], cwd=stage, check=True)
            artifacts = verify(stage / "dist", target)
            remote_check(repo, target)
            if clean() != before:
                raise ValueError("构建期间工作区或分支发生变化，停止发布")
            git("-C", str(stage), "commit", "-m", f"Release {tag}", "--", *FILES)
            commit = git("-C", str(stage), "rev-parse", "HEAD")
            destination.mkdir(parents=True)
            for artifact in artifacts:
                shutil.copy(artifact, destination)
            (destination / "NOTES.md").write_text(notes)
            verify(destination, target)
            kind = "stable" if stable else "prerelease"
            message = f"{tag} {kind}\n\n{digest(destination / 'SHA256SUMS')}\n{digest(destination / 'NOTES.md')}"
            git("merge", "--ff-only", commit)
            git("tag", "-a", tag, "-m", message)
        finally:
            git("worktree", "remove", "--force", str(stage))
    print(f"已创建本地 {tag}，产物在 {destination}。确认后执行 ./release.sh --publish")


def publish(current):
    branch, head = clean()
    repo = repository()
    tag = "v" + current
    if git("rev-parse", tag + "^{commit}") != head:
        raise ValueError("HEAD 与版本标签不一致")
    root = Path("dist") / tag
    artifacts = verify(root, current)
    notes = root / "NOTES.md"
    message = git("tag", "-l", tag, "--format=%(contents)").split()
    if message not in ([tag, mode, digest(root / "SHA256SUMS"), digest(notes)]
                       for mode in ("stable", "prerelease")):
        raise ValueError("标签与发布产物或说明不匹配")
    remote_check(repo, current, publishing=True)
    print(f"即将公开发布 {repo} {tag} ({message[1]})，并推送 {branch} 和标签")
    if input(f"输入 {tag} 确认：").strip() != tag:
        raise ValueError("取消发布")
    if clean() != (branch, head):
        raise ValueError("分支或工作区已改变")
    if digest(root / "SHA256SUMS") != message[2] or digest(notes) != message[3]:
        raise ValueError("确认期间发布文件已改变")
    verify(root, current)
    subprocess.run(["git", "push", "--atomic", "origin", f"HEAD:refs/heads/{branch}", f"refs/tags/{tag}"], check=True)
    flags = ["--prerelease"] if message[1] == "prerelease" else []
    subprocess.run(["gh", "release", "create", tag, "--repo", repo, "--verify-tag",
                    "--title", f"Quaybolt {tag}", "--notes-file", notes, *flags, *artifacts], check=True)


def main():
    parser = argparse.ArgumentParser(description="准备本地版本，默认标记为预发布")
    parser.add_argument("version", nargs="?", help="patch / minor / major / X.Y.Z")
    parser.add_argument("--dry-run", action="store_true", help="联网预检，不写入项目")
    parser.add_argument("--stable", action="store_true", help="准备正式版")
    parser.add_argument("--publish", action="store_true", help="确认并推送已准备的版本")
    args = parser.parse_args()
    current = Path("VERSION").read_text().strip()
    number(current)
    if args.publish:
        if args.version or args.dry_run or args.stable:
            parser.error("--publish 只能单独使用")
        publish(current)
    else:
        request = args.version or input(f"当前 {current}，请选择 patch / minor / major 或指定版本：").strip()
        prepare(current, bump(current, request), args.stable, args.dry_run)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, EOFError, subprocess.CalledProcessError) as exc:
        sys.exit(f"发布已停止：{exc}")
