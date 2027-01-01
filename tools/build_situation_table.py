#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What a situation file keeps of the plugins' variables (docs/SITUATIONS.md).

    python3 -I tools/build_situation_table.py --sdk <X-Plane SDK>               shows every variable that nobody has decided yet
    python3 -I tools/build_situation_table.py --sdk <X-Plane SDK> --propose     the same, and writes a proposal for each into its list
    python3 -I tools/build_situation_table.py --sdk <X-Plane SDK> --write       writes the tables; both build.py do this

The variables come from the debug information of the compiler (macOS: clang, dwarfdump), so nobody writes a field by hand. The
tables use sizeof and offsetof and are right for every system. The lists beside the sources say for every static variable:

    S name                saved: a static, one member of a static struct (hyda.model), or a pointer to a struct on the heap
    S name key text       a list whose order may change: text is the C expression for the name of element %d
    - Type.field          a field of a saved struct that is left out (pointers and handles always are)
    N name[,name] why     not saved, and why (a handle, a timer, a cache, a setting ...). Names may have * and ?
                          a static inside a function: function().name    in another file of the plugin: file.c:name
    S? name, -? Type.field   the same as S and -, but nobody complains when this version of the plugin does not have it

A variable in none of the lists stops the build: whoever adds one decides whether a pilot would miss it after a load. A saved
variable that is set to a moment of X-Plane's clock stops it too: that clock begins again with X-Plane.
X-Plane's own values stand in avionics/situation_xplane_values.txt; --datarefs compares them with X-Plane's DataRefs.txt."""
import argparse, binascii, concurrent.futures, fnmatch, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

UNITS = (   # module, source, list, table
    ('av', 'avionics/a380x_avionics.c', 'avionics/situation_avionics.txt', 'avionics/a380x_situation_table.h'),
    ('efb', 'avionics/a380x_efb.c', 'avionics/situation_tablet.txt', 'avionics/a380x_efb_situation_table.h'),
    ('afs', 'afs/afs_plugin.c', 'afs/situation_autopilot.txt', 'afs/afs_situation_table.h'))
VALUES, VALUES_HEADER = 'avionics/situation_xplane_values.txt', 'avionics/a380x_situation_values.h'
FLAGS = ['-std=c11', '-w', '-g', '-O0', '-DAPL=1', '-DA380X_SITUATION_TABLE_PASS', *['-DXPLM%d=1' % v for v in (200, 210, 300, 301, 400, 410)],
         '-DA380X_XPAP_DEFAULT=0', '-DA380X_XPAP_DATAREF=1']
DISPLAYS = 'A380X_XPKIT'                # avionics/build.py --xpkit: a plugin built without it lacks the variables of those displays
NAMED = ('DW_TAG_typedef', 'DW_TAG_const_type', 'DW_TAG_volatile_type', 'DW_TAG_atomic_type')
RECORD = ('DW_TAG_structure_type', 'DW_TAG_union_type')


class Problem(Exception):
    pass


# ---- the debug information ------------------------------------------------------------------------
class Debug:
    def __init__(self, obj, plain=None):
        self.dies, self.root, self.plain, stack, cur = {}, [], plain, [], None
        text = subprocess.run(['dwarfdump', '--debug-info', str(obj)], stdout=subprocess.PIPE, text=True, errors='replace', check=True).stdout
        entry, value = re.compile(r'0x([0-9a-f]+):( +)(DW_TAG_\w+|NULL)'), re.compile(r'\s+(DW_AT_\w+)\s+\((.*)\)\s*$')
        for line in text.splitlines():
            m = entry.match(line)
            if m:
                if m.group(3) == 'NULL': cur = None; continue
                cur = {'off': int(m.group(1), 16), 'tag': m.group(3), 'a': {}, 'c': [], 'd': (len(m.group(2)) - 1) // 2}
                self.dies[cur['off']] = cur
                while stack and stack[-1]['d'] >= cur['d']: stack.pop()
                (stack[-1]['c'] if stack else self.root).append(cur)
                stack.append(cur)
            elif cur is not None:
                m = value.match(line)
                if m: cur['a'][m.group(1)] = m.group(2)
        types = [d for unit in self.root for d in unit['c'] if d['tag'] in RECORD or d['tag'] == 'DW_TAG_typedef']
        self.records = {name(d): self.strip(d) for d in types if name(d) and (self.strip(d) or {'tag': ''})['tag'] in RECORD}

    def always(self, d):   # it is there in a plugin without the displays, too
        path = os.path.normpath(d['a'].get('DW_AT_decl_file', '').strip('"'))
        return self.plain is None or number(d['a'].get('DW_AT_decl_line', '0')) in self.plain.get(path, ())

    def ref(self, d):
        t = d['a'].get('DW_AT_type')
        return self.dies.get(int(re.match(r'0x([0-9a-f]+)', t).group(1), 16)) if t else None

    def strip(self, t):
        while t and t['tag'] in NAMED: t = self.ref(t)
        return t

    def element(self, d, pointers=False):   # without array and typedef, or what the pointer points to
        t = self.strip(self.ref(d))
        while t and (t['tag'] == 'DW_TAG_array_type' or pointers and t['tag'] == 'DW_TAG_pointer_type'): t = self.strip(self.ref(t))
        return t

    def members(self, t):
        return [m for m in t['c'] if m['tag'] == 'DW_TAG_member'] if t and t['tag'] in RECORD else []

    def is_const(self, t):
        while t:
            if t['tag'] == 'DW_TAG_const_type': return True
            if t['tag'] not in ('DW_TAG_typedef', 'DW_TAG_array_type'): return False
            t = self.ref(t)
        return False

    def only_handles(self, d):   # pointers, and structs of pointers with their names: nothing to save
        t = self.element(d)
        if t is None or t['tag'] in ('DW_TAG_pointer_type', 'DW_TAG_subroutine_type'): return True
        return t['tag'] in RECORD and all(self.only_handles(m) or name(m) == 'name' for m in self.members(t))

    def statics(self):   # (variable, function or None)
        found = []
        def walk(d, fn):
            for c in d['c']:
                if c['tag'] == 'DW_TAG_variable' and 'DW_OP_addr' in c['a'].get('DW_AT_location', '') and name(c): found.append((c, fn))   # DW_OP_addrx (DWARF 5) or DW_OP_addr (Apple clang 15)
                if c['tag'] in ('DW_TAG_subprogram', 'DW_TAG_lexical_block'): walk(c, name(c) if c['tag'] == 'DW_TAG_subprogram' else fn)
        for unit in self.root: walk(unit, None)
        return [(v, fn) for v, fn in found if not self.is_const(self.ref(v)) and not self.only_handles(v)], {name(v): v for v, fn in found if fn is None}

    def size(self, d):
        t, count = self.strip(self.ref(d)), 1
        while t and t['tag'] == 'DW_TAG_array_type':
            for c in t['c']: count *= number(c['a'].get('DW_AT_count', '1')) if c['tag'] == 'DW_TAG_subrange_type' else 1
            t = self.strip(self.ref(t))
        return count * number(t['a'].get('DW_AT_byte_size', '8')) if t else 0

    def type_text(self, d):   # as a programmer writes it
        dims, t = '', self.ref(d)
        while t:
            if t['tag'] == 'DW_TAG_array_type':
                dims += ''.join('[%d]' % number(c['a'].get('DW_AT_count', '0')) for c in t['c'] if c['tag'] == 'DW_TAG_subrange_type')
                t = self.ref(t)
            elif t['tag'] in ('DW_TAG_const_type', 'DW_TAG_volatile_type', 'DW_TAG_atomic_type'): t = self.ref(t)
            else: break
        if t is None: return 'void' + dims
        if t['tag'] == 'DW_TAG_pointer_type': return 'pointer' + dims
        kind = {'DW_TAG_structure_type': 'struct', 'DW_TAG_union_type': 'union', 'DW_TAG_enumeration_type': 'enum'}.get(t['tag'], '')
        text = name(t) if t['tag'] == 'DW_TAG_typedef' or not kind else (kind + ' ' + name(t)).strip()
        names = [name(m) for m in self.members(t)]
        return text + dims + (' of %d members: %s' % (len(names), ', '.join(names[:12] + ['...'] * (len(names) > 12))) if t['tag'] in RECORD else '')


def compiled_lines(command):   # {file: the numbers of its lines that are not left out by an #if}
    found, here, line = {}, set(), 0
    for row in subprocess.run(command, stdout=subprocess.PIPE, text=True, errors='replace').stdout.splitlines():
        m = re.match(r'# (\d+) "(.*?)"', row)
        if m: here, line = found.setdefault(os.path.normpath(m.group(2)), set()), int(m.group(1)); continue
        if row.strip(): here.add(line)
        line += 1
    return found


def name(d): return d['a'].get('DW_AT_name', '').strip('"')
def number(s): return int(s, 16) if s.startswith('0x') else int(s)


# ---- the lists ------------------------------------------------------------------------------------
class Listing:
    def __init__(self, path):
        self.path, self.saved, self.fields, self.not_saved, self.may_be_gone = path, [], {}, [], set()
        for n, line in enumerate(path.read_text().splitlines(), 1):
            w = line.split('#')[0].split(None, 2)
            if not w: continue
            if len(w) < 2 or w[0] not in ('S', 'S?', '-', '-?', 'N'): raise Problem('%s:%d: not understood: %s' % (path.name, n, line.strip()))
            rest = w[2].strip() if len(w) > 2 else ''
            if w[0].endswith('?'): self.may_be_gone.add(n)
            if w[0][0] == '-': self.fields[w[1]] = n
            elif w[0][0] == 'S': self.saved.append((w[1], rest[3:].strip() if rest.startswith('key ') else '', n))
            elif not rest: raise Problem('%s:%d: say why it is not saved: %s' % (path.name, n, line.strip()))
            else: self.not_saved += [(p, n) for p in w[1].split(',')]
        self.used = set()

    def left_out(self, path):
        for pattern, n in self.not_saved:
            if fnmatch.fnmatchcase(path, pattern): self.used.add((pattern, n)); return True
        return False


# ---- moments of X-Plane's clock ----------------------------------------------------------------------
CLOCK, VALUE = 'XPLMGetElapsedTime', re.compile(r'([\w.]+)\s*(\(\s*\))?\s*(\+[^-?<>=]*)?$')       # not a difference: that is a time span
ROW = re.compile(r'^(?=[}\w#])|\b(\w+)\s*(?:const\s*)?\*\s*(?:const\s*)?(\w+)\s*(?=[,)=;])|'
                 r'\b([A-Za-z_]\w*(?:(?:\.|->)\w+|\[[^\]\n]*\])*)\s*=(?!=)\s*([^;,{}]*)', re.M)


class Sources:   # of one folder: every "a = b" and "a = b + c", function by function, with the types of the pointers there
    def __init__(self, folder):
        paths = sorted(p for e in ('*.c', '*.h', '*.inc') for p in folder.glob(e) if not p.name.startswith(('._', 'test_')))
        self.texts, self.read = {p.name: p.read_text(errors='replace') for p in paths}, {}

    def rows(self, file):   # (): something new begins, (type, pointer), (place, a, b)
        if file not in self.read:
            text, rows, line, at = self.texts[file], [], 1, 0
            for m in ROW.finditer(text):
                if m.group(1): rows.append((m.group(1), m.group(2)))
                elif not m.group(3): rows.append(())
                else:
                    w = VALUE.match(re.sub(r'^(\(\w+\)\s*)+', '', m.group(4).strip()).replace('->', '.'))
                    line, at = line + text.count('\n', at, m.start()), m.start()
                    rows.append(('%s:%d' % (file, line), re.sub(r'\[[^\]]*\]', '', m.group(3)).replace('->', '.'), w.group(1) if w else ''))
            self.read[file] = rows
        return self.read[file]


# ---- one module: everything that is wrong is found in one run ------------------------------------------
class Module:
    def __init__(self, unit, native, debug, sources):
        self.module, self.source, self.table = unit[0], native / unit[1], native / unit[3]
        self.list, self.debug, self.problems, self.open = Listing(native / unit[2]), debug, [], []
        self.types, self.index, self.blocks, self.used_fields, self.labels = [], {}, [], set(), {}
        self.statics, self.all = self.debug.statics()
        both = lambda path: all(self.debug.always(d) for d in (self.all.get(path.split('.')[0]), self.member(path, {})) if d)
        for some in (True, False):                          # what only the displays have comes last: a plugin without them does without the end of the tables
            if not some: self.plain_blocks, self.plain_types = len(self.blocks), len(self.types)
            for path, key, line in [s for s in self.list.saved if both(s[0]) == some]: self.add_block(path, key, line)
        self.find_open()
        self.find_moments(sources)
        for field, line in self.list.fields.items():
            if field not in self.used_fields and line not in self.list.may_be_gone: self.wrong(line, '- %s' % field, 'no saved struct has that field (any more)')

    def wrong(self, line, what, why):
        self.problems.append('%s:%d: %s: %s' % (self.list.path.name, line, what, why))

    def add_block(self, path, key, line):
        db, parts = self.debug, path.split('.')
        cur = self.all.get(parts[0])
        for p in parts[1:]: cur = next((m for m in db.members(db.strip(db.ref(cur))) if name(m) == p), None) if cur else None
        if cur is None and line in self.list.may_be_gone: return self.list.saved.remove((path, key, line))
        if cur is None: return self.wrong(line, 'S ' + path, 'not in the source (any more). Take the line out, or give the new name')
        kind, size, count, sd, sn, arrays = self.describe(cur)
        address = '&' + path
        if kind == 'p':      # a pointer to a struct on the heap: what it points to
            q, sn = db.ref(db.strip(db.ref(cur)) or {'a': {}}), None
            while q and q['tag'] in NAMED: sn = sn or name(q); q = db.ref(q)
            if not q or q['tag'] != 'DW_TAG_structure_type': return self.wrong(line, 'S ' + path, 'a pointer or a union cannot be saved')
            sd, sn, kind, count, address = q, sn or 'struct ' + name(q), 's', 1, path
        if key and count < 2: return self.wrong(line, 'S ' + path, '"key" is for lists')
        sub = self.add_type(sd, sn or '__typeof__(%s%s)' % (path, '[0]' * arrays)) if kind == 's' else -1
        self.blocks.append((path, address, kind, max(count, 1), sub, key))

    def member(self, path, pointers):   # what "a.b.c" is: the variable or the member of a struct
        first, *parts = path.split('.')
        t, d = self.debug.records.get(pointers.get(first)), None if first in pointers else self.all.get(first)
        for p in parts:
            if d: t = self.debug.element(d, True)
            d = next((m for m in self.debug.members(t) if name(m) == p), None)
            if d is None: return None
        return d

    def find_moments(self, sources):   # saved, a moment of X-Plane's clock would be another one in the next session
        self.moments, fresh, places = {}, {CLOCK}, {}
        while fresh:                                                                        # what is set to one of them is one as well
            names, words, fresh = {name(d) for d in self.moments.values()}, fresh, set()
            for file in (f for f, text in sources.texts.items() if any(w in text for w in words)):
                for row in [()] + sources.rows(file):
                    if not row: now, pointers = {'now'} if CLOCK in sources.texts[file] else set(), {}
                    if len(row) == 2: pointers[row[1]] = row[0]
                    if len(row) < 3: continue
                    where, var, value = row
                    source = self.member(value, pointers) if value.split('.')[-1] in names else None
                    if value != CLOCK and value not in now and not (source and source['off'] in self.moments): now.discard(var); continue
                    now.add(var)                                                            # names that hold it, inside one function
                    d = self.member(var, pointers)
                    if d is None or self.describe(d)[0] != 'f': continue
                    places.setdefault((where, var), d)
                    if d['off'] not in self.moments: self.moments[d['off']] = d; fresh |= {'.' + name(d), '>' + name(d)} if '.' in var else {var}
        for (where, var), d in places.items():
            label, first = self.labels.get(d['off']), var.split('.')[0]
            saved = [p for p, _, _ in self.list.saved if (var + '.').startswith(p + '.')]
            if label in self.list.fields or not (saved or label and first not in self.all): continue
            self.problems.append("%s: %s: %s sets %s to a moment of X-Plane's clock, which begins again with X-Plane: %s" % (
                self.list.path.name, 'S ' + saved[0] if saved else label, where, var, 'leave the field out with "- %s"' % label if label else 'put it under N'))

    def describe(self, d):   # kind, element size, count, struct, its name, array depth
        db, t, count, arrays = self.debug, self.debug.ref(d), 1, 0
        while True:
            t0, t = t, db.strip(t)
            if t is None or t['tag'] != 'DW_TAG_array_type': break
            for c in t['c']:
                if c['tag'] == 'DW_TAG_subrange_type': count *= number(c['a'].get('DW_AT_count', '0')); arrays += 1
            t = db.ref(t)
        label, q = None, t0
        while q and q['tag'] in NAMED:
            if q['tag'] == 'DW_TAG_typedef' and label is None: label = name(q)
            q = db.ref(q)
        if t is None or t['tag'] == 'DW_TAG_pointer_type': return 'p', 8, count, None, None, arrays
        size = number(t['a'].get('DW_AT_byte_size', '0'))
        if t['tag'] in RECORD:
            if label is None and name(t): label = 'struct ' + name(t)
            return 's' if t['tag'] == 'DW_TAG_structure_type' else 'p', size, count, t, label, arrays
        if t['tag'] == 'DW_TAG_enumeration_type': return 'i', size, count, None, None, arrays
        coding = t['a'].get('DW_AT_encoding', '')
        return 'f' if 'float' in coding else 'u' if 'unsigned' in coding or 'boolean' in coding else 'i', size, count, None, None, arrays

    def add_type(self, die, expr):
        if die['off'] in self.index: return self.index[die['off']]
        n = self.index[die['off']] = len(self.types)
        self.types.append(None)
        short, rows = re.findall(r'\w+', re.sub(r'\[\d*\]', '', expr))[-1], []             # of a struct without a name: that of the member
        for m in self.debug.members(die):
            field = name(m)
            label = self.labels[m['off']] = '%s.%s' % (short, field or '(no name)')
            if 'DW_AT_bit_size' in m['a'] or not field:
                self.problems.append('%s: %s: a bit field or a member without a name cannot be saved: give it a whole number and a name' % (self.where(m), label))
                continue
            kind, size, count, sd, sn, arrays = self.describe(m)
            if self.debug.always(die) and not self.debug.always(m):
                self.problems.append('%s: %s is only there with %s, but a saved struct has to be the same in every plugin: declare it outside of the #if'
                                     % (self.where(m), label, DISPLAYS))
            if label in self.list.fields: self.used_fields.add(label); kind = 'p'
            elif kind == 'p' and sd is not None:
                self.problems.append('%s: %s is a union and cannot be saved: put "- %s" into %s' % (self.where(m), label, label, self.list.path.name))
            sub = self.add_type(sd, sn or '__typeof__(((%s *)0)->%s%s)' % (expr, field, '[0]' * arrays)) if kind == 's' else -1
            rows.append((field, kind, max(count, 1), sub))
        self.types[n] = (expr, rows)
        return n

    def find_open(self):
        db, whole = self.debug, {p for p, _, _ in self.list.saved}
        parts = {p.split('.')[0] for p in whole if '.' in p} - whole
        for v, fn in self.statics:
            path = '%s().%s' % (fn, name(v)) if fn else name(v)
            if fn is None and (path in whole or path in parts): continue
            if not self.list.left_out(path): self.open.append((path, v, fn))
        for s in sorted(parts & set(self.all)):              # saved in parts: what about the rest of it
            for m in db.members(db.strip(db.ref(self.all[s]))):
                path = '%s.%s' % (s, name(m))
                if path not in whole and not db.only_handles(m) and not self.list.left_out(path): self.open.append((path, m, None))

    def where(self, d):
        path = d['a'].get('DW_AT_decl_file', '').strip('"')
        return '%s:%s' % (os.path.relpath(path, self.source.parent.parent) if path else self.source.name, d['a'].get('DW_AT_decl_line', '?'))

    def text(self):
        m, w = self.module, []
        def put(rows, plain): w.extend(rows[:plain] + (['#ifdef ' + DISPLAYS, *rows[plain:], '#endif'] if len(rows) > plain else []))
        w.append('/* Generated by tools/build_situation_table.py from %s: %d types, %d blocks. */' % (self.list.path.name, len(self.types), len(self.blocks)))
        put(['\n'.join(['static const SitField %s_f%d[] = {' % (m, i),
                        *("    {\"%s\", offsetof(%s, %s), sizeof(((%s *)0)->%s) / %d, %d, %d, '%s'},"
                          % (field, expr, field, expr, field, count, count, sub, kind) for field, kind, count, sub in rows),
                        '};']) for i, (expr, rows) in enumerate(self.types)], self.plain_types)
        w.append('static const SitType %s_types[] = {' % m)
        put(['    {"%s", sizeof(%s), %s_f%d, %d},' % (expr[-60:], expr, m, i, len(rows)) for i, (expr, rows) in enumerate(self.types)], self.plain_types)
        w.append('};')
        keys = [(i, 'static const char *%s_key%d(int i) { return %s; }' % (m, i, b[5].replace('%d', 'i'))) for i, b in enumerate(self.blocks) if b[5]]
        put([k for _, k in keys], sum(i < self.plain_blocks for i, _ in keys))
        w.append('static const SitRoot %s_roots[] = {' % m)
        put(["    {\"%s\", sizeof(*(%s)) / %d, %d, %d, '%s', %s}," % (path, address, count, count, sub, kind, '%s_key%d' % (m, i) if key else '0')
             for i, (path, address, kind, count, sub, key) in enumerate(self.blocks)], self.plain_blocks)
        w += ['};', 'static void *%s_address(int i)' % m, '{', '    switch (i) {']
        put(['    case %d: return (void *)(%s);' % (i, b[1]) for i, b in enumerate(self.blocks)], self.plain_blocks)
        size = lambda what: '(int)(sizeof %s_%s / sizeof *%s_%s)' % (m, what, m, what)
        w += ['    }', '    return NULL;', '}', 'static const SitModule %s_module = {"%s", %s_types, %s, %s_roots, %s, %s_address};'
              % (m, m, m, size('types'), m, size('roots'), m)]
        body = '\n'.join(w) + '\n'
        if m != 'av': return body
        return body + ('#define SIT_LAYOUT 0x%08xu   /* changes with the variables: tells in a file which version wrote it */\n'
                       % binascii.crc32(body.encode()))


# ---- proposals: S for what a pilot would miss, N with the reason for the rest -------------------------------
# The words of a name are read from the last one back: "page_count" is a count, "msg_timer" a timer, "mode_sent" was sent.
WORDS = {
    'handles: found again': 'ref refs cmd cmds command commands handle handles handler probe widget menu host plugin link api fn func env',
    'drawing: made again': 'tex texture textures font gl image picture pixel pixels glyph atlas draw drawn draws window canvas vbo screen frame '
                           'frames cam camera anim',
    'a thread or a request on its way': 'thread mutex lock job queue socket net http curl request requests reply poll fetching worker abort pending',
    'a measured value': 'ms us fps cost bench measure measured stat stats load avg mean peak hitch',
    'a cache: made again': 'cache cached buf buffer scratch work tmp text label line lines json blob list table map path root folder name names',
    'a key or the mouse': 'held press pressed drag dragging key keys mouse click clicks touch repeat',
    'the log': 'log logged told warned reported said noted',
    'a setting: has its own file': 'setting settings cfg config option options pref prefs enabled rev revision',
    "the plugin's own life, or borrowed from X-Plane": 'ready init inited initialized registered started running bound loaded alive installed owned '
                                                       'owns lease borrowed original valid',
    'the edge of a new flight or a replay': 'replay settle spawn reseed',
    'a timer': 'timer time t at age clock wait delay since elapsed due next until hold dt now s',
    'read every frame': 'in input inputs raw sample samples sensor sensors value values',
    'made every frame': 'out output outputs pub published feed ratio smooth filtered filter vel acc rate gain',
    'what was seen or sent last': 'last prev previous was seen old before sent written had edge count counter counts n hash changed dirty'}
WHY = {word: why for why, words in WORDS.items() for word in words.split()}
STATE = set('state mode modes armed selected select sel target phase page active msg msgs message messages cleared recalled latched latch '
            'position status on open plan route logon atc'.split())


def comment_of(where, native):   # what the programmer wrote beside the declaration
    path, _, line = where.rpartition(':')
    try: lines = (native / path).read_text(errors='replace').splitlines()
    except OSError: return ''
    if not line.isdigit() or int(line) > len(lines): return ''
    m = re.search(r'/\*\s*(.*?)\s*(\*/|$)|//\s*(.*)$', lines[int(line) - 1])
    return re.sub(r'\s+', ' ', (m.group(1) or m.group(3) or '')).strip().replace('#', 'no.')[:90] if m else ''


def propose(debug, path, die, fn, said, moments=()):   # S or N, and the reason
    words = re.sub(r'(?<=[a-z0-9])(?=[A-Z])', '_', re.split(r'[.:]', path)[-1]).lower().strip('_').split('_')
    note = lambda why: why + (': ' + said if said else '')
    t = debug.element(die)
    if t is not None and t['tag'] == 'DW_TAG_union_type': return 'N', note('a union: cannot be saved')
    if die['off'] in moments: return 'N', note("a moment of X-Plane's clock")
    fields = debug.members(t)
    for word in reversed(words[1:] or ([] if fields else words)):      # the first word is mostly the module's
        if word in STATE and not fn: return 'S', said
        if word in WHY: return 'N', note(WHY[word])
    if fn: return 'N', note('remembered inside %s()' % fn)
    if fields:
        if sum(debug.only_handles(m) for m in fields) * 2 > len(fields): return 'N', note('mostly handles')
        if all(propose(debug, name(m), m, None, '')[0] == 'N' for m in fields if not debug.only_handles(m)):
            return 'N', note('handles, timers and values of the moment')
    return 'S', said


# ---- the other files of the plugins: the tables cannot reach their variables -------------------------------
def other_sources(native):
    mine = {native / u[1] for u in UNITS}
    return [p for p in sorted((native / 'avionics').glob('a380x_*.c')) if p not in mine]


def check_others(others, listing):
    found = []
    for source, db in others:
        for v, fn in db.statics()[0]:
            path = '%s:%s' % (source.name, '%s().%s' % (fn, name(v)) if fn else name(v))
            if listing.left_out(path): continue
            place = os.path.basename(v['a'].get('DW_AT_decl_file', '').strip('"')), v['a'].get('DW_AT_decl_line', '?')
            found.append((path, v, fn, db, 'avionics/%s:%s' % place))
    return found


# ---- X-Plane's own values -------------------------------------------------------------------------
def xplane_values(path, datarefs):   # (header text, number of values, what is wrong)
    rows, wrong, known = {}, [], None
    if datarefs:
        lines = [line.rstrip('\n').split('\t') for line in datarefs.read_text(errors='replace').splitlines()]
        known = {w[0]: (w[1], w[2]) for w in lines if len(w) >= 3 and w[0].startswith('sim/')}
    for n, line in enumerate(path.read_text().splitlines(), 1):
        w = line.split('#')[0].split()
        if not w: continue
        why = ('three words are needed: use, name, type' if len(w) != 3 else 'the use is one of C L A F E W' if w[0] not in 'CLAFEW' else
               'twice' if w[1] in rows else 'not a type of X-Plane' if not re.fullmatch(r'double|(int|float)(\[\d+\])?', w[2]) else
               '' if known is None else "not in X-Plane's DataRefs.txt" if w[1] not in known else
               'X-Plane has it as %s' % known[w[1]][0] if known[w[1]][0] != w[2] else '' if known[w[1]][1] == 'y' else 'X-Plane does not let it be written')
        if why: wrong.append('%s:%d: %s: %s' % (path.name, n, line.strip(), why))
        else: rows[w[1]] = w[0]
    text = '/* Generated by tools/build_situation_table.py from %s. */\nstatic const struct { char use; const char *name; } sit_values[] = {\n' % path.name
    return text + ''.join('    {\'%s\', "%s"},\n' % (use, name) for name, use in rows.items()) + '};\n', len(rows), wrong


# ---- run ------------------------------------------------------------------------------------------
HELP = '''What to do: one line for each, in the list named above it.
    S name          a pilot would miss it after loading a situation: a mode, a selection, a message, a counter of the flight
    N name  why     everything else: handles, drawing, caches, timers, measured values, settings, keys that are held
    - Type.field    one field of a saved struct that is left out
    A file of its own (file.c:name) cannot be reached by S. When a pilot would miss it, give it a getter and a setter and save it
    by name, as a380x_situation.inc does with the navaids of the POSITION page ("deselected").
All proposals at once:  python3 -I tools/build_situation_table.py --sdk <X-Plane SDK> --propose   and then read each line it wrote.
More: docs/SITUATIONS.md, "A new variable".'''


def report(native, modules, others, wrong, write):
    rows = [(m.list.path, path, die, fn, m.debug, m.where(die), m) for m in modules for path, die, fn in m.open]
    rows += [(modules[0].list.path, path, die, fn, db, where, None) for path, die, fn, db, where in others]
    lists = [native / u[2] for u in UNITS]
    rows.sort(key=lambda r: (lists.index(r[0]), re.sub(r'\d+$', lambda n: n.group().zfill(6), r[5])))      # list by list, as in the sources
    problems = [p for m in modules for p in m.problems] + wrong
    lines = []
    if problems: lines += ['SITUATIONS: the lists do not fit the sources any more:'] + ['    ' + p for p in problems] + ['']
    proposals, threads = {}, {path.split(':')[0] for path, die, fn, db, where in others if db.type_text(die).startswith('pthread_')}
    if rows:
        lines += ['SITUATIONS: %d variable%s nobody has decided: saved with the flight, or left out?' % (len(rows), '' if len(rows) == 1 else 's'), '']
        for path, var, die, fn, db, where, module in rows:
            called = var
            kind, why = propose(db, var, die, fn, comment_of(where, native), module.moments if module else ())
            if var.split(':')[0] in threads:
                kind, var, why = 'N', var.split(':')[0] + ':*', 'a thread of its own, with a lock: PLEASE LOOK whether a pilot would miss anything of it'
            elif module is None and kind == 'S': kind, why = 'N', 'PLEASE DECIDE, a pilot may miss it' + (': ' + why if why else '')
            line = ('S %s' % var + (' ' * max(1, 28 - len(var)) + '# ' + why if why else '')) if kind == 'S' else 'N %-20s %s' % (var, why)
            if line not in proposals.setdefault(path, []): proposals[path].append(line)
            lines += ['native/%s' % where, '    %s   (%s, %s bytes)' % (called, db.type_text(die), format(db.size(die), ',')),
                      '    proposed for native/%s:   %s' % (path.relative_to(native), line)]
        lines += ['', HELP]
    if write:
        for path, add in proposals.items():
            head = '# ---- proposed by build_situation_table.py: please read each line, then move it to its place'
            path.write_text('\n'.join([path.read_text().rstrip('\n'), head, *add]) + '\n')
            lines.append('%d proposals written into %s' % (len(add), path))
    return '\n'.join(lines)


def read_sources(native, sdk, clang, folder, only, others):   # {module: Debug}, [(other file, Debug)]
    pages = sorted(p.stem[len('a380x_mfd_page_'):] for p in (native / 'avionics').glob('a380x_mfd_page_*.c'))
    flags = FLAGS + ['-DA380X_MFD_HAVE_PAGE_%s=1' % p.upper() for p in pages if p != 'data'] + ['-I', str(sdk / 'CHeaders/XPLM')]
    names, mine = [u[0] for u in UNITS if u[0] in only], {Path(u[1]).name for u in UNITS}
    sources = [native / u[1] for u in UNITS if u[0] in only] + (other_sources(native) if others else [])
    def one(source):
        obj = folder / ('%s-%s.o' % (source.parent.name, source.stem))
        r = subprocess.run([clang, *flags, '-D%s=1' % DISPLAYS, '-c', str(source), '-o', str(obj)], text=True, capture_output=True)
        if r.returncode: return r.stderr
        if source.name in mine: return Debug(obj, compiled_lines([clang, *flags, '-E', str(source)]))
        symbols = subprocess.run(['nm', '-m', str(obj)], stdout=subprocess.PIPE, text=True).stdout     # most files have none: quicker
        return Debug(obj) if re.search(r'\(__DATA,__(data|bss|common)\)', symbols) else None
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool: read = list(pool.map(one, sources))
    failed = [t for t in read if isinstance(t, str)]
    if failed: raise Problem('the sources do not compile:\n' + '\n'.join(failed))
    return dict(zip(names, read)), [(f, d) for f, d in zip(sources[len(names):], read[len(names):]) if d]


def put(path, text):   # only when it is new: the date of the file stays
    if path.is_file() and path.read_text() == text: return False
    part = path.with_suffix('.part')
    part.write_text(text)
    os.replace(part, path)
    return True


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--sdk', type=Path, required=True, help='folder of the X-Plane SDK (with CHeaders)')
    p.add_argument('--native', type=Path, default=Path(__file__).resolve().parent.parent / 'native', help='the sources, if they are not beside this folder')
    p.add_argument('--only', default='av,efb,afs', help='some of av (cockpit), efb (tablet), afs (autopilot)')
    p.add_argument('--datarefs', type=Path, help="X-Plane 12/Resources/plugins/DataRefs.txt, to check X-Plane's values")
    p.add_argument('--write', action='store_true', help='write the tables')
    p.add_argument('--propose', action='store_true', help='write a proposal for every undecided variable into its list')
    p.add_argument('--objects', type=Path, help='an empty folder that keeps the compiled sources, for the test of the whole plugin')
    p.add_argument('--clang', default='clang')
    a = p.parse_args(argv)
    only, native = a.only.split(','), a.native.resolve()
    if not shutil.which('dwarfdump') or not shutil.which(a.clang): raise SystemExit('SITUATIONS: this needs clang and dwarfdump (Xcode command line tools)')
    with tempfile.TemporaryDirectory(prefix='situation-') as folder:
        try:
            debug, more = read_sources(native, a.sdk, a.clang, a.objects or Path(folder), only, 'av' in only)
            sources = {f: Sources(native / f) for f in {u[1].split('/')[0] for u in UNITS if u[0] in only}}
            modules = [Module(u, native, debug[u[0]], sources[u[1].split('/')[0]]) for u in UNITS if u[0] in only]
            others = check_others(more, modules[0].list)
        except Problem as e: raise SystemExit('SITUATIONS: %s' % e)
    values, count, wrong = xplane_values(native / VALUES, a.datarefs) if 'av' in only else ('', 0, [])
    text = report(native, modules, others, wrong, a.propose)
    if text: raise SystemExit(text)
    if count:
        if a.write: put(native / VALUES_HEADER, values)
        print("%d values of X-Plane%s" % (count, ', as in its DataRefs.txt' if a.datarefs else ''))
    for m in modules:
        new = put(m.table, m.text()) if a.write else False
        rows = [r for _, rs in m.types for r in rs]
        print('%s: %d variables saved, %d types, %d fields, %d of them left out%s'
              % (m.source.name, len(m.blocks), len(m.types), len(rows), sum(r[1] == 'p' for r in rows), ' (table is new)' if new else ''))
        if not a.write:
            dead = [n for n in m.list.not_saved if n not in m.list.used]
            if dead: print('    in %s, but nothing has that name (any more): %s' % (m.list.path.name, ', '.join('%s (line %d)' % d for d in dead)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
