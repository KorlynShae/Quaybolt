"""Exercise release automation without network access or changing the developer checkout."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ReleaseTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.repo = Path(folder.name)
        (self.repo / "build").mkdir()
        self.env = dict(os.environ, PATH=f"{self.repo}/build:{os.environ['PATH']}", GIT_CONFIG_GLOBAL="/dev/null")
        (self.repo / "packaging").mkdir()
        for name in ("release.sh", "packaging/release.py", "README.md", "README.en.md", ".gitignore"):
            shutil.copy(ROOT / name, self.repo / name)
        self.current = (ROOT / "VERSION").read_text().strip()
        (self.repo / "VERSION").write_text(self.current + "\n")
        parts = list(map(int, self.current.split(".")))
        self.minor = f"{parts[0]}.{parts[1]+1}.0"
        self.patch = f"{parts[0]}.{parts[1]}.{parts[2]+1}"
        self.major = f"{parts[0]+1}.0.0"
        (self.repo / "CHANGELOG.md").write_text("### 未发布\n\n- 中文\n\n## English\n\n### Unreleased\n\n- English\n")
        self.script("gh", '[[ $1 == api ]] || exit 99\necho "${REMOTE_VERSION:-}"')
        self.script("packaging/build.sh", """
[[ ! -v FAIL ]] || exit 1
v=$(<VERSION)
mkdir dist
cd dist
for f in quaybolt_${v}_{ubuntu24.04,ubuntu26.04,debian13}_amd64.deb quaybolt-$v-1.fc44.x86_64.rpm quaybolt-$v-1-x86_64.pkg.tar.zst Quaybolt-$v-x86_64.AppImage; do
    echo "$v" > "$f"
done
sha256sum * >SHA256SUMS
if [[ -v TAMPER ]]; then echo oops >> Quaybolt-$v-x86_64.AppImage; fi
""")
        self.git("init", "-q")
        self.git("config", "user.name", "Release Test")
        self.git("config", "user.email", "test@example.invalid")
        self.git("remote", "add", "origin", "https://github.com/example/test.git")
        self.git("add", ".")
        self.git("commit", "-qm", "fixture")

    def script(self, name, body):
        path = self.repo / name if "/" in name else self.repo / "build" / name
        path.write_text("#!/usr/bin/env bash\nset -e\n" + body)
        path.chmod(0o755)

    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.repo, env=self.env, text=True).strip()

    def release(self, *args, fail=False, **env):
        result = subprocess.run(["./release.sh", *args], cwd=self.repo, env={**self.env, **env},
                                text=True, capture_output=True, input="cancel\n")
        self.assertEqual(result.returncode != 0, fail, result.stderr)
        return result.stderr if fail else result.stdout

    def test_preview(self):
        for request, target in (("patch", self.patch), ("minor", self.minor), ("major", self.major),
                                (self.major, self.major)):
            self.assertIn(target, self.release(request, "--dry-run"))
        self.assertEqual(self.git("status", "--porcelain"), "")

    def test_guards(self):
        for version in ("0.0.0", self.current, "01.2.3", "1.2.3-rc"):
            self.release(version, fail=True)
        self.release("minor", fail=True, REMOTE_VERSION="v" + self.minor)
        self.release("patch", fail=True, REMOTE_VERSION="v" + self.major)
        self.git("tag", "v" + self.minor)
        self.release("minor", fail=True)
        (self.repo / "CHANGELOG.md").write_text("### 未发布\n- 中文\n### Unreleased\n")
        self.assertIn("工作区", self.release("major", fail=True))
        self.assertIn("Unreleased", self.release("major", "--dry-run", fail=True))

    def test_failed_build(self):
        head = self.git("rev-parse", "HEAD")
        self.release("minor", fail=True, FAIL="yes")
        self.assertIn("SHA256SUMS", self.release("minor", fail=True, TAMPER="yes"))
        self.assertEqual(self.git("rev-parse", "HEAD"), head)
        self.assertEqual(self.git("tag"), "")
        self.assertEqual(self.git("status", "--porcelain"), "")

    def test_publish_commands(self):
        self.release("patch", "--stable")
        # Record both external writes locally. All repository reads still use real Git.
        self.script("git", f'''if [[ $1 == push ]]; then
    echo "$@" >> build/commands
    exit 0
fi
exec "{shutil.which('git')}" "$@"''')
        self.script("gh", 'if [[ $1 == release ]]; then echo "$@" >> build/commands; fi')
        result = subprocess.run(["./release.sh", "--publish"], cwd=self.repo, env=self.env,
                                text=True, input="v" + self.patch + "\n", capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        push, create = (self.repo / "build/commands").read_text().splitlines()
        self.assertIn("push --atomic origin", push)
        self.assertIn("refs/tags/v" + self.patch, push)
        self.assertIn("release create v" + self.patch, create)
        self.assertIn("--verify-tag", create)
        self.assertNotIn("--prerelease", create)
        self.assertIn("SHA256SUMS", create)

    def test_local_release(self):
        self.release("minor")
        self.assertEqual(self.git("tag"), "v" + self.minor)
        self.assertEqual(self.git("status", "--porcelain"), "")
        for name in ("VERSION", "README.md", "README.en.md", "CHANGELOG.md"):
            self.assertIn(self.minor, (self.repo / name).read_text())
        self.assertIn("取消发布", self.release("--publish", fail=True))
        (self.repo / "dist" / ("v" + self.minor) / "NOTES.md").write_text("changed")
        self.assertIn("不匹配", self.release("--publish", fail=True))


if __name__ == "__main__":
    unittest.main()
