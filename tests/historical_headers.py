"""Build a reference with the headers and test adapters from one Git revision."""
import io
import subprocess
import zipfile

import northlight_paths as fp


def git_bytes(*args):
    return subprocess.check_output(['git', *args], cwd=fp.REPO)


def reference_file(out, ref, path):
    """Materialize one frozen source without changing the working tree."""
    target = out / 'reference-inputs' / path
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        data = git_bytes('cat-file', 'blob', f'{ref}:{path}')
    except subprocess.CalledProcessError as error:
        raise RuntimeError(f'Missing reference {ref}:{path}. Fetch the full Git history.') from error
    target.write_bytes(data)
    return target


class HistoricalHeaders:
    def __init__(self, out, ref, *, sources=False):
        self.commit = git_bytes('rev-parse', '--verify', '--end-of-options', ref + '^{commit}').decode().strip()
        self.root = out / 'control' / self.commit
        directories = set()
        extensions = {'.h', '.hpp', '.inc', '.inl', '.def'}
        if sources:
            extensions.update(('.cpp', '.c'))
        archive = git_bytes('archive', '--format=zip', self.commit, 'src')
        with zipfile.ZipFile(io.BytesIO(archive)) as files:
            for entry in files.infolist():
                path = self.root / entry.filename
                if entry.is_dir() or path.suffix not in extensions:
                    continue
                path.resolve().relative_to(self.root.resolve())
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(files.read(entry))
                directories.add(path.parent)
        # Never satisfy a missing reference header from the current source tree.
        self.flags = ['-I' + str(folder) for folder in (self.root, *sorted(directories))]

    def test_source(self, name):
        return git_bytes('cat-file', 'blob', self.commit + ':tests/' + name).decode('utf-8')
