# A380X Installer (FlightCore Simulations)

Installs and updates the A380X for X-Plane 12 from this repository: it downloads `output/A380X-XP12` of the
`main` branch into `X-Plane 12/Aircraft/A380X-XP12` and checks every file against GitHub's checksum.
This is version 2.3, a beta.

## Download

| | File |
| --- | --- |
| macOS 11 or later (Apple Silicon and Intel) | [`download/A380X Installer.dmg`](download/A380X%20Installer.dmg) |
| Windows 10 / 11 (64-bit) | [`download/A380X Installer.exe`](download/A380X%20Installer.exe) |

On a file's GitHub page, press **Download raw file**.

- **macOS:** open the .dmg, then right-click **A380X Installer** → Open → Open. The app is not notarized by Apple. On
  macOS 15 and later you may need System Settings → Privacy & Security → **Open Anyway**.
- **Windows:** the exe is not code-signed, so SmartScreen may show "Windows protected your PC". Click
  **More info** → **Run anyway**.

## Using it

![Aircraft tab](download/screenshot-aircraft.png)

**Aircraft tab**
- **X-Plane 12 folder:** found automatically from X-Plane's install list, Steam and its library folders, and the
  usual places. **Choose… / Browse…** picks another one.
- **Textures:** see [Which textures](#which-textures). It shows what is installed. Choose the other size and press
  **Update** to change it; only the textures that differ are downloaded.
- **Install:** the first install downloads about 3 GB, with 2K textures about 2.5 GB.
- **Update:** brings an installed A380X to the latest version without installing it again: only the files that changed
  on GitHub are downloaded. Your liveries, X-Plane's preferences for the aircraft and the settings you edited
  (`fcu-calibration.ini`, `plugins/A380XDoors/door_timing.ini`, your list of X-Camera) stay. The ready
  [cockpit views](../docs/COCKPIT_VIEWS.md) are added to the preferences where you have stored none of your own. It also
  works on an `A380X-XP12` folder installed by hand: the first update compares every file with GitHub (it reads the whole
  folder once) and then downloads only the ones that differ. The status card shows the installed and the latest version.
- **An A380X that is newer than GitHub's**, for example from a zip that you unpacked by hand: Update, Repair, Reinstall
  and Apply Changes stop before they change anything and ask. **Keep Mine** (Windows: No) is the default.
- **Repair:** checks every file and downloads the missing or damaged ones. Settings you edited stay.
- **Reinstall:** installs again, downloading every file. Settings you edited go back to the original. To get only one
  original back, delete the file and press **Update**.
- **Uninstall:** removes the A380X files. Your own liveries stay.
- **Progress and Activity:** a progress bar with speed and time left, Cancel (Update continues later), and a log.

![Liveries tab](download/screenshot-liveries.png)

**Liveries tab**
- Tick the GitHub liveries to install and press **Apply Changes**. Unticked ones are removed and skipped by later
  updates.
- **Add Livery…** copies your own livery folder into the aircraft.
- Your own liveries are never touched by Install, Update or Uninstall.

**Help tab:** what each button does, and links.

### Which textures

| Your computer | Choose |
| --- | --- |
| Graphics card with more than 8 GB of video memory, or a Mac with Apple silicon and 16 GB of memory or more | Full size |
| Graphics card with 8 GB or less, or a Mac with Apple silicon and 8 GB of memory | 2K |

2K needs about 0.7 GB less video memory and a smaller download. The cockpit lettering looks the same from the seat; only
very close views and small notes on the fuselage are softer. With 2K leave X-Plane's texture quality in the middle or
higher. Liveries you added yourself keep their size. You can change back at any time.

**Sounds that are not on GitHub:** after an install or update the installer adds the A330 sounds from your own X-Plane 12,
and the FlyByWire sounds if the folder `A380X sounds` is in your X-Plane 12 folder (the developers share it as
`A380X-sounds.zip`). See `docs/A330_SOUND_FILL.md`.

**Safety**
- It refuses to run while X-Plane is open.
- It never writes through a linked `Aircraft/A380X-XP12` folder.
- It asks before updating an `A380X-XP12` folder it did not install, and before replacing a newer aircraft by an older
  one. It compares the version inside the aircraft's own plugins (`plugins/A380XAvionics/*/A380XAvionics.xpl`, the text
  behind `A380X version: `) with the file `VERSION` on GitHub. An aircraft from before 24 December 2026 has no
  version there and is updated as always.
- It keeps the aircraft's X-Plane prefs file with your own views, and with Update and Repair the settings you edited.

**GitHub limits:** the latest version comes from git's own endpoint. The file list is one GitHub API request per new
version (two with 2K textures) and is cached on the computer. If GitHub's 60-requests-an-hour limit for a network is
reached, the installer says when to try again.

The large files (2.5 GB) come from the packs of a GitHub release when there is one: GitHub does not limit that traffic.
Files that are in no pack, or whose pack cannot be had, come from Git LFS: GitHub gives this repository 10 GB of that a
month, for all players together. When it is used up, the installer says so, keeps what it has and goes on with Update
later. When GitHub is busy or the connection breaks, it waits a little longer each time (1 to 30 seconds, or as long as
GitHub asks for, up to 5 minutes) and goes on where it was.

## For maintainers: the packs

A pack is a file with the large files of the aircraft one behind the other. `installer/packs.txt` says which file lies
where. The installer reads that list from the same commit as the aircraft. **Without the list, or without the release,
everything works as before**, from Git LFS. So nothing has to be done for a small update: only the changed files come
from Git LFS then.

Only the owner of the repository can publish a release. Order of the steps:

1. Finish the public aircraft and its 2K textures, exactly as they will be committed. The file `VERSION` has to be the
   version in the plugins (`python3 tools/aircraft_version.py <aircraft>`), or every player is asked whether to replace
   a newer aircraft.
2. Make the packs, with a new tag for each release (two packs of at most 1.9 GB for the whole aircraft):

   ```sh
   python3 tools/make_release_packs.py make --aircraft <public aircraft> --small <2K textures> --tag v0.2.0-beta.20261231 \
       --out <folder outside the repository>
   ```

   Leave out `--small` when there are no 2K textures. No room on the disk for all packs: add `--only 1`, upload that
   pack (step 4), delete it, then `--only 2` and so on. The list is the same each time. The tool refuses private files
   (FlyByWire's sounds and modules, logs) and reads every pack again after writing it.
3. Commit `installer/packs.txt` together with the aircraft. It is an ordinary file, not Git LFS. Do not push yet.
4. On github.com: **Releases**, **Draft a new release**, type the same tag and choose **Create new tag**, target `main`.
   Drop the `.pack` files into the box for files, wait until all are uploaded, tick **Set as a pre-release** for a beta,
   press **Save draft**. Do not rename the files.
5. Push the commit.
6. Open the draft and press **Publish release**. Only now can players download the packs. Between step 5 and this one
   they get the large files from Git LFS, so do it at once.
7. Check: `python3 tools/make_release_packs.py check --repo . --commit origin/main` has to say that all large files are
   in a pack. Then load one livery into an empty folder that has the folders `Aircraft` and `Resources`:
   `a3i_cli --install <folder> --only "liveries/Lufthansa"`. The line "Large files" says where it came from (it is
   only there when the list names a pack).

A later release only needs a pack with what is new: the same command with a new tag. Never delete or change the files of a
published release while the list names it: the tool leaves earlier releases as they are.

## Building

Run `installer/build.sh <output folder>` on a Mac with the Xcode command line tools, MinGW-w64 and Python 3 + Pillow.
It:
- runs the engine self-test, the engine against a mock GitHub made of files, the Mac's network layer against a server on
  this computer, and the test of the pack tool (nothing goes to the internet);
- draws the icons from `flightcore_logo.png`;
- builds the universal macOS app and the `.dmg` (ad-hoc signed);
- builds the Windows `.exe` (static, system DLLs only).

| Path | Contents |
| --- | --- |
| `core/` | Engine (C11): GitHub listing, release packs, Git LFS pointers, version check, 4 parallel workers, sha1 / sha256, modes, liveries, marker file `A380X-installer.txt` |
| `mac/` | libcurl + POSIX platform layer, Cocoa window (`app.m`) |
| `win/` | WinHTTP + Win32 platform layer and window, resources and manifest |
| `cli/` | Test tool: `--selftest`, `--detect`, `--check`, `--import`, `--install <xplane> [--mode update\|repair\|reinstall\|uninstall] [--textures full\|2k] [--allow-older] [--exclude NAME] [--only prefix]` |
| `packs.txt` | The list of the release packs, once there is a release; made by `tools/make_release_packs.py` |
| `test/` | The mock GitHub and the tests that use it; `test_http.py` tests the Mac's network layer |
| `download/` | The built installers and screenshots |

**Not tested:** the Windows program is built and its engine is the tested one, but its window and its network layer
(WinHTTP) have not run on a Windows PC with this version. No release exists yet, so no pack has come from GitHub itself
so far.
