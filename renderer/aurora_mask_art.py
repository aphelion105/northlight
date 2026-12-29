"""Read the verified Icecrown repair texture locally. No client artwork ships in the installer."""
from pathlib import Path

import client_archives
import northlight_paths

MASK = Path('northlight/aurora-mask.blp')
TEXTURE = r'environments\stars\auroramask_b_orange.blp'


def verify(blob):
    # Load the MPQ tools only when preparing local artwork, not on installer startup.
    from renderer.world_scene_builder import blp_mips
    from renderer.emission_catalog import fnv

    if not blob or tuple(blob[8:11]) != (2, 8, 7):
        raise ValueError('The installed Aurora mask must contain authored BC3 mipmaps')
    mip = next((entry for entry in blp_mips(blob) if entry[1:3] == (32, 16)), None)
    if (fnv(blob) != 0xe19d105098e741c2 or mip is None or
            fnv(blob[mip[3]:mip[3] + mip[4]]) != 0x5f9b4767929f6573):
        raise ValueError('The installed Aurora mask does not match the reviewed Icecrown artwork')
    return blob


def read(client, locale=None):
    """Probe the winning archive directly, including archives without a listfile."""
    from mpq import Archive

    for path in reversed(client_archives.chain(client, locale=locale)):
        with Archive(path) as archive:
            if archive.has(TEXTURE):
                return verify(archive.read(TEXTURE))
    raise FileNotFoundError('The installed game archives do not contain the Icecrown Aurora mask')


def optional(client, locale=None):
    try:
        return read(client, locale), None
    except (OSError, ValueError, northlight_paths.Missing) as exc:
        # Keep the native texture path for modified clients or a missing extractor.
        return None, str(exc)
