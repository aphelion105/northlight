#!/usr/bin/env python3
"""Opt in to local cleanup of merged GitHub PRs in this clone."""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

import merged_pr_cleanup as cleanup


NAME = "northlight-auto-cleanup"
INCLUDE = NAME + "/config"
EVENTS = ("reference-transaction", "post-checkout", "post-merge")


def git(*args):
    return cleanup.run("git", *args)


def values(*args):
    result = subprocess.run(["git", "config", *args], capture_output=True, encoding="utf-8")
    if result.returncode not in (0, 1):
        raise ValueError(result.stderr.strip())
    return result.stdout.splitlines()


def select_remote(remote, base):
    remotes = git("remote").splitlines()
    if remote is None:
        tracking = values("--get", f"branch.{base}.remote")
        if tracking and tracking[0] in remotes:
            remote = tracking[0]
        elif len(remotes) == 1:
            remote = remotes[0]
    if not remote or remote not in remotes or not re.fullmatch(r"[a-zA-Z0-9_][a-zA-Z0-9_.-]*", remote):
        raise ValueError("Choose a GitHub remote with --remote NAME.")
    if values("--get-all", f"remote.{remote}.fetch") != [f"+refs/heads/*:refs/remotes/{remote}/*"]:
        raise ValueError("Cleanup needs the standard branch fetch refspec to prune safely.")
    return remote


def settings(remote, base):
    git("check-ref-format", "--branch", base)
    remote = select_remote(remote, base)
    gh = shutil.which("gh")
    if not gh:
        raise ValueError("Install GitHub CLI (gh) and sign in with gh auth login.")
    return dict(remote=remote, base=base, repo=cleanup.repository(remote),
                gh=[str(Path(gh).absolute())])


def launcher(options):
    # Keep ordinary Git writes fast. Never start a second cleanup on local deletions.
    prefix = shlex.quote("refs/remotes/" + options["remote"] + "/")
    base = shlex.quote(options["base"])
    python = shlex.quote(Path(sys.executable).as_posix())
    return f'''#!/bin/sh
case "$1" in
    prepared)
        if test -n "$NORTHLIGHT_DELETE_REF"; then
            actual=$(git rev-parse --verify "$NORTHLIGHT_DELETE_REF") || exit 1
            test "$actual" = "$NORTHLIGHT_DELETE_OID" || exit 1
        fi
        exit 0 ;;
    committed)
        changed=
        while read -r old new ref; do
            case "$ref" in
                {prefix}{base}) changed=yes ;;
                {prefix}*) case "$new" in *[!0]*) ;; *) changed=yes ;; esac ;;
            esac
        done
        test -n "$changed" || exit 0 ;;
    0|1) ;;
    *) test "$3" = 1 || exit 0 ;;
esac
{python} -I "$(dirname "$0")/merged_pr_cleanup.py" || :
'''


def config_hooks():
    # Probe the installed Git, including distributions that backport features.
    help_text = subprocess.run(["git", "hook", "-h"], capture_output=True, env=dict(os.environ, LC_ALL="C"))
    return b"git hook list" in help_text.stdout + help_text.stderr


def traditional_hooks(folder, common):
    # Older Git has one hook directory. Delegate existing hooks to their original
    # location, keeping relative paths relative to each linked checkout.
    configured = values("--path", "--get", "core.hooksPath")
    original = Path(configured[0]) if configured else common / "hooks"
    if (original / "reference-transaction").exists():
        raise ValueError("An existing reference-transaction hook needs Git with config-based hooks.")
    hooks = folder / "hooks"
    hooks.mkdir()
    names = set(EVENTS)
    if original.is_dir():
        names.update(p.name for p in original.iterdir()
                     if p.is_file() and re.fullmatch("[a-z][a-z-]+", p.name))
    for name in sorted(names):
        cmd = shlex.quote((original / name).as_posix())
        script = "#!/bin/sh\n"
        if name != "reference-transaction":
            script += f'if test -x {cmd}; then {cmd} "$@" || exit $?; fi\n'
        if name in EVENTS:
            script += 'exec sh "$(dirname "$0")/../dispatch.sh" "$@"\n'
        path = hooks / name
        path.write_bytes(script.encode())
        path.chmod(0o755)


def install(common, options):
    if sys.platform == "win32":
        if subprocess.call([sys.executable, "-I", "-c", "import psutil"], stderr=subprocess.DEVNULL):
            raise ValueError("Install psutil in this Python environment for Windows process checks.")
    elif sys.platform != "linux" or not Path("/proc/self/cwd").exists():
        raise ValueError("Use Windows or Linux with /proc available.")
    folder = common / NAME
    if folder.resolve() != folder or (folder.exists() and not (folder / "settings.json").is_file()):
        raise ValueError(f"Unrecognized installation directory: {folder}")
    # Publish a private snapshot. Switching to an old or untrusted branch must
    # never change the cleanup code Git runs. The include is enabled last.
    with tempfile.TemporaryDirectory(dir=common) as tmp:
        stage = Path(tmp)
        (stage / "settings.json").write_text(json.dumps(options), encoding="utf-8")
        (stage / "merged_pr_cleanup.py").write_bytes(Path(cleanup.__file__).read_bytes())
        (stage / "dispatch.sh").write_bytes(launcher(options).encode())

        def add(key, value):
            git("config", "--file", str(stage / "config"), "--add", key, value)

        native = config_hooks()
        if native:
            add(f"hook.{NAME}.command", "sh " + shlex.quote((folder / "dispatch.sh").as_posix()))
            for event in EVENTS:
                add(f"hook.{NAME}.event", event)
        else:
            traditional_hooks(stage, common)
            add("core.hooksPath", (folder / "hooks").as_posix())
        add(f"remote.{options['remote']}.prune", "true")
        folder.mkdir(exist_ok=True)
        for source in stage.rglob("*"):
            target = folder / source.relative_to(stage)
            if source.is_dir():
                target.mkdir(exist_ok=True)
                if target.resolve() != target:
                    raise ValueError(f"Unexpected installation path: {target}")
            else:
                os.replace(source, target)
    git("config", "--local", "--add", "include.path", INCLUDE)
    try:
        if values("--bool", "--get", f"remote.{options['remote']}.prune") != ["true"]:
            raise ValueError("A later Git setting overrides remote pruning.")
        if not native:
            if Path(git("rev-parse", "--git-path", "hooks")).resolve() != folder / "hooks":
                raise ValueError("A later Git setting overrides the cleanup hook path.")
    except Exception:
        git("config", "--local", "--fixed-value", "--unset-all", "include.path", INCLUDE)
        raise


def legacy_active():
    command = values("--local", "--get", "hook.northlight-merged-pr.command")
    return (command and "/northlight-merged-pr.sh" in command[0]
            and values("--local", "--bool", "--get", "hook.northlight-merged-pr.enabled") != ["false"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--status", action="store_true", help="show this clone's settings")
    mode.add_argument("--disable", action="store_true", help="remove the clone-local configuration")
    mode.add_argument("--dry-run", action="store_true", help="preview cleanup without changing anything")
    parser.add_argument("--remote", help="GitHub remote (default: base upstream or only remote)")
    parser.add_argument("--base", help="PR target branch (default: main)")
    args = parser.parse_args()
    root = Path(git("rev-parse", "--show-toplevel"))
    os.chdir(root)
    common = Path(git("rev-parse", "--git-common-dir")).resolve(strict=True)
    folder = common / NAME
    installed = INCLUDE in values("--local", "--get-all", "include.path")
    if args.status and legacy_active() and not installed:
        print("The earlier Northlight cleanup hook is active. Run setup without arguments to migrate.")
        return
    if args.disable or (args.status and not installed):
        if args.disable and installed:
            git("config", "--local", "--fixed-value", "--unset-all", "include.path", INCLUDE)
        if args.disable and legacy_active():
            git("config", "--local", "hook.northlight-merged-pr.enabled", "false")
        print("Northlight auto cleanup is disabled.")
        return
    if installed:
        options = json.loads((folder / "settings.json").read_text(encoding="utf-8"))
        if (args.remote and args.remote != options["remote"]) or (args.base and args.base != options["base"]):
            parser.error("Disable cleanup before changing the remote or base.")
    else:
        options = settings(args.remote, args.base or "main")
    if args.dry_run:
        print(f"Preview for {options['repo']} ({options['remote']}/{options['base']}).")
        cleanup.clean(options, dry_run=True)
        return
    if not installed:
        install(common, options)
    if not args.status and legacy_active():
        git("config", "--local", "hook.northlight-merged-pr.enabled", "false")
    print(f"Northlight auto cleanup is enabled for {options['repo']} ({options['remote']}/{options['base']}).")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        sys.exit(f"Setup failed: {error}")
