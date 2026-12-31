# Textures and video memory

The A380X comes in two texture sizes: full size and 2K. You choose in the A380X Installer (2.2 or later). Everything else is the same
aircraft. Written on 23 Dec 2026, tested offline, **not yet seen in X-Plane**.

## Which one to choose

| Your computer | Choose | Textures of the A380X in video memory | Download |
|---|---|---|---|
| Graphics card with more than 8 GB of video memory, Mac with Apple silicon and 16 GB of memory or more | Full size | about 1.2 GB | about 3 GB |
| Graphics card with 8 GB or less, Mac with Apple silicon and 8 GB of memory | 2K | about 0.5 GB | about 2.5 GB |

- **To change it:** close X-Plane, open the installer, choose the other size under **Textures** and press **Update**. Only the textures that
  differ are downloaded. You can change back at any time.
- **What you see with 2K:** the lettering in the cockpit looks the same from the seat. Only very close views and small notes on the fuselage
  are softer.
- **With 2K leave X-Plane's texture quality in the middle or higher.** That setting makes every texture smaller once more, the small ones too.
- Liveries from GitHub come in the chosen size. Liveries you added yourself keep their size and work with both.
- **Which one is installed:** flyPad, Settings > X-Plane Options > Textures, or the line "A380X textures: ..." in `Log.txt`.
- **Is the video memory enough?** Search `Log.txt` for "Target scale moved to". Values below 1 mean that X-Plane had to make textures
  smaller because the memory ran out. Values above 1 mean that there is room.

## Numbers (MB of video memory, default livery)

| | Until December 2026 | Full size | 2K |
|---|---|---|---|
| All textures of the attached objects | 1727 | 1247 | 555 |
| Of these, never lowered by X-Plane ("hi-res") | 878 | 305 | 153 |

With another livery: full size 1245 to 1288, 2K 553 to 580. `texture_sets.py report` counts them from the files.

What X-Plane 12.4 does with our PNG files (measured in its texture cache):

- An RGB file needs half a byte per pixel, an RGBA file twice as much, also when its alpha says nothing. Normal and gloss maps need one byte.
- "hi-res" in Plane Maker (bit value 4 of `P _obja/<n>/_obj_flags`) takes the object's textures out of X-Plane's control: they are never
  lowered, neither by the texture setting nor when the memory runs out. Everything else has to shrink instead. So it is only for small lettering.

## For maintainers

All of it is in `tools/texture_sets.py` (needs numpy and Pillow, start it with `--help`). `<aircraft>` is always a **complete** aircraft folder.

### Step A: less memory for everybody, without a visible loss

```
python3 tools/texture_sets.py everyone --aircraft <aircraft> --dry-run
python3 tools/texture_sets.py everyone --aircraft <aircraft> --backup <new folder outside the aircraft, on the same disk>
```

1. The aircraft file: "hi-res" stays only on objects with small lettering. The list is `LETTERING` in the tool (31 objects keep it, 62 lost it).
   If a part looks soft that must not be, add its name there.
2. Colour textures lose an alpha channel that nobody looks at: opaque everywhere, or drawn with `ATTR_no_blend 0`. LIT files never change.
3. Normal and gloss maps that say the same at a smaller size become smaller (14 files).
4. The state files of the older texture tools (`halved-cabin.json`, `smoothed-maps.json`, `cleaned-paint.json`) get the new checksums. Without
   that, those tools would halve or repaint the same file again.

Run it again after every tool that writes a texture, after every new livery and after a rebuild of the aircraft file. What is right already stays
untouched. X-Plane must not have the aircraft loaded. A run that was cut off is finished by the next one. For painters: a livery's colour texture
needs an alpha channel only where the aircraft's own texture has one.

The first run over the development aircraft with its 14 liveries: 357 files, about 7 minutes. It asks for 1.6 GB of free space and writes 1.2 GB.
With `--liveries` and only the published ones (names below) it is 189 files, about 4 minutes, and it asks for 1 GB; the other liveries can follow
later. The backup folder holds hard links to the originals: making it costs no space, and their space comes back when you delete it.
`undo --aircraft <aircraft> --backup <folder>` puts the originals back; what was changed in these files after the run is lost then. It moves
everything out of that folder, so it refuses one that holds anything else than such originals.

These tools keep the rule: `build_development_aircraft.py` and `cockpit_lights.py` set "hi-res" by the same list, and `validate_aircraft.py`
reports an error for a "hi-res" object without lettering, for more than 1300 MB in total or 320 MB never lowered, and for a DDS beside a PNG.

### Step B: the 2K set

```
python3 tools/texture_sets.py make2k --aircraft <aircraft> --out output/A380X-XP12-2K --liveries \
    "Emirates A6-EUI" "Lufthansa D-AIMM Old Livery" "Malaysia Airlines 9M-MNA" "Thai Airways HS-TUA"
```

Colour and LIT files at most 2048 pixels, normal and gloss maps at most 1024. Each is halved exactly as X-Plane makes its own smaller levels, so the
2K file is the picture X-Plane would show from further away. The folder holds only the files that differ, under the same paths, and
`sources.json` with the checksums of both versions. Now: 161 files, 206 MB, about 100 seconds. A later run makes only what changed.

`--liveries` names the liveries that are on GitHub. Never publish a 2K copy of a livery that is not published itself.

### At each publication

1. Step A on the complete aircraft, at least with `--liveries` and the published ones. `everyone --dry-run` with the same names must say
   0 objects, 0 files, 0 maps.
2. `make2k` as above.
3. **The gate**, about two minutes. It must say "the aircraft and its 2K set are ready" (exit code 0):

   ```
   python3 tools/texture_sets.py check --aircraft <aircraft> --set output/A380X-XP12-2K --liveries <the same names>
   ```

   It finds textures changed after the set was made, missing or unknown files, wrong sizes, wrong pictures, a DDS that would hide a PNG, and an
   unfinished step A. Without it a user of the 2K set would see old textures and nobody would know why.
4. `python3 tools/validate_aircraft.py <aircraft>`.
5. Commit `output/A380X-XP12` and `output/A380X-XP12-2K` together. The installer reads both from the same commit.
6. Before the push: each `full` checksum in `sources.json` must be the Git LFS object id of that file below `output/A380X-XP12` in the commit
   (`git lfs ls-files --long`). If not, the aircraft folder holds a texture that is not published.

Once, before the first commit of the 2K folder:

- `.gitattributes`: `output/A380X-XP12-2K/**/*.png filter=lfs diff=lfs merge=lfs -text`. Commit it first: the installer takes the PNG files from
  Git LFS and `sources.json` as an ordinary file.
- `.gitignore`: `!/output/A380X-XP12-2K/` and `!/output/A380X-XP12-2K/**`, after the lines for `output/A380X-XP12`.

After the publication, once with a scratch X-Plane folder (`Aircraft` and `Resources` inside):
`a3i_cli --install <folder> --only textures/interior/cockpit-panels --textures 2k`, then the same with `--textures full`.

GitHub's free plan has 10 GB of LFS downloads a month. The first publication of step A replaces 189 textures: every user downloads about 0.7 GB
once, users of the 2K set less.

### Trying the 2K set without the installer

`apply --aircraft <aircraft> --set output/A380X-XP12-2K --backup <new folder>`, and `undo` with the same backup folder. X-Plane must not have the
aircraft loaded.

### In the installer

- `installer/core/a3i_core.c`, `use_small()`: every file that the 2K folder has too comes from there. The marker file `A380X-installer.txt` keeps the
  choice (`textures 2k`) and the checksums of what is really installed, so Update and Repair need nothing else.
- A first install and a changed choice write the marker file before the first download too, as unfinished (`complete 0`): a run that was cut off
  goes on with the same textures, also after the installer was closed, and until then the window says so.
- A version without the 2K folder: full size is installed, the log says so, and the wish stays for the next update.
- `installer/test/test_installer.py` checks all of it against a GitHub made of files, without a network. `installer/build.sh` runs it.

### In the plugin

`native/avionics/a380x_textures.h`: at the start the plugin reads the first 26 bytes of one texture that is 4096 pixels wide at full size and 2048
in the 2K set (`a380_cockpit_mip01_8k_albedo.png`). It gives the flyPad the set and a rounded amount of memory. When the numbers above change,
change them there. A missing or unknown file: one line in `Log.txt`, and the flyPad says nothing.

### Traps

- Do not use `convert_textures_to_dds.py` any more: X-Plane takes a DDS before the PNG of the same name, so the 2K file would never be shown. DDS
  cannot hold our normal maps without a loss either.
- Installer 2.1 and older do not know the choice: an Update with them brings a 2K aircraft back to full size, and replaces edited settings.
- The Skunkcrafts feed, if it is ever used, knows only full size and would replace the 2K files.
- A copy of the aircraft from Google Drive: point the installer at the X-Plane folder and press Update. Do not tell Mac users to copy the 2K folder
  over the aircraft: Finder replaces whole folders instead of merging them.
- Ground vehicles (`objects/ground/`) have their own small textures and are in neither step.

### To look at in X-Plane

- Lettering from the pilots' seats, full size and 2K, by day and with the integral lights on.
- Cabin windows from outside, day and night (that texture keeps its alpha).
- One livery from close by.
- Developer > VRAM Profiler, and the "Target scale" lines in `Log.txt` before and after: step A should leave about 0.55 GB more, 2K another 0.7 GB.
