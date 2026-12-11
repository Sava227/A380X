-- A380X WASM Import: drop the FlyByWire A380X package folder (flybywire-aircraft-a380-842) on this app.
-- It runs the bundled a380x-wasm-tool in Terminal (so the result stays readable): the FlyByWire WASM modules,
-- the A380XWasm plugin (mac_x64, win_x64), simvars.lua and config.json go into the X-Plane A380X
-- ("A380X-XP12 Latest" in X-Plane 12's Aircraft folder), every module is test-run and the sounds are checked.
-- Built by native/wasm/package_droplet.sh.
on open dropped
	set pkg to POSIX path of (item 1 of dropped)
	set tool to POSIX path of (path to resource "a380x-wasm-tool")
	set pluginDir to (POSIX path of (path to me)) & "Contents/Resources/plugins"
	tell application "Terminal"
		activate
		do script quoted form of tool & " import " & quoted form of pkg & " --plugins " & quoted form of pluginDir
	end tell
end open

on run
	display dialog "Drag the FlyByWire A380X package folder (flybywire-aircraft-a380-842) onto this app." & return & return & "It installs FlyByWire's A380X WASM modules and the A380XWasm plugin into the X-Plane A380X (A380X-XP12 Latest), test-runs every module and checks the sounds. Undo: a380x-wasm-tool uninstall." buttons {"OK"} default button 1 with title "A380X WASM Import"
end run
