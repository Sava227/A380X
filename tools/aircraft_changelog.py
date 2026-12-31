#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""docs/aircraft/changelog.txt, the aircraft's own list of news, from docs/WHATS_NEW.md: the same words as plain text.

  python3 tools/aircraft_changelog.py            writes the file
  python3 tools/aircraft_changelog.py --check    says whether it is up to date (exit 1: no)
"""
import re
import sys
import textwrap
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE, TARGET = ROOT / 'docs/WHATS_NEW.md', ROOT / 'docs/aircraft/changelog.txt'
WIDTH = 120
OLDER = """0.1.0-alpha.20261029
- Added a SkunkCrafts Updater 4-compatible development feed and repair manifests.
- Protected preferences, FCU calibration, camera profiles, and custom liveries during repairs.
- Restore the macOS display helper's executable permission before it is launched.
- Added the optional FBW control-law startup safety guard.
"""


def words(text):
    text = re.sub(r'\[([^\]]+)\]\(([A-Z_]+\.md)\)', r'docs/\2', text)      # a document beside WHATS_NEW.md
    text = re.sub(r'\[([^\]]+)\]\(([^)]+)\)', r'\1 (\2)', text)
    text = re.sub(r'\*\*(.+?)\*\*', r'\1', text, flags=re.S)
    text = re.sub(r'(?<!\*)\*([^*\n]+)\*(?!\*)', r'\1', text)
    return text.replace('`', '').replace('°C', 'deg C').replace('°', ' deg')


def plain(markdown):
    """Paragraphs, bullets and two-column tables, as docs/WHATS_NEW.md has them."""
    out, block = [], []

    def flush():
        if block:
            text = ' '.join(words(' '.join(block)).split())
            bullet = text.startswith('- ')
            out.append(textwrap.fill(text, WIDTH, subsequent_indent='  ' if bullet else '', break_long_words=False, break_on_hyphens=False))
            block.clear()

    for line in markdown.splitlines():
        if line.startswith('# ') or re.fullmatch(r'\|[ |:-]+\|', line):
            continue
        if line.startswith('|'):
            left, right = (cell.strip() for cell in line.strip('|').split('|'))
            flush()
            if (left, right) != ('New', 'Where'):
                block.append(f'- {left}: {right}')
                flush()
            continue
        if line.startswith('#') or not line.strip() or line.startswith('- '):
            flush()
        if line.startswith('#'):
            out.append(('\n' if line.startswith('## ') else '') + words(line.lstrip('# ')))
        elif line.strip():
            block.append(line.strip())
        elif out and out[-1] != '':
            out.append('')
    flush()
    return re.sub(r'\n{4,}', '\n\n\n', '\n'.join(out)).strip('\n') + '\n'


def text():
    return plain(SOURCE.read_text(encoding='utf-8')) + '\nDocuments named docs/... are at https://github.com/Sava227/A380X\n\n' + OLDER


def main():
    new = text()
    new.encode('ascii')                     # every editor on every computer shows it right
    if '--check' in sys.argv:
        if TARGET.is_file() and TARGET.read_text(encoding='ascii') == new:
            print('up to date')
            return
        sys.exit(f'{TARGET} is not up to date: run tools/aircraft_changelog.py')
    TARGET.write_text(new, encoding='ascii')
    print(TARGET, len(new.splitlines()), 'lines')


if __name__ == '__main__':
    main()
