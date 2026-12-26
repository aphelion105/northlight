"""Give each Vulkan fixture a private layer directory and share only the immutable DLL."""
import os
from shutil import copy2


def stage_layer(source, target):
    target.mkdir(parents=True, exist_ok=True)
    dll = source / 'northlight.vulkan.dll'
    staged = target / dll.name
    if not staged.exists() or not staged.samefile(dll):
        # A previous direct run may have linked a different build. Never
        # overwrite through that link, even when the new volume cannot link.
        staged.unlink(missing_ok=True)
        try:
            os.link(dll, staged)
        except OSError:
            copy2(dll, staged)
    copy2(source / 'northlight.vulkan.manifest.json', target)
