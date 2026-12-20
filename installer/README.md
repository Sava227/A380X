# A380X Installer (FlightCore Simulations)

Installs and updates the A380X for X-Plane 12 from this repository: it downloads `output/A380X-XP12` of the
`main` branch into `X-Plane 12/Aircraft/A380X-XP12` and checks every file against GitHub's checksum.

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
- **Install:** the first install downloads about 3.1 GB.
- **Update:** brings an installed A380X to the latest version without installing it again: only the files that changed
  on GitHub are downloaded, and your liveries and X-Plane preferences for the aircraft stay. It also works on an
  `A380X-XP12` folder installed by hand: the first update compares every file with GitHub (it reads the whole folder
  once) and then downloads only the ones that differ. The status card shows the installed and the latest version.
- **Repair:** checks every file and downloads the missing or damaged ones.
- **Reinstall:** installs again, downloading every file.
- **Uninstall:** removes the A380X files. Your own liveries stay.
- **Progress and Activity:** a progress bar with speed and time left, Cancel (Update continues later), and a log.

![Liveries tab](download/screenshot-liveries.png)

**Liveries tab**
- Tick the GitHub liveries to install and press **Apply Changes**. Unticked ones are removed and skipped by later
  updates.
- **Add Livery…** copies your own livery folder into the aircraft.
- Your own liveries are never touched by Install, Update or Uninstall.

**Help tab:** what each button does, and links.

**Sounds that are not on GitHub:** after an install or update the installer adds the A330 sounds from your own X-Plane 12,
and the FlyByWire sounds if the folder `A380X sounds` is in your X-Plane 12 folder (the developers share it as
`A380X-sounds.zip`). See `docs/A330_SOUND_FILL.md`.

**Safety**
- It refuses to run while X-Plane is open.
- It never writes through a linked `Aircraft/A380X-XP12` folder.
- It asks before updating an `A380X-XP12` folder it did not install.
- It keeps the aircraft's X-Plane prefs file.

**GitHub limits:** the latest version comes from git's own endpoint. The file list is one GitHub API request per new
version and is cached on the computer. If GitHub's 60-requests-an-hour limit for a network is reached, the installer
says when to try again.

## Building

Run `installer/build.sh <output folder>` on a Mac with the Xcode command line tools, MinGW-w64 and Python 3 + Pillow.
It:
- runs the engine self-test;
- draws the icons from `flightcore_logo.png`;
- builds the universal macOS app and the `.dmg` (ad-hoc signed);
- builds the Windows `.exe` (static, system DLLs only).

| Path | Contents |
| --- | --- |
| `core/` | Engine (C11): GitHub listing, Git LFS pointers, 4 parallel workers, sha1 / sha256, modes, liveries, marker file `A380X-installer.txt` |
| `mac/` | libcurl + POSIX platform layer, Cocoa window (`app.m`) |
| `win/` | WinHTTP + Win32 platform layer and window, resources and manifest |
| `cli/` | Test tool: `--selftest`, `--detect`, `--check`, `--import`, `--install <xplane> [--mode update\|repair\|reinstall\|uninstall] [--exclude NAME] [--only prefix]` |
| `download/` | The built installers and screenshots |
