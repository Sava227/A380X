#!/usr/bin/env python3
"""Announcement recordings for the flyPad ANNOUNCEMENTS page (native/avionics/a380x_efb_announce.h).

Converts the aircraft owner's recordings (MP3) to the plugin's PCM16 WAV files with ffmpeg: mono, 22.05 kHz, peak
normalised to -1 dBFS. Output: <out>/*.wav (plugins/A380XAvionics/sounds/announcements) and provenance.json.

    python3 build_announcements.py --pa ~/Downloads/A380/Edited --replies "~/Downloads/Interraction A380/Capt-purser" \
        --purser "~/Downloads/Interraction A380/Purser" --out <folder>

Captain PAs: the "Edited" set (PA chime before and after the voice). "21-AFTER LANDING" is split: its voice ends with a
separate short sentence ("Thank you for choosing ...") after a full one-second pause. Part 1 keeps the closing chime,
part 2 gets the opening chime. Change SPLITS below to split another one. "05-DOORS CLOSING" holds two announcements glued
together (the doors, then the cruising altitude); it stays whole, and the plugin leaves out the part that is not wanted
(cut_from / cut_to in a380x_efb_announce.h).
Purser replies: "falsealert" says "Are we going to use the emergency slides?", "doornotopened" "Sir, I can't open the doors".
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

RATE = 22050
PA = {   # output file: recording in --pa
    'pa_welcome_aboard.wav': '01-WELCOME ABOARD.MP3',
    'pa_boarding_complete.wav': '02- BOARDING COMPLETE.MP3',
    'pa_safety_demonstration.wav': '03- SAFETY DEMONSTRATION.MP3',
    'pa_cabin_crew_preparation.wav': '04- CABIN CREW PREPERATION.MP3',
    'pa_doors_closing.wav': '05-DOORS CLOSING.MP3',
    'pa_flight_information.wav': '11-GENERAL FLIGHT INFORMATION.MP3',
    'pa_landing_preparation.wav': '19-LANDING PREPERATION.MP3',
    'pa_final_approach.wav': '20-FINAL APPROACH.MP3',
    'pa_diversion.wav': 'DIVERSION.MP3',
    'pa_medical_emergency.wav': 'MEDICAL EMERGENCY.MP3',
}
# recording: (first part file, second part file, end of the opening chime s, cut s, start of the closing chime s)
SPLITS = {'21-AFTER LANDING.MP3': ('pa_after_landing.wav', 'pa_after_landing_2.wav', 3.84, 12.44, 16.40)}
REPLIES = {
    'reply_yes.wav': 'yes?.mp3', 'reply_all_ears.wav': 'all.mp3', 'reply_affirm.wav': 'affirm.mp3',
    'reply_boarding_complete.wav': 'boardingcomplete.mp3', 'reply_good_day.wav': 'goodday.mp3',
    'reply_door_not_opened.wav': 'doornotopened.mp3', 'reply_false_alert.wav': 'falsealert.mp3',
}
PURSER = {'purser_welcome.wav': 'welcome.mp3', 'purser_descent.wav': 'desent.mp3', 'purser_safety_demonstration.wav': 'safetydemo.mp3'}


def ffmpeg(args: list[str]) -> None:
    subprocess.run(['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y', *args], check=True)


def convert(source: Path, target: Path, filters: str | None = None) -> None:
    graph = (filters + ',' if filters else '') + f'aresample={RATE},aformat=sample_fmts=s16:channel_layouts=mono'
    ffmpeg(['-i', str(source), '-af', graph, '-c:a', 'pcm_s16le', str(target)])


def normalise(path: Path) -> None:
    """Peak to -1 dBFS (the recordings are quiet: about -5 dBFS peaks)."""
    out = subprocess.run(['ffmpeg', '-hide_banner', '-nostats', '-i', str(path), '-af', 'volumedetect', '-f', 'null', '-'],
                         capture_output=True, text=True).stderr
    peak = next((float(line.split(':')[1].split()[0]) for line in out.splitlines() if 'max_volume' in line), None)
    if peak is None or peak >= -1.0:
        return
    with tempfile.TemporaryDirectory() as tmp:
        staged = Path(tmp) / path.name
        ffmpeg(['-i', str(path), '-af', f'volume={-1.0 - peak:.2f}dB', '-c:a', 'pcm_s16le', str(staged)])
        path.write_bytes(staged.read_bytes())


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--pa', type=Path, required=True)
    ap.add_argument('--replies', type=Path, required=True)
    ap.add_argument('--purser', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    sources = {}
    jobs = [(args.pa / src, name) for name, src in PA.items()] + [(args.replies / src, name) for name, src in REPLIES.items()] \
        + [(args.purser / src, name) for name, src in PURSER.items()]
    for source, name in jobs:
        if not source.is_file():
            sys.exit(f'missing recording: {source}')
        convert(source, args.out / name)
        normalise(args.out / name)
        sources[name] = {'source': source.name, 'sha256': hashlib.sha256(source.read_bytes()).hexdigest()}
    for recording, (first, second, chime_end, cut, closing) in SPLITS.items():
        source = args.pa / recording
        if not source.is_file():
            sys.exit(f'missing recording: {source}')
        # part 1: voice up to the cut + the closing chime; part 2: the opening chime + the rest (its own closing chime)
        convert(source, args.out / first, f'aselect=\'lt(t\\,{cut})+gte(t\\,{closing})\',asetpts=N/SR/TB')
        convert(source, args.out / second, f'aselect=\'lt(t\\,{chime_end})+gte(t\\,{cut})\',asetpts=N/SR/TB')
        for name in (first, second):
            normalise(args.out / name)
            sources[name] = {'source': recording, 'sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                             'split': {'opening_chime_end_s': chime_end, 'cut_s': cut, 'closing_chime_s': closing}}
    (args.out / 'provenance.json').write_text(json.dumps({
        'origin': "The aircraft owner's own announcement recordings (Downloads/A380 Edited, Interraction A380/Capt-purser and "
                  'Purser), converted by tools/build_announcements.py', 'format': f'PCM16 mono {RATE} Hz, peak -1 dBFS',
        'files': sources}, indent=1) + '\n')
    total = sum(p.stat().st_size for p in args.out.glob('*.wav'))
    print(f'{len(sources)} announcement files, {total / 1e6:.1f} MB in {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
