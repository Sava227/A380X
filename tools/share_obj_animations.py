#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Less animation work in the aircraft's OBJ8 files, with exactly the same picture (docs/OBJECT_ANIMATIONS.md).

The exporter wrote the full animation chain in front of every single part: 1,680 parts of one keyboard object each repeat
the seven animations of the first officer's table, and 39 cockpit objects carry the same 82 animation groups that draw
nothing. X-Plane evaluates all of them on its main thread. This tool

  1. removes animation groups that draw nothing and set nothing, and animations after the last part of a group,
  2. removes animations that never move anything (all values 0),
  3. lets neighbouring groups that begin with the same animations share them: one outer group, the rest nested,
  4. joins TRIS commands whose index ranges follow each other directly.

Vertices, indices, attributes, lights, manipulators and comments stay as they are, in the same order. Nothing is moved
across an attribute: only comments and blank lines may stand between groups that share. Every line is copied byte for byte,
only a joined TRIS is new. Displays (everything under ATTR_cockpit...) stay as they are, their groups too: the display
tools and validate_aircraft.py know a screen by its own TRIS of six indices.

Proof (always done before a file is written): the old and the new commands are reduced to the same canonical list - for
every run of triangles, light, line and attribute the exact chain of animations it stands in. Equal chains give equal
positions for every value of every dataref.

    share_obj_animations.py --aircraft <aircraft> [--dry-run]     the 18 objects that cost most, X-Plane closed
    share_obj_animations.py <file.obj or folder> [...]            report only
    share_obj_animations.py --write <file.obj or folder> [...]    replace the files that become better

Always the LAST step on the objects: other tools look for the exporter's groups, and what they add is not shared yet. A
second run changes nothing, so run it again whenever another tool ran after it. A converted object cannot be turned back:
keep the one it was made from.
"""
import argparse
import hashlib
import os
import shutil
import sys

# The most expensive first: these hold 61 % of all animation work that can be saved, in 155 of 774 MB of objects
COSTLY = (
    'interior/cockpit-panels/panel_a380_cockpit_keyboard2.obj',
    'interior/cockpit-panels/panel_a380_cockpit_seats02_4k.obj',
    'exterior/wings/a380x_eng_cores_lh.obj',
    'exterior/wings/a380x_wing1.obj',
    'exterior/wings/a380x_eng_cores_rh.obj',
    'exterior/wings/a380x_wing2.obj',
    'exterior/wings/a380x_wing1_2.obj',
    'exterior/wings/a380x_wing2_2.obj',
    'interior/cockpit/cockpit_a380_cockpit_sidewall_misc01_4k.obj',
    'interior/cockpit-panels/panel_a380_cockpit_keyboard.obj',
    'interior/cockpit-controls/a380x_cockpit_controls.obj',
    'interior/cockpit-panels/panel_a380_cockpit_aft_misc05_4k.obj',
    'interior/cockpit-panels/panel_a380_cockpit_misc01_4k.obj',
    'interior/cockpit-panels/decal_a380x_cockpit_decal_emis.obj',
    'exterior/wings/a380x_eng_lh.obj',
    'exterior/wings/a380x_eng_rh.obj',
    'interior/cockpit-panels/panel_a380_cockpit_seats03_4k.obj',
    'interior/cockpit-panels/panel_a380_cockpit_sidewall01_4k.obj',
)
TABLES = {'VT', 'VLINE', 'VLIGHT', 'IDX', 'IDX10'}
SIMPLE = {'ANIM_trans', 'ANIM_rotate', 'ANIM_show', 'ANIM_hide'}
KEYED = {'ANIM_trans_begin': ('ANIM_trans_key', 'ANIM_trans_end'), 'ANIM_rotate_begin': ('ANIM_rotate_key', 'ANIM_rotate_end')}


class ObjError(ValueError):
    pass


def split_lines(text):
    """Lines with their own ends. The last one gets an end if it has none: another line may come to stand behind it."""
    lines = [line + '\n' for line in text.split('\n')]
    return lines if lines[-1] != '\n' else lines[:-1]


# ---- reading: a tree of ['G', items, begin, end], ('A', key, lines, still), ('T', first, count, line), ('C', line),
#      ('R', key, line); a group with a display in it is an 'S' instead of a 'G' and is never touched
def split(lines):
    """(lines up to the last vertex / index line, command lines)"""
    last = -1
    for i, line in enumerate(lines):
        word = line.split(None, 1)
        if word and word[0] in TABLES:
            last = i
    return lines[:last + 1], lines[last + 1:]


def number(text):
    return float(text)


def still(kind, words, keys):
    """An animation that leaves everything where it is, whatever the dataref says."""
    if kind == 'ANIM_trans':
        return all(number(words[k]) == 0 for k in range(1, 7))
    if kind == 'ANIM_rotate':
        return number(words[4]) == 0 and number(words[5]) == 0
    if kind in KEYED:
        last = 5 if kind == 'ANIM_trans_begin' else 3
        return bool(keys) and all(number(k[j]) == 0 for k in keys for j in range(2, last))
    return False


def parse(commands):
    root = ['G', []]
    stack = [root]
    screen = False                           # a display attribute is in force; it stays so when its group ends
    i, n = 0, len(commands)
    while i < n:
        line = commands[i]
        words = line.split()
        items = stack[-1][1]
        i += 1
        if not words or words[0].startswith('#'):
            items.append(('C', line))
            continue
        kind = words[0]
        if kind == 'ANIM_begin':
            group = ['S' if screen else 'G', [], line, '']
            items.append(group)
            stack.append(group)
        elif kind == 'ANIM_end':
            if len(stack) < 2:
                raise ObjError('ANIM_end without ANIM_begin')
            stack.pop()[3] = line
        elif kind in SIMPLE or kind in KEYED:
            text, keys = [line], []
            if kind in KEYED:
                key, end = KEYED[kind]
                while True:
                    if i >= n:
                        raise ObjError(kind + ' without its end')
                    w = commands[i].split()
                    if w and w[0] == key:
                        keys.append(w)
                        text.append(commands[i])
                    elif w and w[0] == end:
                        text.append(commands[i])
                        i += 1
                        break
                    elif w and w[0] == 'ANIM_keyframe_loop':
                        text.append(commands[i])
                    elif w and w[0].startswith('#'):
                        items.append(('C', commands[i]))     # other tools look for comments: this one goes in front
                    elif w:
                        raise ObjError(w[0] + ' inside ' + kind)
                    i += 1
            # ANIM_keyframe_loop stands inside the table or just after the animation it belongs to
            j = i
            while j < n and not commands[j].split():
                j += 1
            looped = j < n and commands[j].split()[0] == 'ANIM_keyframe_loop'
            if looped:
                text.append(commands[j])
                i = j + 1
            items.append(('A', tuple(' '.join(t.split()) for t in text), tuple(text), still(kind, words, keys)))
        elif kind.startswith('ANIM_'):
            raise ObjError('unknown command ' + kind)
        elif kind == 'TRIS' and len(words) == 3 and not screen:
            items.append(('T', int(words[1]), int(words[2]), line))
        else:
            if kind.startswith('ATTR_cockpit'):
                screen = True
                for group in stack[1:]:
                    group[0] = 'S'
            elif kind == 'ATTR_no_cockpit':
                screen = False
            items.append(('R', ' '.join(words), line))
    if len(stack) != 1:
        raise ObjError('ANIM_begin without ANIM_end')
    return root[1]


# ---- the four steps
def drop(items):
    """Groups that draw and set nothing, animations that never move, animations nothing follows."""
    out = []
    for item in items:
        if item[0] == 'G':
            inner = drop(item[1])
            if any(x[0] == 'A' for x in inner) and any(x[0] in 'GTR' for x in inner):
                out.append(['G', inner] + item[2:])
            else:
                out.extend(x for x in inner if x[0] != 'A')     # no group needed; a comment in an empty one stays
        elif not (item[0] == 'A' and item[3]):
            out.append(item)
    tail = len(out)
    while tail and out[tail - 1][0] in 'AC':
        tail -= 1
    return out[:tail] + [x for x in out[tail:] if x[0] == 'C']


def lead(items):
    """The animations a group begins with (comments between them do not matter). Where a group hides itself and shows itself
    again, both stay in it: whether X-Plane shows a part inside a hidden group is written nowhere."""
    shows = any(x[0] == 'A' and x[1][0].startswith('ANIM_show') for x in items)
    chain = []
    for item in items:
        if item[0] == 'A' and not (shows and item[1][0].startswith('ANIM_hide')):
            chain.append(item)
        elif item[0] != 'C':
            break
    return chain


def without(items, count):
    """A group's items without its first <count> animations."""
    out = []
    for item in items:
        if count and item[0] == 'A':
            count -= 1
        else:
            out.append(item)
    return out


def common(a, b):
    m = 0
    while m < len(a) and m < len(b) and a[m][1] == b[m][1]:
        m += 1
    return m


def share(items):
    out, i = [], 0
    while i < len(items):
        item = items[i]
        chain = lead(item[1]) if item[0] == 'G' else []
        if not chain:
            out.append(['G', share(item[1])] + item[2:] if item[0] == 'G' else item)
            i += 1
            continue
        # neighbouring groups with the same beginning; the length of beginning that saves most
        best, members, j = None, 1, i + 1
        while j < len(items):
            other = items[j]
            if other[0] == 'G':
                m = common(chain, lead(other[1]))
                if not m:
                    break
                chain = chain[:m]
                members += 1
                saved = (members - 1) * m
                if best is None or saved > best[0]:
                    best = (saved, j, m)
            elif other[0] != 'C':
                break
            j += 1
        if best is None:
            out.append(['G', share(item[1])] + item[2:])
            i += 1
            continue
        _, end, m = best
        inner = []
        for other in items[i:end + 1]:
            if other[0] == 'G':
                rest = without(other[1], m)
                if any(x[0] == 'A' for x in rest):
                    inner.append(['G', rest] + other[2:])
                else:
                    inner.extend(rest)      # nothing left to animate: straight into the shared group
            else:
                inner.append(other)
        out.append(['G', list(lead(item[1])[:m]) + share(inner)] + item[2:])
        i = end + 1
    return out


def join(items):
    out = []
    for item in items:
        if item[0] == 'G':
            item = ['G', join(item[1])] + item[2:]
        elif item[0] == 'T':
            k = len(out) - 1
            while k >= 0 and out[k][0] == 'C':
                k -= 1
            if k >= 0 and out[k][0] == 'T' and out[k][1] + out[k][2] == item[1]:
                _, first, size, line = out[k]
                size += item[2]
                out[k] = ('T', first, size, '%sTRIS\t%d\t%d%s' % (line[:len(line) - len(line.lstrip())], first, size, line[len(line.rstrip()):]))
                continue
        out.append(item)
    return out


def write(items, out):
    for item in items:
        if item[0] in 'GS':
            out.append(item[2])
            write(item[1], out)
            out.append(item[3])
        elif item[0] == 'A':
            out.extend(item[2])
        else:
            out.append(item[-1])


# ---- the proof
def canonical(items):
    """[(what, chain of animations)]: triangle runs that follow each other in one chain are one run."""
    rows, ids = [], {}

    def walk(items, chain, around):
        hides = around                       # ANIM_hide in this group and in those around it
        for item in items:
            if item[0] in 'GS':
                walk(item[1], chain, hides)
            elif item[0] == 'A':
                if not item[3]:
                    kind = item[1][0].split(' ', 1)[0]
                    hides += kind == 'ANIM_hide'
                    step = (around,) + item[1] if kind == 'ANIM_show' else item[1]      # a show must not change its group
                    chain = chain + (ids.setdefault(step, len(ids)),)
            elif item[0] == 'T':
                if not item[2]:
                    continue
                if rows and rows[-1][0] == 'T' and rows[-1][3] == chain and rows[-1][1] + rows[-1][2] == item[1]:
                    rows[-1] = ('T', rows[-1][1], rows[-1][2] + item[2], chain)
                else:
                    rows.append(('T', item[1], item[2], chain))
            elif item[0] == 'R':
                rows.append(('R', item[1], 0, chain))
    walk(items, (), 0)
    names = {v: k for k, v in ids.items()}
    digest = hashlib.sha256()
    for kind, first, count, chain in rows:
        digest.update(repr((kind, first, count, [names[c] for c in chain])).encode())
    return len(rows), digest.hexdigest()


def count(items):
    ops = groups = tris = keys = 0
    for item in items:
        if item[0] in 'GS':
            a = count(item[1])
            ops, groups, tris, keys = ops + a[0], groups + 1 + a[1], tris + a[2], keys + a[3]
        elif item[0] == 'A':
            ops += 1
            keys += max(2, len(item[2]) - 2) if len(item[2]) > 2 else 2
        elif item[0] == 'T' or item[0] == 'R' and item[1].startswith('TRIS '):
            tris += 1
    return ops, groups, tris, keys


def improve(lines):
    """(new lines, count before, count after); the proof has passed when this returns."""
    head, commands = split(lines)
    old = tree = parse(commands)
    text = None
    while True:                              # shared groups can be neighbours that share: until nothing is left to do
        new = []
        write(join(share(drop(tree))), new)
        if new == text:
            break
        text, tree = new, parse(split_lines(''.join(new)))       # what X-Plane will read
    if canonical(old) != canonical(tree):
        raise ObjError('the new commands do not draw the same')
    return head + text, count(old), count(tree)


# ---- files
def read(path):
    """The file's lines. A byte above 127 (UTF-8 in a tooltip) must not pass for a blank or a line end."""
    with open(path, encoding='ascii', errors='surrogateescape', newline='') as f:
        return split_lines(f.read())


def save(path, lines):
    """The whole new file or the old one, never half of it."""
    part = path + '.part'
    try:
        with open(part, 'w', encoding='ascii', errors='surrogateescape', newline='') as f:
            f.writelines(lines)
            f.flush()
            os.fsync(f.fileno())             # a full disk shows here at the latest
        shutil.copymode(path, part)
        os.replace(part, path)
    finally:
        if os.path.exists(part):
            os.remove(part)


def files(arguments):
    for a in arguments:
        if os.path.isdir(a):
            for folder, _, names in os.walk(a):
                for name in sorted(names):
                    if name.lower().endswith('.obj') and not name.startswith('._'):
                        yield os.path.join(folder, name)
        else:
            yield a


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--aircraft', help='the aircraft folder: converts the 18 objects that cost most')
    p.add_argument('--dry-run', action='store_true', help='report only')
    p.add_argument('--write', action='store_true', help='replace the given files that become better')
    p.add_argument('--least', type=int, default=1, help='leave a file alone that saves fewer animations than this')
    p.add_argument('paths', nargs='*')
    a = p.parse_args()
    if bool(a.aircraft) == bool(a.paths):
        p.error('give --aircraft <folder>, or files and folders')
    objects = os.path.join(a.aircraft, 'objects') if a.aircraft else ''
    if objects and not os.path.isdir(objects):
        p.error('no objects folder in ' + a.aircraft)
    change = (a.write or objects) and not a.dry_run
    sys.setrecursionlimit(100000)
    total, found, failed = [0] * 10, 0, 0
    for path in [os.path.join(objects, name) for name in COSTLY] if objects else files(a.paths):
        name = os.path.relpath(path, objects) if objects else path
        try:
            lines = new = read(path)
            before = after = (0, 0, 0, 0)
            if any(line.lstrip().startswith('ANIM_begin') for line in lines):
                new, before, after = improve(lines)
            better = new is not lines and before[0] - after[0] >= a.least
            if better and change:
                save(path, new)
        except (OSError, ValueError, IndexError) as error:       # not readable, not OBJ8, no room: this file stays as it is
            failed += 1
            print('LEFT ALONE %s: %s' % (name, error))
            continue
        sizes = sum(map(len, lines)), sum(map(len, new if better else lines))
        for k in range(4):
            total[k] += before[k]
            total[4 + k] += after[k] if better else before[k]
        total[8] += sizes[0]
        total[9] += sizes[1]
        found += better
        if better:
            print('%6d -> %5d animations %6d -> %5d TRIS %6.1f -> %5.1f MB  %s'
                  % (before[0], after[0], before[2], after[2], sizes[0] / 1e6, sizes[1] / 1e6, name))
        elif objects:
            print('nothing to do (%d animations)  %s' % (before[0], name))
    print('all: %d -> %d animations, %d -> %d groups, %d -> %d TRIS, %d -> %d keys, %.0f -> %.0f MB; %d files %s, %d left alone'
          % (total[0], total[4], total[1], total[5], total[2], total[6], total[3], total[7], total[8] / 1e6, total[9] / 1e6,
             found, 'converted' if change else 'can be converted', failed))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
