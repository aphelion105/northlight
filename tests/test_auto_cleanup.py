#!/usr/bin/env python3
# northlight-test:
"""Exercise opt-in cleanup with real Git events and offline GitHub replies."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.SCRIPTS))
import merged_pr_cleanup as cleanup


def check_outputs(root):
    def eligible(name):
        return cleanup.build_output("!! " + name, root)

    for name in ("out/x64-proxy/d3d9.dll", ".local/out/vklayer/generated/sky.h", ".zig-cache/h/timestamp",
                 ".zig-cache/o/1234/sky.obj", "tests/__pycache__/example.pyc", "example.pyc",
                 ".pytest_cache/v/cache/nodeids", "tests/.pytest_cache/v/cache/lastfailed",
                 ".local/out/test-durations.json", "out/test-output/20261226-112233-1234abcd/results.tsv",
                 ".local/out/test-output/test_frame/validation.json", "out/fixture-cache/" + "a"*32 + "/deps.json"):
        assert eligible(name), name
        assert not cleanup.build_output("?? " + name, root)
        assert not cleanup.build_output("M  " + name, root)
    for name in ("out/backup.bundle", "out/notes.md", "out/test-output/manual/results.json",
                 "out/verification/release/results.json", ".local/notes.dll", ".local/out/config.ini",
                 "tests/__pycache__/source.py", ".pytest_cache/notes.txt", "renderer/records/run/results.json",
                 "src/out/sky.obj", ".zig-cache/config.ini", "northlight.local.ini"):
        assert not eligible(name), name
    lock = "out/fixture-cache/" + "b"*32 + ".lock"
    (root / lock).parent.mkdir(parents=True)
    (root / lock).touch()
    assert not eligible(lock)
    past = time.time() - 3600
    os.utime(root / lock, (past, past))
    assert eligible(lock)


def exercise(root):
    repo = root / "developer's clone"
    repo.mkdir()
    env = dict(os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1",
               GIT_AUTHOR_NAME="Fixture", GIT_COMMITTER_NAME="Fixture",
               GIT_AUTHOR_EMAIL="test@example.org", GIT_COMMITTER_EMAIL="test@example.org")
    for key in cleanup.run("git", "rev-parse", "--local-env-vars").splitlines():
        env.pop(key, None)
    # No account, external GitHub CLI, network or credentials required.
    stub = root / ("gh.exe" if os.name == "nt" else "gh")
    stub.touch()
    stub.chmod(0o755)
    env["PATH"] = str(root) + os.pathsep + env["PATH"]

    def command(*args, cwd=repo, extra=None, fail=False):
        p = subprocess.run(args, cwd=cwd, env={**env, **(extra or {})}, text=True,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
        assert (p.returncode != 0) == fail, (args, p.stdout)
        return p.stdout.strip()

    def git(*args, **kw):
        return command("git", *args, **kw)

    def setup(*args, **kw):
        return command(sys.executable, "-B", str(fp.SCRIPTS / "setup_auto_cleanup.py"), *args, **kw)

    git("init", "-q", "--template=", "-b", "main")
    git("remote", "add", "origin", "git@github.com:example/northlight.git")
    git("remote", "add", "upstream", "https://github.com/other/northlight.git")
    git("config", "branch.main.remote", "origin")
    git("config", "branch.main.merge", "refs/heads/main")
    git("config", "remote.origin.prune", "false")
    git("config", "core.hooksPath", "githooks")
    previous = repo / "githooks" / "pre-commit"
    previous.parent.mkdir()
    previous.write_bytes(b"#!/bin/sh\necho original-hook\n")
    previous.chmod(0o755)
    (repo / ".gitignore").write_bytes(b"/out/\n/.local/\n.zig-cache/\n*.pyc\n.pytest_cache/\n*.ini\n")
    git("add", ".")
    git("commit", "-qm", "base")
    git("switch", "-qc", "feature/sample")
    (repo / "source").write_bytes(b"one\n")
    git("add", "source")
    git("commit", "-qm", "part one")
    (repo / "source").write_bytes(b"two\n")
    git("commit", "-qam", "part two")
    oid = git("rev-parse", "HEAD")
    git("switch", "-q", "main")
    git("merge", "--squash", "feature/sample")
    git("commit", "-qm", "squash")
    merge = git("rev-parse", "HEAD")
    base = "refs/remotes/origin/main"
    upstream = "refs/remotes/origin/feature/sample"
    git("update-ref", base, "main^")
    git("update-ref", upstream, oid)
    git("branch", "--set-upstream-to=origin/feature/sample", "feature/sample")
    assert "disabled" in setup("--status")
    assert "origin/main" in setup()
    assert "origin/main" in setup()
    assert git("config", "--get-all", "include.path").count("northlight-auto-cleanup/config") == 1
    assert git("config", "--get", "remote.origin.prune") == "true"
    assert "original-hook" in git("hook", "run", "pre-commit")
    folder = repo / ".git" / "northlight-auto-cleanup"
    settings = folder / "settings.json"
    options = json.loads(settings.read_text())
    assert options["repo"] == "example/northlight"
    answers = root / "replies.json"
    options["gh"] = [sys.executable, "-I", "-c",
                     "import sys; print(open(sys.argv[1]).read())", str(answers)]
    settings.write_text(json.dumps(options), encoding="utf-8")
    pr = dict(number=4, headRefName="feature/sample", headRefOid=oid, baseRefName="main",
              isCrossRepository=False, state="MERGED", mergeCommit={"oid": merge})
    answers.write_text(json.dumps([pr]))

    def retained():
        assert git("rev-parse", "refs/heads/feature/sample") == oid

    git("hook", "run", "post-merge", "--", "0")
    retained()
    git("update-ref", "-d", upstream)
    retained()  # Local origin/main has not received the squash yet.
    answers.write_text("invalid response")
    git("update-ref", base, merge)
    retained()
    answers.write_text(json.dumps([{**pr, **change} for change in (
        {"state": "CLOSED"}, {"isCrossRepository": True}, {"headRefOid": merge},
        {"headRefName": "other"}, {"baseRefName": "other"}, {"mergeCommit": None})]))
    git("hook", "run", "post-merge", "--", "0")
    retained()
    answers.write_text(json.dumps([pr]))
    assert "Would remove" in setup("--dry-run")
    retained()
    git("remote", "set-url", "origin", "https://github.com/other/project.git")
    git("hook", "run", "post-merge", "--", "0")
    retained()
    git("remote", "set-url", "origin", "https://github.com/example/northlight.git")
    git("branch", "-D", "feature/sample", fail=True, extra={
        "NORTHLIGHT_DELETE_REF": "refs/heads/feature/sample", "NORTHLIGHT_DELETE_OID": merge})
    retained()
    linked = root / "linked checkout"
    git("worktree", "add", "-q", str(linked), "feature/sample")
    git("hook", "run", "post-merge", "--", "0", cwd=linked)
    retained()
    git("worktree", "lock", str(linked))
    git("hook", "run", "post-merge", "--", "0")
    retained()
    git("worktree", "unlock", str(linked))
    for name in ("source", "new.txt", "private.ini", ".local/out/backup.bundle"):
        file = linked / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(b"local")
        git("hook", "run", "post-merge", "--", "0")
        retained()
        assert file.read_bytes() == b"local"
        if name == "source":
            git("restore", "source", cwd=linked)
        else:
            file.unlink()
    with subprocess.Popen([sys.executable, "-c", "import sys; sys.stdin.read()"],
                          stdin=subprocess.PIPE, cwd=linked) as child:
        try:
            git("hook", "run", "post-merge", "--", "0")
            retained()
        finally:
            child.communicate()
    for name in (".local/out/x64-proxy/d3d9.dll", ".pytest_cache/v/cache/nodeids",
                 "out/test-output/20261226-112233-1234abcd/results.json", ".zig-cache/h/timestamp"):
        file = linked / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text("generated")
    git("update-ref", upstream, oid)
    # Fetch from this disposable repository, never a network remote.
    git("fetch", "--prune", "--no-tags", ".", "+refs/heads/main:refs/remotes/origin/main",
        "+refs/heads/expired/*:refs/remotes/origin/feature/*")
    assert not linked.exists() and not git("branch", "--list", "feature/sample")
    assert git("branch", "--show-current") == "main"
    assert "disabled" in setup("--disable")
    assert "disabled" in setup("--disable")
    assert git("config", "--get", "core.hooksPath") == "githooks"
    assert git("config", "--get", "remote.origin.prune") == "false"
    assert "original-hook" in git("hook", "run", "pre-commit")
    git("config", "hook.northlight-merged-pr.command", "sh ignored/northlight-merged-pr.sh")
    assert "origin/main" in setup("--remote", "origin")
    assert git("config", "hook.northlight-merged-pr.enabled") == "false"
    setup("--disable")


with tempfile.TemporaryDirectory(dir=fp.output_dir()) as temp:
    check_outputs(Path(temp))
    exercise(Path(temp))
print("PASS: optional merged PR cleanup")
