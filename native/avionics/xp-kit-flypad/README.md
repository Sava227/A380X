# The tablets' page: FlyByWire's A380X flyPad in X-Plane

`dist/efb.html` is what both cockpit tablets show: the flyPad of FlyByWire's A380X (flyPadOS 3), built from FlyByWire's
own source, a bridge that gives it X-Plane's values and our plugin's functions, and a few pages for what this aircraft
has in addition. How the page and the plugin talk to each other: [docs/EFB_DEVELOPMENT.md](../../../docs/EFB_DEVELOPMENT.md).

Licence: GPL-3.0, as FlyByWire's source. `NOTICE.txt` and `dist/licenses.txt` go with the page into the aircraft.

## Folder

| Path | Content |
| --- | --- |
| `build.mjs` | Builds the page. FlyByWire's files are never edited; the build applies `patches/` to them |
| `template.html` | The page around the script; starts the flyPad with the plugin's first frame |
| `src/` | The bridge: frames and actions (`bridge.ts`), simulator variables (`vars.ts`), saved settings (`store.ts`), the simulator's script environment (`globals.ts`), web answers through the plugin (`network.ts`), our pages (`shell.tsx`, `pages/`), whole files of FlyByWire's we replace (`overrides/`) |
| `patches/` | What changes in FlyByWire's files and texts, one module per subject |
| `Fonts/efb/` | The fonts of the page, from FlyByWire's aircraft, with their licence |
| `dist/` | The built page, the licences of the libraries inside it, and the hashes of the sources it was built from |
| `package.json`, `package-lock.json` | The libraries needed to build |

## Build

Needs Node.js 18 or newer, about 500 MB of disk and the internet (only the first time).

```sh
mkdir flypad-workspace && cd flypad-workspace
cp <repository>/native/avionics/xp-kit-flypad/package*.json . && npm ci
git clone --filter=blob:none --no-checkout https://github.com/flybywiresim/aircraft.git fbw
A=fbw-a380x/src/base/flybywire-aircraft-a380-842
git -C fbw sparse-checkout set fbw-common/src/systems fbw-common/src/typings fbw-a32nx/src/systems fbw-a380x/src/systems \
    fbw-a380x/src/localization $A/config $A/html_ui/Fonts/fbw-a380x/EFB \
    $A/html_ui/Pages/VCockpit/Instruments/Airliners/FlyByWire_A380/EFB
git -C fbw checkout 2baa2b35eadaf4c78e172ce41bbe6b40b4aeafb2
node <repository>/native/avionics/xp-kit-flypad/build.mjs .
```

The aircraft build (`native/avionics/build.py`) packages `dist/` and refuses a page that is older than its sources, so
build the page after every change here and keep `dist/` in the repository with it.

## Change something

- **Small change in FlyByWire's page:** a `[find, replace]` pair in `patches/<subject>.mjs`. Each `find` must occur exactly
  once in the file; the build stops when it does not, so a newer FlyByWire version cannot lose a change silently.
- **Text:** `texts: {'Settings.SomePage.SomeText': 'New text'}` there. The other languages then show the English text.
- **Value the page reads or writes:** `src/vars.ts`. `node tools/flypad_dependencies.mjs <workspace> <inputs>` lists the
  simulator variables in the page that the bridge does not handle.
- **Own page:** `src/pages/`, with its button in `src/shell.tsx`. Use FlyByWire's components and theme classes.
- The page has no network, no mouse and no keyboard of its own. The plugin passes on the touches of the cockpit screens
  and fetches what the pilot asks for.
- A tablet is drawn again only when the page changed: no endless animations, and no timer that changes the picture while
  nothing happens.

## See it without X-Plane

`tools/efb_session.m` runs the built page in macOS WebKit against the plugin's own code and a mock X-Plane, taps it by a
script and takes pictures:

```sh
clang -fobjc-arc -framework Cocoa -framework WebKit tools/efb_session.m -o efb_session
efb_session <folder of package_efb>/efb.html <test_efb_adapter> <folder for settings> tools/efb_page_check.script pictures
```

`native/avionics/build.py` does exactly this with every build; its pictures are in `efb-previews/` of the output folder.

## A newer FlyByWire version

Check out the new revision in the workspace, set `FBW_REVISION` in `build.mjs` (and in `NOTICE.txt`), build, repair the
patches the build complains about, compare `tools/flypad_dependencies.mjs` before and after, and look at every page.
