# Reporting a fault

1. **Look first**: flyPad, Settings, About, Aircraft Check. A row with "Look here" says what to do. Often that is all.
2. **Still wrong?** Leave everything as it is and press Write Report on that page. Without a flyPad: X-Plane's Aircraft menu, Write Fault Report, or a key for `a380x/xp12/check/report`.
3. **Take two files** out of the X-Plane 12 folder before you start X-Plane again: `Output/A380X-XP12_report.txt` and `Log.txt`. Every start begins a new `Log.txt`; newer versions of X-Plane keep the last ones in `Output/Log Archive`.
4. **What is in them**: the report holds no names, codes or folders. `Log.txt` is X-Plane's own file and names the folders of your computer, perhaps with your name in them: replace it with a text editor if you mind.
5. **X-Plane has crashed**: copy `Log.txt` before the next start, or take the one of that flight out of `Output/Log Archive`. Then start X-Plane again, load the aircraft and write a report all the same.
6. **Say what you did**: airport, phase of the flight, and which buttons in which order.
7. **Say what you saw** and what you expected instead. With a time (UTC, as on the flyPad) we find the place in the log.
8. **Say how often**: every time, sometimes or once, and whether the version before had it too. The version is in the report's fourth line.
9. **Add a picture**. For displays, lights, textures and 3D parts it says more than words.
10. **Send it** to [github.com/Sava227/A380X, Issues](https://github.com/Sava227/A380X/issues), one fault in one report, both files attached.
