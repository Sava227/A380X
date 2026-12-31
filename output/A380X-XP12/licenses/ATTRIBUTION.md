# Who made what, and what you may do with it

A380X-XP12 is a free, non-commercial Airbus A380-842 for X-Plane 12. The aircraft as a whole may not be sold: its model and
its aircraft file are licensed for non-commercial use only. It is not made, approved or supported by Airbus, FlyByWire
Simulations, Laminar Research, Microsoft or anybody else who is named here. Names and trademarks belong to their owners.

This is version 0.2.0-beta.20261231.

| Part | From | Licence |
| --- | --- | --- |
| 3D model and pictures (`objects`, `textures`) | FlyByWire Simulations, `flybywiresim/aircraft-large-files` | CC BY-NC 4.0 |
| Displays, flyPad, many system rules (`plugins/A380XAvionics`) | FlyByWire Simulations, `flybywiresim/aircraft` | GPL-3.0 |
| Terrain on the ND (in `A380XAvionics`) | FlyByWire Simulations, `flybywiresim/simbridge` | GPL-3.0 |
| Aircraft files `*.acf` and `airfoils` | `mSparks43/747-400` | CC BY-NC-SA 4.0 |
| Brake to vacate, runway overrun warnings | Project XWB | MIT |
| All other plugins and code, ground vehicles, jet bridge | this project | GPL-3.0-or-later |
| Sounds | see `sounds/ORIGIN.txt` | see there |
| Liveries | their painters, see `README.txt` in each livery | see there |

## The 3D model

Original FlyByWire 3D assets, Creative Commons Attribution-NonCommercial 4.0 International:
<https://creativecommons.org/licenses/by-nc/4.0/>. Revision `5f07408bfec09c66dd6b5c5e484027f64664fb43` of
<https://github.com/flybywiresim/aircraft-large-files>. Changed for X-Plane: converted to X-Plane's formats, joints and
animations made again, pictures repaired and scaled, parts added (ground vehicles, jet bridge, windows, engine looks).
FlyByWire writes that some assets of its aircraft may come from Microsoft Flight Simulator and stay under Microsoft's Game
Content Usage Rules.

## The program code, and where its source is

FlyByWire's code: revision `2baa2b35eadaf4c78e172ce41bbe6b40b4aeafb2` of <https://github.com/flybywiresim/aircraft>, and
revision `f5932323e2f21dd44a5fcfa3e3aab0cdb35b2f36` of <https://github.com/flybywiresim/simbridge>. GPL-3.0, text in
`GPL-3.0.txt`. Changed: compiled for X-Plane, partly translated to C, with changes and pages of our own.

The complete source of the plugins in this folder, with the tools and scripts that build them, is free at
<https://github.com/Sava227/A380X>. The file `VERSION` there names the version it belongs to. You may use, change and pass on
the code under the GNU General Public License, version 3 or later for our own part. There is no warranty.

## The aircraft files

`A380X-XP12.acf`, `A380X-XP12_NoCabin.acf` and `airfoils` began as those of <https://github.com/mSparks43/747-400>, revision
`041c9ffa4b2b0c72a4aad36643759b7cace836c0`, Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International, text in
`mSparks-747-400-CC-BY-NC-SA-4.0.txt`. Changed: its objects and its cockpit were removed; dimensions, wings, masses, engines
and systems are those of an A380. The changed files stay under the same licence.

## Libraries, fonts and data

- Libraries and fonts inside the flyPad: `flypad-notice.txt`, `flypad-licenses.txt` and `Fonts/efb/OFL.txt` in
  `plugins/A380XAvionics/*/xp-kit`.
- Microsoft WebView2 loader: `plugins/A380XAvionics/win_x64/WebView2-LICENSE.txt`.
- Python 3.14 and the libraries that come with it: `plugins/A380XAvionics/win_x64/python/LICENSE.txt`.
- Everything else, and OpenStreetMap: `THIRD-PARTY-NOTICES.txt` in this folder.
