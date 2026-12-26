"""Clone-local cleanup of merged Northlight PRs. No fetch, checkout or push."""
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import time

FIELDS = "%09".join("%(" + field + ")" for field in (
    "refname", "objectname", "upstream:remotename", "upstream:remoteref",
    "upstream", "worktreepath", "symref"))


def repository(remote):
    url = run("git", "remote", "get-url", remote)
    m = re.fullmatch(r"(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)"
                     r"([\w.-]+/[\w.-]+?)(?:\.git)?/?", url, re.ASCII | re.I)
    if not m:
        raise ValueError(f"{remote} must use a GitHub HTTPS or SSH URL.")
    return m[1]

def pytest_cache(filename, path):
    key = filename.split(".pytest_cache/", 1)[1]
    headers = {
        ".gitignore": b"# Created by pytest automatically.",
        "readme.md": b"# pytest cache directory",
        "cachedir.tag": b"Signature: 8a477f597d28d172789f06886806bc55",
    }
    if key in headers:
        with path.open("rb") as stream:
            return stream.read(80).startswith(headers[key])
    return key in {"v/cache/nodeids", "v/cache/lastfailed", "v/cache/stepwise"}


def fixture_output(rel, path):
    if re.fullmatch(r"fixture-cache/[0-9a-f]{32}\.lock", rel):
        # Match northlight_paths._cached_object's abandoned lock timeout.
        info = path.stat()
        return info.st_size == 0 and time.time() - info.st_mtime > 1800
    return bool(re.fullmatch(r"fixture-cache/(?:\.tmp-)?[0-9a-f]{32}/(?:o\.obj|o\.d|deps\.json)", rel))


def runner_output(rel, path):
    # Default run_tests.py layout, or a direct invocation via output_dir().
    run, sep, rest = rel.partition("/")
    if sep and re.fullmatch(r"[0-9]{8}-[0-9]{6}-[0-9a-f]{8}", run):
        rel = rest
    if rel.startswith("fixture-cache/"):
        return fixture_output(rel, path)
    if rel in {"results.json", "results.tsv", "junit.xml", "pytest.xml", "report.json"}:
        return True
    if re.fullmatch(r"logs/[a-z0-9_.-]+\.log", rel):
        return True
    if not re.match(r"(?:\.build/)?(?:test|verify|validate|benchmark)_[a-z0-9_]+/", rel):
        return False
    leaf = rel.rsplit("/", 1)[-1]
    return (leaf in {"validation.json", "result.json", "results.json", "results.tsv", "report.json",
                     "fixture-builds.jsonl", "timing.json", "timings.json", "cases.txt", "target.txt",
                     "proof.png", "junit.xml", "pytest.xml"}
            or leaf.endswith((".log", ".exe", ".dll", ".obj", ".pdb", ".lib", ".exp", ".bin",
                              ".spv", ".fgr", ".fgrs", ".frf", ".fgs", ".raw", ".ppm")))


def build_output(entry, root):
    # Never exempt tracked edits, staged files or ordinary untracked files.
    if not entry.startswith("!! "):
        return False
    filename = entry[3:].casefold()
    if ".pytest_cache" in filename.split("/")[:-1]:
        return pytest_cache(filename, root / entry[3:])
    if filename.endswith(".pyc"):
        return True
    # A cache directory is not a blanket exemption, even inside build output.
    if "__pycache__" in filename.split("/"):
        return False
    if entry.startswith("!! .zig-cache/"):
        rel = entry.removeprefix("!! .zig-cache/")
        return (rel == "h/timestamp"
                or bool(re.fullmatch(r"h/[0-9a-f]{32}\.txt|z/[0-9a-f]+", rel))
                or rel.endswith((".obj", ".obj.d", ".o", ".o.d", ".d", ".lib", ".a",
                                 ".exe", ".dll", ".pdb", ".bin", ".spv"))
                or bool(re.fullmatch(r"(?:o|tmp|c)/[0-9a-f]{16,64}/(?:builtin\.zig|build|test|dependencies\.zig)", rel)))
    if entry.startswith("!! .local/out/"):
        rel = entry.removeprefix("!! .local/out/").casefold()
    elif entry.startswith("!! out/"):
        rel = entry.removeprefix("!! out/").casefold()
    else:
        return False
    if rel.startswith("test-output/"):
        return runner_output(rel.removeprefix("test-output/"), root / entry[3:])
    if rel.startswith("fixture-cache/"):
        return fixture_output(rel, root / entry[3:])
    if rel == "test-durations.json":
        return True
    if rel.startswith("verification/"):
        return False
    leaf = rel.rsplit("/", 1)[-1]
    if leaf.endswith((".dll", ".exe", ".lib", ".exp", ".pdb", ".obj", ".o", ".a",
                      ".so", ".addon32", ".addon64", ".map", ".ilk", ".bin", ".spv",
                      ".cso", ".log", ".obj.d", ".o.d")):
        return True
    if leaf in {"northlight-client-builds.json", "northlight.vulkan.manifest.json",
                "vklayer_northlight.json", "cmakecache.txt", "cmake_install.cmake",
                "build.ninja", "rules.ninja", ".ninja_deps", ".ninja_log", "makefile"}:
        return True
    if "cmakefiles" in rel.split("/")[:-1]:
        return leaf.endswith((".cmake", ".make", ".marks", ".internal", ".rsp", ".ts",
                              ".yaml", ".txt", ".check_cache", ".verify_globs")) or leaf in {
            "cmakeccompilerid.c", "cmakecxxcompilerid.cpp", "makefile2"} or rel.endswith(
                ("/cmakefiles/showincludes/foo.h", "/cmakefiles/showincludes/main.c"))
    if rel.startswith("renderer-assets/"):
        return leaf.endswith(".h") or leaf in {"build_info.cpp", "d3d9.def", "renderer-assets.json"}
    if rel.startswith(("vklayer/generated/", "d3d11/sm5/")):
        return leaf.endswith((".h", ".hlsl", ".hlsli", ".frag", ".glsl", ".vert", ".comp", ".stamp"))
    if rel in {"d3d11/northlight-d3d11-x64.zip", "vklayer-package/northlight/debug.ini",
               "vklayer-package/northlight/miniz-license.txt"}:
        return True
    if rel.startswith("d3d11/"):
        return leaf.endswith((".h", ".inl"))
    return rel.startswith(("packages/", "vklayer-package/")) and (
        leaf.endswith(".zip") or leaf in {"packages.json", "release-manifest.json", "sha256sums.txt"})


def plain_checkout(root):
    # Bytecode may be anywhere. Reject junctions and nested repositories even
    # when Git hides their contents behind an ignored directory.
    pending = [root]
    local = root / ".local"
    while pending:
        folder = pending.pop()
        local_data = folder.is_relative_to(local) and not folder.is_relative_to(local / "out")
        with os.scandir(folder) as items:
            for item in items:
                info = item.stat(follow_symlinks=False)
                if (not (stat.S_ISDIR(info.st_mode) or stat.S_ISREG(info.st_mode))
                        or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
                        or (item.is_dir(follow_symlinks=False) and os.path.ismount(item.path))):
                    return False
                if item.name.casefold() == ".git":
                    if folder != root or not item.is_file(follow_symlinks=False):
                        return False
                    continue
                if item.is_dir(follow_symlinks=False):
                    pending.append(Path(item.path))
                elif (local_data and not item.name.casefold().endswith(".pyc")
                      and ".pytest_cache" not in folder.relative_to(local).parts):
                    return False
    return True


def run(*args, env=None):
    return subprocess.check_output(args, stdin=subprocess.DEVNULL, env=env,
                                   timeout=12, encoding="utf-8").rstrip("\r\n")


def in_use(path):
    """Best-effort process check in addition to Git's explicit worktree locks."""
    if sys.platform == "linux":
        for entry in Path("/proc").iterdir():
            if entry.name.isdecimal():
                try:
                    cwd = os.readlink(entry / "cwd")
                except (FileNotFoundError, ProcessLookupError, PermissionError):
                    continue
                if Path(cwd).is_relative_to(path):
                    return True
        return False
    try:
        import psutil
    except ImportError:
        return True
    return any(p.info["cwd"] and Path(p.info["cwd"]).is_relative_to(path)
               for p in psutil.process_iter(["cwd"]))


def removable(row):
    """Only an idle linked checkout of this exact PR head can be removed."""
    ref, oid, _, _, _, name, _ = row
    records = run("git", "worktree", "list", "--porcelain", "-z").split("\0\0")
    matches = [r.split("\0") for r in records if "branch " + ref in r.split("\0")]
    expected = ["worktree " + name, "HEAD " + oid, "branch " + ref]
    # Additional fields include locked and prunable. The first entry is primary.
    if matches != [expected] or expected == records[0].split("\0"):
        return False
    path = Path(name)
    if (not path.is_absolute() or path.resolve(strict=True) != path or os.path.ismount(path)
            or not (path / ".git").is_file()):
        return False
    primary = Path(records[0].split("\0")[0].removeprefix("worktree ")).resolve(strict=True)
    current = Path(run("git", "rev-parse", "--show-toplevel")).resolve(strict=True)
    if any(p.is_relative_to(path) for p in (primary, current, Path.cwd().resolve())) or in_use(path):
        return False
    common = Path(run("git", "rev-parse", "--git-common-dir")).resolve(strict=True)
    local = run("git", "rev-parse", "--local-env-vars").splitlines()
    env = {k: v for k, v in os.environ.items() if k not in local}

    def there(*args):
        return run("git", "--no-optional-locks", "-C", name, "-c", "core.fsmonitor=false",
                   "-c", "core.untrackedCache=false", *args, env=env)

    admin = Path(there("rev-parse", "--absolute-git-dir")).resolve(strict=True)
    if (admin.parent != common / "worktrees" or not (admin / "gitdir").is_file()
            or Path((admin / "gitdir").read_text(encoding="utf-8").strip()) != path / ".git"
            or Path(there("rev-parse", "--show-toplevel")) != path):
        return False
    pending = {"rebase-apply", "rebase-merge", "sequencer", "MERGE_HEAD", "CHERRY_PICK_HEAD",
               "REVERT_HEAD", "BISECT_START", "REBASE_HEAD", "locked", "index.lock", "HEAD.lock"}
    if any((admin / marker).exists() for marker in pending):
        return False
    # Git's ordinary clean check skips ignored files and may trust index flags.
    if any(item and not item.startswith("H ") for item in there("ls-files", "-v", "-z").split("\0")):
        return False
    if not plain_checkout(path):
        return False
    status = there("status", "--porcelain=v1", "-z", "--ignored", "--untracked-files=all",
                   "--ignore-submodules=none")
    if any(entry and not build_output(entry, path) for entry in status.split("\0")):
        return False
    return there("symbolic-ref", "-q", "HEAD") == ref and there("rev-parse", "HEAD") == oid


def merged_pr(settings, branch, oid, base):
    prs = json.loads(run(*settings["gh"], "pr", "list", "--repo", "github.com/" + settings["repo"],
                         "--head", branch, "--base", settings["base"], "--state", "merged", "--limit", "10",
                         "--json", "number,state,baseRefName,headRefName,headRefOid,isCrossRepository,mergeCommit",
                         env=dict(os.environ, GH_PROMPT_DISABLED="1", GH_NO_UPDATE_NOTIFIER="1")))
    for pr in prs:
        if (pr["isCrossRepository"] is not False or pr["state"] != "MERGED"
                or pr["baseRefName"] != settings["base"] or pr["headRefName"] != branch
                or pr["headRefOid"] != oid or not pr["mergeCommit"]):
            continue
        merge = pr["mergeCommit"]["oid"]
        if re.fullmatch(r"[0-9a-f]{40,64}", merge) and subprocess.call(
                ["git", "--no-replace-objects", "merge-base", "--is-ancestor", merge, base],
                stderr=subprocess.DEVNULL) == 0:
            return pr["number"]
    return None


def unchanged(row):
    # Querying both names also checks that the upstream is still gone.
    return run("git", "for-each-ref", "--format=" + FIELDS, row[0], row[4]) == "\t".join(row)


def clean(settings, dry_run=False):
    remote = settings["remote"]
    if repository(remote) != settings["repo"]:
        raise ValueError("The remote has changed. Check the cleanup configuration.")
    prefix = f"refs/remotes/{remote}/"
    base = prefix + settings["base"]
    rows = run("git", "for-each-ref", "--format=" + FIELDS, "refs/heads/", prefix)
    refs = {line.split("\t")[0]: line.split("\t") for line in rows.splitlines()}
    if base not in refs:
        return
    for row in refs.values():
        ref, oid, tracking, target, upstream, worktree, symref = row
        branch = ref.removeprefix("refs/heads/")
        if (not ref.startswith("refs/heads/") or branch in {"main", settings["base"]}
                or tracking != remote or target != ref or symref
                or upstream != prefix + branch or upstream in refs):
            continue
        if worktree and not removable(row):
            if dry_run:
                print(f"Keep {branch} (protected worktree).")
            continue
        number = merged_pr(settings, branch, oid, base)
        if not number or not unchanged(row) or (worktree and not removable(row)):
            if dry_run:
                print(f"Keep {branch} (merge unconfirmed or state changed).")
            continue
        if dry_run:
            print(f"Would remove {branch} (PR #{number})" + (f" and {worktree}" if worktree else ""))
            continue
        if worktree:
            # Git checks the checkout again. Never force worktree removal.
            subprocess.run(["git", "worktree", "remove", "--", worktree], check=True,
                           stdin=subprocess.DEVNULL)
            print(f"Removed worktree {worktree} (PR #{number}).", file=sys.stderr)
            row[5] = ""
            if not unchanged(row):
                continue
        # A squash commit has a different ID. Git still protects checked-out
        # branches, and the prepared transaction hook checks the locked tip.
        run("git", "branch", "-D", "--", branch,
            env=dict(os.environ, NORTHLIGHT_DELETE_REF=ref, NORTHLIGHT_DELETE_OID=oid))
        print(f"Removed local {branch} ({oid[:10]}, merged PR #{number}).", file=sys.stderr)


if __name__ == "__main__":
    try:
        clean(json.loads(Path(__file__).with_name("settings.json").read_text(encoding="utf-8")))
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        print(f"Local PR cleanup skipped: {error}", file=sys.stderr)
