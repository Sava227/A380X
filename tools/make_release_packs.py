#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The large files of the A380X as files of a GitHub release (installer/README.md, "For maintainers: the packs").

GitHub gives a free account 10 GB of Git LFS traffic a month, about four installations. Files of a release have no such limit.
A pack holds the large files one behind the other, without compression; installer/packs.txt says where each one lies.

  make   --aircraft DIR --small DIR --tag TAG --out DIR [--repo DIR --commit COMMIT] [--only N] [--size BYTES] [--again]
         the packs of a new release and the list. What a pack of an earlier release has already is not packed again.
         --aircraft, --small   the public aircraft and its 2K textures, as they are committed (--small may be left out)
         --repo, --commit      only what this commit lists, and only if the folders hold the same content
         --only N              writes pack N only, for a disk that has no room for all; the list is complete each time
         --size BYTES          largest pack (1.9 GB; GitHub's limit is 2 GiB)
         --again               makes the packs of a tag again that is in the list already, but not published yet
  check  [--packs DIR] [--repo DIR --commit COMMIT]
         reads the list, the packs that are in DIR, and tells what of the commit would still come from Git LFS

--index FILE: another list than installer/packs.txt. Nothing is sent anywhere.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
from collections.abc import Iterable, Iterator
from dataclasses import dataclass, field
from pathlib import Path

from build_skunkcrafts_depot import LFS_HEADER, PRIVATE, atomic_write

PROJECT = Path(__file__).resolve().parents[1]
FORMAT = 'A380X packs 1'
AIRCRAFT, SMALL = 'output/A380X-XP12/', 'output/A380X-XP12-2K/'
LARGE = ('objects/', 'textures/', 'liveries/', 'plugins/')      # in Git LFS: .gitattributes, and lfs_prefixes in installer/core/a3i_core.c
SIZE, GITHUB_LIMIT = 1_900_000_000, 2 << 30
NAME = re.compile(r'[A-Za-z0-9_-][A-Za-z0-9._-]{0,62}')          # the installer puts tag and pack into an address


class PackError(RuntimeError):
    """These packs must not be published."""


@dataclass(frozen=True)
class File:
    path: str           # in the repository
    source: Path
    pointer: str        # git blob id of its LFS pointer: what GitHub's list of files shows
    sha256: str
    size: int


@dataclass(frozen=True)
class Pack:
    tag: str
    name: str
    size: int
    sha256: str


@dataclass(frozen=True)
class Place:
    sha256: str
    size: int
    pack: int           # 1 = the first pack of the list
    offset: int


@dataclass
class Index:
    packs: list[Pack] = field(default_factory=list)
    places: dict[str, Place] = field(default_factory=dict)      # by pointer

    def of_pack(self, number: int) -> list[tuple[str, Place]]:
        return sorted(((k, p) for k, p in self.places.items() if p.pack == number), key=lambda item: item[1].offset)

    def text(self) -> str:
        lines, tag = [FORMAT], None
        for pack in self.packs:
            if pack.tag != tag:
                tag = pack.tag
                lines.append(f'release {tag}')
            lines.append(f'pack {pack.name} {pack.size} {pack.sha256}')
        for number in range(1, len(self.packs) + 1):
            lines += [f'{k} {p.sha256} {p.size} {p.pack} {p.offset}' for k, p in self.of_pack(number)]
        return '\n'.join(lines) + '\n'


def pointer_id(sha256: str, size: int) -> str:
    text = f'version https://git-lfs.github.com/spec/v1\noid sha256:{sha256}\nsize {size}\n'.encode()
    return hashlib.sha1(b'blob %d\0' % len(text) + text).hexdigest()


def gigabytes(size: int) -> str:
    return f'{size / 1e9:.2f} GB'


# ---- the list ----------------------------------------------------------------------------------
def read_index(path: Path) -> Index:
    """The list, as strict as the installer reads it: one wrong line, and every player loads from Git LFS."""
    index, tag = Index(), None
    lines = path.read_text(encoding='ascii').splitlines()
    if lines[:1] != [FORMAT]:
        raise PackError(f'{path} does not begin with "{FORMAT}"')
    for number, line in enumerate(lines[1:], 2):
        if m := re.fullmatch(r'release (\S+)', line):
            tag = m[1]
            good = NAME.fullmatch(tag) and tag not in {p.tag for p in index.packs}
        elif m := re.fullmatch(r'pack (\S+) (\d+) ([0-9a-f]{64})', line):
            good = tag and NAME.fullmatch(m[1]) and 0 < int(m[2]) < GITHUB_LIMIT
            index.packs.append(Pack(tag, m[1], int(m[2]), m[3]))
        elif m := re.fullmatch(r'([0-9a-f]{40}) ([0-9a-f]{64}) (\d+) (\d+) (\d+)', line):
            place = Place(m[2], int(m[3]), int(m[4]), int(m[5]))
            good = (m[1] not in index.places and m[1] == pointer_id(place.sha256, place.size) and place.size > 0
                    and 1 <= place.pack <= len(index.packs) and place.offset + place.size <= index.packs[place.pack - 1].size)
            index.places[m[1]] = place
        else:
            good = False
        if not good:
            raise PackError(f'{path}, line {number} is wrong: {line[:80]}')
    for number, pack in enumerate(index.packs, 1):
        end = 0
        for pointer, place in index.of_pack(number):
            if place.offset < end:
                raise PackError(f'{path}: {pointer} lies over another file of {pack.name}')
            end = place.offset + place.size
    return index


# ---- the files ---------------------------------------------------------------------------------
def blocks(path: Path) -> Iterator[bytes]:
    with path.open('rb') as stream:
        while block := stream.read(1 << 20):
            yield block


def listed(repo: Path, commit: str) -> dict[str, str]:
    """The large files of a commit: path and git blob id. Reads no file of the repository, and asks no server for what it lacks."""
    run = subprocess.run(['git', '-C', str(repo), 'ls-tree', '--full-tree', '-r', '-z', commit, '--', AIRCRAFT, SMALL],
                         capture_output=True, env=dict(os.environ, GIT_NO_LAZY_FETCH='1', GIT_OPTIONAL_LOCKS='0'))
    if run.returncode:
        raise PackError(f'git cannot list {commit}: {run.stderr.decode(errors="replace").strip()}')
    files = {}
    for row in run.stdout.decode().split('\0'):
        if row:
            meta, path = row.split('\t', 1)
            if large(path):
                files[path] = meta.split()[2]
    if not files:
        raise PackError(f'{commit} has no large files below {AIRCRAFT}')
    return files


def large(path: str) -> bool:
    return any(path.startswith(folder + part) for folder in (AIRCRAFT, SMALL) for part in LARGE)


def in_folders(folders: dict[str, Path]) -> dict[str, str | None]:
    files: dict[str, str | None] = {}
    for prefix, folder in folders.items():
        if not folder.is_dir():
            raise PackError(f'no such folder: {folder}')
        for source in folder.rglob('*'):
            path = prefix + source.relative_to(folder).as_posix()
            if not large(path) or source.name == '.DS_Store' or source.name.startswith('._'):
                continue
            if source.is_symlink():
                raise PackError(f'a link, not a file: {path}')
            if source.is_file():
                files[path] = None
    alone = [path for path in files if path.startswith(SMALL) and AIRCRAFT + path.removeprefix(SMALL) not in files]
    if alone:
        raise PackError(f'2K textures of something that is not in the aircraft, an unpublished livery? {alone[0]} ({len(alone)} files)')
    return files


def collect(args: argparse.Namespace) -> list[File]:
    """What the packs have to hold, by path. The commit says what is public; the folders have the content."""
    folders = {AIRCRAFT: args.aircraft} | ({SMALL: args.small} if args.small else {})
    wanted = listed(args.repo, args.commit) if args.commit else in_folders(folders)
    private = [path for path in wanted if path.startswith(tuple(AIRCRAFT + p for p in PRIVATE)) or path.endswith(('.log', '_prefs.txt'))]
    if private:
        raise PackError(f'private, never in a pack: {private[0]} ({len(private)} files)')
    files, other = [], []
    for path, listed_id in sorted(wanted.items()):
        prefix = SMALL if path.startswith(SMALL) else AIRCRAFT
        source = folders[prefix] / path.removeprefix(prefix) if prefix in folders else None
        if not source or not source.is_file():
            other.append(path)
            continue
        sha, size, begin = hashlib.sha256(), 0, b''
        for block in blocks(source):
            begin = begin or block[:len(LFS_HEADER)]
            sha.update(block)
            size += len(block)
        if begin == LFS_HEADER:
            raise PackError(f'only the Git LFS pointer, not the file: {source}')
        item = File(path, source, pointer_id(sha.hexdigest(), size), sha.hexdigest(), size)
        if listed_id and listed_id != item.pointer:
            other.append(path)
        elif size:                                              # an empty file has no pointer: git keeps it itself
            files.append(item)
    if other:
        raise PackError(f'the folders do not hold what the commit lists: {other[0]} ({len(other)} files)')
    return files


# ---- packs -------------------------------------------------------------------------------------
def split(files: Iterable[File], limit: int) -> list[list[File]]:
    packs: list[list[File]] = []
    size = limit
    for item in files:
        if item.size > limit:
            raise PackError(f'{item.path} is larger than a pack: {item.size} bytes')
        if size + item.size > limit:
            packs.append([])
            size = 0
        packs[-1].append(item)
        size += item.size
    return packs


def pour(files: list[File], target: Path | None) -> str:
    """The files one behind the other, into target or nowhere: the list has the checksum of each pack, the disk may have room for one.
    Returns the checksum."""
    whole = hashlib.sha256()
    out = target.open('wb') if target else None
    try:
        for item in files:
            one = hashlib.sha256()
            for block in blocks(item.source):
                one.update(block)
                whole.update(block)
                if out:
                    out.write(block)
            if one.hexdigest() != item.sha256:
                raise PackError(f'{item.path} was changed while it was packed')
    finally:
        if out:
            out.close()
    return whole.hexdigest()


def verify(path: Path, index: Index, number: int) -> None:
    """Reads a pack and compares it and every file in it with the list."""
    pack = index.packs[number - 1]
    if path.stat().st_size != pack.size:
        raise PackError(f'{path.name} has {path.stat().st_size} bytes, the list says {pack.size}')
    whole = hashlib.sha256()
    with path.open('rb') as stream:
        def read(count: int, *sums) -> None:
            while count:
                block = stream.read(min(count, 1 << 20))
                if not block:
                    raise PackError(f'{path.name} ends too early')
                for one in (whole, *sums):
                    one.update(block)
                count -= len(block)
        for _, place in index.of_pack(number):
            one = hashlib.sha256()
            read(place.offset - stream.tell())                  # a file that no version needs any more
            read(place.size, one)
            if one.hexdigest() != place.sha256:
                raise PackError(f'{path.name}: the file at {place.offset} is not what the list says')
        read(pack.size - stream.tell())
    if whole.hexdigest() != pack.sha256:
        raise PackError(f'{path.name} has another checksum than in the list')


def make(args: argparse.Namespace) -> None:
    if not NAME.fullmatch(args.tag):
        raise PackError(f'letters, digits, "-", "_" and "." only: {args.tag!r}')
    if not 0 < args.size < GITHUB_LIMIT:
        raise PackError('a file of a release has to be smaller than 2 GiB')
    old = read_index(args.index) if args.index.exists() else Index()
    before = [pack for pack in old.packs if pack.tag != args.tag]
    if old.packs[:len(before)] != before:
        raise PackError(f'{args.tag} is not the last release of {args.index}: take a new tag')
    files: dict[str, File] = {}
    for item in collect(args):
        files.setdefault(item.pointer, item)                    # equal files only once
    new = Index(before, {k: p for k, p in old.places.items() if p.pack <= len(before) and k in files})
    groups = split((item for k, item in files.items() if k not in new.places), args.size)
    for number, group in enumerate(groups, len(before) + 1):
        offset = 0
        for item in group:
            new.places[item.pointer] = Place(item.sha256, item.size, number, offset)
            offset += item.size
    first, last = len(before) + 1, len(before) + len(groups)
    if len(old.packs) > len(before) and not args.again and ([p.size for p in old.packs[len(before):]] != [sum(i.size for i in g) for g in groups] or
                                                            any(old.of_pack(n) != new.of_pack(n) for n in range(first, last + 1))):
        raise PackError(f'{args.tag} is in {args.index} with other files. A published release never changes: take a new tag, or --again '
                        'if it is not published yet')
    if args.only is not None and not first <= args.only <= last:
        raise PackError(f'there is no pack {args.only} to make' + (f': this release has {first} to {last}' if groups else ', nothing is new'))
    args.out.mkdir(parents=True, exist_ok=True)
    for number, group in enumerate(groups, first):
        name, size = f'a380x-files-{number}.pack', sum(item.size for item in group)
        part = args.out / (name + '.part') if args.only in (None, number) else None
        try:
            if part and shutil.disk_usage(args.out).free < size + (100 << 20):
                raise PackError(f'no room for {name} ({gigabytes(size)}): --only makes one pack at a time, --size smaller ones')
            new.packs.append(Pack(args.tag, name, size, pour(group, part)))
            if part:
                verify(part, new, number)
                part.replace(args.out / name)
        finally:
            if part:
                part.unlink(missing_ok=True)
        print(f'{name}  {gigabytes(size)}, {len(group)} files, sha256 {new.packs[-1].sha256}' + ('' if part else '  (not written)'))
    atomic_write(args.index, new.text())
    kept = sum(p.pack < first for p in new.places.values())
    print(f'{args.index}: {len(new.places)} different files, {gigabytes(sum(p.size for p in new.places.values()))}'
          + (f', {kept} of them in earlier releases' if before else ''))
    if not groups:
        print('Nothing is new: this version needs no release.')
    for number, pack in enumerate(before, 1):
        if not new.of_pack(number):
            print(f'{pack.name} of {pack.tag} holds nothing that this version needs.')


def check(args: argparse.Namespace) -> None:
    index = read_index(args.index)
    print(f'{args.index}: {len(index.packs)} packs, {len(index.places)} files, {gigabytes(sum(p.size for p in index.places.values()))}')
    for number, pack in enumerate(index.packs, 1):
        path = args.packs / pack.name if args.packs else None
        if path and path.is_file():
            verify(path, index, number)
            print(f'{pack.name}  is right')
        elif path:
            print(f'{pack.name}  is not in {args.packs}')
    if args.commit:
        files = listed(args.repo, args.commit)
        missing = sorted(path for path, pointer in files.items() if pointer not in index.places)
        print(f'{args.commit}: {len(files) - len(missing)} of {len(files)} large files are in a pack' +
              ''.join(f'\n  from Git LFS: {path}' for path in missing[:20]) + ('\n  ...' if len(missing) > 20 else ''))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    for name in ('make', 'check'):
        one = commands.add_parser(name)
        one.add_argument('--index', type=Path, default=PROJECT / 'installer/packs.txt')
        one.add_argument('--repo', type=Path)
        one.add_argument('--commit')
        if name == 'check':
            one.add_argument('--packs', type=Path)
            continue
        one.add_argument('--aircraft', type=Path, required=True)
        one.add_argument('--small', type=Path)
        one.add_argument('--tag', required=True)
        one.add_argument('--out', type=Path, required=True)
        one.add_argument('--only', type=int)
        one.add_argument('--size', type=int, default=SIZE)
        one.add_argument('--again', action='store_true')
    args = parser.parse_args(argv)
    if bool(args.repo) != bool(args.commit):
        parser.error('--repo and --commit belong together')
    try:
        {'make': make, 'check': check}[args.command](args)
    except (PackError, OSError, UnicodeError) as error:
        print(f'error: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
