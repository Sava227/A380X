#!/usr/bin/env python3
"""Video memory of the A380X textures: less for everybody, and a 2K set for weaker computers (docs/TEXTURES.md).

  report   --aircraft DIR [--livery NAME]
           video memory of the attached objects' textures, in the formats X-Plane 12.4 makes of PNG files
  everyone --aircraft DIR --backup DIR [--liveries NAME ...] [--dry-run]
           no visible loss: "hi-res" only on objects with small lettering, no unused alpha, no oversized maps
  make2k   --aircraft DIR --out DIR [--liveries NAME ...] [--dry-run]
           the 2K set: only the files that get smaller, plus sources.json; a second run makes only what changed
  check    --aircraft DIR --set DIR [--liveries NAME ...] [--fast]
           the gate before each publication: "everyone" is done, the set fits this aircraft, nothing is stale or missing
  apply    --aircraft DIR --set DIR --backup DIR
           try the 2K set in an installed aircraft
  undo     --aircraft DIR --backup DIR
           move the originals back that "everyone" or "apply" put aside

--liveries: only these liveries, for example the published ones; without it all liveries of the aircraft.
X-Plane must not have the aircraft loaded during everyone, apply and undo.
"""
from __future__ import annotations

import argparse
import collections
import contextlib
import json
import os
import re
import shutil
import struct
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from convert_textures_to_dds import sha256

try:
    import numpy as np
    from PIL import Image
    from PIL.PngImagePlugin import PngInfo
    Image.MAX_IMAGE_PIXELS = None
except ImportError:                 # validate_aircraft.py and build_development_aircraft.py need only the rules and the PNG headers
    np = Image = PngInfo = None

MB = 1 << 20
WORKERS = 4                         # a 4K picture takes about half a gigabyte while it is worked on
SOURCES = 'sources.json'

HIRES = 4                           # P _obja/N/_obj_flags: Plane Maker's "hi-res". X-Plane never lowers these textures,
COCKPIT_OBJECT = 2048               # not even when video memory runs out: everything else has to shrink instead
# Only these objects may be hi-res: their textures carry small lettering that must stay readable on every computer.
LETTERING = re.compile(r'decal_|panel_a380_cockpit_(?:fcu_4k|glareshield_4k|mip0[1-4]|mip_knob|ovhd0[12]|ovhd_knobs|pedestal0[1-4]|'
                       r'pedestal_knobs0|pushbuttons01|keyboard)|a380x_cockpit_controls|a380x_mfd_screens|screen_powered_off')
COLOUR_MAX, MAPS_MAX = 2048, 1024   # the 2K set: longest side of colour and LIT files / of normal and gloss maps
TOTAL_LIMIT_MB, LOCKED_LIMIT_MB = 1300, 320     # full size: all textures / those X-Plane can never lower (23 Dec 2026: 1247, 305)

# halve_cabin_textures.py, smooth_exterior_maps.py, clean_fuselage_paint.py and halve_normal_maps.py know the files they have
# finished by checksum. Without a new checksum there they would halve or repaint a rewritten file a second time.
STATES = {'halved-cabin.json': None, 'smoothed-maps.json': None, 'cleaned-paint.json': None, 'normal-map-manifest.json': 'halved_sha256'}

NAMES = re.compile(rb'^P _obja/(\d+)/_v10_att_file_stl ([^\r\n]+)', re.M)
FLAGS = re.compile(rb'^(P _obja/(\d+)/_obj_flags )(-?\d+)(?=\r?$)', re.M)
COMMAND = re.compile(rb'^[ \t]*(TRIS|TEXTURE(?:_LIT|_NORMAL|_MAP)?|(?:ATTR|GLOBAL)_no_blend|ATTR_blend|(?:ATTR|GLOBAL)_shadow_blend|'
                     rb'BLEND_GLASS)\b([^\r\n]*)', re.M)


# ---------------------------------------------------------------- the aircraft file and the objects

def acf_path(root: Path) -> Path:
    return root / 'A380X-XP12.acf'


def may_be_hires(obj: str, flags: int = 0) -> bool:
    """obj: path of an object; flags: its _obj_flags. The object with the manipulators carries the displays."""
    return bool(flags & COCKPIT_OBJECT or LETTERING.search(obj.rsplit('/', 1)[-1]))


def attached(acf: bytes) -> dict[str, list[int]]:
    """object path (below objects/) -> the flags of each of its attachments"""
    names = {int(i): name.decode() for i, name in NAMES.findall(acf)}
    out = {name: [] for name in names.values()}
    for m in FLAGS.finditer(acf):
        if int(m[2]) in names:
            out[names[int(m[2])]].append(int(m[3]))
    return out


def clear_hires(acf: bytes) -> tuple[bytes, list[str]]:
    """Takes "hi-res" from every object without small lettering; returns the new .acf and the names of these objects."""
    names, changed = {int(i): name.decode() for i, name in NAMES.findall(acf)}, []

    def one(m):
        flags, name = int(m[3]), names.get(int(m[2]), '')
        if not flags & HIRES or may_be_hires(name, flags):
            return m[0]
        changed.append(name)
        return m[1] + str(flags & ~HIRES).encode()
    return FLAGS.sub(one, acf), changed


class Use:
    """What the objects do with one texture file"""
    def __init__(self):
        self.roles, self.blend = set(), set()       # 'colour', 'lit', 'normal', 'material_gloss' ...; how its triangles are blended
        self.attached = self.hires = False

    @property
    def is_map(self) -> bool:
        return not self.roles & {'colour', 'lit'}

    @property
    def kind(self) -> str:
        return 'normal' if 'normal' in self.roles else 'gloss' if self.is_map else 'colour'

    def small(self, width: int, height: int) -> tuple[int, int]:
        """its size in the 2K set"""
        while max(width, height) > (MAPS_MAX if self.is_map else COLOUR_MAX):
            width, height = width // 2, height // 2
        return width, height


def commands(data: bytes):
    """The commands of an OBJ8 file that name a texture or draw, without its vertex and index tables (millions of lines)"""
    first, last = data.find(b'\nVT'), data.rfind(b'\nIDX')
    return COMMAND.finditer(data if first < 0 or last < first else data[:first] + data[last:])


def texture_uses(root: Path) -> dict[str, Use]:
    """texture (relative path) -> Use. Plugins draw objects as well: a picture that one of those blends needs its alpha too."""
    flags, uses = attached(acf_path(root).read_bytes()), collections.defaultdict(Use)
    others = {p.relative_to(root / 'objects').as_posix() for p in (root / 'objects').rglob('*.obj') if not p.name.startswith('.')}
    for rel in sorted(others | set(flags)):
        obj, state, mine, blend = root / 'objects' / rel, 'blend', {}, set()
        if not obj.is_file():
            continue
        for m in commands(obj.read_bytes()):
            word, values = m[1], m[2].split()
            if word == b'TRIS':
                blend.add(state)
            elif word.endswith(b'_no_blend'):
                state = 'none' if values and float(values[0]) == 0 else 'test'
            elif not word.startswith(b'TEXTURE'):
                state = 'blend'
            elif values:
                role = {b'TEXTURE': 'colour', b'TEXTURE_LIT': 'lit', b'TEXTURE_NORMAL': 'normal'}.get(word) or values[0].decode()
                path = os.path.normpath(os.path.join('objects', os.path.dirname(rel), values[-1].decode())).replace(os.sep, '/')
                mine.setdefault(path, set()).add(role)
        for path, roles in mine.items():
            use = uses[path]
            use.roles |= roles
            use.blend |= blend
            use.attached |= rel in flags
            use.hires |= any(value & HIRES for value in flags.get(rel, ()))
    return dict(uses)


def livery_names(root: Path) -> list[str]:
    folder = root / 'liveries'
    return sorted(p.name for p in folder.iterdir() if p.is_dir()) if folder.is_dir() else []


def attached_files(root: Path, liveries: list[str] | None = None):
    """(relative path, Use, is a livery's copy) of every PNG the attached objects show, in the base and in the liveries"""
    names = livery_names(root) if liveries is None else sorted(set(liveries))
    unknown = [name for name in names if not (root / 'liveries' / name).is_dir()]
    if unknown:
        raise SystemExit(f'{root} has no livery named {", ".join(unknown)}')
    for rel, use in sorted(texture_uses(root).items()):
        if use.attached and rel.lower().endswith('.png'):
            for path in (rel, *(f'liveries/{name}/{rel}' for name in names)):
                if (root / path).is_file():
                    yield path, use, path != rel


# ---------------------------------------------------------------- video memory

def png_header(path: Path) -> tuple[int, int, bool] | None:
    """width, height, has an alpha channel"""
    with path.open('rb') as f:
        head = f.read(26)
    if len(head) < 26 or head[:8] != b'\x89PNG\r\n\x1a\n' or head[12:16] != b'IHDR':
        return None
    width, height, _depth, colour = struct.unpack('>2I2B', head[16:26])
    return width, height, colour in (4, 6)


def memory(width: int, height: int, byte_per_texel: bool) -> int:
    """Bytes with all smaller levels. X-Plane 12.4 makes BC1 of RGB (half a byte per texel), BC3 of RGBA, BC5 of normal and gloss
    maps (one byte each)."""
    total = 0
    while True:
        total += ((width + 3) // 4) * ((height + 3) // 4) * (16 if byte_per_texel else 8)
        if width == height == 1:
            return total
        width, height = max(1, width // 2), max(1, height // 2)


def report(root: Path, livery: str | None = None) -> tuple[int, int, dict[str, int]]:
    """bytes of all textures, bytes X-Plane can never lower, bytes by texture folder"""
    total = locked = 0
    folders = collections.Counter()
    for rel, use in texture_uses(root).items():
        path = root / 'liveries' / livery / rel if livery else root / rel
        if not path.is_file():
            path = root / rel
        size = png_header(path) if use.attached and path.is_file() else None
        if size:
            need = memory(size[0], size[1], size[2] or use.is_map)
            total += need
            locked += need if use.hires else 0
            folders[os.path.dirname(rel)] += need
    return total, locked, folders


def aircraft_errors(root: Path) -> tuple[list[str], int, int]:
    """Whether the aircraft needs more video memory than everybody should have to give; and report()'s two sums"""
    errors = [f'{name}: "hi-res" in the ACF without small lettering; run texture_sets.py everyone, or add it to LETTERING there'
              for name in clear_hires(acf_path(root).read_bytes())[1]]
    total, locked, _folders = report(root)
    for name, size, limit in (('all textures need', total, TOTAL_LIMIT_MB),
                              ('the textures X-Plane can never lower ("hi-res") need', locked, LOCKED_LIMIT_MB)):
        if size > limit * MB:
            errors.append(f'{name} {size / MB:.0f} MB of video memory, at most {limit}: docs/TEXTURES.md')
    return errors, total, locked


# ---------------------------------------------------------------- pictures

def open_png(path: Path) -> Image.Image:
    with Image.open(path) as image:
        image.load()
    if image.mode in ('RGB', 'RGBA'):
        return image
    plain = image.convert('RGBA' if image.mode in ('LA', 'PA') or 'transparency' in image.info else 'RGB')   # palette or grey
    plain.info = {k: v for k, v in image.info.items() if k == 'gamma'}
    return plain


def save_png(image: Image.Image, path: Path, source: Image.Image):
    info = PngInfo()
    if 'gamma' in source.info:
        info.add(b'gAMA', int(round(source.info['gamma'] * 100000)).to_bytes(4, 'big'))
    image.save(path, 'PNG', compress_level=9, pnginfo=info)


def halve(image: Image.Image, kind: str) -> Image.Image:
    """The next level exactly as X-Plane 12.4 makes it (measured in its texture cache), so that the smaller file is the picture
    X-Plane would have shown anyway. Colour and LIT: average in linear light, alpha a plain average. Normal: averaged vectors,
    normalised again. Gloss: a plain average."""
    if image.width % 2 or image.height % 2:
        raise ValueError(f'the size {image.width} x {image.height} is not a power of two')
    a = np.asarray(image)

    def box(x):
        return (x[0::2, 0::2] + x[1::2, 0::2] + x[0::2, 1::2] + x[1::2, 1::2]) * np.float32(.25)

    def plain(first):
        return [box(a[..., i].astype(np.float32)) for i in range(first, a.shape[2])]
    if kind == 'normal':
        x, y = a[..., 0] / np.float32(127.5) - 1, a[..., 1] / np.float32(127.5) - 1
        x, y, z = box(x), box(y), box(np.sqrt(np.maximum(0, 1 - x * x - y * y)))
        length = np.sqrt(x * x + y * y + z * z) + 1e-9
        out = [(x / length + 1) * 127.5, (y / length + 1) * 127.5, *plain(2)]
    elif kind == 'gloss':
        out = plain(0)
    else:
        light = np.arange(256, dtype=np.float32) / 255
        light = np.where(light <= .04045, light / 12.92, ((light + .055) / 1.055) ** 2.4).astype(np.float32)
        out = [box(light[a[..., i]]) for i in range(3)]
        out = [np.where(v <= .0031308, v * 12.92, 1.055 * np.maximum(v, 1e-9) ** (1 / 2.4) - .055) * 255 for v in out] + plain(3)
    return Image.fromarray(np.rint(np.stack(out, -1)).clip(0, 255).astype(np.uint8))


def two_k(use: Use, image: Image.Image) -> Image.Image:
    size = use.small(*image.size)
    while image.size != size:
        image = halve(image, use.kind)
    return image


def content_width(image: Image.Image) -> int:
    """A normal or gloss map: the smallest width that still says the same (RMS below 0.7 of 255, 99.9 % of the texels within 6)."""
    if any(low != high for low, high in image.getextrema()[2:]):
        return image.width                          # X-Plane reads red and green only; what else is in there is not ours to judge
    full = image.convert('RGB').split()[:2]
    want, small, best = [np.asarray(c, dtype=np.int16) for c in full], list(full), image.width
    while min(small[0].size) > 16:
        small = [c.reduce(2) for c in small]
        off = [np.abs(np.asarray(c.resize(image.size, Image.Resampling.BILINEAR), dtype=np.int16) - w) for c, w in zip(small, want)]
        if max(float(np.sqrt((e.astype(np.float32) ** 2).mean())) for e in off) >= .7 or max(np.percentile(e, 99.9) for e in off) > 6:
            break
        best = small[0].width
    return best


def drops_alpha(use: Use, image: Image.Image) -> bool:
    """RGBA costs twice the video memory of RGB. The alpha goes when it is (nearly) opaque everywhere, or when no triangle looks at it
    (ATTR_no_blend 0). There a fully transparent texel may still be cut out: a file with more than a few of them keeps its alpha.
    LIT files are never touched."""
    if image.mode != 'RGBA' or use.roles != {'colour'}:
        return False
    alpha = image.getchannel('A')
    return alpha.getextrema()[0] >= 250 or use.blend == {'none'} and alpha.histogram()[0] < image.width * image.height / 1000


def improved(use: Use, image: Image.Image, livery: bool) -> Image.Image | None:
    """The picture everybody gets instead of this one, or None when it stays"""
    if not use.is_map:
        return image.convert('RGB') if drops_alpha(use, image) else None
    width = image.width if livery or max(image.size) < 512 else content_width(image)
    if width == image.width:
        return None
    image = image.convert('RGB')
    while image.width > width:
        image = halve(image, use.kind)
    return image


# ---------------------------------------------------------------- files

def in_threads(work, jobs) -> list:
    """Pillow and numpy work side by side. A failure or Ctrl-C ends the run after the pictures in hand."""
    with ThreadPoolExecutor(WORKERS) as pool:
        try:
            return list(pool.map(work, jobs))
        except BaseException:
            pool.shutdown(cancel_futures=True)
            raise


def existing(folder: Path) -> Path:
    folder = folder.absolute()
    while not folder.exists():
        folder = folder.parent
    return folder


def need_space(folder: Path, size: int):
    free = shutil.disk_usage(existing(folder)).free
    if free < size + 200 * MB:
        raise SystemExit(f'{size / MB + 200:.0f} MB of free space are needed at {folder}, {free / MB:.0f} MB are there: nothing was changed')


def outside(root: Path, folder: Path):
    here = existing(folder).resolve()
    if any(parent.samefile(root) for parent in (here, *here.parents)):      # also when somebody types it in lower case
        raise SystemExit(f'{folder} is inside the aircraft: choose a folder outside of it')


def keep(path: Path, copy: Path):
    """Puts the original aside, as a hard link where the disk can do that: it takes no space. A new version never writes into the
    old file, it takes over its name, so the kept one stays as it is."""
    if copy.exists():
        return
    copy.parent.mkdir(parents=True, exist_ok=True)
    try:
        os.link(path, copy)
    except OSError:
        shutil.copy2(path, copy)


@contextlib.contextmanager
def replacing(path: Path):
    """Gives a name to write to; that file takes the place of path at the end, or is gone after a failure. Nothing is ever half written."""
    part = path.with_name(path.name + '.part')
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        yield part
        if path.exists():
            shutil.copymode(path, part)
        os.replace(part, path)
    finally:
        part.unlink(missing_ok=True)


def stranger(root: Path, backup: Path) -> Path | None:
    """A file in the backup folder that this tool did not put aside: undo moves everything in there into the aircraft"""
    for path in backup.rglob('*'):
        rel = path.relative_to(backup)
        if path.is_file() and not path.name.startswith('.') and (
                not (root / rel).is_file() or rel.suffix.lower() != '.png' and str(rel) not in (acf_path(root).name, *STATES)):
            return rel
    return None


def prepare_backup(root: Path, backup: Path, files: list[str], size: int):
    """Everything that can go wrong with the backup is found before the first file changes."""
    outside(root, backup)
    if strange := stranger(root, backup):
        raise SystemExit(f'{backup} holds something else, {strange}: choose a new backup folder. Nothing was changed')
    other = [rel for rel in files if (backup / rel).exists() and sha256(backup / rel) != sha256(root / rel)]
    if other:
        raise SystemExit(f'{backup} already holds another version of {other[0]}' + (f' and {len(other) - 1} more' if other[1:] else '')
                         + ': choose a new backup folder. Nothing was changed')
    need_space(root, size)
    if os.stat(existing(backup)).st_dev != os.stat(root).st_dev:
        need_space(backup, sum((root / rel).stat().st_size for rel in files))


def remember(root: Path, backup: Path, rel: str, old: str, new: str):
    """The older tools' state files get the new checksum of a file they have finished (STATES)."""
    for name, field in STATES.items():
        path = root / name
        if not path.is_file():
            continue
        state = json.loads(path.read_text(encoding='utf-8'))
        entry, key = (state.get(rel), field) if field else (state, rel)
        if not isinstance(entry, dict) or entry.get(key) != old:
            continue
        entry[key] = new
        keep(path, backup / name)
        with replacing(path) as part:
            part.write_text(json.dumps(state, indent=2) + '\n', encoding='utf-8')


# ---------------------------------------------------------------- step A

def wasteful(root: Path, liveries: list[str] | None = None) -> list[tuple[str, Use, bool, int, int]]:
    """(relative path, Use, is a livery's copy, width, new width) of every file that needs more video memory than it shows"""
    def look(job):
        rel, use, livery = job
        image = open_png(root / rel)
        out = improved(use, image, livery)
        return None if out is None else (rel, use, livery, image.width, out.width)
    return [found for found in in_threads(look, attached_files(root, liveries)) if found]


def everyone(root: Path, backup: Path | None, liveries: list[str] | None = None, dry: bool = False) -> dict:
    """Returns {'hires': objects, 'alpha': files, 'maps': files, 'bytes': size of these files}; files: (path, old width, new width)."""
    new_acf, cleared = clear_hires(acf_path(root).read_bytes())
    jobs = wasteful(root, liveries)
    done = {'hires': cleared, 'bytes': sum((root / job[0]).stat().st_size for job in jobs)}
    for what in ('alpha', 'maps'):
        done[what] = [(rel, old, new) for rel, use, _livery, old, new in jobs if use.is_map == (what == 'maps')]
    if dry or not (jobs or cleared):
        return done
    prepare_backup(root, backup, [job[0] for job in jobs] + ([acf_path(root).name] if cleared else []), done['bytes'])
    lock, count = threading.Lock(), [0]

    def rewrite(job):
        rel, use, livery = job[:3]
        path, image = root / rel, open_png(root / rel)
        with replacing(path) as part:
            save_png(improved(use, image, livery), part, image)
            keep(path, backup / rel)
            old, new = sha256(path), sha256(part)
            with lock:                              # first the checksum, then the file: a run that is cut off can simply be repeated
                remember(root, backup, rel, old, new)
                count[0] += 1
                if count[0] % 50 == 0:
                    print(f'{count[0]} of {len(jobs)} files', flush=True)
    in_threads(rewrite, jobs)
    if cleared:
        path = acf_path(root)
        keep(path, backup / path.name)
        with replacing(path) as part:
            part.write_bytes(new_acf)
    return done


# ---------------------------------------------------------------- step B

def plan2k(root: Path, liveries: list[str] | None = None) -> dict[str, tuple[Use, int, int]]:
    """relative path -> (Use, width, width in the 2K set) of every file above the limits"""
    plan = {}
    for rel, use, _livery in attached_files(root, liveries):
        size = png_header(root / rel)
        if not size:
            raise SystemExit(f'{rel} is not a PNG file')
        width = use.small(*size[:2])[0]
        if width != size[0]:
            plan[rel] = use, size[0], width
    return plan


def read_sources(folder: Path) -> dict:
    try:
        return json.loads((folder / SOURCES).read_text(encoding='utf-8'))
    except FileNotFoundError:
        raise SystemExit(f'{folder} is not a 2K set made by this tool: it has no {SOURCES}') from None


def set_files(folder: Path) -> set[str]:
    return {p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file() and not p.name.startswith('.')} - {SOURCES}


def make2k(root: Path, out: Path, liveries: list[str] | None = None, dry: bool = False) -> dict:
    """Returns {'made': files, 'kept': number of files that were right already, 'removed': files, 'bytes': size of the set}."""
    outside(root, out)
    filled = out.is_dir() and any(not p.name.startswith('.') for p in out.iterdir())
    plan, sources = plan2k(root, liveries), read_sources(out) if filled else {}
    full = dict(zip(plan, in_threads(lambda rel: sha256(root / rel), plan)))

    def is_right(rel):
        # The same picture packed by another Pillow gives another file. Files that are right stay, so nobody downloads them again.
        made = sources.get(rel)
        return bool(made) and (made['full'], made['to']) == (full[rel], plan[rel][2]) and (out / rel).is_file() \
            and sha256(out / rel) == made['small']
    right = dict(zip(plan, in_threads(is_right, plan)))
    todo, gone = [rel for rel in plan if not right[rel]], sorted(set_files(out) - set(plan)) if filled else []
    done = {'made': [(rel, *plan[rel][1:]) for rel in todo], 'kept': len(plan) - len(todo), 'removed': gone, 'bytes': 0}
    if dry:
        return done
    need_space(out, int(sum((root / rel).stat().st_size * (plan[rel][2] / plan[rel][1]) ** 2 for rel in todo) * 1.5))
    out.mkdir(parents=True, exist_ok=True)
    sources = {rel: sources[rel] for rel in plan if right[rel]}

    def make(rel):
        image = open_png(root / rel)
        small = two_k(plan[rel][0], image)
        with replacing(out / rel) as part:
            save_png(small, part, image)
        sources[rel] = {'full': full[rel], 'small': sha256(out / rel), 'from': image.width, 'to': small.width}

    def write_sources():
        with replacing(out / SOURCES) as part:
            part.write_text(json.dumps(dict(sorted(sources.items())), indent=1) + '\n', encoding='utf-8')
    write_sources()                                 # marks the folder as ours, so that a run that is cut off can simply be repeated
    try:
        in_threads(make, todo)
    finally:
        write_sources()
    for rel in gone:
        (out / rel).unlink()
    remove_empty_folders(out)
    done['bytes'] = sum((out / rel).stat().st_size for rel in plan)
    return done


def check(root: Path, folder: Path, liveries: list[str] | None = None, fast: bool = False) -> list[str]:
    """What is wrong with this aircraft and its 2K set before a publication; fast: without looking at the pictures"""
    plan, sources, files = plan2k(root, liveries), read_sources(folder), set_files(folder)
    errors = aircraft_errors(root)[0]
    if not fast:
        errors += [f'needs more video memory than it shows, run everyone: {found[0]}' for found in wasteful(root, liveries)]
    errors += [f'missing in the 2K set: {rel}' for rel in sorted(set(plan) - files)]
    errors += [f'in the 2K set but not needed: {rel}' for rel in sorted(files - set(plan))]

    def look(rel):
        use, made = plan[rel][0], sources.get(rel)
        if not made or made['full'] != sha256(root / rel):
            return f'stale, made from another version: {rel}'
        if made['small'] != sha256(folder / rel):
            return f'changed after it was made: {rel}'
        size, small = png_header(root / rel), png_header(folder / rel)
        if not small or small[:2] != use.small(*size[:2]):
            return f'wrong size: {rel}'
        if not fast and not np.array_equal(np.asarray(two_k(use, open_png(root / rel))), np.asarray(open_png(folder / rel))):
            return f'not the reduced picture: {rel}'
        return None
    errors += [error for error in in_threads(look, sorted(files & set(plan))) if error]
    for dds in sorted(root.rglob('*.dds')):         # X-Plane takes the DDS, whatever the 2K set brings
        if dds.with_suffix('.png').is_file():
            errors.append(f'a DDS hides the PNG beside it: {dds.relative_to(root).as_posix()}')
    return errors


def apply(root: Path, folder: Path, backup: Path) -> int:
    """Returns the number of files replaced. Liveries the aircraft does not have are left out."""
    todo, sources = [], read_sources(folder)
    for rel, made in sources.items():
        now = sha256(root / rel) if (root / rel).is_file() else made['small']
        if now == made['small']:
            continue
        if now != made['full'] or not (folder / rel).is_file() or sha256(folder / rel) != made['small']:
            raise SystemExit(f'the 2K set was made from another version of {rel}: run make2k again. Nothing was changed')
        todo.append(rel)
    prepare_backup(root, backup, todo, sum((folder / rel).stat().st_size for rel in todo))
    for rel in todo:
        with replacing(root / rel) as part:
            shutil.copyfile(folder / rel, part)
            keep(root / rel, backup / rel)
    return len(todo)


def remove_empty_folders(folder: Path):
    for path in sorted((p for p in folder.rglob('*') if p.is_dir()), reverse=True):
        if not any(path.iterdir()):
            path.rmdir()


def undo(root: Path, backup: Path) -> int:
    """Moves the originals back, which takes no space; the backup folder is empty afterwards. A folder with anything else in it (the
    aircraft itself, another tool's backup) is refused."""
    outside(root, backup)
    if strange := stranger(root, backup):
        raise SystemExit(f'{backup} holds {strange}: not put aside by this tool, or this aircraft does not have it any more. '
                         'Nothing was changed')
    files = sorted(p for p in backup.rglob('*') if p.is_file() and not p.name.startswith('.'))
    if not files:
        raise SystemExit(f'{backup} holds no files. Nothing was changed')
    for path in files:
        target = root / path.relative_to(backup)
        try:
            os.replace(path, target)
        except OSError:                             # the backup is on another disk
            with replacing(target) as part:
                shutil.copy2(path, part)
        path.unlink(missing_ok=True)                # still there after a copy, or when both names are the same file
    remove_empty_folders(backup)
    return len(files)


# ---------------------------------------------------------------- command line

def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    folder, flag, name = {'type': Path, 'metavar': 'DIR', 'required': True}, {'action': 'store_true'}, {'metavar': 'NAME'}
    options = {'aircraft': folder, 'backup': folder, 'out': folder, 'set': folder, 'livery': name, 'liveries': name | {'nargs': '*'},
               'dry-run': flag, 'fast': flag, 'backup?': folder | {'required': False}}
    parsers = parser.add_subparsers(dest='what', required=True, metavar='command')
    for what, own in {'report': 'livery', 'everyone': 'backup? liveries dry-run', 'make2k': 'out liveries dry-run',
                      'check': 'set liveries fast', 'apply': 'set backup', 'undo': 'backup'}.items():
        command = parsers.add_parser(what)          # each with its own options: nobody shall believe in an "undo --dry-run"
        for option in ('aircraft', *own.split()):
            command.add_argument('--' + option.rstrip('?'), **options[option])
    a = parser.parse_args(argv)
    if a.what == 'everyone' and not (a.dry_run or a.backup):
        parser.error('everyone needs --backup')
    if not acf_path(a.aircraft).is_file():
        parser.error(f'there is no {acf_path(a.aircraft).name} in {a.aircraft}')
    if Image is None and a.what in ('everyone', 'make2k', 'check'):
        parser.error('this needs the Python packages numpy and Pillow')

    if a.what == 'report':
        if a.livery and a.livery not in livery_names(a.aircraft):
            parser.error(f'there is no livery {a.livery}')
        total, locked, folders = report(a.aircraft, a.livery)
        for folder, size in sorted(folders.items(), key=lambda item: -item[1]):
            print(f'{size / MB:7.0f} MB  {folder}')
        print(f'{total / MB:7.0f} MB  all textures; X-Plane can never lower {locked / MB:.0f} MB of them')
    elif a.what == 'everyone':
        done = everyone(a.aircraft, a.backup, a.liveries, a.dry_run)
        if a.dry_run:
            for name in done['hires']:
                print('not hi-res any more:', name)
            for what, text in (('alpha', 'without alpha'), ('maps', 'smaller map')):
                for rel, old, new in done[what]:
                    print(f'{text}: {rel}' + (f'  {old} -> {new}' if old != new else ''))
        print(f'{"would change" if a.dry_run else "changed"}: {len(done["hires"])} objects no longer hi-res, {len(done["alpha"])} files '
              f'without alpha, {len(done["maps"])} smaller maps; these files have {done["bytes"] / MB:.0f} MB')
    elif a.what == 'make2k':
        done = make2k(a.aircraft, a.out, a.liveries, a.dry_run)
        if a.dry_run:
            for rel, old, new in done['made']:
                print(f'{rel}  {old} -> {new}')
            for rel in done['removed']:
                print('no longer needed:', rel)
        print(f'{len(done["made"])} files {"to make" if a.dry_run else "made"}, {done["kept"]} were right already, {len(done["removed"])} '
              + (f'no longer needed; {a.out}' if a.dry_run else f'removed; {a.out} has {done["bytes"] / MB:.0f} MB'))
    elif a.what == 'check':
        errors = check(a.aircraft, a.set, a.liveries, a.fast)
        print('\n'.join(errors) or 'the aircraft and its 2K set are ready')
        return 1 if errors else 0
    elif a.what == 'apply':
        print(apply(a.aircraft, a.set, a.backup), 'files replaced by their 2K version; originals in', a.backup)
    else:
        print(undo(a.aircraft, a.backup), 'files put back')
    return 0


if __name__ == '__main__':
    sys.exit(main())
