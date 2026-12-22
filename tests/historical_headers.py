"""Build a reference with the headers and test adapters from one Git revision."""
import io
import subprocess
import zipfile

import northlight_paths as fp


def git_bytes(*args):
    return subprocess.check_output(['git', *args], cwd=fp.REPO)


class HistoricalHeaders:
    def __init__(self, out, ref):
        self.commit = git_bytes('rev-parse', '--verify', '--end-of-options', ref + '^{commit}').decode().strip()
        self.root = out / 'control' / self.commit
        directories = set()
        archive = git_bytes('archive', '--format=zip', self.commit, 'src')
        with zipfile.ZipFile(io.BytesIO(archive)) as files:
            for entry in files.infolist():
                path = self.root / entry.filename
                if entry.is_dir() or path.suffix not in ('.h', '.hpp', '.inc', '.inl', '.def'):
                    continue
                path.resolve().relative_to(self.root.resolve())
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(files.read(entry))
                directories.add(path.parent)
        # Never satisfy a missing reference header from the current source tree.
        self.flags = ['-I' + str(folder) for folder in (self.root, *sorted(directories))]

    def test_source(self, name):
        return git_bytes('cat-file', 'blob', self.commit + ':tests/' + name).decode('utf-8')
